# INTERFACES_BASELINE.md — базовые C-ABI контракты (v0.1, для всех 9 агентов)

Это исходная точка контрактов между модулями. Агенты уточняют и расширяют свои заголовки,
но **не меняют имена/семантику базовых функций без пометки «ОТКЛОНЕНИЕ»** и указания причины.
Итоговые версии сводятся оркестратором в `mt_api/` (каталог контрактов — источник истины).

## 0. Общие типы (`mt_api/mt_types.h`)

```c
#ifndef MT_TYPES_H
#define MT_TYPES_H
#include <stdint.h>
#include <stddef.h>

#define MT_TICK_HZ 8000u
#define MT_DT_S    (1.0f / (float)MT_TICK_HZ)   /* 1.25e-4f, ровно как float-константа */

typedef uint64_t mt_tick_t;
typedef uint32_t mt_id_t;
typedef struct { float x, y, z; }    mt_vec3;
typedef struct { float x, y, z, w; } mt_quat;         /* w — скалярная часть */
typedef struct {
    mt_vec3 pos;      /* world, m, Y-up */
    mt_quat rot;      /* FRD->world, единичный */
    mt_vec3 vel;      /* world, m/s */
    mt_vec3 ang_vel;  /* body FRD, rad/s */
} mt_pose;

/* Абстракция памяти; NULL allocator => libc malloc/free (только вне тика). */
typedef struct mt_alloc mt_alloc;
struct mt_alloc {
    void* (*alloc)(void* ctx, size_t size, size_t align);
    void  (*free)(void* ctx, void* ptr);
    void* ctx;
};

typedef enum { MT_OK = 0, MT_ERR_INVALID, MT_ERR_NOMEM, MT_ERR_CONFIG, MT_ERR_SIM } mt_status;
#endif
```

## 1. Поток данных по тикам

```
            hid_poll() -> mt_input_sample (тик, каналы, свитчи)
                               │
                               ▼
   fc_sitl: fc_set_rc() ───────────────┐
                                       ▼
   каждый тик 1/8000:
     1) core_physics: cp_step(fc_motor_out, ...) -> cp_state (снапшот)
     2) fc_sitl: синтетические IMU/VBAT/Current из cp_state ->
        fc_step(sensors) -> motor_out (DShot), OSD grid, MSP, Blackbox
     3) audio_synth: push(as_telemetry) (lock-free)
     4) render_retro / ui_layer: читают последний снапшот (60 Гц)
```

Ключевое: `fc_sitl` не вызывает `core_physics` и наоборот. Композицию делает `mt_app`.

## 2. `core_math` (`mt_api/core_math.h`)

```c
/* Детерминированная математика. Все функции побитово одинаковы на всех платформах.
 * Только +,-,*,/,sqrtf и собственные полиномы. */
float mt_sin(float x);
float mt_cos(float x);
float mt_tan(float x);
float mt_atan2(float y, float x);
float mt_exp(float x);
float mt_log(float x);
float mt_pow(float x, float y);
float mt_sqrt(float x);              /* = sqrtf, IEEE-exact */
float mt_rsqrt(float x);             /* приближение + 1 итерация Ньютона, фикс. формула */
float mt_saturate(float x);          /* clamp 0..1, NaN -> 0 */
float mt_lerp(float a, float b, float t);
float mt_clampf(float v, float lo, float hi);

void  mt_vec3_cross(mt_vec3* out, mt_vec3 a, mt_vec3 b);
float mt_vec3_dot(mt_vec3 a, mt_vec3 b);
void  mt_quat_mul(mt_quat* out, mt_quat a, mt_quat b);
void  mt_quat_normalize(mt_quat* q);
void  mt_quat_rotate_vec3(mt_vec3* out, mt_quat q, mt_vec3 v);
void  mt_quat_integrate_gyro(mt_quat* q, mt_vec3 gyro_rad_s, float dt); /* экспоненциальное отобр. */

/* Кадры: FRD <-> world (Y-up, -Z forward) */
mt_vec3 mt_frd_to_world(mt_quat q, mt_vec3 v_frd);
mt_vec3 mt_world_to_frd(mt_quat q, mt_vec3 v_world);

typedef struct { uint64_t s[4]; } mt_rng;
void     mt_rng_seed(mt_rng* r, uint64_t seed, uint64_t stream); /* SplitMix64 -> xoshiro256** */
uint32_t mt_rng_u32(mt_rng* r);
float    mt_rng_f32(mt_rng* r);       /* [0,1), 24 бита мантиссы, детерминированно */
float    mt_rng_gauss(mt_rng* r);     /* Box-Muller с mt_cos/mt_log */
```

## 3. `core_physics` (`mt_api/core_physics.h`)

```c
typedef struct cp_world cp_world;

/* --- Вход от рантайма: команды ESC, полученные из fc_sitl --- */
typedef struct {
    uint16_t dshot[4];        /* 0..2047, как в Betaflight (0 = idle/off, 48..2047 throttle) */
    float    motor_cmd[4];    /* 0..1 нормализованная команда (после DShot-декодера) */
    uint8_t  turtle_mode[4];  /* 0/1 — реверс */
} cp_esc_input;

/* --- Параметры модели (заполняются из JSON пресета дрона) --- */
typedef struct {
    float dry_mass_kg;
    float arm_len_m;
    float spin_dirs[4];          /* +1 / -1, порядок: FR, RL, FL, RR (Betaflight) */
    float battery_cells;
    /* мотор */ float kv, r_phase_ohm, l_phase_h, rotor_inertia_kgm2, motor_mass_kg, k_t_thermal;
    /* пропеллер */ float dia_in, pitch_in, inertia_prop_kgm2, cd0, c_t[16], c_q[16];
    /* аэро корпуса */ float drag_area[3], body_inertia[3], propwash_gain, ground_effect_h;
    /* аккумулятор */ int chemistry; /* 0 LiPo, 1 LiHV, 2 Li-Ion */ float cap_ah;
    float r0_ref, r1_ref, c1_f, r2_ref, c2_f, tau_temp; float cell_mass_kg;
    /* мир */ float gravity; float wind[3]; float turbulence_sigma; float ground_z;
} cp_desc;

/* --- Выход: снапшот (read-only для render/audio/ui) --- */
typedef struct {
    mt_tick_t tick;
    mt_pose pose;
    mt_vec3 accel_body;       /* FRD, m/s^2 (без гравитации = то, что видит акселерометр) */
    mt_vec3 gyro_body;        /* FRD, rad/s */
    float rpm[4];             /* об/мин текущие */
    float motor_cmd_applied[4];
    float thrust_n[4];
    float torque_nm[4];
    float vbat_v;             /* под нагрузкой */
    float ibat_a;             /* ток от АКБ */
    float soc;                /* 0..1 */
    float temp_cell_c;
    float esc_temp_c[4];
    float airspeed_m_s;
    uint32_t contact_flags;   /* биты касания по осям/точкам */
    float energy_used_wh;
} cp_state;

typedef struct { float wind[3]; float turbulence_seed; } cp_env_state;

cp_world* cp_create(const cp_desc* desc, const mt_alloc* alloc);
void      cp_destroy(cp_world* w);
void      cp_reset(cp_world* w, const cp_desc* desc, uint64_t seed);
void      cp_step(cp_world* w, const cp_esc_input* in, cp_state* out);   /* 1 тик = 1/8000 с */
void      cp_get_state(const cp_world* w, cp_state* out);
uint64_t  cp_state_hash(const cp_world* w);     /* xxHash64 канонического состояния */
int       cp_validate(const cp_desc* desc, char* err, size_t err_cap);
/* Подсистемы напрямую (для тестов и отдельной переиспользуемости): */
/* pt_* см. pt_api, cp_body_* см. ниже */
```

`core_physics` = фасад над `core_powertrain` (`pt_*`) и `core_body` (`cb_*`).

## 4. `core_powertrain` (`mt_api/core_powertrain.h`) — владелец Agent 03

```c
typedef struct pt_battery pt_battery;
typedef struct pt_motor   pt_motor;
typedef struct pt_esc     pt_esc;

void pt_battery_init(pt_battery* b, const pt_battery_desc* d);
void pt_battery_step(pt_battery* b, float ibat_a, float dt, pt_battery_out* out); /* Thevenin */
void pt_esc_dshot_rx(pt_esc* e, uint16_t dshot_frame);                 /* декод, CRC, команда */
void pt_esc_step(pt_esc* e, float dt, pt_esc_out* out);                /* Bluejay: PWM 24/48/96k, timing */
void pt_motor_step(pt_motor* m, float v_bus, float esc_duty, float omega, float dt, pt_motor_out* out);
```

## 5. `fc_sitl` (`mt_api/fc_sitl.h`) — владелец Agent 02

```c
typedef struct fc_ctx fc_ctx;

typedef struct {
    mt_tick_t tick;
    mt_vec3 gyro_rad_s;    /* FRD, «сырое» значение реального гироскопа (шум/вибрации уже добавлены) */
    mt_vec3 accel_m_s2;    /* FRD */
    float vbat_v, ibat_a;
    float baro_alt_m, baro_pressure_pa;
    float mag[3];
    float esc_rpm[4];      /* RPM-телеметрия bidirectional DShot, 0 если нет */
    float esc_temp_c[4];
    mt_pose pose;          /* только для GPS/утилит; основная навигация — по датчикам */
} fc_sensors;

typedef struct {
    uint16_t rc_us[16];    /* 1000..2000, каналы Betaflight */
    uint8_t  switch_state[16];
} fc_rc_input;

#define FC_OSD_COLS 30
#define FC_OSD_ROWS 16
typedef struct {
    uint8_t  ch[FC_OSD_ROWS][FC_OSD_COLS];  /* коды символов MAX7456 (шрифт 256 глифов 12x18) */
    uint8_t  attr[FC_OSD_ROWS][FC_OSD_COLS];
    uint32_t seq;                            /* счётчик изменений */
    uint8_t  mode;                           /* 0 = MAX7456, 1 = MSP DisplayPort */
} fc_osd_frame;

typedef struct {
    uint16_t dshot[4];        /* кадр DShot для ESC */
    float    motor_cmd[4];    /* нормализовано 0..1 */
    const fc_osd_frame* osd;  /* указывает на внутренний буфер, валиден до следующего fc_step */
    const uint8_t* msp_out; size_t msp_len;
    const uint8_t* bb_chunk; size_t bb_len;
} fc_outputs;

fc_ctx* fc_create(const fc_config* cfg, const mt_alloc* alloc);
void    fc_destroy(fc_ctx* c);
void    fc_reset(fc_ctx* c, const fc_config* cfg);
void    fc_set_rc(fc_ctx* c, const fc_rc_input* rc);
void    fc_step(fc_ctx* c, const fc_sensors* s, fc_outputs* out); /* один тик FC (loop rate) */
/* MSP: байты от Configurator -> fc_msp_rx(); ответ -> fc_msp_poll() */
size_t  fc_msp_rx(fc_ctx* c, const uint8_t* in, size_t len);
size_t  fc_msp_poll(fc_ctx* c, uint8_t* out, size_t cap);
/* Blackbox: готовый .bbl поток */
size_t  fc_blackbox_read(fc_ctx* c, uint8_t* out, size_t cap);
const fc_osd_frame* fc_osd_get(const fc_ctx* c);
```

## 6. `platform_hid` (`mt_api/platform_hid.h`) — владелец Agent 07

```c
typedef struct {
    uint64_t seq;           /* монотонный номер сэмпла устройства */
    uint64_t device_ts_us;  /* метка времени устройства/USB-кадра (не wall clock симуляции) */
    float ch[16];           /* -1..1, калиброванные (AETR по умолчанию) */
    uint32_t switches;      /* битовая маска 2/3-позиционных свитчей */
    uint8_t connected;
} mt_input_sample;

int  hid_init(void);
int  hid_enumerate(hid_device_info* out, int cap);
int  hid_open(mt_id_t device_id, const hid_device_config* cfg);
int  hid_poll(mt_input_sample* out, int cap);   /* drain SPSC-очереди, неблокирующе */
void hid_shutdown(void);
/* Слой калибровки/кривых (чистая функция, детерминирована): */
void hid_apply_profile(const hid_profile* p, const mt_input_sample* raw, float out_ch[16]);
```

## 7. `render_retro` (`mt_api/render_retro.h`) — владелец Agent 05

```c
/* Строго read-only: никаких указателей на живые объекты симуляции с правом записи. */
typedef struct rr_renderer rr_renderer;
typedef struct {
    float view[16], proj[16];   /* column-major */
    float fov_deg; float cam_tilt_deg; float lens_k1, lens_k2;  /* для FPV-шейдера */
    mt_vec3 pos, forward;
} rr_camera;

typedef struct {
    const cp_state*  states; int state_count;   /* снапшоты на кадр (интерполяция в рендере) */
    const fc_osd_frame* osd;                     /* буфер OSD (read-only) */
    rr_camera cam;
    uint32_t level_id;
    float time_of_day;
    uint32_t flags;                              /* RR_FLAG_OSD, RR_FLAG_DEBUG, ... */
} rr_frame_desc;

int  rr_init(const rr_config* cfg);              /* создаёт GL-контекст через mt_platform */
void rr_shutdown(void);
void rr_upload_level(const rr_level_gpu* lvl);   /* BSP/меши/lightmaps/LOD */
void rr_render_frame(const rr_frame_desc* f);
void rr_resize(int w, int h);
```

## 8. `audio_synth` (`mt_api/audio_synth.h`) — владелец Agent 07

```c
typedef struct {
    float rpm[4];          /* 0..40000 */
    float cmd[4];          /* 0..1 */
    float airspeed_m_s;
    float vbat_v, ibat_a;
    float wind_gain;
    float contact;         /* 0..1 удар */
} as_telemetry;

int  as_init(const as_config* cfg, uint32_t sample_rate, uint32_t max_voices);
void as_shutdown(void);
void as_push_telemetry(const as_telemetry* t);     /* SPSC, вызывается из тика */
void as_render(float* interleaved_out, uint32_t frames, uint32_t channels); /* аудио-поток */
```

## 9. `ui_layer` (`mt_api/ui_layer.h`) — владелец Agent 06

```c
typedef enum { UI_SCREEN_MAIN, UI_SCREEN_LEVELS, UI_SCREEN_GARAGE, UI_SCREEN_FLIGHT,
               UI_SCREEN_PAUSE, UI_SCREEN_OSD_MENU } ui_screen;
typedef struct {
    ui_screen screen;
    uint32_t level_id; uint32_t drone_preset_id;
    float osd_alpha;
    uint32_t flags;
} ui_state;

int  ui_init(const ui_config* cfg);
void ui_input(const mt_input_sample* s, ui_state* st);   /* навигация стиками/кнопками */
void ui_render(const ui_state* st, const cp_state* drone, const fc_osd_frame* osd);
```

## 10. `mt_app` (не библиотека, исполняемый файл)

- Владеет порядком вызовов (см. §1), реплей-логером, headless-режимом (`--headless`),
  парсером CLI, загрузкой `levels/<id>/level.json` и `presets/drone/*.json`.
- Не содержит физики/рендера — только композиция.

## 11. Требования к финализации контрактов (что должны сделать агенты)

1. В своём отчёте привести **полный** заголовок `mt_api/<module>.h` (дополненный).
2. Указать инварианты (единицы, допустимые диапазоны, кто владеет памятью, что живёт
   между тиками, что можно вызывать из другого потока).
3. Указать стоимость каждого вызова в микросекундах (оценка) и число аллокаций (0 в тике).
4. Перечислить тесты на детерминизм и граничные случаи.
5. Если нужен новый тип в `mt_types.h` — предложить его, не дублировать существующий.
