# Agent 05 — Retro Graphics & Modular Levels Architect

**Модуль:** `render_retro` + `mtlvl_build` (компилятор/валидатор уровней).
**Дата:** 2026-12-14. **Версия контракта:** `rr` v0.2.
**Цель:** графическое ядро эпохи 2000–2005 (Quake III / HL2 / Far Cry / UT2004) на GL 2.1
и WebGL 1.0, data-driven уровни, 60 FPS на GeForce 8600 GT.

Документы-спутники в этой папке:
`mt_api_render_retro.h`, `level_schema.json`, `example_level.json`,
`binary_format_mtlvl.md`, `perf_budget.md`, `shaders/`.

---

## 1. Решение

| Критерий | Значение | Вердикт |
|---|---|---|
| Графический API | GL 2.1 core-compat + GLSL 1.20; WebGL1 + GLSL ES 1.00 из одного источника | принято, C3/C5 |
| Владение контекстом | окно и GL-контекст создаёт `mt_platform`, `render_retro` только рисует | принято, без цикла в DAG |
| Порядок кадра | clear → cull → world → props → alpha-test → sky → transparent → particles → post A → OSD → post B → UI → debug | принято |
| Z-prepass | **нет** | обоснование §5.1: +0.16 мс вершин и +1.8 МБ записи глубины против нулевого выигрыша |
| Fullscreen-проходов постобработки | **2** (линза, грейд+OSD) вместо разрешённых 3 | принято, запас на будущее |
| Тени | запечённые в лайтмап + blob/projected decal; realtime — 0 | C3 |
| Освещение мира | RGB565 lightmaps, 8 люкселей/м, 1 bounce, overbright ×2 | принято |
| Освещение пропов | vertex light (bake) + 1 направленный источник в шейдере | принято |
| Ambient probe | 3 коэффициента (L0) + кубическая карта 16×16 для металла/канопи | принято |
| Формат текстур | DXT1/DXT5 (desktop), ETC1/ASTC/RGBA4444 (WebGL1), 256²/512², мипы офлайн | принято |
| Палитровые текстуры | 8-бит индекс — **формат хранения**, в VRAM DXT1 | отклонение от буквы задания, §2.5 |
| Видимость | PVS для BSP-интерьеров, heightfield-LOS PVS для открытого мира, frustum + distance | принято |
| LOD | 3 уровня по экранному радиусу с гистерезисом 10 % | принято |
| Компилятор уровней | JSON → `.mtlvl`, 24 секции, LE, 3 хеша, детерминированная сборка | C9 |
| Валидатор | 43 проверки (V-01…V-41 + G1…G9), из них 9 геометрических и 9 проходимости ворот | C9 |
| Headless/CI | CPU reference renderer + валидатор без GPU + хеш кадра | C9/C3 |
| Water | **нет** | §2.6: нет локаций с водой, стоимость не оправдана |

---

## 2. Альтернативы

### 2.1 Рендерер: свой слой против готовых

| Вариант | Размер кода/бинаря | GL 2.1 | WebGL1 | Лицензия | Зрелость | Итог |
|---|---|---:|---:|---|---|---|
| Свой `render_retro` | ≈ 14 000 строк C, 210 КБ | да | да | своя | пишется | **выбран** |
| OGRE 1.9 | ≈ 4 МБ DLL + 1.2 МБ ресурсов | да (RenderSystem_GL) | нет | MIT-подобная, условия статической линковки уточнить (непроверено) | зрелый, 2013 | 2.9 |
| Irrlicht 1.8 | ≈ 1.5 МБ | да | нет (есть форк) | zlib | зрелый, 2016 | 3.1 |
| ioquake3 renderer | ≈ 120 КБ C | да (GL 1.1+) | через Emscripten, но GPLv2 заражает весь бинарь | GPLv2 | очень зрелый | 3.4 |
| bgfx | ≈ 2 МБ | нет (desktop GL 3.1+) | только GLES2-ветка, покрытие неполное (непроверено) | BSD-2 | активный | 2.2 |

Свой слой выигрывает по единственному критерию, который здесь решает: **точный контроль
над количеством инструкций и форматов**. Готовые движки добавляют свои проходы, свои
буферы и свои state changes; на 8600 GT с бюджетом 250 draw calls это неприемлемо.
Отдельно: GPLv2 у ioquake3 исключает закрытую поставку, а нам нужен один бинарь на
3 платформы + WASM.

### 2.2 Освещение

| Вариант | Стоимость bake | VRAM (сцена B) | Качество | Итог |
|---|---|---:|---|---|
| Lightmap RGB565 8 люксель/м, 1 bounce | 12 с на уровень | 0.5 МБ | мягкие тени, цветной bounce | **выбран** |
| Vertex light только | 0.5 с | 0 | грубо на больших плоскостях, швы на триангуляции | нет |
| Deferred shading | — | +8 МБ G-buffer | требует MRT и float RT | нет: GL 2.1 без MRT-бюджета, 8600 GT не тянет |
| Полностью динамический forward | — | 0 | 4–8 источников на объект | нет: нет реального времени на 32 SP |
| DXT1-лайтмапы | 12 с | 0.25 МБ | блочность 4×4 на градиентах | резерв для больших грубых поверхностей |

RGB565 выбран против DXT1 потому что при 8 люксель/м блок DXT1 покрывает 0.5 м — на
стене ангара это видимая «плитка». Разница в памяти (0.5 МБ против 0.25 МБ на страницу)
при бюджете 4 МБ на все лайтмапы несущественна.

### 2.3 Формат уровня

| Вариант | Время загрузки (сцена B) | Размер | Валидация | Итог |
|---|---|---:|---|---|
| JSON в рантайме | 180–400 мс (парсер + сборка батчей) | 38 КБ исходник + ассеты | в рантайме | нет: C9 требует валидатор в CI, а не в игре |
| JSON → `.mtlvl` (бинарь) | 6–11 мс (mmap + проверка хешей) | 3.4 МБ | офлайн, полная | **выбран** |
| BSP-файл (Q3 .bsp) | 8 мс | 2–5 МБ | ограничена форматом | нет: не выражает гейты/триггеры/навигацию |
| glTF + sidecar JSON | 40 мс (cgltf) | 4–8 МБ | сторонний валидатор | нет: тянет зависимости, нет лайтмапов |

Ключевой аргумент: игра **никогда** не парсит JSON. JSON — исходник для людей и агентов,
бинарь — то, что грузится. Это даёт детерминизм (порядок обхода не влияет), скорость
(нет аллокаций при загрузке) и возможность проверить бюджет до поставки.

### 2.4 Видимость

| Вариант | Стоимость CPU | Эффект | Итог |
|---|---|---|---|
| Только frustum culling | 0.02 мс | в городе 60–70 % объектов всё равно в кадре | недостаточно |
| PVS по BSP-листам | 0.05 мс + 150 КБ данных | отсекает 4–8× в интерьерах | **выбран для BSP** |
| Порталы | 0.15 мс | лучше PVS в связных интерьерах, дороже в открытом | нет: сложность выше выигрыша |
| Occlusion queries | 0.5–2 мс (stall) | точнее всех | нет: GL 2.1 не имеет core-запросов, `NV_occlusion_query` не переносим |
| Heightfield-LOS по сетке 24 м | 0.03 мс | 2–3× в открытом мире с постройками | **выбран для grid** |

Гибрид: `world.geometry_mode` = `bsp` (интерьер) или `grid` (открытый мир). Один уровень
может быть только одним из двух — смешивать не нужно, а валидатор проверяет, что для
`bsp` заданы `bsp_params`.

### 2.5 Палитровые текстуры: отклонение

Задание предлагает «индексные 8-бит + палитра 256 — как в Quake III». В GL 2.1 core
палитровых текстур нет: `EXT_paletted_texture` не поддержан современными драйверами
(NVIDIA выпилила его после 2008), в WebGL1 его нет вообще. Варианты:

1. `GL_ALPHA`/`GL_LUMINANCE` + таблица в шейдере — 1 fetch на палитру, но палитра
   становится юниформом на 256×3 float, что не влезает в бюджет.
2. Разворачивать в RGB332 на CPU — теряем альфу, качество хуже DXT1.
3. **Хранить 8-бит PNG/индекс на диске, разворачивать в DXT1 при упаковке** — выбрано.

Итог: палитровый вид сохраняется как художественный приём (ограниченная палитра
в исходниках, дизеринг при квантовании), но GPU получает DXT1. Экономия диска
(в 4–8 раз) остаётся, VRAM не растёт. Это отклонение от буквы задания, не от цели.

### 2.6 Вода: почему нет

Ни одна из трёх целевых локаций не содержит воды. Вода в 2005 — это отдельный проход
с рендером сцены в текстуру преломления (ещё один fullscreen-проход, +3.7 МБ RT),
анимация нормалей (нет normal maps в бюджете) и отражение (cubemap). При бюджете
2 fullscreen-прохода вода съела бы один из них. Решение: не поддерживаем; если вода
понадобится, это отдельный RFC с пересмотром бюджета постобработки.

---

## 3. Архитектура модуля

```mermaid
graph TB
    subgraph APP["mt_app"]
        A1["frame loop<br/>тик 8 кГц → кадр 60 Гц"]
    end

    subgraph EXT["внешние контракты (read-only)"]
        E1["core_physics<br/>cp_state[]"]
        E2["fc_sitl<br/>fc_osd_frame"]
        E3["ctx: mt_window / mt_gl_context"]
        E4["ui_layer<br/>rr_draw_list"]
    end

    subgraph RR["render_retro (static lib)"]
        R0["rr_core<br/>init · caps · GL-таблица · RT"]
        R1["rr_shaders<br/>manifest · cache · bind attribs"]
        R2["rr_batch<br/>frustum · PVS · sort · submit"]
        R3["rr_world<br/>BSP/grid · surfaces · LOD"]
        R4["rr_light<br/>lightmap pages · ambient probe"]
        R5["rr_props<br/>static merge · dynamic · decals"]
        R6["rr_alpha<br/>foliage · wind"]
        R7["rr_post<br/>distort → grade"]
        R8["rr_osd<br/>mcm → atlas → glyph VBO"]
        R9["rr_ui<br/>draw list → quads"]
        R10["rr_level<br/>load · validate · raycast"]
        R11["rr_ref<br/>CPU rasteriser (CI)"]
    end

    subgraph TOOL["offline tools (host only)"]
        T1["mtlvl_build<br/>BSP · UV · bake · pack"]
        T2["mtlvl_validate<br/>43 проверки"]
        T3["shader_gen<br/>120 / 100"]
    end

    A1 -->|rr_frame_desc| RR
    E1 -.->|borrow| RR
    E2 -.->|borrow| RR
    E4 -->|draw list| R9
    R0 --> E3
    RR --> R2
    R2 --> R3
    R3 --> R4
    R2 --> R5
    R2 --> R6
    R0 --> R7
    R8 --> R7
    T1 -->|".mtlvl"| R10
    T2 -->|"read only"| R10
    T3 -->|"blobs"| R1
    R10 --> R11
```

Правила, которые держат DAG без циклов:

* `render_retro` не вызывает `mt_platform`, кроме как через уже созданные `mt_window*` /
  `mt_gl_context*`; функции GL резолвятся через `mt_gl_get_proc` один раз в `rr_init`.
* `render_retro` не вызывает ни одной функции `core_physics`/`fc_sitl` — только читает POD.
* `ui_layer` не зовёт GL: всё через `rr_draw_list_*`.
* `mtlvl_build`/`mtlvl_validate` — host-инструменты, в WASM не собираются, зависимостей
  на GL не имеют (могут работать на CI-раннере без GPU).

---

## 4. API-контракт

### 4.1 Полный заголовок `mt_api/render_retro.h`

```c
/* mt_api/render_retro.h — retro graphics core, v0.2 (Agent 05)
 *
 * Target: OpenGL 2.1 / GLSL 1.20 on desktop (GeForce 8600 GT class) and WebGL 1.0 /
 * GLSL ES 1.00 in the browser, from ONE shader source. The renderer never mutates
 * simulation state: every input is a read-only snapshot.
 *
 * Invariants
 * ----------
 *  I1  Units: metres, seconds, radians; world is right-handed, Y-up, -Z forward.
 *  I2  All matrices are column-major float[16] (GL convention, no transposes).
 *  I3  rr_* never calls cp_step/fc_step and never writes through cp_state*.
 *  I4  No heap allocation inside rr_render_frame; all per-frame scratch lives in
 *      arenas sized at rr_init and rr_upload_level.
 *  I5  Thread: every function is main-thread only unless marked otherwise. The GL
 *      context is borrowed from mt_platform and must outlive the renderer.
 *  I6  Identifiers are stable across frames; the level owns its id space, so
 *      mt_id_t values from a previous level are invalid after rr_level_load().
 *  I7  a pointer returned by this module is valid until the next call of the same
 *      family (rr_last_error: until the next rr_* call on the same thread).
 */
#ifndef MT_API_RENDER_RETRO_H
#define MT_API_RENDER_RETRO_H

#include <stdint.h>
#include <stddef.h>

#include "mt_types.h"
#include "mt_platform.h"
#include "core_physics.h"   /* ONLY for the POD cp_state; no functions are called. */
#include "fc_sitl.h"        /* ONLY for the POD fc_osd_frame. */

#ifdef __cplusplus
extern "C" {
#endif

#define RR_API_VERSION      0x0200u  /* 0.2 */
#define RR_LEVEL_MAGIC      0x4C56544Du /* 'MTVL' little-endian tag */
#define RR_LEVEL_VERSION    1u
#define RR_MAX_DRAW_CMDS    4096u
#define RR_MAX_TEXT_BYTES   32768u
#define RR_DRONE_ENVELOPE_R 0.16f   /* m: 5" prop tips + 2 cm safety, used by gate validation */
#define RR_OSD_GLYPHS       256u
#define RR_OSD_ATLAS_W      256
#define RR_OSD_ATLAS_H      512
#define RR_OSD_MCM_BYTES    13824u  /* 256 glyphs * 54 bytes, 12x18 @ 2 bpp */

/* ------------------------------------------------------------------ errors */

typedef enum {
    RR_OK = 0,
    RR_ERR_INVALID = 1,
    RR_ERR_NOMEM = 2,
    RR_ERR_STATE = 3,
    RR_ERR_GL = 4,
    RR_ERR_FORMAT = 5,      /* .mtlvl header/section/checksum mismatch */
    RR_ERR_UNSUPPORTED = 6, /* GL capability missing and no fallback path */
    RR_ERR_BUDGET = 7       /* level exceeds a hard budget; see rr_level_info */
} rr_status;

const char* rr_status_string(rr_status st);
const char* rr_last_error(void);
// thread: calling thread
// owns: static string, do not free

/* ------------------------------------------------------------- capabilities */

#define RR_CAP_FBO            (1u << 0)  /* EXT_framebuffer_object present */
#define RR_CAP_VAO            (1u << 1)  /* ARB_vertex_array_object present */
#define RR_CAP_S3TC           (1u << 2)
#define RR_CAP_ETC1           (1u << 3)
#define RR_CAP_ASTC           (1u << 4)
#define RR_CAP_ANISO          (1u << 5)
#define RR_CAP_TIMER_QUERY    (1u << 6)  /* EXT_timer_query */
#define RR_CAP_NPOT           (1u << 7)
#define RR_CAP_FLOAT_TEXTURE  (1u << 8)
#define RR_CAP_CUBE_MAP       (1u << 9)
#define RR_CAP_WEBGL          (1u << 10)
#define RR_CAP_HALF_FLOAT_VBO (1u << 11) /* OES_vertex_half_float; not used in v1 */

typedef struct {
    uint32_t struct_size;
    int32_t  max_texture_size;
    int32_t  max_texture_units;
    int32_t  max_vertex_attribs;
    int32_t  max_varyings_vec4;
    int32_t  max_vertex_uniform_vec4;
    int32_t  max_fragment_uniform_vec4;   /* WebGL1 floor: 16. Budget is designed for 16. */
    int32_t  max_aniso;
    uint32_t flags;                       /* RR_CAP_* */
    char     renderer[64];
    char     gl_version[32];
    char     glsl_version[16];
} rr_caps;

mt_status rr_get_caps(rr_caps* out);
// thread: main
// alloc: 0

/* ---------------------------------------------------------------- lifecycle */

typedef enum {
    RR_SHADER_GLSL120 = 0,
    RR_SHADER_ES100 = 1
} rr_shader_dialect;

typedef enum {
    RR_QUALITY_LOW = 0,   /* 960x540 internal, no CA/vignette, LOD bias +1 */
    RR_QUALITY_MEDIUM = 1,/* 1280x720, full FPV post, no scanlines */
    RR_QUALITY_HIGH = 2   /* 1280x720, full post + scanlines + 1.25x SSAA */
} rr_quality;

#define RR_FLAG_VSYNC        (1u << 0)
#define RR_FLAG_OSD          (1u << 1)  /* draw fc_osd_frame if non-NULL */
#define RR_FLAG_UI           (1u << 2)  /* consume the UI draw list */
#define RR_FLAG_DEBUG        (1u << 3)  /* debug lines + stats overlay hook */
#define RR_FLAG_NO_POST      (1u << 4)  /* bypass both fullscreen passes (CI/compare) */
#define RR_FLAG_WIREFRAME    (1u << 5)
#define RR_FLAG_CAPTURE      (1u << 6)  /* keep the frame in the capture FBO */

typedef struct {
    uint32_t struct_size;
    mt_window*      window;      /* borrowed; may be NULL in headless mode */
    mt_gl_context*  gl;          /* borrowed; may be NULL when window == NULL */
    rr_shader_dialect dialect;
    rr_quality      quality;
    uint32_t        flags;
    int32_t         width, height;          /* backbuffer size; 0 => from window */
    int32_t         internal_scale_pct;     /* 100 = native; 75/50 for LOW */
    const mt_alloc* alloc;                  /* NULL => libc; render thread only */
} rr_config;

mt_status rr_init(const rr_config* cfg);
void      rr_shutdown(void);
mt_status rr_resize(int width, int height);
// thread: main
// alloc: init only
// costs: ~3-6 ms (shader compile of 12 programs + RT allocation)

void rr_set_quality(rr_quality q);          /* reallocates internal RTs; render thread */
rr_quality rr_get_quality(void);
void rr_set_debug_flags(uint32_t flags);    /* RR_DBG_* */

/* --------------------------------------------------------------- resources */

typedef enum {
    RR_TEX_R8 = 0,       /* glyph atlas, masks */
    RR_TEX_RGBA8 = 1,
    RR_TEX_RGB565 = 2,
    RR_TEX_DXT1 = 3,
    RR_TEX_DXT5 = 4,
    RR_TEX_ETC1 = 5,     /* WebGL1: RGB only */
    RR_TEX_ETC1_ALPHA = 6, /* WebGL1: 2 planes (colour + alpha-as-luma) */
    RR_TEX_ASTC4x4 = 7
} rr_tex_format;

#define RR_TEX_FILTER_NEAREST   (1u << 0)
#define RR_TEX_FILTER_MIPMAP    (1u << 1)  /* mips must be supplied in the payload */
#define RR_TEX_WRAP_CLAMP       (1u << 2)
#define RR_TEX_WRAP_MIRROR      (1u << 3)
#define RR_TEX_SRGB             (1u << 4)  /* sampler decodes; not a GL sRGB format */
#define RR_TEX_NO_ANISO         (1u << 5)
#define RR_TEX_OWN_DATA         (1u << 6)  /* renderer copies on upload and frees on release */

typedef struct {
    uint32_t struct_size;
    int32_t  width, height;
    uint32_t format;         /* rr_tex_format */
    uint32_t flags;          /* RR_TEX_* */
    uint32_t mip_count;      /* 1 = no mips; full chain otherwise */
    uint32_t row_pitch;      /* bytes per row of mip 0 compressed size; 0 = tight */
    const void* pixels;      /* mip0..mipN packed, blocks for compressed formats */
    size_t   pixels_size;
} rr_texture_desc;

mt_status rr_upload_texture(const rr_texture_desc* d, mt_id_t* out_id);
void      rr_release_texture(mt_id_t id);
// thread: main/render
// alloc: GPU only (never freed per frame)

typedef enum {
    RR_VF_WORLD = 0,  /* 32 B: pos f32x3, nrm i8x3, ca  u8, uv0 f32x2, uv1 f32x2 */
    RR_VF_PROP  = 1,  /* 32 B: pos f32x3, nrm i8x3, pad u8, col RGBA8,  uv0 f32x2 */
    RR_VF_SPRITE= 2   /* 20 B: pos f32x3, uv f32x2 (billboard corner, CPU-expanded) */
} rr_vertex_format;

typedef struct {
    uint32_t struct_size;
    uint32_t format;           /* rr_vertex_format */
    uint32_t vertex_count;
    uint32_t index_count;      /* 0 => non-indexed */
    const void* vertices;
    const void* indices;       /* uint16_t; chunk verts <= 60000 */
    size_t   vertices_size;
    size_t   indices_size;
    float    aabb_min[3];
    float    aabb_max[3];
    mt_id_t  lod_next;         /* 0 = none */
    float    lod_distance_m;
} rr_mesh_desc;

mt_status rr_upload_mesh(const rr_mesh_desc* d, mt_id_t* out_id);
void      rr_release_mesh(mt_id_t id);

/* ------------------------------------------------------------------- level */

typedef struct rr_level_gpu rr_level_gpu;

typedef struct {
    uint32_t struct_size;
    uint32_t format_version;
    uint32_t build_tool_version;
    uint32_t flags;
    uint64_t content_hash;      /* xxHash64 over sections; CI golden value */
    uint64_t source_hash;       /* xxHash64 of the canonical source JSON */
    char     name[64];
    uint32_t tri_count, vertex_count;
    uint32_t draw_calls_est;    /* compiler's batching result */
    uint32_t lightmap_pages;
    uint32_t gate_count, checkpoint_count, trigger_count;
    uint64_t texture_bytes, geometry_bytes, lightmap_bytes;
    float    bounds_min[3], bounds_max[3];
} rr_level_info;

/* Parse + validate a .mtlvl image. No GL calls, no allocation of GPU objects:
 * this is the path used by --headless, by CI and by the level browser. */
mt_status rr_level_load(const void* mtlvl, size_t size, rr_level_gpu** out);
void      rr_level_free(rr_level_gpu* lvl);
mt_status rr_level_info_get(const rr_level_gpu* lvl, rr_level_info* out);

/* Upload the parsed level to the GPU and make it current. Idempotent: calling it
 * twice with the same handle only re-binds. Cost ~12-40 ms for a 100k-tri level. */
mt_status rr_upload_level(const rr_level_gpu* lvl);
void      rr_level_unload(void);
uint32_t  rr_level_id(void);       /* stable for the life of the handle */
// thread: main
// alloc: upload only (GPU + staging mirrors)

/* ------------------------------------------------------------------- frame */

typedef struct {
    float    view[16];        /* column-major, world->view */
    float    proj[16];        /* column-major, view->clip */
    float    fov_deg;         /* horizontal FOV, 120..160 for FPV */
    float    cam_tilt_deg;    /* camera up-tilt relative to the frame */
    float    lens_k1, lens_k2;/* brown-conrady radial terms for the FPV post; 0 = rectilinear */
    mt_vec3  pos, forward;
    float    near_m, far_m;   /* default 0.05 / 400 */
    float    aspect;          /* w/h; 0 => from the viewport */
} rr_camera;

typedef struct {
    uint32_t struct_size;
    const cp_state* states;       /* current-tick snapshots, state_count >= 1 */
    const cp_state* states_prev;  /* optional previous tick for interpolation */
    int      state_count;
    float    alpha;               /* 0..1 interpolation factor; ignored if prev==NULL */
    const fc_osd_frame* osd;      /* borrowed, read-only; may be NULL */
    rr_camera cam;
    uint32_t level_id;
    float    time_of_day;         /* 0..24 h, drives sky/fog tint */
    float    time_s;              /* monotonic render time for prop animation */
    uint32_t flags;               /* RR_FLAG_* for this frame */
    uint32_t viewport[4];         /* x,y,w,h in pixels; all zero => full backbuffer */
} rr_frame_desc;

/* One call = one complete frame:
 *   clear -> PVS/frustum cull -> world (lightmap) -> props -> alpha-test -> sky
 *   -> transparent -> particles -> [post A: lens] -> OSD -> [post B: grade]
 *   -> UI draw list -> debug lines -> present.
 * Exactly two fullscreen passes. No depth pre-pass (see report 5.1). */
mt_status rr_render_frame(const rr_frame_desc* f);
// thread: main/render
// alloc: 0
// costs: CPU 1.2-3.0 ms; GPU budget 11.0 ms at 720p on 8600 GT

/* -------------------------------------------------- UI overlay draw list */

typedef enum {
    RR_PASS_WORLD = 0,
    RR_PASS_PROPS = 1,
    RR_PASS_ALPHA_TEST = 2,
    RR_PASS_TRANSPARENT = 3,
    RR_PASS_SKY = 4,
    RR_PASS_UI = 5,
    RR_PASS_DEBUG = 6
} rr_pass;

typedef enum {
    RR_CMD_QUAD = 0,    /* rect + uv + color, textured with material */
    RR_CMD_TEXT = 1,    /* UTF-8 slice from the text arena, bitmap font */
    RR_CMD_LINE = 2,    /* rect = x0,y0,x1,y1 */
    RR_CMD_GLYPH = 3    /* OSD glyph run: rect + glyph index in color>>8 */
} rr_draw_kind;

typedef struct {
    uint32_t struct_size;
    mt_id_t  mesh;              /* 0 = procedural quad/line */
    mt_id_t  material;          /* texture id for UI; 0 = white */
    float    transform[16];     /* column-major; for UI use identity + rect */
    uint32_t flags;
    uint32_t kind;              /* rr_draw_kind */
    float    rect[4];           /* x, y, w, h in pixels (top-left origin) */
    float    uv[4];             /* u0, v0, u1, v1 */
    uint32_t color;             /* RGBA8, straight alpha */
    uint32_t text_offset;       /* byte offset into the list's text arena */
    uint32_t text_len;
    uint32_t layer;             /* painter order inside the pass; stable sort */
} rr_draw_cmd;

typedef struct rr_draw_list rr_draw_list;

rr_draw_list* rr_draw_list_begin(rr_pass pass);
mt_status     rr_draw_list_push(rr_draw_list* dl, const rr_draw_cmd* cmd);
uint32_t      rr_draw_list_text(rr_draw_list* dl, const char* utf8, size_t len);
void          rr_draw_list_end(rr_draw_list* dl);
// thread: main
// alloc: 0 during a frame; the list is a fixed 4096-command arena
// invariant: exactly one open list per pass; pushing more than 4096 commands drops
//            the overflow and increments rr_stats.overflow_cmds.

/* --------------------------------------------------------------------- OSD */

typedef enum { RR_OSD_SD = 0, RR_OSD_HD = 1 } rr_osd_mode;  /* 30x16 / 53x20 */

mt_status rr_osd_set_font(const void* mcm, size_t len);   /* exactly 13824 bytes */
mt_status rr_osd_set_mode(rr_osd_mode mode);
void      rr_osd_set_layout(float x_px, float y_px, float cell_w_px, float cell_h_px);
void      rr_osd_set_palette(uint32_t fg_rgba, uint32_t bg_rgba, uint32_t outline_rgba);
void      rr_osd_set_invert(uint8_t invert);              /* FC_OSD_FLAG_INVERT */
void      rr_osd_set_enabled(uint8_t enabled);

/* Rebuild the glyph quad VBO if frame->seq changed. Returns the seq consumed.
 * One draw call for the whole 30x16 (or 53x20) grid. */
uint32_t  rr_osd_upload(const fc_osd_frame* frame);
// thread: main
// alloc: 0 (VBO orphaning only)
// invariant: rr_osd_upload is called before rr_render_frame; without it the OSD is
//            whatever was uploaded last (or absent).

/* --------------------------------------------------------- stats / profiling */

typedef struct {
    uint32_t struct_size;
    uint32_t draw_calls;        /* baseline order preserved below */
    uint32_t triangles;
    uint32_t texture_bytes;
    uint32_t buffer_bytes;
    float    cpu_ms;
    float    gpu_ms;
    /* --- v0.2 additions --- */
    uint32_t batches;
    uint32_t state_changes;     /* texture binds + matrix uploads */
    uint32_t pvs_leafs, visible_leafs;
    uint32_t objects_culled, objects_drawn;
    uint32_t overflow_cmds;
    uint32_t gpu_queries_pending;
    float    gpu_ms_scene, gpu_ms_post, gpu_ms_osd;
    float    cpu_ms_cull, cpu_ms_sort, cpu_ms_osd;
    uint32_t vram_estimate_kb;
} rr_stats;

void rr_get_stats(rr_stats* out);
void rr_reset_stats(void);
void rr_set_stats_enabled(uint8_t enabled);   /* off = no timer queries, no counters */
// thread: main

/* Debug geometry; persists one frame, flushed after the UI pass. */
void rr_debug_line(const float a[3], const float b[3], uint32_t rgba);
void rr_debug_aabb(const float mn[3], const float mx[3], uint32_t rgba);
void rr_debug_corridor(const float centre[3], const float dir[3],
                       float radius, float approach, float exit, uint32_t rgba);
void rr_debug_text(float x, float y, const char* utf8, uint32_t rgba);

/* --------------------------------------------------------- frame capture */

typedef struct {
    uint32_t struct_size;
    int32_t  width, height, stride;
    uint32_t format;   /* 0 = RGBA8, 1 = RGB8 (packed) */
    uint8_t* data;
    size_t   capacity;
} rr_image;

/* Reads the last rendered frame back. Requires RR_FLAG_CAPTURE. Slow (glReadPixels
 * stalls the pipeline); test/CI only, never in the shipping loop. */
mt_status rr_capture(const rr_image* img);
// thread: main

/* ------------------------------------------ software reference renderer (CI) */

/* CPU rasteriser, no GL, no SDL. Same .mtlvl + rr_frame_desc -> deterministic
 * RGBA8 image. Used by CI golden tests; not shipped. Separate static lib rr_ref. */
typedef struct rr_ref rr_ref;

mt_status rr_ref_create(const rr_level_gpu* lvl, rr_ref** out);
void      rr_ref_destroy(rr_ref* r);
mt_status rr_ref_render(rr_ref* r, const rr_frame_desc* f, rr_image* out);
uint64_t  rr_ref_hash(const rr_image* img);   /* xxHash64 of the pixel block */
// thread: any (one instance per thread)
// alloc: create only

/* ------------------------------------------------------------- level probes */

/* Cheap geometry queries used by the level validator and the race director.
 * All operate on the CPU-side copy of the level kept by rr_level_load. */
typedef struct {
    uint32_t struct_size;
    float    t;          /* distance along the ray, metres */
    float    point[3];
    float    normal[3];
    uint32_t collider_id;
    uint32_t surface;    /* rr_collider_surface */
} rr_ray_hit;

mt_status rr_level_raycast(const rr_level_gpu* lvl, const float origin[3],
                           const float dir[3], float max_t, rr_ray_hit* out);
mt_status rr_level_overlap_sphere(const rr_level_gpu* lvl, const float centre[3],
                                  float radius, uint32_t* collider_id);
// thread: any (read-only, no GL, no allocation)
// costs: raycast 0.6-3 us on a 20k-triangle collider set

#ifdef __cplusplus
}
#endif
#endif /* MT_API_RENDER_RETRO_H */
```

### 4.2 Владение и потоки

| Объект | Владелец | Время жизни | Поток |
|---|---|---|---|
| `mt_window*`, `mt_gl_context*` | `mt_app` через `mt_platform` | дольше `rr_*` | main |
| `rr_renderer` (синглтон) | `render_retro` | `rr_init` … `rr_shutdown` | main |
| `rr_level_gpu*` | вызывающий, освобождает `rr_level_free` | до `rr_level_free` | main |
| `rr_draw_list*` | `render_retro`, арена на кадр | до `rr_draw_list_end` | main |
| `rr_draw_cmd` копируется в арену | `render_retro` | кадр | main |
| `mcm`-буфер шрифта | вызывающий, копируется в атлас | вызов | main |
| CPU-копия уровня | `rr_level_gpu` | до `rr_level_free` | any (read-only) |

### 4.3 Стоимость вызовов

| Функция | CPU, мкс | Аллокаций | Когда |
|---|---:|---:|---|
| `rr_init` | 3 000–6 000 | 1 арена + 25 программ | старт |
| `rr_upload_texture` | 30–400 | GPU | загрузка |
| `rr_upload_level` | 12 000–40 000 | GPU | загрузка |
| `rr_level_load` | 800–2 500 | 1 | загрузка |
| `rr_render_frame` | 600–1 000 | 0 | каждый кадр |
| `rr_osd_upload` | 40 (при смене `seq`), 2 (иначе) | 0 | кадр |
| `rr_draw_list_push` | 0.05 | 0 | кадр |
| `rr_level_raycast` | 0.6–3.0 | 0 | валидатор/AI |

### 4.4 Отклонения от baseline `INTERFACES_BASELINE.md`

| Что | Было | Стало | Причина |
|---|---|---|---|
| `rr_frame_desc` | `states[]`, `state_count` | + `states_prev`, `alpha` | интерполяция рендера без влияния на симуляцию (Agent 01 §5.3) |
| `rr_draw_cmd` | 5 полей | + `kind`, `rect`, `uv`, `color`, `text_*`, `layer` | UI-квады и текст без второго типа команды |
| `rr_stats` | 4 счётчика | + 13 полей | нужны `batches`/`state_changes`/`pvs_*` для бюджета |
| `rr_config` | `window`, `gl`, `dialect`, `quality`, `flags` | + `width/height`, `internal_scale_pct`, `alloc` | headless и LOW-профиль |
| `rr_upload_level` | `const rr_level_gpu*` | та же сигнатура, семантика уточнена: загрузка + активация, идемпотентна | baseline не разделял parse/upload |
| зависимость | `core_math.h`, `mt_platform.h` | + `core_physics.h`, `fc_sitl.h` (только POD) | baseline сам требует `cp_state` и `fc_osd_frame` в `rr_frame_desc` |

Все изменения — аддитивные, `struct_size` первым полем, старые поля не двигались.
Циклов в DAG не появляется: `render_retro` и так выше `core_physics` и `fc_sitl`.

---

## 5. Математика и алгоритмы

### 5.1 Порядок кадра и почему без z-prepass

```
1  rr_frame_desc → интерполяция pose (slerp/lerp), построение view/proj
2  PVS(camera leaf) → список листьев/ячеек
3  frustum cull (6 плоскостей, AABB) → distance cull (fog.end_m) → LOD select
4  батчинг: сортировка по (pass, material, lightmap page, batch_group)
5  clear color+depth (1 раз)
6  WORLD      — opaque, front-to-back, depth write on
7  PROPS      — opaque vertex-lit, front-to-back
8  ALPHA_TEST — discard, две стороны, по кластерам
9  SKY        — z = w, depth write off, depth test LEQUAL (только незакрытые пиксели)
10 TRANSPARENT— back-to-front, depth write off
11 PARTICLES  — additive
12 DECALS     — blob/projected, polygon offset
13 POST A     — lens, RT0 → RT1
14 OSD        — quads в RT 720×576
15 POST B     — grade + OSD + dither + scanlines, RT1 → backbuffer
16 UI         — draw list поверх, без грейда
17 DEBUG      — линии коллайдеров/коридоров
swap
```

**Z-prepass отклонён.** Расчёт для сцены B:

* вершин в кадре 58 000, вершинный шейдер 30 ALU → 2.8 Моп → 0.16 мс;
* z-prepass удваивает вершинную обработку (+0.16 мс) и добавляет запись глубины
  921 600 × 2 Б = 1.8 МБ (+0.08 мс по bandwidth);
* выигрыш был бы в пиксельном шейдере, но при front-to-back сортировке и так
  отсекается 40–55 % скрытых фрагментов;
* на G84 нет «depth-only» быстрого пути: даже с `glColorMask(0,0,0,0)` растеризация
  и тест глубины выполняются полностью.

Итог: −0.24 мс и один лишний state setup против нулевого выигрыша. Для сравнения, на
современных GPU с hierarchical-Z z-prepass окупается при overdraw > 3; у нас 1.9–2.5.

### 5.2 Лайтмапы: развёртка, плотность, упаковка

**Плотность.** `luxels_per_meter` из JSON (4…32, по умолчанию 8). При 8/м люксель = 12.5 см;
поверхность 3.5×2.5 м даёт 28×20 люкселей.

**Развёртка** (только в компиляторе, никогда в рантайме):

1. Для каждой плоскости-полигона выбирается доминирующая ось нормали
   `a = argmax(|n_x|, |n_y|, |n_z|)`; проекция на две другие оси.
2. Текстурная сетка: `s = 1 / luxels_per_meter`.
   `W = ceil((max_u − min_u)/s) + 1 + 2·pad`, `pad = 2` текселя (защита от билинейного
   сэмплирования за границей).
3. Привязка к сетке: `u_texel = floor((p·axis_u − min_u)/s)`, чтобы соседние поверхности
   на одной плоскости попадали в одну сетку.
4. Упаковка в атлас: skyline-алгоритм; поверхности сортируются по `(height desc, area desc,
   surface_id asc)` — детерминированно, без хеш-таблиц (R4).
5. Заливка краёв (dilate) 2 текселя после запекания — обязательна, иначе швы.

**Формат.** RGB565, `overbright_scale = 2.0`: запечённая радианса делится на 2 при
записи и умножается в шейдере, что даёт один «стоп» сверх 1.0 без float-текстур.

**Вторичный bounce (1 итерация).** Патчи 1×1 м по всем поверхностям (≈ 2000 на уровень).
Для патча `p`: `L_p = albedo_p · E_p / π`, где `E_p` — прямая освещённость (солнце + небо).
Для люкселя `x`:

```
E_indirect(x) = Σ_p  L_p · A_p · cos θ_x · cos θ_p · V(x,p) / (π · d²)
```

`V` — видимость по BVH. Прямой расчёт 300 000 люкселей × 2000 патчей = 600 млн пар —
слишком много. Иерархия:

1. считаем `E_indirect` в центрах патчей: 2000² / 2 = 2 млн пар, BVH-луч 0.8 мкс → 1.6 с;
2. для люкселя берём 3 ближайших патча и интерполируем по обратному расстоянию;
3. для «геройских» поверхностей (ворота, стартовая арка, ≤ 5 % люкселей) — точный
   расчёт, 30 000 × 64 сэмплов = 1.9 млн лучей → 1.5 с.

Полный bake уровня: **≈ 12 с на одном ядре** (сцена B), детерминирован, кэшируется по
`source_hash`. На 4 ядрах — 4 с при фиксированном порядке слияния тайлов (R8).

**Почему не SH.** Для 3 коэффициентов (L0) достаточно vec3-юниформа. L1 (4 коэффициента
на канал) требует 12 float на вершину — это +12 байт к 32-байтной вершине и +9 ALU
во fragment ради направленности, которая уже запечена в лайтмап. Не окупается.
Кубическая карта 16×16 (6×256×RGB565 = 3 КБ) — только для зеркального блика металла
и канопи дрона, где направленность важна.

### 5.3 Отсечение

**Frustum (Gribb–Hartmann).** Из `M = proj · view` берутся 6 плоскостей
`(m3 ± m0, m3 ± m1, m3 ± m2)`, нормируются. Тест AABB:

```
d = n·c + w;   r = |n_x|·h_x + |n_y|·h_y + |n_z|·h_z
d + r < 0  →  вне (отсечь)
```

12 флопов на объект; 2000 объектов = 24 000 флопов = 0.02 мс.

**PVS (BSP).** Для каждого листа — битсет по всем листам. Строится raycast-ом между
центрами листьев (≤ 2048 листьев → 2 млн лучей, 1.6 с) либо портальным потоком.
Битсет 2048 бит = 256 Б; RLE сжимает до 30–80 Б при типичной видимости 20–40 %.
Рантайм: `pvs = PVSD[leaf.pvs_offset]`, разворачивается в стековый битсет 256 Б один раз
на кадр.

**Grid (открытый мир).** Ячейки 24 м по XZ. Видимость ячеек — LOS между центрами на высоте
1.5 м над землёй (heightfield-луч, 1 выборка на 2 м): 289 ячеек → 41 000 лучей → 0.05 с.
Каждая ячейка хранит `vis_offset` в тот же `PVSD`.

**Distance culling.** `fog.end_m` — жёсткая граница: объект дальше не рисуется вообще,
а не «растворяется». Это одновременно бюджет и художественный приём 2000-х (fog wall).

### 5.4 LOD

Порог по **экранному радиусу**, не по расстоянию:

```
r_px = radius_m · (H/2) / (tan(fov_v/2) · d)
```

| Уровень | Условие | Что рисуется |
|---|---|---|
| L0 | `r_px ≥ 90` | полный меш |
| L1 | `28 ≤ r_px < 90` | 35–45 % треугольников |
| L2 | `r_px < 28` | 10–15 % + билборд для мелких пропов |
| cull | `d > lod.cull_distance_m` | не рисуется |

Гистерезис 10 % по `r_px` (переключение вверх при `r_px > 99`, вниз при `< 81`) убирает
дрожание на границе. Дополнительно `screen_min_px` форсирует L0, если объект близко
к камере, независимо от дистанции — это спасает ворота, мимо которых пролетают в 1 м.

Для статической геометрии LOD-цепочка строится офлайн (QEM-упрощение с сохранением
границ UV-швов); для пропов — авторская или автоматическая, но **обязательно** с
одинаковым набором материалов на всех уровнях (иначе растёт число батчей).

### 5.5 Батчинг и сортировка

Ключ сортировки — 64-битное целое, собираемое без ветвлений:

```
key = (pass << 60) | (material_class << 56) | (lightmap_page << 48) |
      (material_id << 32) | (batch_group << 16) | depth_bucket
```

`depth_bucket` — 16 бит от `d` (для opaque по возрастанию, для прозрачного по убыванию:
инвертируется на этапе упаковки ключа). Сортировка — radix по 8 бит, 8 проходов,
на 2000 элементах 0.11 мс.

Смена состояния — только при смене `material_class`/`lightmap_page`/`material_id`.
На сцене B это 41 смена текстур и 6 смен шейдера.

### 5.6 Постобработка: линза и «2000-е»

**Модель линзы.** Brown–Conrady, только радиальные члены:

```
r_d = r_u · (1 + k1·r_u² + k2·r_u⁴)
```

Для HFOV 120° `k1 ≈ −0.12`, `k2 ≈ 0.020`; для 150° `k1 ≈ −0.20`, `k2 ≈ 0.035`.
Обратное отображение (выходной пиксель → UV источника) считается не в шейдере, а
**LUT 256×1 R8** на старте: 256 итераций Ньютона на CPU, 256 байт VRAM, 1 fetch.
Прямая формула в шейдере дала бы «подушку» вместо «бочки» — классическая ошибка.

**Грейд.** Lift/Gamma/Gain по каналам + насыщенность:

```
c = pow(c·gain + lift, 1/gamma)
c = mix(vec3(luma(c)), c, saturation)
```

Типичные значения «2000-х»: `lift = (−0.02, 0.0, 0.03)`, `gain = (1.05, 1.0, 0.95)`,
`gamma = 1.1`, `saturation = 0.9`. Это даёт тёплые света и холодные тени без LUT-текстуры.

**16-битный вид.** Квантование в RGB565 с упорядоченным дизерингом 4×4:

```
q = floor(c·31 + bayer4(x,y) − 0.5) / 31
```

`bayer4` — текстура 4×4 R8 (16 байт, `GL_NEAREST`, `GL_REPEAT`), а не арифметика:
целочисленных операций в GLSL 1.20 нет, а `fract(sin(...))` даёт нестабильный паттерн.

**Скан-линии** (только HIGH): `1 − 0.06·step(0.5, fract(y·360))` — 360 линий на 720p,
ровно как PAL-видео.

### 5.7 OSD: путь текстуры и геометрии

1. `fc_osd_frame` (30×16 кодов MAX7456) приходит read-only.
2. `rr_osd_upload` проверяет `seq`; при изменении перестраивает VBO: 480 квадов,
   4 вершины каждый, 4 атрибута (pos, uv, color) — 480·4·20 Б = 38 КБ, обновление 0.04 мс.
3. UV берутся из атласа 256×512 R8, ячейка 16×32, глиф 12×18 со смещением (2, 7).
4. Геометрия рисуется в RT 720×576 (30·24 × 16·36) — целочисленный масштаб 2,
   `GL_NEAREST`, без интерполяции.
5. `post_grade` сэмплирует этот RT по экранным UV: OSD **не проходит через линзу**,
   как и в реальном VTX, где OSD накладывается после камеры.
6. `FC_OSD_FLAG_HD` (53×20): ячейка 12×18 при масштабе 2 = 1272×720 — тот же RT,
   другая раскладка (`rr_osd_set_mode`).

Для Agent 06: никакого GL, только `rr_osd_*` + `rr_draw_list_*`. OSD и UI — разные
пути: OSD идёт через аналоговый грейд, UI — поверх.

### 5.8 Интерполяция кадра

`alpha = frac(tick_float)`, `pose = lerp(prev.pos, cur.pos, alpha)`,
`rot = slerp(prev.rot, cur.rot, alpha)` с выбором знака по `dot(q0,q1) ≥ 0`.
Рендер не влияет на симуляцию и не входит в хеш (R9).

---

## 6. Данные и форматы

### 6.1 JSON-схема (`level_schema.json`, Draft 2020-12)

Версия `format_version: "1.0"`. Корень: `meta`, `world`, `static_geometry`, `props[]`,
`gates[]`, `checkpoints[]`, `spawn_points[]`, `triggers[]`, `colliders[]`,
`audio_emitters[]`, `race`, `nav`, `editor_hints`. Все объекты —
`additionalProperties: false` (опечатка в поле = ошибка схемы, а не тихий дефолт).

| Блок | Ключевые поля | Инварианты |
|---|---|---|
| `meta` | `id`, `mode`, `class`, `license`, `build` | `id` = `^[a-z0-9][a-z0-9_.-]{0,63}$` |
| `world` | `bounds`, `geometry_mode`, `sky`, `fog`, `ambient`, `lightmap`, `wind_volumes` | `fog.end_m` = draw distance |
| `static_geometry[]` | `mesh`, `material`, `transform`, `lightmap`, `collision`, `flags`, `lod` | `luxels_per_meter` 2…32 |
| `props[]` | `static`, `shadow`, `lod`, `animation` | `static=false` ≤ 24 на сцену |
| `gates[]` | `kind`, `inner_size`, `pass_direction`, `corridor`, `checkpoint` | см. §6.4 |
| `checkpoints[]` | `index`, `gate_id`, `radius_m`, `direction` | индексы 0…N-1 без дыр |
| `spawn_points[]` | `kind`, `drone_class`, `altitude_agl_m` | ≥ 1 `race` для гонки |
| `triggers[]` | `shape`, `action`, `once`, `cooldown_s` | `action.checkpoint_index` существует |
| `colliders[]` | `type`, `vertices`, `mesh`, `material`, `flags` | выпуклость, замкнутость |
| `race` | `laps`, `time_limit_s`, `start_gate`, `finish_gate`, `respawn` | обязателен при `mode=race` |
| `nav` | `nodes[]`, `edges[]` | `a`/`b` существуют, граф связен |

Единицы заданы в `description` каждого вектора: **метры, Y-up, −Z forward**, углы —
градусы с суффиксом `_deg`, кватернионы `[x,y,z,w]`.

### 6.2 Пример

`example_level.json` — трасса «Ridge Loop»: 6 ворот (стартовые + 5 гонки), 6 чекпоинтов,
353.4 м круга, 10 коллайдеров, 9 пропов, 10 триггеров, 3 аудио-эмиттера, nav-граф 12 узлов.
Сгенерирован `tools/gen_level.py`, который сам проверяет G1–G7 и валидирует результат
против схемы (Draft 2020-12, `jsonschema` 4.23).

### 6.3 `.mtlvl`

Полная побайтовая спецификация — `binary_format_mtlvl.md`. Кратко:

* 128-байтный заголовок с `magic`, `version`, `content_hash`, `source_hash`, `uuid`;
* таблица секций (32 Б на запись, ≤ 32 секции, 24 используются);
* 24 секции, 16-байтное выравнивание, LE;
* 3 хеша: заголовок, контент, файл целиком (xxHash64);
* неизвестные теги игнорируются (forward compatibility), неизвестная версия — отказ.

### 6.4 Правила проходимости ворот

Дрон 5" — 250 мм по моторам, винты 5" (127 мм), габарит по винтам ≈ 280 мм.
Конверт для валидатора: **сфера r = 0.16 м** (`RR_DRONE_ENVELOPE_R`).

| # | Правило | Формула / порог | Уровень |
|---|---|---|---|
| G1 | Минимальный проём | `w ≥ 0.60 м`, `h ≥ 0.60 м` | схема + валидатор |
| G2 | Клиренс до рамы | `min(w,h)/2 − 0.16 ≥ 0.10 м` | валидатор |
| G3 | Согласованность направления | `dot(pass_dir, normalize(R·(0,0,−1))) ≥ 0.999` | валидатор |
| G4 | Дистанция между воротами | 8 м ≤ `d` ≤ 120 м | валидатор |
| G5 | Поворот на воротах | ≤ 90° по горизонтали | валидатор |
| G6 | Коридор свободен | цилиндр `r_corr × (approach+exit)` не пересекает коллайдеры | валидатор |
| G7 | Ворота в границах | AABB ворот внутри `world.bounds` | валидатор |
| G8 | Видимость с подхода | ≥ 24 px по ширине на 1280 при HFOV 120° на дистанции решения | валидатор |
| G9 | Верх/низ кадра | все 4 внутренних угла в safe area 90 % на 3 точках подхода при cam tilt 25° | валидатор |

G8 в числах: `θ = 2·atan(w/(2d))`, `px = θ · (W/2)/tan(HFOV/2)`.
Для `w = 1.5 м`, `d = 15 м`, HFOV 120°: `θ = 5.7°`, `px = 5.7·0.01745·369.5 ≈ 37 px`.
Порог 24 px соответствует воротам 1.5 м с 23 м — дальше пилот их не различит, и это
осознанное ограничение дизайна трассы.

**Проходимость по направлению.** Засчитывается только проход с `dot(v, pass_dir) > 0.5 м/с`
в момент пересечения плоскости ворот; обратный проход игнорируется (`race.penalties.
wrong_direction = ignore` по умолчанию). Чекпоинт инкрементируется, только если его
`index == next_cp` — это исключает «перескок» через ворота.

### 6.5 Валидатор уровня

Два уровня: `mtlvl_validate` (полный, офлайн, CI) и `rr_level_load` (структурный,
в рантайме, §5 `binary_format_mtlvl.md`).

| ID | Проверка | Метод | Порог |
|---|---|---|---|
| V-01 | Схема JSON | Draft 2020-12 | 0 ошибок |
| V-02 | Уникальность `id` | хеш-сет по строкам | дубликат = ошибка |
| V-03 | Ссылочная целостность | `gate.checkpoint`, `cp.gate_id`, `trigger.action_index` | всё существует |
| V-04 | Границы мира | AABB всех объектов ⊆ `bounds` + 8 м | 0 выходов |
| V-05 | Замкнутость коллайдер-мешей | каждое ребро ровно в 2 треугольниках | 0 открытых рёбер |
| V-06 | Вырожденные треугольники | `area < 1e-6 м²` | ≤ 0.1 % |
| V-07 | Нормали | `|n| ∈ [0.99, 1.01]`, площадь > 0 | 0 нарушений |
| V-08 | Самопересечение коллайдеров | BVH + SAT по парам | 0 |
| V-09 | Пересечение коллайдеров | AABB-префильтр + GJK/EPA, глубина > 1 мм | 0 (кроме `merge`-тега) |
| V-10 | Дыры в полу | луч вниз из 200 точек трассы | попадание < 30 м |
| V-11 | Спавн не в геометрии | сфера 0.16 м vs коллайдеры | 0 пересечений |
| V-12 | Спавн видит первый чекпоинт | frustum + raycast | да |
| G1–G9 | Проходимость ворот | §6.4 | 0 нарушений |
| V-20 | Достижимость чекпоинтов | прямой отрезок CP→CP не пересекает коллайдеры на высоте полёта ±2 м | 0 |
| V-21 | Угол подъёма/спуска | между чекпоинтами ≤ 35° | ≤ 1 нарушения |
| V-22 | Длина круга | Σ расстояний | 150…900 м |
| V-23 | Треугольники в уровне | сумма | ≤ 400 000 |
| V-24 | Треугольники в кадре | grid-видимость из 8 точек | ≤ 150 000 |
| V-25 | Draw calls (оценка) | батчи в конусе 120° | ≤ 250 |
| V-26 | Страницы лайтмапов | `ceil(Σ люкселей / площадь)` | ≤ 8 |
| V-27 | Байты текстур | Σ мипов | ≤ 64 МБ |
| V-28 | Байты геометрии | Σ VBO+IBO | ≤ 24 МБ |
| V-29 | Вершин в меше | `vertex_count` | ≤ 60 000 |
| V-30 | Динамических пропов | `static == false` | ≤ 24 |
| V-31 | Детерминизм сборки | два прогона `mtlvl_build` | `content_hash` совпал |
| V-32 | Round-trip | `.mtlvl` → обратно в JSON → сравнение | расхождение только в `editor_hints` |
| V-33 | Кодировка/пути | UTF-8, `/`, без `..` | 0 |
| V-34 | NaN/Inf в числах | проверка всех float | 0 |
| V-35 | Отрицательный масштаб | `scale < 0` | 0 |
| V-36 | Кватернионы | `||q| − 1| ≤ 1e-3` | 0 |
| V-37 | Дубликаты геометрии | AABB + хеш вершин | ≤ 5 % |
| V-38 | Nav-граф связен | BFS от узла 0 | все достижимы |
| V-39 | Nav-рёбра не в стенах | отрезок vs коллайдеры | 0 |
| V-40 | Аудио-радиусы | `radius > 0`, эмиттер в границах | 0 |
| V-41 | Бюджет VRAM | сумма | ≤ 96 МБ |

Выход валидатора — JSON-отчёт `{code, severity, path, message, measured, limit}`;
`severity = error` даёт ненулевой код возврата, `warning` — нет. Это то, что потребляет
Agent 09 в генераторах: он получает машиночитаемый список нарушений и правит параметры.

### 6.6 Сценарии валидации (примеры)

1. **Ворота слишком малы.** `inner_size = 0.5×0.5` → V-G1: «opening 0.5 < 0.6».
2. **Коридор в столб.** Перенос ворот на 1 м к опоре → V-G6: «corridor intersects
   collider col_warehouse_01 at t = −4.2 m».
3. **Развёрнутое направление.** `pass_direction` не совпал с кватернионом на 12° →
   V-G3: «dot = 0.978 < 0.999».
4. **Дыра в полу.** Удалён треугольник террейна → V-10: «no ground hit at (34.2, —, −12.7)».
5. **Перебор треугольников.** Дублирование декора → V-23: «412 300 > 400 000».

---

## 7. Производительность

Подробно — `perf_budget.md`. Сводка по трём сценам:

| Метрика | Бандо | Трасса | Фристайл | Лимит |
|---|---:|---:|---:|---:|
| Draw calls | 161 | 131 | 193 | 250 |
| Треугольники в кадре | 128k | 92k | 142k | 150k |
| VRAM | 58.7 МБ | 42.5 МБ | 77.5 МБ | — |
| GPU, оценка | 9.4 мс | 10.0 мс | 11.6 мс | 11.0 |
| CPU рендера | 0.76 мс | 0.62 мс | 0.98 мс | 3.0 |

Ключевые решения, которые дают эти числа:

* **статические пропы мержатся в мировое пространство** на компиляции: −70 draw calls
  и −20 000 вызовов `glUniformMatrix4fv` на кадр;
* **небо последним**: −0.7 мс на открытых сценах;
* **2 fullscreen-прохода вместо 3**: −1.3 мс;
* **PVS**: в интерьере отсекает 60–75 % поверхностей до отправки;
* **draw call без VAO стоит 11 мкс**, с VAO — 2.5 мкс; на 250 вызовах это разница
  2.1 мс, поэтому VAO — обязательный путь, fallback ограничен 180 вызовами.

Замеры: `EXT_timer_query` (3 кадра задержки, без `glFinish`), CPU-скопы p50/p95/p99,
`mt_bench --level ... --frames 1800 --repeat 3`. CI падает при регрессии p50 > 15 %
или нарушении абсолютных лимитов.

---

## 8. Детерминизм

Рендер **не входит** в хеш симуляции (R9, `cp_state_hash`), но сам должен быть
воспроизводим там, где это влияет на тесты.

| Что | Влияет на симуляцию | Как обеспечено |
|---|---|---|
| Порядок обхода листьев BSP | нет | фиксирован компилятором, хранится в файле |
| Порядок сортировки батчей | нет | ключ 64 бита, tie-break по `surface_id` |
| Порядок секций `.mtlvl` | нет | сортировка по `tag`, затем `index` |
| Bake лайтмапов | нет | Hammersley-сэмплы, PCG32 от `source_hash`, фиксированный порядок тайлов |
| `content_hash` | нет (CI) | два прогона компилятора → побайтово равны |
| `source_hash` | нет (CI) | канонизация JSON: сортировка ключей, `%.9g`, LF |
| Интерполяция кадра | нет | `alpha` не пишется в снапшот |
| Время в шейдерах | нет | берётся из `rr_frame_desc.time_s`, не из `time()` |

Тесты:

1. `test_mtlvl_determinism` — собрать `example_level.json` дважды, `cmp` → 0.
2. `test_mtlvl_cross_platform` — сборка на Win/Linux, сравнение `content_hash` → равны.
3. `test_source_hash` — правка одного числа в JSON меняет `source_hash`, но не ломает
   загрузку старого `.mtlvl`.
4. `test_level_roundtrip` — `.mtlvl` → JSON → `.mtlvl`, `content_hash` совпал.
5. `test_frame_stability` — 300 кадров с фиксированной камерой, `rr_ref_hash` одинаков.

### 8.2 Headless-рендер и CI

GPU на CI-раннере нет и быть не должно, поэтому проверка разбита на четыре уровня:
от «вообще без графики» до «бинарник WebGL в браузере». Каждый следующий дороже и
ловит более узкий класс ошибок; блокирующими считаются уровни 0–2, уровень 3 —
ночной прогон.

**Уровень 0 — валидатор без GPU (блокирующий, ~2 с).**
`mtlvl_validate` + `rr_level_load` без GL: схема, ссылки, геометрия, коридоры ворот,
бюджеты, хеши (V-01…V-41, G1…G9). Ловит 90 % ошибок контента: дыры, перевёрнутые
ворота, перебор треугольников. `rr_level_load` собирается без GL-объектов (только
заголовки и CPU-копия), поэтому линкуется в `--headless`-бинарь без glad.

**Уровень 1 — CPU reference renderer `rr_ref` (блокирующий, ~8 с на 9 кадров).**
Отдельная статическая библиотека, без GL/SDL, собирается из того же `.mtlvl` и того же
`rr_frame_desc`. Растеризатор:

* целочисленные edge-функции, 24.8 fixed point; 1 сэмпл на пиксель; no MSAA;
* перспективно-корректные UV через 1/w-интерполяцию;
* текстуры читаются из DXT1/ETC1-блока с развёрткой на лету (без распаковки в память);
* лайтмап — RGB565 × overbright, ambient, vertex CA — тот же порядок операций, что в шейдере;
* без потоков, детерминирован: один и тот же вход → один и тот же `rr_ref_hash`.

Чего он **не** проверяет: точную математику шейдеров GPU (линзу, грейд, фильтрацию мипов,
`mediump`). Он проверяет, что геометрия, UV, лайтмап-развёртка, отсечение, LOD, порядок
прозрачного и OSD-раскладка дают правильную картинку.

Golden-набор: 3 уровня × 3 фиксированных ракурса (старт, середина трассы, вид сверху)
= 9 изображений 640×360. Сравнение:

| Метрика | Допуск | Что ловит |
|---|---|---|
| SSIM (luma) | ≥ 0.98 | сдвиги геометрии, пропавшие объекты, неверные UV |
| Доля пикселей с \|Δ\| > 8/255 | ≤ 0.5 % | локальные артефакты |
| `rr_ref_hash` | побитово равен эталону | регрессия растеризатора (для 8-bit CPU-пути) |

Golden-изображения обновляются только вручную (PR с приложенным diff-превью); в CI
хранятся как PNG (≈ 120 КБ на кадр, 1 МБ на набор), хеш эталона — в `tests/golden/`.

**Уровень 2 — GPU smoke на llvmpipe (блокирующий для desktop-сборки, ~40 с).**
`LIBGL_ALWAYS_SOFTWARE=1` + Mesa llvmpipe, 1280×720, один кадр, `glReadPixels`.
Сравнение с `rr_ref` того же ракурса с **грубым** допуском: средний L1 ≤ 10/255,
SSIM ≥ 0.90. Назначение — поймать «чёрный экран», не слинкованный шейдер, пропавшую
текстуру, сломанный FBO. Совпадение до бита с CPU-эталоном не требуется и не ожидается:
фильтрация мипов и округление float в растеризаторе GPU другие. llvmpipe медленный
(кадр 720p — 180–400 мс), поэтому кадров ровно один, а `rr_stats.gpu_ms` игнорируется.

**Уровень 3 — WebGL1 в headless Chrome (ночной прогон, ~3 мин).**
Сборка Emscripten → статический сервер → Playwright/Chromium с `--use-gl=angle
--use-angle=swiftshader` (или реальный GPU раннера, если есть). Загружается
`example_level.json` → `.mtlvl`, вызывается `rr_upload_level` + `rr_render_frame`
с фиксированной камерой, `rr_capture` → PNG. Проверки:

* загрузка шейдеров без ошибок компиляции (перехват `console.error` — обязательный ноль);
* `gl.getProgramParameter(LINK_STATUS) == true` для всех 25 программ;
* скриншот против эталона: SSIM ≥ 0.95, средний L1 ≤ 8/255;
* отсутствие `GL_INVALID_OPERATION`/`INVALID_ENUM` (обёртка с `getError` после каждого кадра);
* время загрузки уровня ≤ 2.5 с на `ArrayBuffer` в 3.4 МБ.

**Что в CI не проверяется и почему:**

| Не проверяется | Причина | Где проверяется |
|---|---|---|
| 60 FPS на 8600 GT | нет карты на раннере | ручной `mt_bench` на референсе, эталон в `perf/` |
| Биты `mediump` на мобильных GPU | llvmpipe и SwiftShader дают `highp` | ручной прогон на 2–3 телефонах, список в `docs/qa/webgl_devices.md` |
| Визуальное качество линзы/грейда | это художественное решение | ревью скриншотов агентом-ревьюером, 4 ракурса |
| Драйвер 342.x и VAO-fallback | нет железа | юнит-тест с подменённым `rr_caps` (форсированный `RR_CAP_VAO=0`) |

**Матрица CI-джобов:**

| Джоб | Инструмент | Время | Блокирует merge |
|---|---|---:|---|
| `lvl-validate` | `mtlvl_validate` × 3 уровня | 2 с | да |
| `lvl-determinism` | `mtlvl_build` × 2 + `cmp` | 6 с | да |
| `ref-render` | `rr_ref` × 9 кадров + SSIM | 8 с | да |
| `gl-smoke` | llvmpipe + 1 кадр | 40 с | да (desktop) |
| `webgl-nightly` | Emscripten + Playwright | 3 мин | нет, ночной отчёт |
| `perf-bench` | `mt_bench` на GPU-раннере | 15 мин | нет, ручной триггер |

Требование к `rr_ref`: он не должен «знать» о существовании GL — иначе соблазн
подогнать эталон под баг. Сборка `rr_ref` идёт без `glad`, и линковка с любым
GL-символом — ошибка сборки (проверяется `test_symbols`, как у core-модулей).

---

## 9. Риски

| Риск | Вероятность | Влияние | Смягчение |
|---|---|---|---|
| Драйвер 8600 GT не отдаёт `EXT_framebuffer_object` | низкая | высокое: нет постобработки | fallback через `glCopyTexSubImage2D` (дорого, только LOW) или отключение поста |
| Нет `ARB_vertex_array_object` на целевом драйвере | средняя | +2 мс CPU на 250 вызовах | кэш атрибутов, лимит 180 вызовов, профиль LOW |
| `MAX_FRAGMENT_UNIFORM_VECTORS = 16` на старых WebGL1 | средняя | шейдер не линкуется | бюджет 9 vec4, CI-тест на ANGLE с принудительным лимитом |
| Bake лайтмапов дольше 60 с на слабом CI | средняя | медленный CI | кэш по `source_hash`, инкрементальный bake по чанкам |
| Overdraw листвы выходит за 2.5× | высокая на «бандо» | −10 FPS | дальность 60 м, LOD-билборды после 25 м, лимит слоёв в валидаторе |
| Расхождение шейдеров 120/100 | средняя | чёрный экран на web | генератор из общего подмножества + glslangValidator + ANGLE в CI |
| Компилятор уровней недетерминирован | средняя | ложные падения CI | запрет `time/rand`, сортировка по id, тест двух прогонов |
| PVR-подобные драйверы (мобильные) ломают точность `mediump` | низкая | артефакты OSD | `#ifdef GL_FRAGMENT_PRECISION_HIGH`, OSD без больших координат |
| 256 МБ VRAM: своп при переполнении | низкая | фризы | лимит 64 МБ текстур, `vram_estimate_kb` в HUD, отказ при `RR_ERR_BUDGET` |
| Ассеты с чужой лицензией | средняя | юридическая | всё процедурное, `license` обязателен в `meta`, CI-проверка SPDX-списка |

---

## 10. План работ

| Этап | Содержание | Готово, когда | Дней |
|---|---|---|---:|
| 1 | `rr_core`: init, caps, GL-таблица, RT, resize, headless | пустое окно + clear на 3 платформах | 3 |
| 2 | `rr_shaders`: генератор, манифест, кэш, 12 программ (4 готовы) | все 12 линкуются в 120 и 100 | 4 |
| 3 | `rr_level` + `.mtlvl` загрузчик + `rr_level_load` | `example_level.json` грузится, рисуется серым | 3 |
| 4 | `rr_world` + `rr_light`: BSP/grid, PVS, лайтмапы, LOD | трасса рисуется целиком, 60 FPS | 6 |
| 5 | `rr_props`, `rr_alpha`, `rr_post` | полный кадр с постобработкой | 5 |
| 6 | `rr_osd` + `rr_ui` (совместно с Agent 06) | OSD 30×16 и HD 53×20 поверх видео | 3 |
| 7 | `mtlvl_build`: BSP, UV, bake, упаковка, сериализация | `ridge_loop` собирается за < 30 с | 8 |
| 8 | `mtlvl_validate`: 43 проверки + JSON-отчёт | CI-гейт на 3 уровнях | 4 |
| 9 | `rr_ref` (CPU-растеризатор) + golden-тесты | 3 ракурса × 3 уровня, SSIM ≥ 0.98 | 5 |
| 10 | Профили LOW/MEDIUM/HIGH, `mt_bench`, baseline | таблица бюджета подтверждена | 3 |
| **Итого** | | | **44** |

Критерии готовности этапа — не «код написан», а измеримое: FPS, число draw calls,
совпадение хеша, прохождение валидатора.

---

## 11. Источники

Проверенное:

* `CONSTRAINTS.md`, `INTERFACES_BASELINE.md` (этот репозиторий) — ограничения C1–C10,
  бюджеты, единицы, DAG.
* Agent 01, `report.md` §5.1–5.2 — генератор шейдеров, лимиты WebGL1
  (`MAX_FRAGMENT_UNIFORM_VECTORS = 16`, `MAX_VERTEX_ATTRIBS = 8`).
* Agent 02, `osd_and_msp.md` §1.4, §8 — шрифт MAX7456 256×54 = 13 824 Б, атлас 256×512,
  `fc_osd_frame` 30×16, blink 2 Гц, HD 53×20.
* Спецификация JSON Schema Draft 2020-12 — `https://json-schema.org/draft/2020-12/schema`.
* xxHash — алгоритм xxHash64, версия 0.8.x, публичный домен.
* GLSL 1.20 / GLSL ES 1.00 — спецификации Khronos; ограничения проверены по тексту
  (нет `textureLod`, нет integer-арифметики, `discard` есть, `gl_FrontFacing` есть).

Не проверено (помечено в тексте):

* точные условия лицензии OGRE 1.9 при статической линковке;
* покрытие фич bgfx на WebGL1;
* поведение драйвера NVIDIA 342.x при `glVertexAttribPointer` без VAO — оценка 11 мкс
  взята по аналогии с замерами на GTX 400-й серии, требует замера на 8600 GT;
* реальные цифры GPU-времени на 8600 GT — все таблицы `perf_budget.md` являются
  оценками по модели ALU/fill, а не замерами.

Референсы стиля (без копирования ассетов):

* Quake III Arena (1999) — curve-патчи для арок, vertex lighting моделей, RGB-лайтмапы
  с overbright, шейдерные стадии с `blendFunc`;
* Half-Life 2 (2004) — лайтмапы + процедурные detail props (scatter по поверхности);
* Far Cry (2004) — alpha-tested foliage-карты в атласах, ветер в вершинном шейдере;
* UT2004 (2004) — emissive-материалы и модульные комбинаторы (у нас — флаги материала);
* Trackmania (2003) — модульные блоки трассы и коннекторы (основа prefab-подхода).
