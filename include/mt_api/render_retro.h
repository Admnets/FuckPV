/* mt_api/render_retro.h — retro graphics core, v0.6 (Agent 05; ADR-032: analog params; ADR-033: OSD readable flag; ADR-035: three-pass OSD/VTX pipeline; ADR-036: motion blur / rolling shutter)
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

#include "mt_api/mt_types.h"
#include "mt_api/mt_platform.h"
#include "mt_api/core_physics.h"   /* ONLY for the POD cp_state; no functions are called. */
#include "mt_api/fc_sitl.h"        /* ONLY for the POD fc_osd_frame. */
#include "mt_api/camera.h"         /* ONLY for the POD mt_analog_params (ADR-032). */

#ifdef __cplusplus
extern "C" {
#endif

#define RR_API_VERSION      0x0240u  /* 0.6 (ADR-032 analog; ADR-033 readable flag; ADR-035 three-pass; ADR-036 motion/rolling) */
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
#define RR_FLAG_NO_POST      (1u << 4)  /* bypass all three fullscreen passes (CI/compare) */
#define RR_FLAG_WIREFRAME    (1u << 5)
#define RR_FLAG_CAPTURE      (1u << 6)  /* keep the frame in the capture FBO */
/* --- append-only flags (v0.4, ADR-033) --- */
#define RR_FLAG_OSD_READABLE (1u << 7)  /* OSD clean after pass 3; clear => OSD after pass 1 before pass 2 (burn-in, ADR-035) */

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
    /* --- append-only (v0.3, ADR-032) --- */
    const mt_analog_params* analog; /* optional; NULL => clean/прежнее поведение; borrowed на вызов */
    /* --- append-only (v0.6, ADR-036) --- */
    float motion_x, motion_y; /* NDC motion vector over one exposure (MT_POSTF_MOTION_BLUR); 0 = off */
    float roll_shear;         /* ndc.x += roll_shear * ndc.y (MT_POSTF_ROLLING_SHUT); 0 = off */
    float roll_shift_y;       /* ndc.y += roll_shift_y (MT_POSTF_ROLLING_SHUT); 0 = off */
} rr_frame_desc;

/* One call = one complete frame:
 *   clear -> PVS/frustum cull -> world (lightmap) -> props -> alpha-test -> sky
 *   -> transparent -> particles -> [pass 1: optics] -> OSD -> [pass 2: VTX]
 *   -> [pass 3: grade/display] -> UI draw list -> debug lines -> present.
 * Three fullscreen passes (ADR-035, PO 2026-12-18). No depth pre-pass (see report 5.1).
 * ADR-033/035: with RR_FLAG_OSD_READABLE the OSD pass moves after pass 3 (clean overlay). */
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
