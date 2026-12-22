/* rr_core.h — private GL-core hooks for render_retro (T-024/T-028).
 * Not part of the frozen include/mt_api/ surface.
 *
 * T-028 note on RR_TEX_OWN_DATA: when set, rr_upload_texture copies the
 * declared pixel payload into renderer-owned CPU memory on upload and frees
 * that copy on rr_release_texture / rr_shutdown; the caller's pointer is
 * never freed. Without the flag the pixels are only read during upload.
 */
#ifndef RR_CORE_H
#define RR_CORE_H

#include "mt_api/render_retro.h"
#include "rr_gl.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Bind the GL function-pointer table used by rr_init/rr_resize/rr_shutdown.
 * The future real GL loader (glad/WebGL glue) and mock-GL tests call this
 * before rr_init; the public API has no resolver hook yet. Validates
 * struct_size and every pointer; rejects rebinding while a table is bound or
 * the renderer is initialized. */
rr_status rr__core_bind_gl(const rr_gl_api* gl);

/* Release the bound table. Returns RR_ERR_STATE while the renderer is
 * initialized; idempotent once unbound. */
rr_status rr__core_unbind_gl(void);

/* Currently bound table (NULL when unbound). Internal use/tests only. */
const rr_gl_api* rr__core_gl(void);

/* Intropection helpers for tests/future core layers. */
rr_status rr__core_rt_size(int* out_w, int* out_h);
rr_shader_dialect rr__core_dialect(void);
uint32_t rr__core_flags(void);
uint32_t rr__core_debug_flags(void);

/* T-028 resource-layer introspection (private; tests/future frame slices). */
typedef struct {
    uint32_t textures_live;
    uint32_t meshes_live;
    uint32_t texture_uploads;
    uint32_t texture_releases;
    uint32_t mesh_uploads;
    uint32_t mesh_releases;
    uint32_t level_loaded;
    uint32_t level_textures;
    uint32_t level_meshes;
    uint32_t level_lightmaps;
    uint32_t level_uploads;
    uint32_t level_unloads;
} rr__core_resource_stats;

typedef struct {
    rr_gl_uint vbo;
    rr_gl_uint ibo;
    uint32_t format;
    uint32_t vertex_count;
    uint32_t index_count;
    uint32_t vertex_bytes;
    uint32_t index_bytes;
    float aabb_min[3];
    float aabb_max[3];
    mt_id_t lod_next;
    float lod_distance_m;
} rr__core_mesh_info;

/* T-070: draw-list hooks (rr_draw.c) and public-resource lookup (rr_core.c). */
int rr__core_texture_id_valid(mt_id_t id);
void rr__core_notify_overflow(uint32_t n);

rr_status rr__core_resource_stats_get(rr__core_resource_stats* out);
rr_status rr__core_mesh_info_get(mt_id_t id, rr__core_mesh_info* out);

/* T-115: internal post-processing controls (not in include/mt_api/).
 *
 * Master switch + per-pass toggles + effect toggles. Defaults equal the
 * pre-T-115 behaviour bit-for-bit (enabled=1, all passes, all effects).
 * enabled=0 or passes=0 (with enabled=1) is the NO_POST fast path: no post
 * resources are created and none of the three fullscreen passes run; OSD and
 * UI go into the scene target exactly like RR_FLAG_NO_POST. RR_FLAG_NO_POST
 * always wins over these controls (per-frame override).
 *
 * Partial pass toggles skip the disabled pass and reconnect the remaining
 * chain: scene -> (optics) -> (vtx) -> (grade) -> default framebuffer, where
 * the last enabled pass renders directly into the default framebuffer at the
 * presented viewport. OSD burn-in is drawn into the current intermediate
 * target before the next enabled pass (scene if optics is off; postA if
 * optics is on) so vtx/grade still process it; if only optics is enabled the
 * burn-in OSD is drawn into the default framebuffer after optics. Readable
 * OSD (RR_FLAG_OSD_READABLE) and UI are always drawn after the post chain in
 * the default framebuffer while post is active. */
#define RR__POST_PASS_OPTICS (1u << 0)
#define RR__POST_PASS_VTX    (1u << 1)
#define RR__POST_PASS_GRADE  (1u << 2)
#define RR__POST_PASS_ALL \
    (RR__POST_PASS_OPTICS | RR__POST_PASS_VTX | RR__POST_PASS_GRADE)

#define RR__POST_FX_AGC        (1u << 0) /* AGC block in post_vtx */
#define RR__POST_FX_CRT        (1u << 1) /* scanline/CRT modulation in post_grade */
#define RR__POST_FX_VIGNETTE   (1u << 2) /* lens (optics) + analog (vtx) vignette */
#define RR__POST_FX_DITHER     (1u << 3) /* ordered dither in post_grade */
#define RR__POST_FX_SATURATION (1u << 4) /* analog saturation in post_vtx */
#define RR__POST_FX_CA         (1u << 5) /* radial chromatic aberration in optics */
#define RR__POST_FX_ALL                                                    \
    (RR__POST_FX_AGC | RR__POST_FX_CRT | RR__POST_FX_VIGNETTE |            \
     RR__POST_FX_DITHER | RR__POST_FX_SATURATION | RR__POST_FX_CA)

/* Validated internally via struct_size/enabled/reserved/passes/effects:
 * NULL, wrong struct_size, enabled > 1, non-zero reserved, unknown pass or
 * effect bits return RR_ERR_INVALID and leave the current state unchanged. */
typedef struct {
    uint32_t struct_size;
    uint8_t  enabled;     /* master post-processing switch (0 = fast path) */
    uint8_t  reserved[3]; /* must be zero */
    uint32_t passes;      /* RR__POST_PASS_* */
    uint32_t effects;     /* RR__POST_FX_* */
} rr__post_controls;

rr_status rr__core_post_controls_set(const rr__post_controls* controls);
rr_status rr__core_post_controls_get(rr__post_controls* out);
void      rr__core_post_controls_reset(void);

/* T-115 CPU variant selectors (pure/deterministic; exposed for unit tests).
 * Return the catalog variant id string for the corresponding post program;
 * the frame path uses the same helpers, so tests cover the real selection. */
const char* rr__core_post_select_optics_variant(int quality_low,
                                                int ca_flag, float ca_px,
                                                int motion_active,
                                                uint32_t effects);
/* T-116: same selector with visibility prep bits (RR__VIS_FX_*) folded into
 * the compile-time post_optics variant (no runtime branches in the shader). */
const char* rr__core_post_select_optics_variant_vis(int quality_low,
                                                    int ca_flag, float ca_px,
                                                    int motion_active,
                                                    uint32_t effects,
                                                    uint32_t vis_fx);
uint32_t    rr__core_post_effective_vtx_flags(uint32_t analog_flags,
                                              uint32_t effects);
const char* rr__core_post_select_vtx_variant(uint32_t analog_flags,
                                             float saturation, float agc_gain,
                                             uint32_t effects);
const char* rr__core_post_select_grade_variant(int identity_params,
                                               int scanlines, int dither);
/* T-118: grade selector with an explicit OSD composite choice.
 * osd_composite != 0 returns the T-115 variants (runtime OSD branch);
 * osd_composite == 0 returns the compile-time RR_GRADE_NO_OSD variants.
 * The core always passes 0: u_osd_params.x is always 0 (burn-in OSD is
 * composited before post_vtx, readable OSD after the post chain). */
const char* rr__core_post_select_grade_variant_ex(int identity_params,
                                                  int scanlines, int dither,
                                                  int osd_composite);
/* T-118 fused final composite selector: maps a specialized post_vtx variant
 * ("clean", "vignette", "vignette_interlace", "vignette_interlace_agc") plus
 * the grade scanline/dither flags to a post_final variant, or NULL when the
 * VTX variant is the complex "base" fallback (keep the two-pass chain). */
const char* rr__core_post_select_final_variant(const char* vtx_variant,
                                               int scanlines, int dither);
/* T-118 test/diagnostic hook: force the legacy post_vtx -> postB ->
 * post_grade two-pass chain instead of the fused post_final pass. Default 0
 * (fused). Reset by rr_init/rr_shutdown. */
void rr__core_post_legacy_final_set(int enabled);
int  rr__core_post_legacy_final_get(void);

/* T-148: UI-only frame for menus (not in include/mt_api/).
 *
 * Clears the default framebuffer and draws only the RR_PASS_UI draw list
 * (when f->flags has RR_FLAG_UI and a list is ready). Scene/world geometry,
 * sky, camera, video-link post passes and OSD are never touched, so no level
 * draw calls or GPU scene work happen while a menu is open. Accepts only
 * RR_FLAG_VSYNC | RR_FLAG_UI | RR_FLAG_CAPTURE in f->flags; requires the
 * usual struct_size and an initialized renderer with a non-empty backbuffer.
 * RR_FLAG_CAPTURE keeps the default-framebuffer contents for rr_capture().
 * Stats reflect only the UI draw calls (objects_drawn/pvs_leafs/... = 0). */
mt_status rr_render_ui_only(const rr_frame_desc* f);

/* T-114: atomic runtime update of rr_quality + internal_scale_pct (not in
 * include/mt_api/). Added because rr_set_quality() resets the internal scale
 * to the quality default (75/100/125), while settings_graphics.json presets
 * control scale and quality independently (e.g. Performance = 25 % + MEDIUM,
 * True = 125 % + HIGH). Validates q in LOW..HIGH and pct in
 * RR_CORE_MIN_SCALE..RR_CORE_MAX_SCALE; reallocates internal RTs once when
 * either value changes. Before rr_init it only stores the values for the
 * subsequent rr_init/config path; on failure the previous values stay. */
rr_status rr__core_graphics_apply(rr_quality q, int32_t internal_scale_pct);

/* T-116: internal visibility prep controls (not in include/mt_api/).
 *
 * Source-resolution contrast + 5-tap unsharp presharpen applied in post_optics
 * at the internal RT resolution, before OSD burn-in and before the bilinear
 * upscale in post_grade. Defaults are disabled and preserve the pre-T-116
 * behaviour bit-for-bit (no new variant, no u_vis uniform call).
 *
 * Only active for downscaled internal targets: 25 <= internal_scale_pct < 100.
 * At native/100% (and SSAA >100%) the prep is a no-op even when enabled so
 * native output stays untouched. If post_optics is disabled there is no
 * source-res pass before OSD burn-in, so the prep is inactive too.
 *
 * Validation: NULL / wrong struct_size / enabled > 1 / non-zero reserved /
 * NaN or Inf strengths -> RR_ERR_INVALID with state unchanged. Finite
 * strengths are clamped to [0, 2]. A zero strength disables that effect.
 * Reset/defaults: enabled=0, contrast_strength=1.5, presharp_strength=1.0
 * (the PO contrast+presharp combination after enabling). */
#define RR__VIS_FX_CONTRAST (1u << 0)
#define RR__VIS_FX_PRESHARP (1u << 1)
#define RR__VIS_FX_ALL \
    (RR__VIS_FX_CONTRAST | RR__VIS_FX_PRESHARP)
#define RR__VIS_STRENGTH_MAX 2.0f
#define RR__VIS_DEFAULT_CONTRAST 1.5f
#define RR__VIS_DEFAULT_PRESHARP 1.0f

typedef struct {
    uint32_t struct_size;
    uint8_t  enabled;            /* 0 = off (default) */
    uint8_t  reserved[3];        /* must be zero */
    float    contrast_strength;  /* 0..2, clamped */
    float    presharp_strength;  /* 0..2, clamped */
} rr__visibility_controls;

rr_status rr__core_visibility_controls_set(const rr__visibility_controls* in);
rr_status rr__core_visibility_controls_get(rr__visibility_controls* out);
void      rr__core_visibility_controls_reset(void);
/* Effective RR__VIS_FX_* bits for the current controls and internal scale. */
uint32_t  rr__core_visibility_effective_fx(void);

#ifdef __cplusplus
}
#endif
#endif /* RR_CORE_H */
