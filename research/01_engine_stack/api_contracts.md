# api_contracts.md — сводка `mt_api`, владение, эволюция

**Agent 01**, 2026-12-14. Источник истины — `include/mt_api/*.h`. Этот документ —
карта контрактов: кто владеет, что можно менять, какие инварианты и тесты. Полные
заголовки `mt_platform.h`, `mt_audio_device.h`, `mt_fs.h` — в `report.md` §4.

## 1. Принципы

1. **C ABI, POD, opaque handles.** Никаких C++ типов, исключений, RTTI, `std::`.
2. **`struct_size` первым полем** каждой публичной структуры; additive-эволюция.
3. **Владение явное:** `owns`, `borrows`, `alloc`, `free`. Указатель, возвращённый
   модулем, живёт до `destroy`/`shutdown` или до следующего вызова — это указано в
   комментарии.
4. **Потоки явные:** `// thread: main`, `// thread: sim`, `// thread: audio`,
   `// thread: any (thread-safe)`, `// thread: not thread-safe`.
5. **Ошибки — `mt_status`.** Никаких `errno`, `abort()`, `assert()` в публичном API.
6. **Нет аллокаций в тике.** Функции с `// alloc: yes` запрещены в `cp_step/fc_step`.
7. **Публичный заголовок не включает private/OS/GL.** Только `mt_api/*` и
   `<stdint.h>/<stddef.h>/<stdbool.h>`.
8. **Заголовок компилируется отдельно** как C17 и C++17; `MT_STATIC_ASSERT` на размеры.

## 2. Инвентарь заголовков

| Заголовок | Владелец | Статус | Зависит от | Потоки | Аллокации |
|---|---|---|---|---|---|
| `mt_types.h` | Agent 01 | **frozen v0.1 + additive** | — | n/a | n/a |
| `mt_api.h` | Agent 01 | frozen v0.1 | `mt_types.h` | any | no |
| `mt_platform.h` | Agent 01 | **frozen v0.1** | `mt_types.h` | main | init only |
| `mt_audio_device.h` | Agent 01/07 | frozen v0.1 | `mt_types.h` | main + audio cb | open only |
| `mt_fs.h` | Agent 01 | frozen v0.1 | `mt_types.h` | main/loader | yes (read_all) |
| `mt_log.h` | Agent 01 | frozen v0.1 | `mt_types.h` | any | no (format buf) |
| `core_math.h` | Agent 04 | frozen v0.1 | `mt_types.h` | sim | no |
| `core_units.h` | Agent 04 | frozen v0.1 | `core_math.h` | sim | no |
| `core_body.h` | Agent 04 | evolving v0.2 | `core_math.h`, `core_units.h` | sim | create only |
| `core_powertrain.h` | Agent 03 | evolving v0.2 | `core_math.h`, `core_units.h` | sim | init only |
| `core_physics.h` | Agent 04 | evolving v0.2 | `core_body.h`, `core_powertrain.h` | sim | create only |
| `fc_sitl.h` | Agent 02 | **evolving v0.2** | `core_math.h`, `core_units.h` | sim | create only |
| `platform_hid.h` | Agent 07 | evolving v0.2 | `mt_types.h` | HID/main | init only |
| `render_retro.h` | Agent 05 | **evolving v0.2** | `core_math.h`, `mt_platform.h` | render | init/upload |
| `audio_synth.h` | Agent 07 | frozen v0.1 | `core_math.h` | sim/audio | init only |
| `ui_layer.h` | Agent 06 | evolving v0.2 | `render_retro.h` | main/render | init only |

«Frozen» = менять только через RFC/contract-change; «evolving» = можно additive до
`contract-v0.2`, затем freeze.

## 3. `mt_types.h`

Базовые типы из baseline + добавления (обратно совместимые):

```c
#define MT_TICK_HZ 8000u
#define MT_DT_S    (1.0f / (float)MT_TICK_HZ)
#define MT_API_VERSION 0x0100u
#define MT_ARRAY_COUNT(a) (sizeof(a) / sizeof((a)[0]))
#define MT_ALIGN_UP(x, a) (((x) + ((a) - 1u)) & ~((a) - 1u))
#define MT_UNUSED(x) ((void)(x))

typedef uint64_t mt_tick_t;
typedef uint32_t mt_id_t;

typedef struct { float x, y, z; }    mt_vec3;
typedef struct { float x, y, z, w; } mt_quat;
typedef struct { mt_vec3 pos; mt_quat rot; mt_vec3 vel; mt_vec3 ang_vel; } mt_pose;

typedef struct { const char* data; size_t size; } mt_str;
typedef struct { const void* data; size_t size; } mt_cslice;
typedef struct { void* data; size_t size; }       mt_slice;

typedef enum {
    MT_OK = 0,
    MT_ERR_INVALID = 1,
    MT_ERR_NOMEM = 2,
    MT_ERR_CONFIG = 3,
    MT_ERR_SIM = 4,
    MT_ERR_IO = 5,
    MT_ERR_UNSUPPORTED = 6,
    MT_ERR_BUSY = 7
} mt_status;
```

Инварианты:
- `mt_vec3`/`mt_quat` — только `float32`; `mt_pose.rot` — единичный кватернион, `w` скаляр.
- `mt_tick_t` — целый тик; `t = tick / 8000.0f` только для отображения.
- Новые enum-значения добавляются в конец; существующие значения не меняются.

## 4. `mt_platform.h`, `mt_audio_device.h`, `mt_fs.h`, `mt_log.h`

Полные тексты — `report.md` §4.2–4.4. Ключевые инварианты:

| Функция | Владеет | Поток | Ошибки |
|---|---|---|---|
| `mt_platform_init` | process-wide | main, once | `MT_ERR_CONFIG`, `MT_ERR_NOMEM` |
| `mt_window_create` | `mt_window*` | main | `MT_ERR_UNSUPPORTED` (headless) |
| `mt_gl_create` | `mt_gl_context*` | main | `MT_ERR_UNSUPPORTED`, `MT_ERR_CONFIG` |
| `mt_audio_device_open` | `mt_audio_device*` | main | `MT_ERR_UNSUPPORTED` |
| `mt_fs_read_all` | `*out_data` | main/loader | `MT_ERR_IO`, `MT_ERR_NOMEM` |
| `mt_log_printf` | — | any | — (не блокирует) |

`mt_gl_caps` — единственный источник правды о GL-возможностях. `render_retro` не вызывает
`glGetString` напрямую, а читает caps. `mt_gl_get_proc` на web возвращает `NULL`.

## 5. `core_math.h`

Baseline + добавления:

```c
void  mt_fp_env_init(void);          /* MXCSR/FPCR: FTZ/DAZ off, RN */
int   mt_fp_env_ok(void);            /* 1 если окружение соответствует */
float mt_sincos(float x, float* out_cos); /* sin + cos, один range reduction */
int   mt_is_finite(float x);
```

Инварианты:
- Все функции, кроме `mt_fp_env_*`, — чистые, без состояния, без аллокаций.
- `mt_sin/cos/tan/atan2/exp/log/pow` — собственные полиномы; результаты побитово
  одинаковы на всех платформах.
- `mt_sqrt` = `sqrtf` (IEEE), `mt_rsqrt` — фиксированная формула (не `rsqrtss`).
- `mt_rng_*` — состояние в `mt_rng`, поток выбирается `stream`; `mt_rng_f32` — 24 бита
  мантиссы, `[0,1)`.

## 6. `core_units.h`

```c
#define MT_GRAVITY_M_S2 9.80665f
mt_vec3 mt_frd_to_world(mt_quat q, mt_vec3 v_frd);
mt_vec3 mt_world_to_frd(mt_quat q, mt_vec3 v_world);
mt_quat mt_quat_from_euler_frd(float roll, float pitch, float yaw);
void    mt_quat_to_euler_frd(mt_quat q, float* roll, float* pitch, float* yaw);
float   mt_wrap_pi(float x);
```

Инварианты: метры/секунды/радианы; FRD→world — единая функция, никаких локальных
матриц в модулях. `mt_frd_to_world` и `mt_world_to_frd` — обратные с точностью до
float-погрешности; тест на 10 000 кватернионов.

## 7. `core_body.h`

```c
typedef struct cb_world cb_world;
typedef struct {
    float mass_kg;
    float inertia_kgm2[3];
    float drag_area_m2[3];
    float lift_coeff[3];
    float propwash_gain;
    float ground_effect_h_m;
    float ground_z;
} cb_desc;

typedef struct {
    mt_pose pose;
    mt_vec3 vel_world;
    mt_vec3 ang_vel_frd;
    mt_vec3 accel_frd;
    uint32_t contact_flags;
} cb_state;

cb_world* cb_create(const cb_desc*, const mt_alloc*);
void      cb_destroy(cb_world*);
void      cb_reset(cb_world*, const cb_desc*, uint64_t seed);
void      cb_step(cb_world*, const float force_n[3], const float torque_nm[3], float dt);
void      cb_get_state(const cb_world*, cb_state*);
uint64_t  cb_hash(const cb_world*);
```

Инварианты: `cb_step` — 1/8000 или 1/4000 с; силы/моменты в FRD; никаких колбэков;
коллизии — только статический мир (BSP/heightfield).

## 8. `core_powertrain.h`

Baseline + описания:

```c
typedef struct {
    int chemistry;          /* 0 LiPo, 1 LiHV, 2 Li-Ion */
    float cells;
    float cap_ah;
    float r0_ref, r1_ref, c1_f, r2_ref, c2_f;
    float tau_temp;
    float cell_mass_kg;
} pt_battery_desc;

typedef struct { float vbat_v, ibat_a, soc, temp_c, energy_wh; } pt_battery_out;

typedef struct {
    float kv, r_phase_ohm, l_phase_h, rotor_inertia_kgm2;
    float k_t_thermal, motor_mass_kg;
} pt_motor_desc;

typedef struct { float rpm, torque_nm, current_a, temp_c; } pt_motor_out;

typedef struct {
    float pwm_hz;           /* 24/48/96 kHz Bluejay */
    float dead_time_ns;
    float demag_comp;
    uint8_t bidirectional_dshot;
} pt_esc_desc;

typedef struct { float duty, erpm, temp_c, current_a; } pt_esc_out;
```

Инварианты: `pt_esc_dshot_rx` декодирует кадр (CRC, throttle 48..2047, telemetry request);
`pt_esc_step` — фиксированный шаг; `pt_motor_step` — BLDC-модель с `omega` от вала;
`pt_battery_step` — Thevenin с 2 RC-звеньями; все — только float32.

## 9. `core_physics.h`

Baseline +:

```c
void      cp_set_env(cp_world*, const cp_env_state*);
void      cp_get_desc(const cp_world*, cp_desc*);
uint64_t  cp_state_hash(const cp_world*);   /* xxHash64 canonical */
int       cp_validate(const cp_desc*, char* err, size_t cap);
```

Инварианты: `cp_step` вызывается ровно раз на тик; `cp_state` — POD, read-only для
render/audio/ui; `cp_state_hash` не аллоцирует; `cp_desc` валидируется до `cp_create`.

## 10. `fc_sitl.h`

Baseline + конфиг/состояние:

```c
typedef struct {
    uint32_t struct_size;
    uint32_t loop_hz;        /* 8000/4000/2000 */
    uint32_t gyro_hz;        /* 8000/4000/2000 */
    uint32_t profile;        /* 0 betaflight_2026_12 */
    const char* board_id;    /* "MTQUAD" */
    const char* eeprom_path; /* NULL => RAM only */
    uint8_t  osd_mode;       /* 0 MAX7456, 1 MSP DP */
    uint8_t  blackbox;       /* 0/1 */
    uint8_t  _pad[2];
} fc_config;

typedef struct {
    mt_tick_t tick;
    uint32_t  loop_time_us;
    uint8_t   armed;
    uint8_t   mode_flags;
    uint8_t   _pad[2];
} fc_state;
```

Функции baseline: `fc_create/destroy/reset/set_rc/step/msp_rx/msp_poll/blackbox_read/osd_get`.
Добавить:
```c
void     fc_get_state(const fc_ctx*, fc_state*);
uint64_t fc_hash(const fc_ctx*);
```
Инварианты:
- `fc_step` — ровно один тик FC; `fc_sensors` заполняет `mt_app` из `cp_state`.
- `fc_outputs.osd/msp/bb` валидны до следующего `fc_step`; владелец — `fc_ctx`.
- `fc_msp_rx`/`fc_msp_poll` — неблокирующие, байтовый поток; никаких сокетов внутри.
- `fc_sitl` не знает про `core_physics`; никаких колбэков в физику.
- Внутри `fc_sitl` разрешён Betaflight C; публичный заголовок — только C ABI.
- Детерминированный режим: `micros()/millis()` заменены на `tick`; `-Ofast` запрещён.

## 11. `platform_hid.h`

Baseline + описания:

```c
typedef struct {
    uint16_t vendor_id, product_id;
    char     path[256];
    char     serial[64];
    char     product[128];
    uint8_t  is_gamepad;
    uint8_t  _pad[3];
} hid_device_info;

typedef struct {
    uint32_t struct_size;
    uint16_t vendor_id, product_id;
    uint32_t report_id;
    uint32_t report_size;
    uint32_t poll_hz;        /* 1000 */
    uint8_t  channels;       /* 16 */
    uint8_t  _pad[3];
} hid_device_config;

typedef struct {
    uint32_t struct_size;
    float    deadband[16];
    float    min[16], max[16];
    float    expo[16];
    float    rate[16];
    uint8_t  invert[16];
} hid_profile;
```

Функции: `hid_init`, `hid_enumerate`, `hid_open`, `hid_poll`, `hid_shutdown`,
`hid_apply_profile`. Инварианты: `hid_poll` — drain SPSC, неблокирующий; сэмпл содержит
`seq` и `device_ts_us`, не wall clock; `hid_apply_profile` — чистая функция; на web —
WebHID/Gamepad, тот же `mt_input_sample`.

## 12. `render_retro.h`

Baseline + конфиг/капы/ресурсы:

```c
typedef enum { RR_SHADER_GLSL120 = 0, RR_SHADER_ES100 = 1 } rr_shader_dialect;

typedef struct {
    uint32_t struct_size;
    mt_window* window;          /* borrowed */
    mt_gl_context* gl;          /* borrowed */
    rr_shader_dialect dialect;  /* выбрана по caps */
    uint32_t quality;           /* 0 low, 1 medium, 2 high */
    uint32_t flags;             /* RR_FLAG_VSYNC, RR_FLAG_DEBUG */
} rr_config;

typedef struct {
    uint32_t struct_size;
    int32_t  max_texture_size;
    int32_t  max_texture_units;
    int32_t  max_varyings_vec4;
    int32_t  max_fragment_uniform_vec4;
    uint32_t flags;             /* RR_CAP_* */
} rr_caps;

typedef struct {
    uint32_t struct_size;
    mt_id_t  mesh;
    mt_id_t  material;
    float    transform[16];     /* column-major */
    uint32_t flags;
} rr_draw_cmd;

typedef struct {
    uint32_t struct_size;
    uint32_t draw_calls;
    uint32_t triangles;
    uint32_t texture_bytes;
    uint32_t buffer_bytes;
    float    cpu_ms;
    float    gpu_ms;
} rr_stats;
```

Функции baseline: `rr_init`, `rr_shutdown`, `rr_upload_level`, `rr_render_frame`,
`rr_resize`. Добавить:
```c
mt_status rr_get_caps(rr_caps* out);
mt_status rr_upload_texture(const mttex_header*, const void* data, mt_id_t* out);
mt_status rr_upload_mesh(const mtmesh_header*, const void* data, mt_id_t* out);
void      rr_draw_list_begin(rr_draw_list*, uint32_t pass);
void      rr_draw_list_push(rr_draw_list*, const rr_draw_cmd*);
void      rr_draw_list_end(rr_draw_list*);
void      rr_get_stats(rr_stats* out);
```

Инварианты:
- `rr_init` borrows `mt_window`/`mt_gl_context`; не создаёт и не уничтожает их.
- `rr_render_frame` только читает `cp_state`/`fc_osd_frame`; не вызывает sim.
- `rr_upload_*` — main/render thread, не в тике; данные копируются в GPU.
- `rr_draw_list` — для `ui_layer`; не более 4096 команд на кадр.
- `rr_caps` отражает реальные лимиты; `ui_layer` не рисует, если `max_texture_units < 2`.

## 13. `audio_synth.h`

Baseline +:

```c
typedef struct {
    uint32_t struct_size;
    uint32_t sample_rate;   /* 48000 */
    uint32_t max_voices;    /* 64 */
    float    master_gain;
} as_config;

typedef struct {
    uint32_t active_voices;
    float    cpu_load;
    uint32_t underruns;
} as_stats;
```

Функции: `as_init`, `as_shutdown`, `as_push_telemetry`, `as_render`, `as_set_master`,
`as_get_stats`. Инварианты: `as_push_telemetry` — SPSC, вызывается из тика, не блокирует;
`as_render` — audio thread, без аллокаций; `as_telemetry` — только float32.

## 14. `ui_layer.h`

Baseline +:

```c
typedef struct {
    uint32_t struct_size;
    uint32_t screen_w, screen_h;
    float    scale;
    uint8_t  touch;
} ui_config;

typedef struct {
    ui_screen screen;
    uint32_t  level_id;
    uint32_t  drone_preset_id;
    float     osd_alpha;
    uint32_t  flags;
} ui_state;
```

Функции: `ui_init`, `ui_input`, `ui_render`, `ui_set_screen`, `ui_get_state`.
Инварианты: `ui_input` не вызывает sim; `ui_render` рисует через `rr_draw_list`;
шрифт — bitmap atlas, OSD — 30×16; никакого raw GL.

## 15. `mt_api.h`

```c
uint32_t mt_api_version(void);
uint64_t mt_api_abi_hash(void);
const char* mt_api_version_string(void);
```

`mt_api_abi_hash` — xxHash64 по нормализованным текстам публичных заголовков; входит в
`contracts.lock.json` и в лог старта. Несовпадение хешей у модулей — ошибка линковки/CI.

## 16. Правила эволюции

| Тип изменения | Версия | Процесс |
|---|---|---|
| Новое поле в конец структуры | minor | PR + `struct_size` + тест ABI |
| Новая функция | minor | PR + contract test |
| Новое enum-значение в конец | minor | PR + тест |
| Перестановка/удаление поля | major | RFC, 2 approval, migration guide |
| Смена семантики/владения | major | RFC, 2 approval, deprecation cycle |
| Новый заголовок | minor | RFC, owner, `CODEOWNERS`, тесты |
| Удаление заголовка | major | RFC, 2 approval, migration |

Процесс:
1. RFC в `docs/ADR/` (шаблон: мотивация, impact, альтернативы, миграция).
2. `contract-change` label; approval Agent 01 + владелец затронутого модуля.
3. Обновить `include/mt_api/*`, `contracts.lock.json`, `api_contracts.md`.
4. `mmake contract-check` + `mmake test` на 4 целях.
5. Тег `contract-vX.Y`; заморозка на интеграционное окно.

## 17. Контрактные тесты

| Тест | Файл | Что проверяет |
|---|---|---|
| `test_headers` | `tests/contract/test_headers.c` | standalone C17/C++17 |
| `test_abi` | `tests/contract/test_abi.c` | sizeof/offsetof/enum |
| `test_null` | `tests/contract/test_null.c` | NULL/0 → `MT_ERR_INVALID` |
| `test_ownership` | `tests/contract/test_ownership.c` | alloc/free, ASan |
| `test_threads` | `tests/contract/test_threads.c` | SPSC, TSan |
| `test_symbols` | `tools/ci/check_symbols.py` | нет чужих символов |
| `test_no_alloc` | `tests/contract/test_no_alloc.c` | 0 аллокаций в тике |
| `test_standalone` | CMake targets | каждый модуль линкуется отдельно |

## 18. Матрица владения/approval

| Изменение | Owner | Second approval |
|---|---|---|
| `mt_types.h` | Agent 01 | Agent 04 |
| `mt_platform.h` | Agent 01 | Agent 05 |
| `mt_audio_device.h` | Agent 01/07 | Agent 07 |
| `mt_fs.h` | Agent 01 | Agent 08 |
| `core_math.h` | Agent 04 | Agent 01 |
| `core_units.h` | Agent 04 | Agent 01 |
| `core_body.h` | Agent 04 | Agent 01 |
| `core_powertrain.h` | Agent 03 | Agent 04 |
| `core_physics.h` | Agent 04 | Agent 03 |
| `fc_sitl.h` | Agent 02 | Agent 01 |
| `platform_hid.h` | Agent 07 | Agent 01 |
| `render_retro.h` | Agent 05 | Agent 01 |
| `audio_synth.h` | Agent 07 | Agent 01 |
| `ui_layer.h` | Agent 06 | Agent 05 |
| `mt_api.h` | Agent 01 | Agent 08 |

## 19. Запрещено

- Менять заголовок «по месту», без RFC, даже если «только комментарий» (комментарии
  входят в ABI hash, если не нормализованы; лучше не трогать).
- Добавлять `#include <SDL3/...>` или `<GL/...>` в публичный заголовок.
- Возвращать указатель на внутренний буфер без документированного lifetime.
- Использовать `bool`/`size_t` в бинарном формате (только fixed-width).
- Вводить второй тип `mt_vec3`/`mt_quat` в модуле.
- Делать `fc_sitl.h` зависимым от Betaflight-типов.
