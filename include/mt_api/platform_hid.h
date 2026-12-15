/* mt_api/platform_hid.h — HID-ввод (Agent 07).
 *
 * Финальный путь в дереве: include/mt_api/platform_hid.h.
 * Расширяет INTERFACES_BASELINE.md §6 (append-only); имена и семантика базовых функций
 * сохранены: hid_init, hid_enumerate, hid_open, hid_poll, hid_shutdown, hid_apply_profile.
 *
 * Инварианты:
 *  - Единицы ввода: каналы -1..+1 (AETR: 0=Roll/A, 1=Pitch/E, 2=Throttle/T, 3=Yaw/R,
 *    4..15=Aux1..Aux12), rc_us 1000..2000 мкс. Время — только mt_tick_t (1/8000 с).
 *  - Поток опроса (desktop) владеет устройством и SPSC-очередью; sim-поток вызывает
 *    hid_tick_begin() ровно один раз на тик. См. hid_design.md.
 *  - hid_apply_profile() и hid_to_rc() — чистые детерминированные функции (float32,
 *    только +,-,*,/ и saturate; одинаковый результат на всех платформах).
 *  - Ни одна функция не аллоцирует память в тике. Аллокации — только hid_init/enumerate/
 *    open/profile_from_json (через mt_alloc из mt_types.h).
 *  - device_ts_us — монотонная метка хоста (мкс), НЕ время симуляции; в логику и хеши
 *    состояния не входит, используется только для диагностики задержки.
 */
#ifndef MT_API_PLATFORM_HID_H
#define MT_API_PLATFORM_HID_H

#include "mt_api/mt_types.h"
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ------------------------------------------------------------------------- */
/* Константы                                                                  */
/* ------------------------------------------------------------------------- */
#define HID_MAX_CHANNELS      16u
#define HID_MAX_AXES          8u
#define HID_MAX_SWITCHES      8u
#define HID_QUEUE_CAP         32u    /* степень двойки, слоты SPSC */
#define HID_REPLAY_CAP        64u    /* степень двойки, буфер реплея */
#define HID_DEFAULT_POLL_HZ   1000u
#define HID_DEFAULT_TIMEOUT_MS 50u   /* 400 тиков 8 кГц */
#define HID_DEVICE_ANY        0xFFFFFFFFu

typedef enum {
    HID_BACKEND_AUTO         = 0,  /* desktop: HIDAPI; web: WebHID -> Gamepad -> Keyboard */
    HID_BACKEND_HIDAPI       = 1,  /* встроенный HIDAPI SDL3 (SDL_hidapi.h), desktop */
    HID_BACKEND_SDL_JOYSTICK = 2,  /* SDL_Joystick/Gamepad API, fallback для XInput/BLE */
    HID_BACKEND_WEBHID       = 3,  /* navigator.hid (Chromium), web */
    HID_BACKEND_GAMEPAD      = 4,  /* navigator.getGamepads(), web fallback */
    HID_BACKEND_KEYBOARD     = 5,  /* клавиатура -> виртуальные оси */
    HID_BACKEND_REPLAY       = 6   /* виртуальный источник (реплей/тесты) */
} hid_backend;

typedef enum {
    HID_CHMAP_AETR = 0,  /* входные оси: A,E,T,R (по умолчанию) */
    HID_CHMAP_TAER = 1   /* T,A,E,R (Spektrum/часть пультов) */
} hid_channel_map;

typedef enum {
    HID_MODE_LIVE   = 0,
    HID_MODE_REPLAY = 1
} hid_mode;

/* axis flags (hid_axis_field.flags) */
#define HID_AXIS_FLAG_SIGNED    0x01u
#define HID_AXIS_FLAG_RELATIVE  0x02u

/* mt_input_sample.switches: 2 бита на свитч, биты (2*i, 2*i+1) = позиция 0..2
 * (0 — нижняя/выключено, 1 — середина, 2 — верх/включено). Свитчи 0..15. */

/* hid_raw_sample.flags */
#define HID_RAW_FLAG_SYNTHETIC  0x01u  /* сгенерирован программно (keyboard/gamepad/инъекция) */
#define HID_RAW_FLAG_DISCONNECT 0x02u  /* маркер разрыва: устройство закрыто */

/* mt_input_tick_sample.flags */
#define HID_TICK_NEW          0x01u  /* на этом тике применён новый сэмпл устройства */
#define HID_TICK_HOLD         0x02u  /* ZOH: удерживается предыдущее значение */
#define HID_TICK_COALESCED    0x04u  /* очередь была >1: промежуточные сэмплы отброшены */
#define HID_TICK_FAILSAFE     0x08u  /* таймаут/нет устройства: failsafe-значения */
#define HID_TICK_DISCONNECTED 0x10u  /* устройство отсутствует */
#define HID_TICK_VALID        0x80u  /* структура заполнена корректно */

/* hid_device_config.flags */
#define HID_OPEN_AUTO_RECONNECT     0x01u /* переоткрывать при hot-plug */
#define HID_OPEN_KEYBOARD_FALLBACK  0x02u /* если устройство не найдено — клавиатура */
#define HID_OPEN_STATS_WALLCLOCK    0x04u /* мерить задержку по device_ts_us (диагностика) */

/* hid_status.event_flags (сбрасываются при hid_get_status) */
#define HID_EVT_ATTACHED     0x01u
#define HID_EVT_DETACHED     0x02u
#define HID_EVT_OPEN_FAILED  0x04u

/* hid_status.flags */
#define HID_STATUS_HAS_SAMPLE 0x01u
#define HID_STATUS_REPLAY     0x02u
#define HID_STATUS_WEB        0x04u

/* hid_profile.flags */
#define HID_PROFILE_THROTTLE_IS_CH2 0x01u /* канонический ch[2] — газ (по умолчанию всегда) */

/* ------------------------------------------------------------------------- */
/* Устройство и конфигурация                                                  */
/* ------------------------------------------------------------------------- */

/* Префикс полей совпадает с api_contracts.md Agent 01 (v0.1); расширения — после. */
typedef struct {
    uint16_t vendor_id, product_id;
    char     path[256];
    char     serial[64];
    char     product[128];
    uint8_t  is_gamepad;
    uint8_t  _pad[3];
    /* --- extensions v1 --- */
    uint16_t usage_page;
    uint16_t usage;
    uint16_t release_number;
    uint8_t  interface_number;
    uint8_t  bus;            /* 0 неизвестно, 1 USB, 2 Bluetooth, 3 виртуальный */
    uint8_t  backend;        /* hid_backend, которым найдено устройство */
    uint8_t  report_len;     /* размер input report (payload), 0 = неизвестно */
    uint16_t poll_hz_max;    /* оценка по bInterval/дескриптору, 0 = неизвестно */
    uint16_t _pad2;
} hid_device_info;

/* Префикс hid_device_config совпадает с api_contracts.md Agent 01; расширения — после. */
typedef struct {
    uint32_t struct_size;
    uint16_t vendor_id, product_id;
    uint32_t report_id;
    uint32_t report_size;
    uint32_t poll_hz;        /* 1000; 0 => HID_DEFAULT_POLL_HZ */
    uint8_t  channels;       /* 16 */
    uint8_t  _pad[3];
    /* --- extensions v1 --- */
    hid_backend backend;     /* AUTO: hidapi (desktop) / webhid (web) */
    uint32_t flags;          /* HID_OPEN_* */
    uint16_t read_timeout_ms;/* 1..10, 0 => 1 мс (один USB FS кадр) */
    uint16_t _pad2;
    char     path[256];      /* непустой => открыть конкретный путь из hid_enumerate() */
} hid_device_config;

/* Сырой сэмпл: логические единицы отчёта до калибровки. 64 байта (static_assert в .c). */
typedef struct {
    uint64_t seq;            /* монотонный номер сэмпла, присваивает поток опроса */
    uint64_t device_ts_us;   /* монотонная метка чтения отчёта (мкс), 0 = нет */
    int32_t  axis_raw[HID_MAX_AXES]; /* логические единицы (например 0..2047) */
    uint32_t buttons;        /* до 32 кнопок, бит 0 = button 1 */
    uint32_t tick_hint;      /* значение счётчика тиков на момент push (для queue_latency) */
    uint8_t  axis_count;     /* 0..8 */
    uint8_t  button_count;   /* 0..32 */
    uint8_t  report_len;     /* байт в отчёте */
    uint8_t  flags;          /* HID_RAW_FLAG_* */
    uint8_t  _pad[4];
} hid_raw_sample;

/* Базовый сэмпл (INTERFACES_BASELINE §6) + явный padding.
 * ch[16] в hid_poll(): нормализованные и калиброванные активным профилем каналы (AETR). */
typedef struct {
    uint64_t seq;
    uint64_t device_ts_us;
    float    ch[HID_MAX_CHANNELS]; /* -1..+1, AETR */
    uint32_t switches;             /* 2 бита на свитч (0..2) */
    uint8_t  connected;
    uint8_t  _pad[3];
} mt_input_sample;

/* Сэмпл, привязанный к тику симуляции (реплей и FC). */
typedef struct {
    mt_tick_t tick;          /* тик, на котором значение вступает в силу */
    uint64_t  seq;           /* seq сэмпла устройства; 0 для синтетики/failsafe */
    float     ch[HID_MAX_CHANNELS]; /* калиброванные, AETR, -1..+1 */
    uint32_t  switches;      /* 2 бита на свитч */
    uint8_t   flags;         /* HID_TICK_* */
    uint8_t   channel_count; /* 1..16 */
    uint8_t   queue_depth;   /* 0..31: сколько сэмплов было в очереди при применении */
    uint8_t   _pad;
} mt_input_tick_sample;

/* ABI-совместим с fc_rc_input (Agent 02, mt_api_fc_sitl.h). static_assert в mt_app. */
typedef struct {
    uint16_t rc_us[16];      /* [0]=Roll [1]=Pitch [2]=Yaw [3]=Throttle [4..15]=Aux1..12 */
    uint8_t  switch_state[16]; /* [i] = позиция свитча на AUX i (0..2), 0xFF = свитча нет */
    uint8_t  channel_count;  /* 16 */
    uint8_t  reserved[3];
} mt_rc_frame;

/* ------------------------------------------------------------------------- */
/* Профиль, раскладка отчёта, калибровка                                     */
/* ------------------------------------------------------------------------- */

/* Поле оси в input report. bit_offset считается от начала payload (после Report ID),
 * младший бит первого байта = бит 0 (HID little-endian bit packing). */
typedef struct {
    uint16_t usage;          /* HID usage (0x30..0x37 Generic Desktop, 0x02xx Sim) */
    uint16_t bit_offset;     /* бит от начала payload */
    uint8_t  bit_size;       /* 1..32 */
    uint8_t  flags;          /* HID_AXIS_FLAG_* */
    int32_t  logical_min;
    int32_t  logical_max;
} hid_axis_field;

typedef struct {
    uint8_t  report_id;      /* 0 = не numbered */
    uint8_t  axis_count;     /* 0 => layout не задан, парсить дескриптор устройства */
    uint8_t  button_offset;  /* байт от начала payload; 0xFF = кнопок нет */
    uint8_t  button_count;   /* 0..32 */
    hid_axis_field axis[HID_MAX_AXES];
} hid_report_layout;

typedef struct {
    uint8_t  source;         /* 0 = ось (index = индекс оси layout), 1 = кнопка (бит button) */
    uint8_t  index;          /* ось 0..7 или бит кнопки 0..31 */
    uint8_t  positions;      /* 2 или 3 */
    uint8_t  aux_channel;    /* 0..11 => канонический канал 4+aux; 0xFF = не выводить */
    int16_t  threshold_milli[2]; /* пороги переключения, тысячные доли -1000..1000 */
    uint8_t  flags;          /* бит0: инвертировать позиции */
    uint8_t  _pad;
    char     name[16];       /* "arm", "mode", "beeper" ... */
} hid_switch_cfg;            /* 26 байт (выравнивание 2) */

/* Префикс hid_profile совпадает с api_contracts.md Agent 01; расширения — после.
 * Массивы [16] индексируются КАНОНИЧЕСКИМ каналом (0=A,1=E,2=T,3=R,4..=Aux). */
typedef struct {
    uint32_t struct_size;
    float    deadband[HID_MAX_CHANNELS]; /* 0..0.5; 0 => 0 */
    float    min[HID_MAX_CHANNELS], max[HID_MAX_CHANNELS]; /* НОРМИРОВАННЫЕ ед. оси -1..+1
                                                              (из logical min/max); 0,0 => -1,+1.
                                                              В JSON задаются в raw counts и
                                                              переводятся hid_profile_from_json(). */
    float    expo[HID_MAX_CHANNELS];     /* 0..1 */
    float    rate[HID_MAX_CHANNELS];     /* 0.1..2.0; 0 => 1.0 */
    uint8_t  invert[HID_MAX_CHANNELS];   /* 0/1 */
    /* --- extensions v1 (append-only) --- */
    uint32_t format_version; /* = 1 */
    char     name[32];
    uint32_t flags;          /* HID_PROFILE_* */
    float    center[HID_MAX_CHANNELS];   /* нормированные ед.; вне (min,max) => (min+max)/2 */
    float    trim[HID_MAX_CHANNELS];     /* -0.5..0.5 */
    uint8_t  src_axis[HID_MAX_CHANNELS]; /* индекс оси layout 0..7; 0xFF = не ось */
    uint8_t  channel_map;    /* hid_channel_map (справочно; маппинг задаёт src_axis) */
    uint8_t  channel_count;  /* 1..16 */
    uint8_t  switch_count;   /* 0..8 */
    hid_backend backend;     /* предпочтительный бэкенд */
    uint16_t vendor_id, product_id; /* 0 = wildcard */
    uint16_t usage_page, usage;     /* 0 = wildcard */
    uint16_t poll_hz;        /* 0 => 1000 */
    uint16_t failsafe_timeout_ms;   /* 0 => 50 */
    uint8_t  failsafe_hold_aux;     /* 1 = удерживать aux-каналы при failsafe */
    uint8_t  failsafe_throttle;     /* 0 = 1000 мкс (низ), 1 = 1500 мкс (центр) */
    uint8_t  _pad[2];
    uint32_t report_id;
    uint8_t  report_size;    /* payload байт; 0 = из устройства */
    uint8_t  _pad2[3];
    hid_report_layout layout;
    hid_switch_cfg switches[HID_MAX_SWITCHES];
} hid_profile;

typedef struct {
    uint32_t samples;
    int32_t  min[HID_MAX_AXES];
    int32_t  max[HID_MAX_AXES];
    int32_t  center[HID_MAX_AXES];
    uint8_t  has_center;
    uint8_t  axis_count;
    uint8_t  _pad[2];
} hid_calibration;

/* ------------------------------------------------------------------------- */
/* Статус и диагностика                                                      */
/* ------------------------------------------------------------------------- */
typedef struct {
    uint32_t struct_size;
    uint8_t  connected;      /* 1: устройство открыто и сэмплы не старше таймаута */
    uint8_t  backend;        /* hid_backend фактический */
    uint8_t  flags;          /* HID_STATUS_* */
    uint8_t  _pad0;
    float    sample_rate_hz; /* EMA частоты новых сэмплов */
    uint32_t queue_depth;    /* заполнение SPSC сейчас */
    uint32_t queue_depth_max;
    uint64_t samples_produced;  /* прочитано отчётов устройством */
    uint64_t samples_consumed;  /* применено на тиках (HID_TICK_NEW) */
    uint64_t samples_coalesced; /* отброшено потребителем при overrun */
    uint64_t samples_dropped;   /* отброшено производителем (очередь полна) */
    uint64_t samples_held;      /* тиков ZOH */
    uint64_t seq_gaps;          /* пропуски seq (потери на шине/USB) */
    uint64_t timeouts;          /* переходы в failsafe по таймауту */
    uint32_t latency_ticks_p50; /* queue_latency_ticks (детерминированно, без wall clock) */
    uint32_t latency_ticks_p99;
    uint32_t latency_ticks_max;
    uint32_t wall_p50_us;       /* только при HID_OPEN_STATS_WALLCLOCK (диагностика) */
    uint32_t wall_p99_us;
    uint32_t wall_max_us;
    uint32_t event_flags;       /* HID_EVT_*; сбрасывается при чтении */
    uint32_t _pad2;
} hid_status;

/* ------------------------------------------------------------------------- */
/* Базовый API (INTERFACES_BASELINE §6)                                       */
/* ------------------------------------------------------------------------- */

/* thread: main, однократно до hid_enumerate/hid_open.
 * owns: внутренний синглтон (арена, дескрипторы).
 * deterministic: n/a. Возвращает 0 при успехе, <0 при ошибке. */
int hid_init(void);

/* thread: main. Освобождает ресурсы; после вызова допустим повторный hid_init.
 * owns: закрывает устройство и поток опроса (join). deterministic: n/a. */
void hid_shutdown(void);

/* thread: main (или поток опроса до старта чтения). Заполняет до cap устройств,
 * сохраняет снимок в внутренней таблице для hid_open(). Возвращает число устройств
 * (>=0) или <0 при ошибке. Аллокаций в тике нет. deterministic: n/a. */
int hid_enumerate(hid_device_info* out, int cap);

/* device_id: индекс из последнего hid_enumerate() либо HID_DEVICE_ANY (первое
 * подходящее под cfg/активный профиль). cfg == NULL => параметры из активного профиля
 * (backend AUTO, poll 1000 Гц). Запускает поток опроса (desktop) / подписку WebHID (web).
 * thread: main. owns: устройство/поток. deterministic: n/a. 0 = успех. */
int hid_open(mt_id_t device_id, const hid_device_config* cfg);

/* Закрывает текущее устройство и останавливает поток опроса; сэмплы очереди
 * сохраняются до вычитывания. thread: main. deterministic: n/a. 0 = успех. */
int hid_close(void);

/* Drain SPSC-очереди без привязки к тикам (устаревший/отладочный путь, тесты, UI).
 * Каждый сэмпл: нормализация по logical_min/max + hid_apply_profile активным профилем.
 * НЕ сочетать с hid_tick_begin() на одном потоке (оба потребляют очередь).
 * thread: sim/main (один потребитель). deterministic: да (при одинаковых raw и профиле).
 * Возвращает число записанных сэмплов 0..cap. */
int hid_poll(mt_input_sample* out, int cap);

/* Чистая функция: вычисляет позиции свитчей из нормированных осей и кнопок.
 * axes_norm[0..7] — -1..+1 по осям layout (ось i = p->layout.axis[i], после logical
 * normalization); buttons — битовая маска кнопок (бит 0 = button 1).
 * Результат — упакованные позиции: 2 бита на свитч i (0..2), клампится по positions.
 * thread: any (чистая). deterministic: да. 0 аллокаций. */
uint32_t hid_eval_switches(const hid_profile* p, const float axes_norm[HID_MAX_AXES],
                           uint32_t buttons);

/* Чистая функция калибровки/кривых: raw -> out_ch[16] (канонические каналы, AETR).
 * raw->ch[c]: нормированное -1..+1 значение оси для канала c (для каналов с
 *   src_axis[c] != 0xFF; для aux/switch-каналов игнорируется).
 * raw->switches: упакованные позиции свитчей (результат hid_eval_switches): 2 бита на
 *   свитч, 0..2.
 * Порядок для каждого канала: split-scale(min/center/max) -> invert -> deadband ->
 * expo -> rate -> trim -> clamp[-1,1]. Aux-канал 4+i свитча с aux_channel=i получает
 * -1.0 / 0.0 / +1.0 (позиции 0 / 1 / 2; для 2-позиционного позиции 0 -> -1, 1 -> +1).
 * thread: any (чистая). deterministic: да (float32, без libm, saturate). 0 аллокаций. */
void hid_apply_profile(const hid_profile* p, const mt_input_sample* raw, float out_ch[16]);

/* ------------------------------------------------------------------------- */
/* Расширения: профиль, канонический путь «сэмпл -> тик»                      */
/* ------------------------------------------------------------------------- */

/* Устанавливает активный профиль (копируется внутрь). Применяется со следующего тика.
 * thread: sim/main. deterministic: да (вход входит в конфиг реплея). 0 = успех. */
int hid_set_profile(const hid_profile* p);

/* Возвращает указатель на внутреннюю копию активного профиля (валиден до следующего
 * hid_set_profile/hid_shutdown). thread: any (read-only). */
const hid_profile* hid_get_profile(void);

/* Парсит JSON профиля (схема — presets/input_profile_elrs.json, format_version 1),
 * валидирует диапазоны и заполняет out. err/err_cap — текст ошибки (может быть NULL).
 * thread: main. owns: аллокации временные (арена на стеке/куче вне тика).
 * deterministic: да. 0 = успех, <0 = ошибка (err заполнен). */
int hid_profile_from_json(const char* json, size_t len, hid_profile* out,
                          char* err, size_t err_cap);

/* Канонический вызов на каждый тик симуляции (ровно один раз на тик, до fc_set_rc).
 * Политика LIVE: ZOH; максимум 1 применённый сэмпл на тик; при >=2 сэмплах в очереди
 * применяется самый свежий, остальные отбрасываются (HID_TICK_COALESCED); при пустой
 * очереди удерживается предыдущее значение (HID_TICK_HOLD), после failsafe_timeout_ms
 * без новых сэмплов — failsafe (HID_TICK_FAILSAFE). REPLAY: сэмплы выдаются по
 * записанным тикам без coalescing.
 * thread: sim. deterministic: да для фиксированного входного потока (в LIVE вход =
 * содержимое очереди на момент тика; записанный tick-sample-поток — источник реплея).
 * 0 = успех (out всегда заполнен), <0 = ошибка аргументов. 0 аллокаций. */
int hid_tick_begin(mt_tick_t tick, mt_input_tick_sample* out);

/* Последний применённый tick-сэмпл (для UI/OSD/отладки, без побочных эффектов).
 * thread: any (копия под seqlock). 0 = успех. */
int hid_get_last_sample(mt_input_tick_sample* out);

/* Конвертация канонического сэмпла в кадр RC для fc_sitl (чистая, детерминированная):
 * ch (AETR) -> rc_us ([Roll, Pitch, Yaw, Throttle, Aux1..12], 1000..2000);
 * ch[4+i] (-1/0/+1) -> switch_state[i] (0/1/2; 0xFF если канал не свитч).
 * Формула: us = 1500 + round_half_away(ch * 500), clamp [1000, 2000].
 * thread: any. deterministic: да. 0 аллокаций. */
void hid_to_rc(const mt_input_tick_sample* s, mt_rc_frame* out);

/* ------------------------------------------------------------------------- */
/* Расширения: сырые сэмплы и калибровка                                      */
/* ------------------------------------------------------------------------- */

/* Drain сырых сэмплов (для экрана калибровки). Взаимоисключимо с hid_tick_begin.
 * thread: sim/main (один потребитель). Возвращает 0..cap. */
int hid_poll_raw(hid_raw_sample* out, int cap);

/* thread: main. Сбрасывает аккумулятор калибровки. */
void hid_calibration_begin(hid_calibration* c);
/* Подать сырой сэмпл (пользователь двигает стики по кругу): обновляет min/max.
 * thread: main. */
void hid_calibration_update(hid_calibration* c, const hid_raw_sample* r);
/* Снять центр покоя (стики отпущены). thread: main. */
void hid_calibration_capture_center(hid_calibration* c, const hid_raw_sample* r);
/* Записать min/center/max (raw counts -> нормированные -1..+1 по logical_min/max оси
 * layout) в p->min/max/center для каналов, у которых src_axis == i.
 * thread: main. deterministic: да. 0 = успех, <0 если калибровка неполная. */
int hid_calibration_finish(const hid_calibration* c, const hid_report_layout* layout,
                           hid_profile* p);

/* ------------------------------------------------------------------------- */
/* Расширения: реплей, инъекция, web                                          */
/* ------------------------------------------------------------------------- */

/* Переводит модуль в HID_MODE_REPLAY с тика start_tick: hid_tick_begin() выдаёт
 * записанные сэмплы по их tick (ZOH между ними). Живое устройство игнорируется.
 * thread: main/sim до первого hid_tick_begin. 0 = успех. */
int hid_replay_begin(mt_tick_t start_tick);
/* Добавляет запись в буфер реплея (до HID_REPLAY_CAP; тики обязаны возрастать).
 * ch — уже калиброванные каналы (как в mt_input_tick_sample). 0 = успех. */
int hid_replay_push(mt_tick_t tick, uint64_t seq, const float ch[HID_MAX_CHANNELS],
                    uint32_t switches, uint8_t connected);
/* Выход из реплея (HID_MODE_LIVE). */
void hid_replay_end(void);

/* Запрос устройства у пользователя (web: navigator.hid.requestDevice; требует
 * user gesture — вызывать из обработчика клика; desktop: no-op, возвращает 0).
 * thread: main. 0 = запрос отправлен/не требуется, <0 = недоступно. */
int hid_request_device(void);

/* Инъекция сырого сэмпла в SPSC-очередь (web-глю, тесты, виртуальный источник).
 * seq/device_ts_us/tick_hint заполняются, если нулевые. Потокобезопасно (SPSC producer).
 * Возвращает 0 или <0 если очередь полна. deterministic: n/a. */
int hid_inject_sample(const hid_raw_sample* raw);

/* Доступность бэкенда на текущей платформе: 1 = да, 0 = нет. thread: any. */
int hid_backend_supported(hid_backend b);

/* Снимок статуса; сбрасывает event_flags. thread: any. 0 аллокаций. */
void hid_get_status(hid_status* out);

/* Сброс счётчиков/гистограмм (не трогает состояние устройства). thread: main. */
void hid_reset_stats(void);

#ifdef __cplusplus
}
#endif

#endif /* MT_API_PLATFORM_HID_H */
