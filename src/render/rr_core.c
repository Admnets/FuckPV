/* rr_core.c — GL core for render_retro (T-024/T-028/T-031).
 *
 * Lifecycle (rr_init / rr_shutdown / rr_resize), capabilities, render
 * targets/FBOs, quality profiles, shader-runtime integration, GPU resource
 * upload (T-028) and the frame pipeline/capture (T-031: PVS/GRID + frustum +
 * distance cull, LOD, deterministic sorting/batching, WORLD/PROPS/ALPHA_TEST/
 * SKY/TRANSPARENT passes, stats, rr_capture). All GL calls go through the
 * private rr_gl_api table bound with rr__core_bind_gl (real loader in a later
 * slice; mock in tests). No GL headers/libraries, no allocation in
 * rr_render_frame, no double/libm.
 */
#include "rr_core.h"
#include "rr_draw.h"
#include "rr_internal.h"
#include "rr_level_internal.h"
#include "rr_shader.h"
#include "rr_ui_font.h"

#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define RR_CORE_MAX_DIM 16384
#define RR_CORE_MIN_SCALE 25
#define RR_CORE_MAX_SCALE 200

typedef struct {
    rr_gl_uint color[2];
    rr_gl_uint depth;
} rr_rt_textures;

typedef struct {
    rr_gl_uint scene;
    rr_gl_uint post;
} rr_rt_fbos;

typedef struct {
    rr_rt_textures tex;
    rr_rt_fbos fbo;
    uint32_t width;
    uint32_t height;
} rr_rt;

static rr_gl_api g_gl;
static int g_gl_bound = 0;
static int g_initialized = 0;
static rr_quality g_quality = RR_QUALITY_MEDIUM;
static rr_shader_dialect g_dialect = RR_SHADER_GLSL120;
static uint32_t g_flags = 0;
static uint32_t g_debug_flags = 0;
static uint32_t g_bb_w = 0;
static uint32_t g_bb_h = 0;
static uint32_t g_internal_scale_pct = 100;
static rr_caps g_caps;
static rr_rt g_rt;
static rr_stats g_stats;
static uint8_t g_stats_enabled = 1;
/* Last successful frame with RR_FLAG_CAPTURE: capture FBO contents and the
 * RT-pixel viewport rectangle (x, y, w, h) the frame rendered into. T-070:
 * post-processed frames present into the default framebuffer; capture then
 * reads default-fb pixels at the presented backbuffer rect. */
static int g_capture_valid = 0;
static int g_capture_source_post = 0;
static uint32_t g_frame_vp[4];
static uint8_t g_capture_row[RR_CORE_MAX_DIM * 4u];

/* T-070: lazily created post-processing resources (outside NO_POST arrays so
 * the existing NO_POST call stream and stats stay bit-identical). */
static int g_post_res_ready = 0;
static rr_gl_uint g_post_lut_tex = 0u;
static rr_gl_uint g_post_dither_tex = 0u;
static rr_gl_uint g_post_white_tex = 0u;
static int g_post_lut_valid = 0;
static float g_post_lut_k1 = 0.0f;
static float g_post_lut_k2 = 0.0f;
static uint8_t g_post_lut_data[256];
static uint32_t g_draw_overflow_pending = 0u;

/* T-081: second fullscreen post target (FBO postB, pass 2 -> pass 3). Lazily
 * created at the first post frame and recreated after RT resize/quality change
 * (outside the NO_POST path, so NO_POST allocates no post targets). */
static int g_post_b_ready = 0;
static rr_gl_uint g_post_tex_b = 0u;
static rr_gl_uint g_post_fbo_b = 0u;
static uint32_t g_post_b_w = 0u;
static uint32_t g_post_b_h = 0u;

/* T-115: internal post-processing controls. Defaults keep the pre-T-115
 * pipeline bit-for-bit (enabled, all three passes, all effects). */
static rr__post_controls g_post_controls = {
    (uint32_t)sizeof(rr__post_controls),
    1u,
    { 0u, 0u, 0u },
    (uint32_t)RR__POST_PASS_ALL,
    (uint32_t)RR__POST_FX_ALL
};

static void post_controls_set_defaults(rr__post_controls* c) {
    memset(c, 0, sizeof(*c));
    c->struct_size = (uint32_t)sizeof(*c);
    c->enabled = 1u;
    c->passes = (uint32_t)RR__POST_PASS_ALL;
    c->effects = (uint32_t)RR__POST_FX_ALL;
}

rr_status rr__core_post_controls_set(const rr__post_controls* in) {
    if (!in) {
        rr__set_error("rr__core_post_controls_set: NULL controls");
        return RR_ERR_INVALID;
    }
    if (in->struct_size != (uint32_t)sizeof(rr__post_controls)) {
        rr__set_error(
            "rr__core_post_controls_set: bad struct_size %u (want %u)",
            (unsigned)in->struct_size,
            (unsigned)sizeof(rr__post_controls));
        return RR_ERR_INVALID;
    }
    if (in->enabled > 1u) {
        rr__set_error("rr__core_post_controls_set: invalid enabled %u",
                      (unsigned)in->enabled);
        return RR_ERR_INVALID;
    }
    if (in->reserved[0] != 0u || in->reserved[1] != 0u ||
        in->reserved[2] != 0u) {
        rr__set_error("rr__core_post_controls_set: reserved bytes non-zero");
        return RR_ERR_INVALID;
    }
    if ((in->passes & ~(uint32_t)RR__POST_PASS_ALL) != 0u) {
        rr__set_error("rr__core_post_controls_set: unknown pass bits 0x%08x",
                      (unsigned)in->passes);
        return RR_ERR_INVALID;
    }
    if ((in->effects & ~(uint32_t)RR__POST_FX_ALL) != 0u) {
        rr__set_error("rr__core_post_controls_set: unknown effect bits 0x%08x",
                      (unsigned)in->effects);
        return RR_ERR_INVALID;
    }
    g_post_controls = *in;
    rr__clear_error();
    return RR_OK;
}

rr_status rr__core_post_controls_get(rr__post_controls* out) {
    if (!out || out->struct_size != (uint32_t)sizeof(rr__post_controls)) {
        rr__set_error("rr__core_post_controls_get: invalid out/struct_size");
        return RR_ERR_INVALID;
    }
    *out = g_post_controls;
    out->struct_size = (uint32_t)sizeof(rr__post_controls);
    rr__clear_error();
    return RR_OK;
}

void rr__core_post_controls_reset(void) {
    post_controls_set_defaults(&g_post_controls);
    rr__clear_error();
}

/* T-116: internal visibility prep controls. Defaults are off and keep the
 * pre-T-116 frame bit-for-bit. */
static rr__visibility_controls g_visibility_controls = {
    (uint32_t)sizeof(rr__visibility_controls),
    0u,
    { 0u, 0u, 0u },
    RR__VIS_DEFAULT_CONTRAST,
    RR__VIS_DEFAULT_PRESHARP
};

static void visibility_controls_set_defaults(rr__visibility_controls* c) {
    memset(c, 0, sizeof(*c));
    c->struct_size = (uint32_t)sizeof(*c);
    c->enabled = 0u;
    c->contrast_strength = RR__VIS_DEFAULT_CONTRAST;
    c->presharp_strength = RR__VIS_DEFAULT_PRESHARP;
}

static int visibility_strength_valid(float v) {
    /* Reject NaN/Inf; finite values are clamped to [0, 2] by the caller. */
    return v == v && v >= -1.0e30f && v <= 1.0e30f;
}

static float visibility_strength_clamp(float v) {
    if (v < 0.0f) return 0.0f;
    if (v > RR__VIS_STRENGTH_MAX) return RR__VIS_STRENGTH_MAX;
    return v;
}

rr_status rr__core_visibility_controls_set(const rr__visibility_controls* in) {
    if (!in) {
        rr__set_error("rr__core_visibility_controls_set: NULL controls");
        return RR_ERR_INVALID;
    }
    if (in->struct_size != (uint32_t)sizeof(rr__visibility_controls)) {
        rr__set_error(
            "rr__core_visibility_controls_set: bad struct_size %u (want %u)",
            (unsigned)in->struct_size,
            (unsigned)sizeof(rr__visibility_controls));
        return RR_ERR_INVALID;
    }
    if (in->enabled > 1u) {
        rr__set_error("rr__core_visibility_controls_set: invalid enabled %u",
                      (unsigned)in->enabled);
        return RR_ERR_INVALID;
    }
    if (in->reserved[0] != 0u || in->reserved[1] != 0u ||
        in->reserved[2] != 0u) {
        rr__set_error(
            "rr__core_visibility_controls_set: reserved bytes non-zero");
        return RR_ERR_INVALID;
    }
    if (!visibility_strength_valid(in->contrast_strength) ||
        !visibility_strength_valid(in->presharp_strength)) {
        rr__set_error(
            "rr__core_visibility_controls_set: non-finite strength");
        return RR_ERR_INVALID;
    }
    g_visibility_controls = *in;
    g_visibility_controls.struct_size =
        (uint32_t)sizeof(rr__visibility_controls);
    g_visibility_controls.reserved[0] = 0u;
    g_visibility_controls.reserved[1] = 0u;
    g_visibility_controls.reserved[2] = 0u;
    g_visibility_controls.contrast_strength =
        visibility_strength_clamp(in->contrast_strength);
    g_visibility_controls.presharp_strength =
        visibility_strength_clamp(in->presharp_strength);
    rr__clear_error();
    return RR_OK;
}

rr_status rr__core_visibility_controls_get(rr__visibility_controls* out) {
    if (!out || out->struct_size != (uint32_t)sizeof(rr__visibility_controls)) {
        rr__set_error("rr__core_visibility_controls_get: invalid out/struct_size");
        return RR_ERR_INVALID;
    }
    *out = g_visibility_controls;
    out->struct_size = (uint32_t)sizeof(rr__visibility_controls);
    rr__clear_error();
    return RR_OK;
}

void rr__core_visibility_controls_reset(void) {
    visibility_controls_set_defaults(&g_visibility_controls);
    rr__clear_error();
}

uint32_t rr__core_visibility_effective_fx(void) {
    uint32_t fx = 0u;
    if (g_visibility_controls.enabled == 0u) return 0u;
    /* Prep is for downscaled internal RTs only: 25 <= scale < 100. Native
     * 100% and SSAA (>100%) are left untouched. */
    if (g_internal_scale_pct < (uint32_t)RR_CORE_MIN_SCALE ||
        g_internal_scale_pct >= 100u) {
        return 0u;
    }
    if (g_visibility_controls.contrast_strength > 0.0001f) {
        fx |= (uint32_t)RR__VIS_FX_CONTRAST;
    }
    if (g_visibility_controls.presharp_strength > 0.0001f) {
        fx |= (uint32_t)RR__VIS_FX_PRESHARP;
    }
    return fx;
}

static int post_f32_unity(float v) {
    return v > 0.9999f && v < 1.0001f;
}

const char* rr__core_post_select_optics_variant_vis(int quality_low,
                                                    int ca_flag, float ca_px,
                                                    int motion_active,
                                                    uint32_t effects,
                                                    uint32_t vis_fx) {
    static const char* const k_optics_variants[2][2][4] = {
        { /* no CA */
          { "no_ca", "no_ca_contrast", "no_ca_presharp",
            "no_ca_contrast_presharp" },
          { "no_ca_motion", "no_ca_motion_contrast",
            "no_ca_motion_presharp",
            "no_ca_motion_contrast_presharp" } },
        { /* CA active */
          { "base", "contrast", "presharp", "contrast_presharp" },
          { "motion", "motion_contrast", "motion_presharp",
            "motion_contrast_presharp" } }
    };
    int ca = (!quality_low) && ca_flag && ((effects & RR__POST_FX_CA) != 0u) &&
             (ca_px > 0.0f);
    uint32_t vis_mode = 0u;
    if (vis_fx & (uint32_t)RR__VIS_FX_CONTRAST) vis_mode |= 1u;
    if (vis_fx & (uint32_t)RR__VIS_FX_PRESHARP) vis_mode |= 2u;
    return k_optics_variants[ca ? 1 : 0][motion_active ? 1 : 0][vis_mode];
}

const char* rr__core_post_select_optics_variant(int quality_low, int ca_flag,
                                                float ca_px, int motion_active,
                                                uint32_t effects) {
    return rr__core_post_select_optics_variant_vis(
        quality_low, ca_flag, ca_px, motion_active, effects, 0u);
}

uint32_t rr__core_post_effective_vtx_flags(uint32_t analog_flags,
                                           uint32_t effects) {
    uint32_t f = analog_flags;
    if ((effects & RR__POST_FX_AGC) == 0u) {
        f &= ~(uint32_t)MT_POSTF_AGC;
    }
    if ((effects & RR__POST_FX_VIGNETTE) == 0u) {
        f &= ~(uint32_t)MT_POSTF_VIGNETTE;
    }
    return f;
}

const char* rr__core_post_select_vtx_variant(uint32_t analog_flags,
                                             float saturation, float agc_gain,
                                             uint32_t effects) {
    const uint32_t other =
        (uint32_t)MT_POSTF_CHROMA | (uint32_t)MT_POSTF_RINGING |
        (uint32_t)MT_POSTF_GHOST | (uint32_t)MT_POSTF_NOISE |
        (uint32_t)MT_POSTF_SNOW | (uint32_t)MT_POSTF_SYNC |
        (uint32_t)MT_POSTF_DIRT;
    uint32_t f = rr__core_post_effective_vtx_flags(analog_flags, effects);
    float sat = ((effects & RR__POST_FX_SATURATION) != 0u) ? saturation : 1.0f;
    int sat_unity = post_f32_unity(sat);
    int vig;
    int inter;
    int agc;

    if ((f & (other | (uint32_t)MT_POSTF_VIGNETTE |
              (uint32_t)MT_POSTF_INTERLACE | (uint32_t)MT_POSTF_AGC)) == 0u &&
        sat_unity) {
        return "clean";
    }
    if ((f & other) != 0u || !sat_unity) return "base";
    vig = (f & (uint32_t)MT_POSTF_VIGNETTE) != 0u;
    inter = (f & (uint32_t)MT_POSTF_INTERLACE) != 0u;
    /* AGC at unity gain is an identity transform (the T-115 prototype drops
     * it in the medium@40 dB fast path; base keeps the explicit 0.999 clamp). */
    agc = ((f & (uint32_t)MT_POSTF_AGC) != 0u) && !post_f32_unity(agc_gain);
    if (vig && inter) {
        return agc ? "vignette_interlace_agc" : "vignette_interlace";
    }
    if (vig && !inter && !agc) return "vignette";
    return "base";
}

const char* rr__core_post_select_grade_variant_ex(int identity_params,
                                                  int scanlines, int dither,
                                                  int osd_composite) {
    if (osd_composite) {
        if (identity_params) {
            if (scanlines) return dither ? "identity" : "identity_no_dither";
            return dither ? "identity_no_scan" : "identity_no_scan_no_dither";
        }
        if (scanlines) return dither ? "base" : "no_dither";
        return dither ? "no_scan" : "no_scan_no_dither";
    }
    if (identity_params) {
        if (scanlines) {
            return dither ? "identity_no_osd" : "identity_no_dither_no_osd";
        }
        return dither ? "identity_no_scan_no_osd"
                      : "identity_no_scan_no_dither_no_osd";
    }
    if (scanlines) return dither ? "no_osd" : "no_dither_no_osd";
    return dither ? "no_scan_no_osd" : "no_scan_no_dither_no_osd";
}

const char* rr__core_post_select_grade_variant(int identity_params,
                                               int scanlines, int dither) {
    return rr__core_post_select_grade_variant_ex(identity_params, scanlines,
                                                 dither, 1);
}

const char* rr__core_post_select_final_variant(const char* vtx_variant,
                                               int scanlines, int dither) {
    static const char* const k_final_variants[2][2] = {
        { "clean_no_scan_no_dither", "clean_no_scan_dither" },
        { "clean_scan_no_dither", "clean_scan_dither" }
    };
    /* Only the neutral VTX copy can be fused into the 1080p pass: measured
     * on GeForce 9600 GT, specialized VTX effects evaluated at 1080p cost
     * +3..+7 ms versus the internal-RT post_vtx pass (RESEARCH-09). */
    if (!vtx_variant || strcmp(vtx_variant, "clean") != 0) return NULL;
    return k_final_variants[scanlines ? 1 : 0][dither ? 1 : 0];
}

/* T-118: legacy two-pass chain hook (0 = fused post_final, default). */
static int g_post_legacy_final = 0;

void rr__core_post_legacy_final_set(int enabled) {
    g_post_legacy_final = enabled ? 1 : 0;
    rr__clear_error();
}

int rr__core_post_legacy_final_get(void) {
    return g_post_legacy_final;
}

static void destroy_post_target_b(void) {
    if (g_gl_bound) {
        if (g_post_fbo_b != 0u) {
            rr_gl_uint id = g_post_fbo_b;
            g_gl.delete_framebuffers(1, &id);
        }
        if (g_post_tex_b != 0u) {
            rr_gl_uint id = g_post_tex_b;
            g_gl.delete_textures(1, &id);
        }
    }
    g_post_b_ready = 0;
    g_post_tex_b = 0u;
    g_post_fbo_b = 0u;
    g_post_b_w = 0u;
    g_post_b_h = 0u;
}

static void destroy_post_resources(void) {
    destroy_post_target_b();
    if (g_post_res_ready && g_gl_bound) {
        rr_gl_uint ids[3];
        rr_gl_sizei n = 0;
        if (g_post_lut_tex != 0u) ids[n++] = g_post_lut_tex;
        if (g_post_dither_tex != 0u) ids[n++] = g_post_dither_tex;
        if (g_post_white_tex != 0u) ids[n++] = g_post_white_tex;
        if (n > 0) g_gl.delete_textures(n, ids);
    }
    g_post_res_ready = 0;
    g_post_lut_tex = 0u;
    g_post_dither_tex = 0u;
    g_post_white_tex = 0u;
    g_post_lut_valid = 0;
    g_post_lut_k1 = 0.0f;
    g_post_lut_k2 = 0.0f;
}

/* T-071: OSD compositor state (font atlas 256x512 GL_ALPHA, glyph VBO,
 * palette/invert/layout, uploaded frame snapshot). All buffers are static:
 * no heap allocation in upload or in the frame. */
#define RR_OSD_MAX_CELLS 1060u /* RR_OSD_HD: 53 x 20 */
#define RR_OSD_MAX_BATCHES 8u
#define RR_OSD_VERTS_PER_QUAD 6u
#define RR_OSD_FLOATS_PER_VERT 8u
#define RR_OSD_FONT_BYTES (RR_OSD_GLYPHS * 54u)
#define RR_OSD_DEF_FG 0xFFFAF5F2u      /* #F2F5FA, alpha 1.0 (canon code 2) */
#define RR_OSD_DEF_BG 0xE6140E0Bu      /* #0B0E14, alpha 0.9 (canon code 0) */
#define RR_OSD_DEF_OUTLINE 0xB3BDA79Au /* #9AA7BD, alpha 0.7 (reserved) */

typedef struct {
    uint32_t first;   /* first vertex in the shared OSD VBO */
    uint32_t count;   /* vertex count (6 per glyph quad) */
    uint8_t font;     /* attr bits 1:0 (0 base, 1 bold, 2/3 inverse) */
    uint8_t inv_attr; /* research attr bit 7 invert (fc_sitl keeps it 0) */
} rr_osd_batch;

typedef struct {
    uint8_t enabled;
    uint8_t mode; /* rr_osd_mode */
    uint8_t invert;
    uint8_t font_loaded;
    uint8_t have_frame;
    uint8_t layout_set;
    uint8_t vbo_dirty;
    uint32_t last_seq;
    float layout_x;
    float layout_y;
    float layout_cell_w;
    float layout_cell_h;
    uint32_t palette_fg;
    uint32_t palette_bg;
    uint32_t palette_outline;
    rr_gl_uint atlas_tex;
    rr_gl_uint vbo;
    uint8_t atlas_data[RR_OSD_ATLAS_W * RR_OSD_ATLAS_H];
    float verts[RR_OSD_MAX_CELLS * RR_OSD_VERTS_PER_QUAD *
                RR_OSD_FLOATS_PER_VERT];
    rr_osd_batch batches[RR_OSD_MAX_BATCHES];
    uint32_t batch_count;
    uint32_t quad_count;
    fc_osd_frame frame;
} rr_osd_state;

static rr_osd_state g_osd;

static void osd_reset_state(void) {
    memset(&g_osd, 0, sizeof(g_osd));
    g_osd.enabled = 1u;
    g_osd.mode = (uint8_t)RR_OSD_SD;
    g_osd.palette_fg = RR_OSD_DEF_FG;
    g_osd.palette_bg = RR_OSD_DEF_BG;
    g_osd.palette_outline = RR_OSD_DEF_OUTLINE;
}

static void destroy_osd_resources(void) {
    if (g_gl_bound) {
        if (g_osd.atlas_tex != 0u) {
            rr_gl_uint id = g_osd.atlas_tex;
            g_gl.delete_textures(1, &id);
        }
        if (g_osd.vbo != 0u) {
            rr_gl_uint id = g_osd.vbo;
            g_gl.delete_buffers(1, &id);
        }
    }
    g_osd.atlas_tex = 0u;
    g_osd.vbo = 0u;
}

void rr__core_notify_overflow(uint32_t n) {
    if (!g_stats_enabled) return;
    g_stats.overflow_cmds += n;
    g_draw_overflow_pending += n;
}

static const char* missing_gl_fn(const rr_gl_api* gl) {
#define RR_REQ(fn)          \
    if (!gl->fn) return #fn;
    RR_REQ(create_shader)
    RR_REQ(shader_source)
    RR_REQ(compile_shader)
    RR_REQ(get_shader_iv)
    RR_REQ(get_shader_info_log)
    RR_REQ(delete_shader)
    RR_REQ(create_program)
    RR_REQ(attach_shader)
    RR_REQ(bind_attrib_location)
    RR_REQ(link_program)
    RR_REQ(get_program_iv)
    RR_REQ(get_program_info_log)
    RR_REQ(use_program)
    RR_REQ(delete_program)
    RR_REQ(get_uniform_location)
    RR_REQ(enable)
    RR_REQ(disable)
    RR_REQ(viewport)
    RR_REQ(clear_color)
    RR_REQ(clear_depth)
    RR_REQ(clear)
    RR_REQ(depth_func)
    RR_REQ(depth_mask)
    RR_REQ(cull_face)
    RR_REQ(front_face)
    RR_REQ(blend_func)
    RR_REQ(color_mask)
    RR_REQ(pixel_storei)
    RR_REQ(read_pixels)
    RR_REQ(get_error)
    RR_REQ(gen_textures)
    RR_REQ(bind_texture)
    RR_REQ(tex_image2d)
    RR_REQ(tex_parameteri)
    RR_REQ(delete_textures)
    RR_REQ(gen_framebuffers)
    RR_REQ(bind_framebuffer)
    RR_REQ(framebuffer_texture2d)
    RR_REQ(check_framebuffer_status)
    RR_REQ(delete_framebuffers)
    RR_REQ(gen_buffers)
    RR_REQ(bind_buffer)
    RR_REQ(buffer_data)
    RR_REQ(delete_buffers)
    RR_REQ(get_string)
    RR_REQ(get_integer)
    RR_REQ(compressed_tex_image2d)
    RR_REQ(vertex_attrib_pointer)
    RR_REQ(enable_vertex_attrib_array)
    RR_REQ(disable_vertex_attrib_array)
    RR_REQ(draw_elements)
    RR_REQ(draw_arrays)
    RR_REQ(active_texture)
    RR_REQ(uniform1i)
    RR_REQ(uniform1f)
    RR_REQ(uniform2f)
    RR_REQ(uniform3f)
    RR_REQ(uniform4f)
    RR_REQ(uniform1fv)
    RR_REQ(uniform2fv)
    RR_REQ(uniform3fv)
    RR_REQ(uniform4fv)
    RR_REQ(uniform_matrix3fv)
    RR_REQ(uniform_matrix4fv)
#undef RR_REQ
    return NULL;
}

rr_status rr__core_bind_gl(const rr_gl_api* gl) {
    const char* missing;
    if (!gl) {
        rr__set_error("rr__core_bind_gl: NULL GL table");
        return RR_ERR_INVALID;
    }
    if (gl->struct_size != (uint32_t)sizeof(rr_gl_api)) {
        rr__set_error("rr__core_bind_gl: bad rr_gl_api.struct_size %u (want %u)",
                      (unsigned)gl->struct_size, (unsigned)sizeof(rr_gl_api));
        return RR_ERR_INVALID;
    }
    if (g_initialized) {
        rr__set_error("rr__core_bind_gl: renderer already initialized");
        return RR_ERR_STATE;
    }
    if (g_gl_bound) {
        rr__set_error("rr__core_bind_gl: GL table already bound");
        return RR_ERR_STATE;
    }
    missing = missing_gl_fn(gl);
    if (missing) {
        rr__set_error("rr__core_bind_gl: rr_gl_api.%s is NULL", missing);
        return RR_ERR_INVALID;
    }
    g_gl = *gl;
    g_gl_bound = 1;
    rr__clear_error();
    return RR_OK;
}

rr_status rr__core_unbind_gl(void) {
    if (g_initialized) {
        rr__set_error("rr__core_unbind_gl: renderer is initialized");
        return RR_ERR_STATE;
    }
    g_gl_bound = 0;
    memset(&g_gl, 0, sizeof(g_gl));
    rr__clear_error();
    return RR_OK;
}

const rr_gl_api* rr__core_gl(void) {
    return g_gl_bound ? &g_gl : NULL;
}

rr_status rr__core_rt_size(int* out_w, int* out_h) {
    if (!out_w || !out_h) {
        rr__set_error("rr__core_rt_size: NULL output");
        return RR_ERR_INVALID;
    }
    if (!g_initialized) {
        rr__set_error("rr__core_rt_size: renderer not initialized");
        return RR_ERR_STATE;
    }
    *out_w = (int)g_rt.width;
    *out_h = (int)g_rt.height;
    rr__clear_error();
    return RR_OK;
}

rr_shader_dialect rr__core_dialect(void) {
    return g_dialect;
}

uint32_t rr__core_flags(void) {
    return g_flags;
}

uint32_t rr__core_debug_flags(void) {
    return g_debug_flags;
}

/* ------------------------------------------------ T-028 GPU resources */

#define RR_CORE_MAX_TEXTURES        2048u
#define RR_CORE_MAX_MESHES          4096u
#define RR_CORE_MAX_LEVEL_TEXTURES  2048u
#define RR_CORE_MAX_LEVEL_MESHES    4096u
#define RR_CORE_MAX_LEVEL_LIGHTMAPS 16u
#define RR_CORE_MAX_VERTICES        60000u
#define RR_CORE_MAX_TEXTURE_BYTES   (64ull * 1024ull * 1024ull)
#define RR_CORE_MAX_GEOMETRY_BYTES  (24ull * 1024ull * 1024ull)
#define RR_CORE_TEX_FLAGS_ALL       0x7Fu

typedef enum {
    RR_FMT_R8 = 0,
    RR_FMT_RGBA8,
    RR_FMT_RGB565,
    RR_FMT_RGBA4444,
    RR_FMT_DXT1,
    RR_FMT_DXT5,
    RR_FMT_ETC1,
    RR_FMT_ASTC4X4
} rr_fmt_kind;

typedef struct {
    const char* name;
    int compressed;
    rr_gl_enum internal_format;
    rr_gl_enum format;
    rr_gl_enum type;
    uint32_t bpp;
    uint32_t block_bytes;
    uint32_t cap_bit;
    const char* cap_name;
} rr_fmt_spec;

typedef struct {
    uint8_t alive;
    uint8_t owns_cpu;
    uint32_t gen;
    rr_gl_uint gl_tex;
    uint32_t width;
    uint32_t height;
    uint32_t format;
    uint32_t flags;
    uint32_t mip_count;
    uint64_t bytes;
    uint8_t* cpu_copy;
    size_t cpu_copy_size;
} rr_tex_slot;

typedef struct {
    uint8_t alive;
    uint32_t gen;
    rr_gl_uint vbo;
    rr_gl_uint ibo;
    uint32_t format;
    uint32_t vertex_count;
    uint32_t index_count;
    uint64_t vertex_bytes;
    uint64_t index_bytes;
    float aabb_min[3];
    float aabb_max[3];
    mt_id_t lod_next;
    float lod_distance_m;
} rr_mesh_slot;

typedef struct {
    rr_gl_uint gl_tex;
    uint32_t width;
    uint32_t height;
    uint32_t format;
    uint32_t flags;
    uint32_t mip_count;
    uint64_t bytes;
} rr_level_tex_slot;

typedef struct {
    uint8_t valid;
    uint8_t has_gl;
    rr_gl_uint vbo;
    rr_gl_uint ibo;
    uint32_t format;
    uint32_t vertex_count;
    uint32_t index_count;
    uint64_t vertex_bytes;
    uint64_t index_bytes;
    float aabb_min[3];
    float aabb_max[3];
    uint32_t lod_next_index;
    float lod_distance_m;
} rr_level_mesh_slot;

typedef struct {
    rr_gl_uint gl_tex;
    uint32_t page_id;
    uint32_t width;
    uint32_t height;
    uint32_t format;
    uint32_t overbright_scale_q8;
    uint64_t bytes;
} rr_level_lm_slot;

typedef struct {
    uint32_t tex_count;
    uint32_t mesh_count;
    uint32_t lm_count;
    uint64_t tex_bytes;
    uint64_t geom_bytes;
    uint64_t lm_bytes;
} rr_level_preflight;

static rr_tex_slot g_tex_slots[RR_CORE_MAX_TEXTURES];
static rr_mesh_slot g_mesh_slots[RR_CORE_MAX_MESHES];
static rr_level_tex_slot g_lvl_textures[RR_CORE_MAX_LEVEL_TEXTURES];
static rr_level_mesh_slot g_lvl_meshes[RR_CORE_MAX_LEVEL_MESHES];
static rr_level_lm_slot g_lvl_lightmaps[RR_CORE_MAX_LEVEL_LIGHTMAPS];

static uint32_t g_live_textures = 0u;
static uint32_t g_live_meshes = 0u;
static uint64_t g_tex_bytes_total = 0u;
static uint64_t g_buf_bytes_total = 0u;
static uint32_t g_tex_uploads = 0u;
static uint32_t g_tex_releases = 0u;
static uint32_t g_mesh_uploads = 0u;
static uint32_t g_mesh_releases = 0u;

static int g_level_loaded = 0;
static const rr_level_gpu* g_level_src = NULL;
static rr_level_gpu* g_level_owned = NULL;
static uint32_t g_level_id_value = 0u;
static uint32_t g_level_texture_count = 0u;
static uint32_t g_level_mesh_count = 0u;
static uint32_t g_level_lightmap_count = 0u;
static uint64_t g_level_tex_bytes = 0u;
static uint64_t g_level_buf_bytes = 0u;
static uint32_t g_level_uploads = 0u;
static uint32_t g_level_unloads = 0u;

/* ------------------------------------------- T-059 static prop merge state
 *
 * Static props are baked into world-space vertex buffers grouped by their
 * complete batch key (pass, material class, material id, lightmap page,
 * batch_group, material flags), so a whole group is drawn with one
 * glDrawElements and one u_mvp/u_normal upload per shader program. The
 * per-frame visible subset keeps the original per-prop frustum/distance cull
 * and LOD selection: visible mesh indices (with the per-instance vertex base)
 * are compacted into one u16 scratch array per chunk and uploaded only when
 * the sequence changes. All storage is allocated at rr_upload_level; the frame
 * path allocates nothing and stays float32/deterministic.
 */
#define RR_MERGE_MAX_CHUNK_VERTS 65535u
#define RR_MERGE_PROG_CACHE 16u

typedef struct {
    uint32_t pass;
    uint32_t material_class;
    uint32_t material_id;
    uint32_t lightmap_page;
    uint32_t batch_group;
    uint32_t mat_flags;
} rr_merge_key;

typedef struct {
    rr_merge_key key;
    rr_gl_uint vbo;
    rr_gl_uint ibo;
    uint32_t vertex_count;
    uint32_t index_count;
    uint64_t last_hash;
    uint32_t last_index_count;
    uint32_t has_upload;
    uint32_t emitted_stamp;
    uint32_t* last_order;
    uint32_t last_order_capacity;
    uint32_t last_order_count;
} rr_merge_chunk;

typedef struct {
    uint32_t chunk;
    uint32_t vertex_base;
    uint32_t vertex_count;
    uint32_t index_count;
    uint32_t prop_index;
    const uint8_t* vertices;
    const uint8_t* indices;
} rr_merge_inst;

typedef struct {
    rr_merge_chunk* chunks;
    uint32_t chunk_count;
    uint32_t chunk_capacity;
    rr_merge_inst* insts;
    uint32_t inst_count;
    uint32_t inst_capacity;
    uint32_t* prop_to_inst;
    uint32_t prop_count;
    uint16_t* scratch_indices;
    uint32_t scratch_capacity;
    uint32_t* scratch_order;
    uint32_t scratch_order_capacity;
    uint32_t stamp;
} rr_merge_state;

static rr_merge_state g_merge;

/* T-083: last rolling-shutter uniform uploaded per scene program. Keeps the
 * zero-roll GL stream identical to pre-T-083 (no uniform call at all unless a
 * nonzero shear was uploaded at least once). */
#define RR_FRAME_ROLL_CACHE 32
typedef struct {
    rr_shader_program* prog;
    float x;
    float y;
    uint8_t used;
} rr_frame_roll_slot;

static rr_frame_roll_slot g_roll_cache[RR_FRAME_ROLL_CACHE];

static rr_status merge_build_level(const rr_level_gpu* lv, const char* fn,
                                   uint64_t* out_bytes);
static void merge_release_level(void);

static void merge_release_level(void) {
    uint32_t i;
    if (g_gl_bound) {
        for (i = 0u; i < g_merge.chunk_count && i < g_merge.chunk_capacity;
             i++) {
            rr_gl_uint del[2];
            rr_gl_sizei n = 0;
            if (g_merge.chunks[i].vbo != 0u) {
                del[n++] = g_merge.chunks[i].vbo;
                g_merge.chunks[i].vbo = 0u;
            }
            if (g_merge.chunks[i].ibo != 0u) {
                del[n++] = g_merge.chunks[i].ibo;
                g_merge.chunks[i].ibo = 0u;
            }
            if (n > 0) g_gl.delete_buffers(n, del);
        }
        for (i = 0u; i < g_merge.chunk_count && i < g_merge.chunk_capacity;
             i++) {
            free(g_merge.chunks[i].last_order);
            g_merge.chunks[i].last_order = NULL;
        }
    }
    free(g_merge.chunks);
    free(g_merge.insts);
    free(g_merge.prop_to_inst);
    free(g_merge.scratch_indices);
    free(g_merge.scratch_order);
    memset(&g_merge, 0, sizeof(g_merge));
}

static void sync_resource_stats(void) {
    g_stats.texture_bytes = (g_tex_bytes_total > 0xFFFFFFFFull)
                                ? 0xFFFFFFFFu
                                : (uint32_t)g_tex_bytes_total;
    g_stats.buffer_bytes = (g_buf_bytes_total > 0xFFFFFFFFull)
                               ? 0xFFFFFFFFu
                               : (uint32_t)g_buf_bytes_total;
}

static rr_status require_renderer(const char* fn) {
    if (!g_gl_bound) {
        rr__set_error("%s: no GL API table bound", fn);
        return RR_ERR_GL;
    }
    if (!g_initialized) {
        rr__set_error("%s: renderer not initialized", fn);
        return RR_ERR_STATE;
    }
    return RR_OK;
}

static int core_f32_finite(float v) {
    uint32_t u;
    memcpy(&u, &v, sizeof(u));
    return rr__f32_finite_bits(u);
}

/* ------------------------------------------------------- T-071 OSD backend */

static float osd_floorf(float v) {
    int i;
    if (v >= 0.0f) {
        i = (int)v;
        return (float)i;
    }
    i = (int)v;
    if ((float)i > v) i -= 1;
    return (float)i;
}

static void osd_build_atlas(const uint8_t* mcm) {
    uint32_t g;
    uint32_t row;
    uint32_t x;
    /* Padding outside the 12x18 glyph is code 1 (transparent = 85). */
    memset(g_osd.atlas_data, 85, sizeof(g_osd.atlas_data));
    for (g = 0u; g < RR_OSD_GLYPHS; g++) {
        const uint8_t* glyph = mcm + (size_t)g * 54u;
        uint32_t cx = g % 16u;
        uint32_t cy = g / 16u;
        for (row = 0u; row < 18u; row++) {
            uint32_t ay = cy * 32u + 7u + row;
            for (x = 0u; x < 12u; x++) {
                uint32_t b = x / 4u;
                uint32_t shift = 6u - 2u * (x % 4u);
                uint32_t code = (uint32_t)((glyph[row * 3u + b] >> shift) & 3u);
                uint32_t ax = cx * 16u + 2u + x;
                g_osd.atlas_data[ay * (uint32_t)RR_OSD_ATLAS_W + ax] =
                    (uint8_t)(code * 85u);
            }
        }
    }
}

static rr_status osd_upload_atlas(void) {
    rr_gl_uint id = g_osd.atlas_tex;
    if (id == 0u) {
        rr_gl_uint ids[1] = { 0u };
        g_gl.gen_textures(1, ids);
        if (ids[0] == 0u) {
            rr__set_error("rr_osd_set_font: atlas texture allocation failed");
            return RR_ERR_GL;
        }
        g_osd.atlas_tex = ids[0];
        id = ids[0];
    }
    g_gl.active_texture(RR_GL_TEXTURE0);
    g_gl.bind_texture(RR_GL_TEXTURE_2D, id);
    g_gl.tex_image2d(RR_GL_TEXTURE_2D, 0, (rr_gl_int)RR_GL_ALPHA,
                     RR_OSD_ATLAS_W, RR_OSD_ATLAS_H, 0,
                     (rr_gl_enum)RR_GL_ALPHA, (rr_gl_enum)RR_GL_UNSIGNED_BYTE,
                     g_osd.atlas_data);
    g_gl.tex_parameteri(RR_GL_TEXTURE_2D, RR_GL_TEXTURE_MIN_FILTER,
                        (rr_gl_int)RR_GL_NEAREST);
    g_gl.tex_parameteri(RR_GL_TEXTURE_2D, RR_GL_TEXTURE_MAG_FILTER,
                        (rr_gl_int)RR_GL_NEAREST);
    g_gl.tex_parameteri(RR_GL_TEXTURE_2D, RR_GL_TEXTURE_WRAP_S,
                        (rr_gl_int)RR_GL_CLAMP_TO_EDGE);
    g_gl.tex_parameteri(RR_GL_TEXTURE_2D, RR_GL_TEXTURE_WRAP_T,
                        (rr_gl_int)RR_GL_CLAMP_TO_EDGE);
    g_gl.bind_texture(RR_GL_TEXTURE_2D, 0u);
    return RR_OK;
}

static void osd_grid_dims(uint32_t* cols, uint32_t* rows) {
    if (g_osd.mode == (uint8_t)RR_OSD_HD) {
        *cols = (uint32_t)FC_OSD_HD_COLS;
        *rows = (uint32_t)FC_OSD_HD_ROWS;
    } else {
        *cols = (uint32_t)FC_OSD_COLS;
        *rows = (uint32_t)FC_OSD_ROWS;
    }
}

static uint8_t osd_cell_glyph(uint32_t r, uint32_t c) {
    if (r >= (uint32_t)FC_OSD_ROWS || c >= (uint32_t)FC_OSD_COLS) {
        return 0x20u;
    }
    return g_osd.frame.ch[r][c];
}

static uint8_t osd_cell_attr(uint32_t r, uint32_t c) {
    if (r >= (uint32_t)FC_OSD_ROWS || c >= (uint32_t)FC_OSD_COLS) {
        return 0u;
    }
    return g_osd.frame.attr[r][c];
}

static void osd_get_layout(uint32_t cols, uint32_t rows, float* x, float* y,
                           float* cw, float* chh) {
    if (g_osd.layout_set) {
        *x = g_osd.layout_x;
        *y = g_osd.layout_y;
        *cw = g_osd.layout_cell_w;
        *chh = g_osd.layout_cell_h;
    } else {
        *x = 0.0f;
        *y = 0.0f;
        *cw = (float)MT_FPV_RASTER_W / (float)cols;
        *chh = (float)MT_FPV_RASTER_H / (float)rows;
    }
}

static void osd_glyph_uv(uint32_t glyph, float* u0, float* v0, float* u1,
                         float* v1) {
    uint32_t cx = glyph % 16u;
    uint32_t cy = glyph / 16u;
    *u0 = ((float)(cx * 16u + 2u) + 0.5f) / (float)RR_OSD_ATLAS_W;
    *u1 = ((float)(cx * 16u + 2u + 12u) - 0.5f) / (float)RR_OSD_ATLAS_W;
    *v0 = ((float)(cy * 32u + 7u) + 0.5f) / (float)RR_OSD_ATLAS_H;
    *v1 = ((float)(cy * 32u + 7u + 18u) - 0.5f) / (float)RR_OSD_ATLAS_H;
}

static void osd_vbo_quad(uint32_t vbase, float x0, float y0, float x1,
                         float y1, uint32_t glyph) {
    static const int order[6] = { 0, 1, 2, 0, 2, 3 };
    float xs[4];
    float ys[4];
    float us[4];
    float vs[4];
    float u0;
    float v0;
    float u1;
    float v1;
    int k;
    osd_glyph_uv(glyph, &u0, &v0, &u1, &v1);
    xs[0] = x0; ys[0] = y0; us[0] = u0; vs[0] = v0;
    xs[1] = x0; ys[1] = y1; us[1] = u0; vs[1] = v1;
    xs[2] = x1; ys[2] = y1; us[2] = u1; vs[2] = v1;
    xs[3] = x1; ys[3] = y0; us[3] = u1; vs[3] = v0;
    for (k = 0; k < 6; k++) {
        int q = order[k];
        float* p = &g_osd.verts[(vbase + (uint32_t)k) *
                                RR_OSD_FLOATS_PER_VERT];
        p[0] = xs[q];
        p[1] = ys[q];
        p[2] = us[q];
        p[3] = vs[q];
        p[4] = 1.0f;
        p[5] = 1.0f;
        p[6] = 1.0f;
        p[7] = 1.0f;
    }
}

static rr_status osd_rebuild_vbo(void) {
    uint32_t cols;
    uint32_t rows;
    uint32_t counts[RR_OSD_MAX_BATCHES];
    uint32_t written[RR_OSD_MAX_BATCHES];
    uint32_t r;
    uint32_t c;
    uint32_t k;
    uint32_t total = 0u;
    uint32_t nbatches = 0u;
    float lx;
    float ly;
    float cw;
    float chh;
    float xs[54];
    float ys[21];

    g_osd.batch_count = 0u;
    g_osd.quad_count = 0u;
    g_osd.vbo_dirty = 0u;
    if (!g_osd.font_loaded || !g_osd.have_frame) return RR_OK;

    osd_grid_dims(&cols, &rows);
    /* T-095 / HR-002-2a: render the entire 30x16 OSD canvas.  Real Betaflight
     * places warnings/telemetry at the frame edges; the former 80% safe-area
     * crop silently dropped those cells and clipped the OSD content. */
    osd_get_layout(cols, rows, &lx, &ly, &cw, &chh);
    for (c = 0u; c <= cols; c++) {
        xs[c] = osd_floorf(lx + (float)c * cw + 0.5f);
    }
    for (r = 0u; r <= rows; r++) {
        ys[r] = osd_floorf(ly + (float)r * chh + 0.5f);
    }

    memset(counts, 0, sizeof(counts));
    for (r = 0u; r < rows; r++) {
        for (c = 0u; c < cols; c++) {
            uint8_t g = osd_cell_glyph(r, c);
            uint8_t attr;
            uint32_t key;
            if (g == 0u || g == 0x20u) continue;
            attr = osd_cell_attr(r, c);
            if ((attr & FC_OSD_ATTR_BLINK) != 0u &&
                g_osd.frame.blink_phase != 0u) {
                continue;
            }
            if (xs[c + 1u] <= xs[c] || ys[r + 1u] <= ys[r]) continue;
            key = ((uint32_t)(attr & FC_OSD_ATTR_FONT_MASK) & 3u) * 2u +
                  (((attr & 0x80u) != 0u) ? 1u : 0u);
            counts[key]++;
        }
    }
    for (k = 0u; k < RR_OSD_MAX_BATCHES; k++) {
        if (counts[k] == 0u) continue;
        g_osd.batches[nbatches].first = total * RR_OSD_VERTS_PER_QUAD;
        g_osd.batches[nbatches].count = counts[k] * RR_OSD_VERTS_PER_QUAD;
        g_osd.batches[nbatches].font = (uint8_t)(k / 2u);
        g_osd.batches[nbatches].inv_attr = (uint8_t)(k % 2u);
        written[k] = g_osd.batches[nbatches].first;
        total += counts[k];
        nbatches++;
    }
    if (total == 0u) return RR_OK;

    for (r = 0u; r < rows; r++) {
        for (c = 0u; c < cols; c++) {
            uint8_t g = osd_cell_glyph(r, c);
            uint8_t attr;
            uint32_t key;
            if (g == 0u || g == 0x20u) continue;
            attr = osd_cell_attr(r, c);
            if ((attr & FC_OSD_ATTR_BLINK) != 0u &&
                g_osd.frame.blink_phase != 0u) {
                continue;
            }
            if (xs[c + 1u] <= xs[c] || ys[r + 1u] <= ys[r]) continue;
            key = ((uint32_t)(attr & FC_OSD_ATTR_FONT_MASK) & 3u) * 2u +
                  (((attr & 0x80u) != 0u) ? 1u : 0u);
            osd_vbo_quad(written[key], xs[c], ys[r], xs[c + 1u], ys[r + 1u],
                         (uint32_t)g);
            written[key] += RR_OSD_VERTS_PER_QUAD;
        }
    }

    if (g_osd.vbo == 0u) {
        rr_gl_uint ids[1] = { 0u };
        g_gl.gen_buffers(1, ids);
        if (ids[0] == 0u) {
            rr__set_error("rr_osd_upload: glyph VBO allocation failed");
            g_osd.vbo_dirty = 1u;
            return RR_ERR_GL;
        }
        g_osd.vbo = ids[0];
    }
    g_gl.bind_buffer(RR_GL_ARRAY_BUFFER, g_osd.vbo);
    g_gl.buffer_data(
        RR_GL_ARRAY_BUFFER,
        (rr_gl_sizeiptr)(total * RR_OSD_VERTS_PER_QUAD *
                         RR_OSD_FLOATS_PER_VERT * sizeof(float)),
        g_osd.verts, RR_GL_DYNAMIC_DRAW);
    g_gl.bind_buffer(RR_GL_ARRAY_BUFFER, 0u);
    g_osd.batch_count = nbatches;
    g_osd.quad_count = total;
    return RR_OK;
}

static void osd_unpack_rgba(uint32_t c, float out[4]) {
    out[0] = (float)(c & 0xFFu) * (1.0f / 255.0f);
    out[1] = (float)((c >> 8) & 0xFFu) * (1.0f / 255.0f);
    out[2] = (float)((c >> 16) & 0xFFu) * (1.0f / 255.0f);
    out[3] = (float)((c >> 24) & 0xFFu) * (1.0f / 255.0f);
}

mt_status rr_osd_set_font(const void* mcm, size_t len) {
    rr_status st;
    if (!mcm || len != (size_t)RR_OSD_MCM_BYTES) {
        rr__set_error("rr_osd_set_font: expected %u bytes",
                      (unsigned)RR_OSD_MCM_BYTES);
        return (mt_status)RR_ERR_INVALID;
    }
    if (!g_initialized || !g_gl_bound) {
        rr__set_error("rr_osd_set_font: renderer not initialized");
        return (mt_status)RR_ERR_STATE;
    }
    osd_build_atlas((const uint8_t*)mcm);
    st = osd_upload_atlas();
    if (st != RR_OK) return (mt_status)st;
    g_osd.font_loaded = 1u;
    g_osd.vbo_dirty = 1u;
    rr__clear_error();
    return (mt_status)RR_OK;
}

mt_status rr_osd_set_mode(rr_osd_mode mode) {
    if (mode != RR_OSD_SD && mode != RR_OSD_HD) {
        rr__set_error("rr_osd_set_mode: invalid mode %d", (int)mode);
        return (mt_status)RR_ERR_INVALID;
    }
    if (!g_initialized) {
        rr__set_error("rr_osd_set_mode: renderer not initialized");
        return (mt_status)RR_ERR_STATE;
    }
    if (g_osd.mode != (uint8_t)mode) {
        g_osd.mode = (uint8_t)mode;
        g_osd.vbo_dirty = 1u;
    }
    rr__clear_error();
    return (mt_status)RR_OK;
}

void rr_osd_set_layout(float x_px, float y_px, float cell_w_px,
                       float cell_h_px) {
    if (!core_f32_finite(x_px) || !core_f32_finite(y_px) ||
        !core_f32_finite(cell_w_px) || !core_f32_finite(cell_h_px) ||
        cell_w_px <= 0.0f || cell_h_px <= 0.0f || x_px < -100000.0f ||
        x_px > 100000.0f || y_px < -100000.0f || y_px > 100000.0f ||
        cell_w_px > 100000.0f || cell_h_px > 100000.0f) {
        rr__set_error("rr_osd_set_layout: invalid layout");
        return;
    }
    g_osd.layout_x = x_px;
    g_osd.layout_y = y_px;
    g_osd.layout_cell_w = cell_w_px;
    g_osd.layout_cell_h = cell_h_px;
    g_osd.layout_set = 1u;
    g_osd.vbo_dirty = 1u;
    rr__clear_error();
}

void rr_osd_set_palette(uint32_t fg_rgba, uint32_t bg_rgba,
                        uint32_t outline_rgba) {
    g_osd.palette_fg = fg_rgba;
    g_osd.palette_bg = bg_rgba;
    g_osd.palette_outline = outline_rgba;
}

void rr_osd_set_invert(uint8_t invert) {
    g_osd.invert = invert ? 1u : 0u;
}

void rr_osd_set_enabled(uint8_t enabled) {
    g_osd.enabled = enabled ? 1u : 0u;
}

uint32_t rr_osd_upload(const fc_osd_frame* frame) {
    if (!frame) return 0u;
    if (!g_initialized || !g_gl_bound) return 0u;
    if (!g_osd.have_frame || frame->seq != g_osd.last_seq) {
        g_osd.frame = *frame;
        g_osd.last_seq = frame->seq;
        g_osd.have_frame = 1u;
        g_osd.vbo_dirty = 1u;
    }
    if (g_osd.vbo_dirty) {
        if (osd_rebuild_vbo() != RR_OK) {
            g_osd.batch_count = 0u;
            g_osd.quad_count = 0u;
        }
    }
    return g_osd.last_seq;
}

static int get_fmt_spec(rr_fmt_kind kind, rr_fmt_spec* s) {
    memset(s, 0, sizeof(*s));
    switch (kind) {
        case RR_FMT_R8:
            /* Luminance replicates the single channel into RGB on GL 2.1,
             * matching rr_ref (R8 texels -> RGB = value, alpha 255) and the
             * .r/.rgb reads of detail_noise, masks and the OSD atlas. */
            s->name = "R8";
            s->internal_format = RR_GL_LUMINANCE;
            s->format = RR_GL_LUMINANCE;
            s->type = RR_GL_UNSIGNED_BYTE;
            s->bpp = 1u;
            return 1;
        case RR_FMT_RGBA8:
            s->name = "RGBA8";
            s->internal_format = RR_GL_RGBA8;
            s->format = RR_GL_RGBA;
            s->type = RR_GL_UNSIGNED_BYTE;
            s->bpp = 4u;
            return 1;
        case RR_FMT_RGB565:
            s->name = "RGB565";
            s->internal_format = RR_GL_RGB565;
            s->format = RR_GL_RGB;
            s->type = RR_GL_UNSIGNED_SHORT_5_6_5;
            s->bpp = 2u;
            return 1;
        case RR_FMT_RGBA4444:
            s->name = "RGBA4444";
            s->internal_format = RR_GL_RGBA4;
            s->format = RR_GL_RGBA;
            s->type = RR_GL_UNSIGNED_SHORT_4_4_4_4;
            s->bpp = 2u;
            return 1;
        case RR_FMT_DXT1:
            s->name = "DXT1";
            s->compressed = 1;
            s->internal_format = RR_GL_COMPRESSED_RGB_S3TC_DXT1_EXT;
            s->block_bytes = 8u;
            s->cap_bit = RR_CAP_S3TC;
            s->cap_name = "S3TC";
            return 1;
        case RR_FMT_DXT5:
            s->name = "DXT5";
            s->compressed = 1;
            s->internal_format = RR_GL_COMPRESSED_RGBA_S3TC_DXT5_EXT;
            s->block_bytes = 16u;
            s->cap_bit = RR_CAP_S3TC;
            s->cap_name = "S3TC";
            return 1;
        case RR_FMT_ETC1:
            s->name = "ETC1";
            s->compressed = 1;
            s->internal_format = RR_GL_ETC1_RGB8_OES;
            s->block_bytes = 8u;
            s->cap_bit = RR_CAP_ETC1;
            s->cap_name = "ETC1";
            return 1;
        case RR_FMT_ASTC4X4:
            s->name = "ASTC4x4";
            s->compressed = 1;
            s->internal_format = RR_GL_COMPRESSED_RGBA_ASTC_4x4_KHR;
            s->block_bytes = 16u;
            s->cap_bit = RR_CAP_ASTC;
            s->cap_name = "ASTC";
            return 1;
        default:
            return 0;
    }
}

static int map_public_format(uint32_t fmt, rr_fmt_kind* kind) {
    switch (fmt) {
        case RR_TEX_R8: *kind = RR_FMT_R8; return 1;
        case RR_TEX_RGBA8: *kind = RR_FMT_RGBA8; return 1;
        case RR_TEX_RGB565: *kind = RR_FMT_RGB565; return 1;
        case RR_TEX_DXT1: *kind = RR_FMT_DXT1; return 1;
        case RR_TEX_DXT5: *kind = RR_FMT_DXT5; return 1;
        case RR_TEX_ETC1: *kind = RR_FMT_ETC1; return 1;
        case RR_TEX_ASTC4x4: *kind = RR_FMT_ASTC4X4; return 1;
        default: return 0;
    }
}

static int map_level_texture_format(uint32_t fmt, rr_fmt_kind* kind) {
    switch (fmt) {
        case 0u: *kind = RR_FMT_RGBA8; return 1;
        case 1u: *kind = RR_FMT_RGB565; return 1;
        case 2u: *kind = RR_FMT_DXT1; return 1;
        case 3u: *kind = RR_FMT_DXT5; return 1;
        case 4u: *kind = RR_FMT_ETC1; return 1;
        case 6u: *kind = RR_FMT_ASTC4X4; return 1;
        case 7u: *kind = RR_FMT_R8; return 1;
        default: return 0;
    }
}

static int map_level_lightmap_format(uint32_t fmt, rr_fmt_kind* kind) {
    switch (fmt) {
        case 0u: *kind = RR_FMT_RGB565; return 1;
        case 1u: *kind = RR_FMT_DXT1; return 1;
        case 2u: *kind = RR_FMT_RGBA4444; return 1;
        default: return 0;
    }
}

static rr_status check_format_support(const char* fn, const rr_fmt_spec* s) {
    if (s->cap_bit != 0u && (g_caps.flags & s->cap_bit) == 0u) {
        rr__set_error("%s: %s requires %s support", fn, s->name,
                      s->cap_name ? s->cap_name : "GL");
        return RR_ERR_UNSUPPORTED;
    }
    if (s->compressed && !g_gl.compressed_tex_image2d) {
        rr__set_error("%s: compressed_tex_image2d is not available", fn);
        return RR_ERR_UNSUPPORTED;
    }
    return RR_OK;
}

static int validate_tex_flags(uint32_t flags, uint32_t mip_count) {
    if ((flags & ~RR_CORE_TEX_FLAGS_ALL) != 0u) return 0;
    if ((flags & RR_TEX_WRAP_CLAMP) && (flags & RR_TEX_WRAP_MIRROR)) return 0;
    if ((flags & RR_TEX_FILTER_MIPMAP) && mip_count < 2u) return 0;
    return 1;
}

static uint32_t max_mips_for(uint32_t w, uint32_t h) {
    uint32_t m = (w > h) ? w : h;
    uint32_t count = 1u;
    while (m > 1u) {
        m >>= 1;
        count++;
    }
    return count;
}

static void mip_dims(uint32_t w, uint32_t h, uint32_t m, uint32_t* ww,
                     uint32_t* hh) {
    uint32_t a = (m >= 31u) ? 1u : (w >> m);
    uint32_t b = (m >= 31u) ? 1u : (h >> m);
    if (a == 0u) a = 1u;
    if (b == 0u) b = 1u;
    *ww = a;
    *hh = b;
}

static int mip_layout(const rr_fmt_spec* s, uint32_t w, uint32_t h,
                      uint32_t m, uint64_t* row_bytes, uint64_t* rows,
                      uint64_t* bytes) {
    uint32_t ww;
    uint32_t hh;
    uint64_t rb;
    uint64_t rw;
    mip_dims(w, h, m, &ww, &hh);
    if (s->compressed) {
        uint64_t bw = (uint64_t)(ww / 4u);
        uint64_t bh = (uint64_t)(hh / 4u);
        if (bw == 0u) bw = 1u;
        if (bh == 0u) bh = 1u;
        if (bw > (UINT64_MAX / (uint64_t)s->block_bytes)) return 0;
        rb = bw * (uint64_t)s->block_bytes;
        rw = bh;
        if (rb > (UINT64_MAX / rw)) return 0;
        *bytes = rb * rw;
    } else {
        rb = (uint64_t)ww * (uint64_t)s->bpp;
        rw = (uint64_t)hh;
        if (rw != 0u && rb > (UINT64_MAX / rw)) return 0;
        *bytes = rb * rw;
    }
    *row_bytes = rb;
    *rows = rw;
    return 1;
}

static int calc_texture_payload(const rr_fmt_spec* s, uint32_t w, uint32_t h,
                                uint32_t mips, uint32_t row_pitch,
                                uint64_t* out_total, uint64_t* out_mip0_row,
                                uint64_t* out_mip0_rows) {
    uint64_t total = 0u;
    uint64_t m0r = 0u;
    uint64_t m0rows = 0u;
    uint32_t m;
    for (m = 0u; m < mips; m++) {
        uint64_t rb;
        uint64_t rw;
        uint64_t mb;
        uint64_t add;
        if (!mip_layout(s, w, h, m, &rb, &rw, &mb)) return 0;
        if (m == 0u) {
            m0r = rb;
            m0rows = rw;
            if (row_pitch != 0u) {
                if ((uint64_t)row_pitch < rb) return 0;
                if (rw != 0u && (uint64_t)row_pitch > (UINT64_MAX / rw)) {
                    return 0;
                }
                add = (uint64_t)row_pitch * rw;
            } else {
                add = mb;
            }
        } else {
            add = mb;
        }
        if (total > UINT64_MAX - add) return 0;
        total += add;
    }
    *out_total = total;
    *out_mip0_row = m0r;
    *out_mip0_rows = m0rows;
    return 1;
}

static rr_gl_int tex_min_filter(uint32_t flags, uint32_t mips) {
    int nearest = (flags & RR_TEX_FILTER_NEAREST) != 0u;
    if (mips > 1u) {
        return nearest ? (rr_gl_int)RR_GL_NEAREST_MIPMAP_NEAREST
                       : (rr_gl_int)RR_GL_LINEAR_MIPMAP_LINEAR;
    }
    return nearest ? (rr_gl_int)RR_GL_NEAREST : (rr_gl_int)RR_GL_LINEAR;
}

static rr_gl_int tex_wrap(uint32_t flags) {
    if (flags & RR_TEX_WRAP_CLAMP) return (rr_gl_int)RR_GL_CLAMP_TO_EDGE;
    if (flags & RR_TEX_WRAP_MIRROR) return (rr_gl_int)RR_GL_MIRRORED_REPEAT;
    return (rr_gl_int)RR_GL_REPEAT;
}

static rr_status gl_upload_texture(const char* fn, const rr_fmt_spec* spec,
                                   uint32_t w, uint32_t h, uint32_t mips,
                                   uint32_t flags, const uint8_t* data,
                                   uint64_t payload_size, uint32_t row_pitch,
                                   rr_gl_uint* out_gl) {
    uint64_t expected = 0u;
    uint64_t m0r = 0u;
    uint64_t m0rows = 0u;
    uint8_t* repack = NULL;
    rr_gl_uint id = 0u;
    uint64_t offset = 0u;
    uint32_t m;
    rr_gl_enum err;
    if (!data || !out_gl) {
        rr__set_error("%s: NULL texture data/output", fn);
        return RR_ERR_INVALID;
    }
    if (!calc_texture_payload(spec, w, h, mips, row_pitch, &expected, &m0r,
                              &m0rows) ||
        expected == 0u) {
        rr__set_error("%s: bad texture layout", fn);
        return RR_ERR_INVALID;
    }
    if (payload_size < expected) {
        rr__set_error("%s: pixel payload too small (%llu < %llu bytes)", fn,
                      (unsigned long long)payload_size,
                      (unsigned long long)expected);
        return RR_ERR_INVALID;
    }
    if (row_pitch != 0u && (uint64_t)row_pitch != m0r) {
        uint64_t tight_size;
        uint64_t r;
        if (m0rows != 0u && m0r > (UINT64_MAX / m0rows)) {
            rr__set_error("%s: texture payload overflow", fn);
            return RR_ERR_INVALID;
        }
        tight_size = m0r * m0rows;
        if (tight_size > (uint64_t)SIZE_MAX) {
            rr__set_error("%s: texture payload too large", fn);
            return RR_ERR_NOMEM;
        }
        repack = (uint8_t*)malloc((size_t)tight_size);
        if (!repack) {
            rr__set_error("%s: out of memory", fn);
            return RR_ERR_NOMEM;
        }
        for (r = 0u; r < m0rows; r++) {
            memcpy(repack + (size_t)(r * m0r),
                   data + (size_t)(r * (uint64_t)row_pitch), (size_t)m0r);
        }
    }

    g_gl.pixel_storei(RR_GL_UNPACK_ALIGNMENT, 1);
    g_gl.gen_textures(1, &id);
    if (id == 0u) {
        free(repack);
        rr__set_error("%s: gen_textures returned zero id", fn);
        return RR_ERR_GL;
    }
    g_gl.bind_texture(RR_GL_TEXTURE_2D, id);
    for (m = 0u; m < mips; m++) {
        uint32_t ww;
        uint32_t hh;
        uint64_t rb;
        uint64_t rw;
        uint64_t mb;
        uint64_t add;
        const uint8_t* ptr;
        mip_dims(w, h, m, &ww, &hh);
        if (!mip_layout(spec, w, h, m, &rb, &rw, &mb)) {
            g_gl.bind_texture(RR_GL_TEXTURE_2D, 0u);
            g_gl.delete_textures(1, &id);
            free(repack);
            rr__set_error("%s: bad mip level layout", fn);
            return RR_ERR_INVALID;
        }
        add = (m == 0u && row_pitch != 0u) ? ((uint64_t)row_pitch * rw) : mb;
        if (m == 0u) {
            if (row_pitch == 0u || (uint64_t)row_pitch == rb) {
                ptr = data;
            } else {
                ptr = repack;
            }
        } else {
            ptr = data + (size_t)offset;
        }
        if (spec->compressed) {
            g_gl.compressed_tex_image2d(
                RR_GL_TEXTURE_2D, (rr_gl_int)m, spec->internal_format,
                (rr_gl_sizei)ww, (rr_gl_sizei)hh, 0, (rr_gl_sizei)mb, ptr);
        } else {
            g_gl.tex_image2d(RR_GL_TEXTURE_2D, (rr_gl_int)m,
                             (rr_gl_int)spec->internal_format,
                             (rr_gl_sizei)ww, (rr_gl_sizei)hh, 0,
                             spec->format, spec->type, ptr);
        }
        offset += add;
    }
    g_gl.tex_parameteri(RR_GL_TEXTURE_2D, RR_GL_TEXTURE_MIN_FILTER,
                        tex_min_filter(flags, mips));
    g_gl.tex_parameteri(RR_GL_TEXTURE_2D, RR_GL_TEXTURE_MAG_FILTER,
                        (flags & RR_TEX_FILTER_NEAREST)
                            ? (rr_gl_int)RR_GL_NEAREST
                            : (rr_gl_int)RR_GL_LINEAR);
    g_gl.tex_parameteri(RR_GL_TEXTURE_2D, RR_GL_TEXTURE_WRAP_S,
                        tex_wrap(flags));
    g_gl.tex_parameteri(RR_GL_TEXTURE_2D, RR_GL_TEXTURE_WRAP_T,
                        tex_wrap(flags));
    g_gl.bind_texture(RR_GL_TEXTURE_2D, 0u);
    err = g_gl.get_error();
    if (err != 0u) {
        g_gl.delete_textures(1, &id);
        free(repack);
        rr__set_error("%s: GL error 0x%04x uploading texture", fn,
                      (unsigned)err);
        return RR_ERR_GL;
    }
    free(repack);
    *out_gl = id;
    return RR_OK;
}

static rr_status gl_create_mesh_buffers(const char* fn, uint32_t index_count,
                                        const void* vertices,
                                        uint64_t vertex_bytes,
                                        const void* indices,
                                        uint64_t index_bytes,
                                        rr_gl_uint* out_vbo,
                                        rr_gl_uint* out_ibo) {
    rr_gl_uint ids[2] = {0u, 0u};
    rr_gl_sizei n = (index_count > 0u) ? (rr_gl_sizei)2 : (rr_gl_sizei)1;
    rr_gl_enum err;
    if (!vertices || vertex_bytes == 0u || !out_vbo || !out_ibo) {
        rr__set_error("%s: invalid vertex buffer arguments", fn);
        return RR_ERR_INVALID;
    }
    if (index_count > 0u && (!indices || index_bytes == 0u)) {
        rr__set_error("%s: invalid index buffer arguments", fn);
        return RR_ERR_INVALID;
    }
    g_gl.gen_buffers(n, ids);
    if (ids[0] == 0u || (index_count > 0u && ids[1] == 0u)) {
        rr_gl_uint del[2];
        rr_gl_sizei nd = 0;
        if (ids[0] != 0u) del[nd++] = ids[0];
        if (ids[1] != 0u) del[nd++] = ids[1];
        if (nd > 0) g_gl.delete_buffers(nd, del);
        rr__set_error("%s: gen_buffers returned zero id", fn);
        return RR_ERR_GL;
    }
    g_gl.bind_buffer(RR_GL_ARRAY_BUFFER, ids[0]);
    g_gl.buffer_data(RR_GL_ARRAY_BUFFER, (rr_gl_sizeiptr)vertex_bytes,
                     vertices, RR_GL_STATIC_DRAW);
    if (index_count > 0u) {
        g_gl.bind_buffer(RR_GL_ELEMENT_ARRAY_BUFFER, ids[1]);
        g_gl.buffer_data(RR_GL_ELEMENT_ARRAY_BUFFER,
                         (rr_gl_sizeiptr)index_bytes, indices,
                         RR_GL_STATIC_DRAW);
    }
    g_gl.bind_buffer(RR_GL_ARRAY_BUFFER, 0u);
    if (index_count > 0u) {
        g_gl.bind_buffer(RR_GL_ELEMENT_ARRAY_BUFFER, 0u);
    }
    err = g_gl.get_error();
    if (err != 0u) {
        g_gl.delete_buffers(n, ids);
        rr__set_error("%s: GL error 0x%04x uploading mesh buffers", fn,
                      (unsigned)err);
        return RR_ERR_GL;
    }
    *out_vbo = ids[0];
    *out_ibo = (index_count > 0u) ? ids[1] : 0u;
    return RR_OK;
}

static mt_id_t make_resource_id(uint32_t index, uint32_t gen) {
    return (mt_id_t)((gen << 16) | (index + 1u));
}

static int decode_resource_id(mt_id_t id, uint32_t* index, uint32_t* gen) {
    uint32_t low;
    uint32_t g;
    if (id == 0u) return 0;
    low = (uint32_t)id & 0xFFFFu;
    g = (uint32_t)id >> 16;
    if (low == 0u || g == 0u) return 0;
    *index = low - 1u;
    *gen = g;
    return 1;
}

static rr_tex_slot* find_tex_slot(mt_id_t id) {
    uint32_t idx;
    uint32_t gen;
    rr_tex_slot* s;
    if (!decode_resource_id(id, &idx, &gen)) return NULL;
    if (idx >= RR_CORE_MAX_TEXTURES) return NULL;
    s = &g_tex_slots[idx];
    if (!s->alive || s->gen != gen) return NULL;
    return s;
}

int rr__core_texture_id_valid(mt_id_t id) {
    if (id == 0u) return 1;
    return find_tex_slot(id) != NULL;
}

static rr_gl_uint public_texture_gl(mt_id_t id) {
    rr_tex_slot* s;
    if (id == 0u) return 0u;
    s = find_tex_slot(id);
    return s ? s->gl_tex : 0u;
}

static uint32_t next_generation(uint32_t gen) {
    uint32_t g = (gen + 1u) & 0xFFFFu;
    if (g == 0u) g = 1u;
    return g;
}

static int find_free_tex_slot(uint32_t* out_index) {
    uint32_t i;
    for (i = 0u; i < RR_CORE_MAX_TEXTURES; i++) {
        if (!g_tex_slots[i].alive) {
            *out_index = i;
            return 1;
        }
    }
    return 0;
}

static int find_free_mesh_slot(uint32_t* out_index) {
    uint32_t i;
    for (i = 0u; i < RR_CORE_MAX_MESHES; i++) {
        if (!g_mesh_slots[i].alive) {
            *out_index = i;
            return 1;
        }
    }
    return 0;
}

static rr_mesh_slot* find_mesh_slot(mt_id_t id, uint32_t* out_index) {
    uint32_t idx;
    uint32_t gen;
    rr_mesh_slot* s;
    if (!decode_resource_id(id, &idx, &gen)) return NULL;
    if (idx >= RR_CORE_MAX_MESHES) return NULL;
    s = &g_mesh_slots[idx];
    if (!s->alive || s->gen != gen) return NULL;
    if (out_index) *out_index = idx;
    return s;
}

mt_status rr_upload_texture(const rr_texture_desc* d, mt_id_t* out_id) {
    rr_fmt_kind kind;
    rr_fmt_spec spec;
    rr_status st;
    uint32_t w;
    uint32_t h;
    uint32_t mips;
    uint32_t flags;
    uint32_t free_idx = 0u;
    uint32_t gen;
    uint64_t expected = 0u;
    uint64_t m0r = 0u;
    uint64_t m0rows = 0u;
    uint8_t* own_copy = NULL;
    rr_gl_uint gl_tex = 0u;
    rr_tex_slot* slot;

    if (out_id) *out_id = 0u;
    if (!d || !out_id) {
        rr__set_error("rr_upload_texture: NULL descriptor or out_id");
        return (mt_status)RR_ERR_INVALID;
    }
    if (d->struct_size != (uint32_t)sizeof(rr_texture_desc)) {
        rr__set_error("rr_upload_texture: bad struct_size %u (want %u)",
                      (unsigned)d->struct_size,
                      (unsigned)sizeof(rr_texture_desc));
        return (mt_status)RR_ERR_INVALID;
    }
    if (d->width <= 0 || d->height <= 0) {
        rr__set_error("rr_upload_texture: invalid width/height %d x %d",
                      (int)d->width, (int)d->height);
        return (mt_status)RR_ERR_INVALID;
    }
    if (d->format > (uint32_t)RR_TEX_ASTC4x4) {
        rr__set_error("rr_upload_texture: invalid format %u",
                      (unsigned)d->format);
        return (mt_status)RR_ERR_INVALID;
    }
    if (d->format == (uint32_t)RR_TEX_ETC1_ALPHA) {
        rr__set_error(
            "rr_upload_texture: RR_TEX_ETC1_ALPHA two-plane upload is "
            "unsupported in this GL backend");
        return (mt_status)RR_ERR_UNSUPPORTED;
    }
    if (!map_public_format(d->format, &kind) || !get_fmt_spec(kind, &spec)) {
        rr__set_error("rr_upload_texture: invalid format %u",
                      (unsigned)d->format);
        return (mt_status)RR_ERR_INVALID;
    }
    w = (uint32_t)d->width;
    h = (uint32_t)d->height;
    mips = d->mip_count;
    if (mips < 1u) {
        rr__set_error("rr_upload_texture: mip_count must be >= 1");
        return (mt_status)RR_ERR_INVALID;
    }
    if (mips > max_mips_for(w, h)) {
        rr__set_error("rr_upload_texture: mip_count %u exceeds full chain %u",
                      (unsigned)mips, (unsigned)max_mips_for(w, h));
        return (mt_status)RR_ERR_INVALID;
    }
    flags = d->flags;
    if (!validate_tex_flags(flags, mips)) {
        rr__set_error("rr_upload_texture: invalid flags 0x%04x",
                      (unsigned)flags);
        return (mt_status)RR_ERR_INVALID;
    }
    if (spec.compressed && ((w & 3u) != 0u || (h & 3u) != 0u)) {
        rr__set_error(
            "rr_upload_texture: compressed width/height must be multiples of 4");
        return (mt_status)RR_ERR_INVALID;
    }
    if (!d->pixels) {
        rr__set_error("rr_upload_texture: pixels is NULL");
        return (mt_status)RR_ERR_INVALID;
    }
    if (!calc_texture_payload(&spec, w, h, mips, d->row_pitch, &expected, &m0r,
                              &m0rows) ||
        expected == 0u) {
        rr__set_error("rr_upload_texture: invalid row_pitch or texture size");
        return (mt_status)RR_ERR_INVALID;
    }
    if ((uint64_t)d->pixels_size < expected) {
        rr__set_error(
            "rr_upload_texture: pixels_size %llu smaller than required %llu",
            (unsigned long long)d->pixels_size,
            (unsigned long long)expected);
        return (mt_status)RR_ERR_INVALID;
    }
    st = require_renderer("rr_upload_texture");
    if (st != RR_OK) return (mt_status)st;
    st = check_format_support("rr_upload_texture", &spec);
    if (st != RR_OK) return (mt_status)st;
    if ((int32_t)w > g_caps.max_texture_size ||
        (int32_t)h > g_caps.max_texture_size) {
        rr__set_error(
            "rr_upload_texture: texture %ux%u exceeds GL_MAX_TEXTURE_SIZE %d",
            (unsigned)w, (unsigned)h, (int)g_caps.max_texture_size);
        return (mt_status)RR_ERR_BUDGET;
    }
    if (expected > RR_CORE_MAX_TEXTURE_BYTES ||
        g_tex_bytes_total > RR_CORE_MAX_TEXTURE_BYTES - expected) {
        rr__set_error("rr_upload_texture: texture memory budget exceeded");
        return (mt_status)RR_ERR_BUDGET;
    }
    if (!find_free_tex_slot(&free_idx)) {
        rr__set_error("rr_upload_texture: texture slot limit %u exceeded",
                      (unsigned)RR_CORE_MAX_TEXTURES);
        return (mt_status)RR_ERR_BUDGET;
    }
    if ((flags & RR_TEX_OWN_DATA) != 0u) {
        if (expected > (uint64_t)SIZE_MAX) {
            rr__set_error("rr_upload_texture: texture payload too large");
            return (mt_status)RR_ERR_NOMEM;
        }
        own_copy = (uint8_t*)malloc((size_t)expected);
        if (!own_copy) {
            rr__set_error("rr_upload_texture: out of memory");
            return (mt_status)RR_ERR_NOMEM;
        }
        memcpy(own_copy, d->pixels, (size_t)expected);
    }
    st = gl_upload_texture("rr_upload_texture", &spec, w, h, mips, flags,
                           own_copy ? own_copy : (const uint8_t*)d->pixels,
                           expected, d->row_pitch, &gl_tex);
    if (st != RR_OK) {
        free(own_copy);
        return (mt_status)st;
    }
    slot = &g_tex_slots[free_idx];
    gen = next_generation(slot->gen);
    slot->gen = gen;
    slot->alive = 1u;
    slot->owns_cpu = own_copy ? 1u : 0u;
    slot->gl_tex = gl_tex;
    slot->width = w;
    slot->height = h;
    slot->format = d->format;
    slot->flags = flags;
    slot->mip_count = mips;
    slot->bytes = expected;
    slot->cpu_copy = own_copy;
    slot->cpu_copy_size = own_copy ? (size_t)expected : 0u;
    *out_id = make_resource_id(free_idx, gen);
    g_live_textures++;
    g_tex_bytes_total += expected;
    g_tex_uploads++;
    sync_resource_stats();
    rr__clear_error();
    return (mt_status)RR_OK;
}

void rr_release_texture(mt_id_t id) {
    uint32_t idx;
    uint32_t gen;
    rr_tex_slot* s;
    if (!decode_resource_id(id, &idx, &gen) || idx >= RR_CORE_MAX_TEXTURES) {
        rr__set_error("rr_release_texture: invalid id 0x%08x",
                      (unsigned)id);
        return;
    }
    s = &g_tex_slots[idx];
    if (!s->alive || s->gen != gen) {
        rr__set_error("rr_release_texture: unknown or already released id 0x%08x",
                      (unsigned)id);
        return;
    }
    if (g_gl_bound && s->gl_tex != 0u) {
        rr_gl_uint t = s->gl_tex;
        g_gl.delete_textures(1, &t);
    }
    if (s->cpu_copy) {
        free(s->cpu_copy);
        s->cpu_copy = NULL;
        s->cpu_copy_size = 0u;
    }
    if (g_tex_bytes_total >= s->bytes) {
        g_tex_bytes_total -= s->bytes;
    } else {
        g_tex_bytes_total = 0u;
    }
    s->alive = 0u;
    s->owns_cpu = 0u;
    s->gl_tex = 0u;
    s->width = 0u;
    s->height = 0u;
    s->format = 0u;
    s->flags = 0u;
    s->mip_count = 0u;
    s->bytes = 0u;
    if (g_live_textures > 0u) g_live_textures--;
    g_tex_releases++;
    sync_resource_stats();
    rr__clear_error();
}

mt_status rr_upload_mesh(const rr_mesh_desc* d, mt_id_t* out_id) {
    rr_status st;
    uint32_t stride;
    uint32_t free_idx = 0u;
    uint32_t gen;
    uint32_t i;
    uint64_t vbytes;
    uint64_t ibytes;
    rr_gl_uint vbo = 0u;
    rr_gl_uint ibo = 0u;
    rr_mesh_slot* slot;

    if (out_id) *out_id = 0u;
    if (!d || !out_id) {
        rr__set_error("rr_upload_mesh: NULL descriptor or out_id");
        return (mt_status)RR_ERR_INVALID;
    }
    if (d->struct_size != (uint32_t)sizeof(rr_mesh_desc)) {
        rr__set_error("rr_upload_mesh: bad struct_size %u (want %u)",
                      (unsigned)d->struct_size,
                      (unsigned)sizeof(rr_mesh_desc));
        return (mt_status)RR_ERR_INVALID;
    }
    if (d->format > (uint32_t)RR_VF_SPRITE) {
        rr__set_error("rr_upload_mesh: invalid vertex format %u",
                      (unsigned)d->format);
        return (mt_status)RR_ERR_INVALID;
    }
    if (d->vertex_count == 0u) {
        rr__set_error("rr_upload_mesh: vertex_count is 0");
        return (mt_status)RR_ERR_INVALID;
    }
    if (d->vertex_count > RR_CORE_MAX_VERTICES) {
        rr__set_error("rr_upload_mesh: vertex_count %u exceeds %u",
                      (unsigned)d->vertex_count,
                      (unsigned)RR_CORE_MAX_VERTICES);
        return (mt_status)RR_ERR_BUDGET;
    }
    if (d->index_count != 0u && (d->index_count % 3u) != 0u) {
        rr__set_error("rr_upload_mesh: index_count %u is not a multiple of 3",
                      (unsigned)d->index_count);
        return (mt_status)RR_ERR_INVALID;
    }
    stride = (d->format == (uint32_t)RR_VF_SPRITE) ? 20u : 32u;
    vbytes = (uint64_t)d->vertex_count * (uint64_t)stride;
    ibytes = (uint64_t)d->index_count * 2ull;
    if (vbytes > RR_CORE_MAX_GEOMETRY_BYTES ||
        ibytes > RR_CORE_MAX_GEOMETRY_BYTES - vbytes) {
        rr__set_error("rr_upload_mesh: mesh bytes exceed geometry budget");
        return (mt_status)RR_ERR_BUDGET;
    }
    if (!d->vertices) {
        rr__set_error("rr_upload_mesh: vertices is NULL");
        return (mt_status)RR_ERR_INVALID;
    }
    if ((uint64_t)d->vertices_size < vbytes) {
        rr__set_error(
            "rr_upload_mesh: vertices_size %llu smaller than required %llu",
            (unsigned long long)d->vertices_size,
            (unsigned long long)vbytes);
        return (mt_status)RR_ERR_INVALID;
    }
    if (d->index_count != 0u) {
        const uint8_t* ip;
        if (!d->indices) {
            rr__set_error("rr_upload_mesh: indices is NULL");
            return (mt_status)RR_ERR_INVALID;
        }
        if ((uint64_t)d->indices_size < ibytes) {
            rr__set_error(
                "rr_upload_mesh: indices_size %llu smaller than required %llu",
                (unsigned long long)d->indices_size,
                (unsigned long long)ibytes);
            return (mt_status)RR_ERR_INVALID;
        }
        ip = (const uint8_t*)d->indices;
        for (i = 0u; i < d->index_count; i++) {
            uint32_t v = (uint32_t)ip[2u * (size_t)i] |
                         ((uint32_t)ip[2u * (size_t)i + 1u] << 8);
            if (v >= d->vertex_count) {
                rr__set_error(
                    "rr_upload_mesh: index %u out of range (vertex_count %u)",
                    (unsigned)v, (unsigned)d->vertex_count);
                return (mt_status)RR_ERR_INVALID;
            }
        }
    }
    for (i = 0u; i < 3u; i++) {
        if (!core_f32_finite(d->aabb_min[i]) ||
            !core_f32_finite(d->aabb_max[i]) ||
            d->aabb_min[i] > d->aabb_max[i]) {
            rr__set_error("rr_upload_mesh: invalid aabb_min/aabb_max");
            return (mt_status)RR_ERR_INVALID;
        }
    }
    if (!core_f32_finite(d->lod_distance_m) || d->lod_distance_m < 0.0f) {
        rr__set_error("rr_upload_mesh: invalid lod_distance_m");
        return (mt_status)RR_ERR_INVALID;
    }
    if (d->lod_next != 0u && !find_mesh_slot(d->lod_next, NULL)) {
        rr__set_error("rr_upload_mesh: lod_next 0x%08x is not a live mesh",
                      (unsigned)d->lod_next);
        return (mt_status)RR_ERR_INVALID;
    }
    st = require_renderer("rr_upload_mesh");
    if (st != RR_OK) return (mt_status)st;
    if (g_buf_bytes_total > RR_CORE_MAX_GEOMETRY_BYTES ||
        (vbytes + ibytes) > RR_CORE_MAX_GEOMETRY_BYTES - g_buf_bytes_total) {
        rr__set_error("rr_upload_mesh: geometry memory budget exceeded");
        return (mt_status)RR_ERR_BUDGET;
    }
    if (!find_free_mesh_slot(&free_idx)) {
        rr__set_error("rr_upload_mesh: mesh slot limit %u exceeded",
                      (unsigned)RR_CORE_MAX_MESHES);
        return (mt_status)RR_ERR_BUDGET;
    }
    st = gl_create_mesh_buffers("rr_upload_mesh", d->index_count, d->vertices,
                                vbytes, d->indices, ibytes, &vbo, &ibo);
    if (st != RR_OK) return (mt_status)st;
    slot = &g_mesh_slots[free_idx];
    gen = next_generation(slot->gen);
    slot->gen = gen;
    slot->alive = 1u;
    slot->vbo = vbo;
    slot->ibo = ibo;
    slot->format = d->format;
    slot->vertex_count = d->vertex_count;
    slot->index_count = d->index_count;
    slot->vertex_bytes = vbytes;
    slot->index_bytes = ibytes;
    for (i = 0u; i < 3u; i++) {
        slot->aabb_min[i] = d->aabb_min[i];
        slot->aabb_max[i] = d->aabb_max[i];
    }
    slot->lod_next = d->lod_next;
    slot->lod_distance_m = d->lod_distance_m;
    *out_id = make_resource_id(free_idx, gen);
    g_live_meshes++;
    g_buf_bytes_total += vbytes + ibytes;
    g_mesh_uploads++;
    sync_resource_stats();
    rr__clear_error();
    return (mt_status)RR_OK;
}

void rr_release_mesh(mt_id_t id) {
    uint32_t idx;
    uint32_t gen;
    rr_mesh_slot* s;
    if (!decode_resource_id(id, &idx, &gen) || idx >= RR_CORE_MAX_MESHES) {
        rr__set_error("rr_release_mesh: invalid id 0x%08x", (unsigned)id);
        return;
    }
    s = &g_mesh_slots[idx];
    if (!s->alive || s->gen != gen) {
        rr__set_error("rr_release_mesh: unknown or already released id 0x%08x",
                      (unsigned)id);
        return;
    }
    if (g_gl_bound) {
        rr_gl_uint del[2];
        rr_gl_sizei n = 0;
        if (s->vbo != 0u) del[n++] = s->vbo;
        if (s->ibo != 0u) del[n++] = s->ibo;
        if (n > 0) g_gl.delete_buffers(n, del);
    }
    if (g_buf_bytes_total >= s->vertex_bytes + s->index_bytes) {
        g_buf_bytes_total -= s->vertex_bytes + s->index_bytes;
    } else {
        g_buf_bytes_total = 0u;
    }
    s->alive = 0u;
    s->vbo = 0u;
    s->ibo = 0u;
    s->format = 0u;
    s->vertex_count = 0u;
    s->index_count = 0u;
    s->vertex_bytes = 0u;
    s->index_bytes = 0u;
    for (gen = 0u; gen < 3u; gen++) {
        s->aabb_min[gen] = 0.0f;
        s->aabb_max[gen] = 0.0f;
    }
    s->lod_next = 0u;
    s->lod_distance_m = 0.0f;
    if (g_live_meshes > 0u) g_live_meshes--;
    g_mesh_releases++;
    sync_resource_stats();
    rr__clear_error();
}

rr_status rr__core_resource_stats_get(rr__core_resource_stats* out) {
    if (!out) {
        rr__set_error("rr__core_resource_stats_get: NULL out");
        return RR_ERR_INVALID;
    }
    memset(out, 0, sizeof(*out));
    out->textures_live = g_live_textures;
    out->meshes_live = g_live_meshes;
    out->texture_uploads = g_tex_uploads;
    out->texture_releases = g_tex_releases;
    out->mesh_uploads = g_mesh_uploads;
    out->mesh_releases = g_mesh_releases;
    out->level_loaded = g_level_loaded ? 1u : 0u;
    out->level_textures = g_level_texture_count;
    out->level_meshes = g_level_mesh_count;
    out->level_lightmaps = g_level_lightmap_count;
    out->level_uploads = g_level_uploads;
    out->level_unloads = g_level_unloads;
    rr__clear_error();
    return RR_OK;
}

rr_status rr__core_mesh_info_get(mt_id_t id, rr__core_mesh_info* out) {
    rr_mesh_slot* s;
    if (!out) {
        rr__set_error("rr__core_mesh_info_get: NULL out");
        return RR_ERR_INVALID;
    }
    s = find_mesh_slot(id, NULL);
    if (!s) {
        rr__set_error("rr__core_mesh_info_get: unknown mesh id 0x%08x",
                      (unsigned)id);
        return RR_ERR_INVALID;
    }
    memset(out, 0, sizeof(*out));
    out->vbo = s->vbo;
    out->ibo = s->ibo;
    out->format = s->format;
    out->vertex_count = s->vertex_count;
    out->index_count = s->index_count;
    out->vertex_bytes = (uint32_t)s->vertex_bytes;
    out->index_bytes = (uint32_t)s->index_bytes;
    for (uint32_t i = 0u; i < 3u; i++) {
        out->aabb_min[i] = s->aabb_min[i];
        out->aabb_max[i] = s->aabb_max[i];
    }
    out->lod_next = s->lod_next;
    out->lod_distance_m = s->lod_distance_m;
    rr__clear_error();
    return RR_OK;
}

static uint32_t compute_level_id(uint64_t content_hash) {
    uint32_t id = (uint32_t)(content_hash ^ (content_hash >> 32));
    if (id == 0u) id = 1u;
    return id;
}

static rr_status level_preflight(const rr_level_gpu* lv, const char* fn,
                                 rr_level_preflight* pre) {
    uint32_t i;
    memset(pre, 0, sizeof(*pre));
    pre->tex_count = rr__level_texture_count(lv);
    pre->mesh_count = rr__level_mesh_count(lv);
    pre->lm_count = rr__level_lightmap_count(lv);
    if (pre->tex_count > RR_CORE_MAX_LEVEL_TEXTURES ||
        pre->mesh_count > RR_CORE_MAX_LEVEL_MESHES ||
        pre->lm_count > RR_CORE_MAX_LEVEL_LIGHTMAPS) {
        rr__set_error("%s: level resource counts exceed renderer capacity", fn);
        return RR_ERR_BUDGET;
    }
    for (i = 0u; i < pre->tex_count; i++) {
        rr__texture_view tv;
        rr_fmt_kind kind;
        rr_fmt_spec spec;
        rr_status st;
        uint64_t expected = 0u;
        uint64_t m0r = 0u;
        uint64_t m0rows = 0u;
        if (!rr__level_texture_get(lv, i, &tv)) {
            rr__set_error("%s: cannot read texture view %u", fn, (unsigned)i);
            return RR_ERR_FORMAT;
        }
        if (tv.format > 7u) {
            rr__set_error("%s: texture %u has invalid format %u", fn,
                          (unsigned)i, (unsigned)tv.format);
            return RR_ERR_FORMAT;
        }
        if (tv.format == 5u) {
            rr__set_error(
                "%s: texture %u uses ETC1_ALPHA (two-plane upload unsupported)",
                fn, (unsigned)i);
            return RR_ERR_UNSUPPORTED;
        }
        if (!map_level_texture_format(tv.format, &kind) ||
            !get_fmt_spec(kind, &spec)) {
            rr__set_error("%s: texture %u has unsupported format %u", fn,
                          (unsigned)i, (unsigned)tv.format);
            return RR_ERR_FORMAT;
        }
        st = check_format_support(fn, &spec);
        if (st != RR_OK) return st;
        if (tv.width == 0u || tv.height == 0u) {
            rr__set_error("%s: texture %u has zero size", fn, (unsigned)i);
            return RR_ERR_FORMAT;
        }
        if ((int32_t)tv.width > g_caps.max_texture_size ||
            (int32_t)tv.height > g_caps.max_texture_size) {
            rr__set_error(
                "%s: texture %u (%ux%u) exceeds GL_MAX_TEXTURE_SIZE %d", fn,
                (unsigned)i, (unsigned)tv.width, (unsigned)tv.height,
                (int)g_caps.max_texture_size);
            return RR_ERR_BUDGET;
        }
        if (spec.compressed &&
            (((tv.width & 3u) != 0u) || ((tv.height & 3u) != 0u))) {
            rr__set_error(
                "%s: texture %u compressed dimensions must be multiples of 4",
                fn, (unsigned)i);
            return RR_ERR_FORMAT;
        }
        if (!validate_tex_flags(tv.flags, tv.mip_count)) {
            rr__set_error("%s: texture %u has invalid flags 0x%04x", fn,
                          (unsigned)i, (unsigned)tv.flags);
            return RR_ERR_FORMAT;
        }
        if (tv.mip_count == 0u ||
            tv.mip_count > max_mips_for(tv.width, tv.height)) {
            rr__set_error("%s: texture %u has bad mip_count %u", fn,
                          (unsigned)i, (unsigned)tv.mip_count);
            return RR_ERR_FORMAT;
        }
        if (!calc_texture_payload(&spec, tv.width, tv.height, tv.mip_count, 0u,
                                  &expected, &m0r, &m0rows) ||
            expected == 0u) {
            rr__set_error("%s: texture %u has bad mip layout", fn,
                          (unsigned)i);
            return RR_ERR_FORMAT;
        }
        if ((uint64_t)tv.data_size != expected) {
            rr__set_error("%s: texture %u data_size mismatch", fn,
                          (unsigned)i);
            return RR_ERR_FORMAT;
        }
        if (!tv.data) {
            rr__set_error("%s: texture %u has no pixel data", fn,
                          (unsigned)i);
            return RR_ERR_FORMAT;
        }
        if (pre->tex_bytes > RR_CORE_MAX_TEXTURE_BYTES ||
            expected > RR_CORE_MAX_TEXTURE_BYTES - pre->tex_bytes) {
            rr__set_error("%s: level texture bytes exceed budget", fn);
            return RR_ERR_BUDGET;
        }
        pre->tex_bytes += expected;
    }
    for (i = 0u; i < pre->mesh_count; i++) {
        rr__mesh_view mv;
        uint64_t stride;
        uint64_t vbytes;
        uint64_t ibytes;
        if (!rr__level_mesh_get(lv, i, &mv)) {
            rr__set_error("%s: cannot read mesh view %u", fn, (unsigned)i);
            return RR_ERR_FORMAT;
        }
        if (mv.vertex_format > 2u) {
            rr__set_error("%s: mesh %u has invalid vertex_format %u", fn,
                          (unsigned)i, (unsigned)mv.vertex_format);
            return RR_ERR_FORMAT;
        }
        if (mv.vertex_count > RR_CORE_MAX_VERTICES) {
            rr__set_error("%s: mesh %u vertex_count %u exceeds %u", fn,
                          (unsigned)i, (unsigned)mv.vertex_count,
                          (unsigned)RR_CORE_MAX_VERTICES);
            return RR_ERR_BUDGET;
        }
        if ((mv.index_count % 3u) != 0u) {
            rr__set_error("%s: mesh %u index_count is not multiple of 3", fn,
                          (unsigned)i);
            return RR_ERR_FORMAT;
        }
        stride = (mv.vertex_format == 2u) ? 20ull : 32ull;
        vbytes = (uint64_t)mv.vertex_count * stride;
        ibytes = (uint64_t)mv.index_count * 2ull;
        if (mv.vertex_count > 0u && !mv.vertices) {
            rr__set_error("%s: mesh %u has no vertex data", fn, (unsigned)i);
            return RR_ERR_FORMAT;
        }
        if (mv.index_count > 0u &&
            (!mv.indices || mv.vertex_count == 0u)) {
            rr__set_error("%s: mesh %u has invalid index data", fn,
                          (unsigned)i);
            return RR_ERR_FORMAT;
        }
        if (vbytes > RR_CORE_MAX_GEOMETRY_BYTES ||
            ibytes > RR_CORE_MAX_GEOMETRY_BYTES - vbytes ||
            pre->geom_bytes > RR_CORE_MAX_GEOMETRY_BYTES ||
            (vbytes + ibytes) >
                RR_CORE_MAX_GEOMETRY_BYTES - pre->geom_bytes) {
            rr__set_error("%s: level geometry bytes exceed budget", fn);
            return RR_ERR_BUDGET;
        }
        pre->geom_bytes += vbytes + ibytes;
        if (mv.lod_next != 0xFFFFFFFFu && mv.lod_next >= pre->mesh_count) {
            rr__set_error("%s: mesh %u lod_next out of range", fn,
                          (unsigned)i);
            return RR_ERR_FORMAT;
        }
    }
    for (i = 0u; i < pre->lm_count; i++) {
        rr__lightmap_view lm;
        rr_fmt_kind kind;
        rr_fmt_spec spec;
        rr_status st;
        uint64_t expected;
        if (!rr__level_lightmap_get(lv, i, &lm)) {
            rr__set_error("%s: cannot read lightmap view %u", fn,
                          (unsigned)i);
            return RR_ERR_FORMAT;
        }
        if (lm.format > 2u) {
            rr__set_error("%s: lightmap %u has invalid format %u", fn,
                          (unsigned)i, (unsigned)lm.format);
            return RR_ERR_FORMAT;
        }
        if (!map_level_lightmap_format(lm.format, &kind) ||
            !get_fmt_spec(kind, &spec)) {
            rr__set_error("%s: lightmap %u has unsupported format %u", fn,
                          (unsigned)i, (unsigned)lm.format);
            return RR_ERR_FORMAT;
        }
        st = check_format_support(fn, &spec);
        if (st != RR_OK) return st;
        if (lm.width == 0u || lm.height == 0u ||
            (lm.width & 3u) != 0u || (lm.height & 3u) != 0u) {
            rr__set_error("%s: lightmap %u has invalid size %ux%u", fn,
                          (unsigned)i, (unsigned)lm.width,
                          (unsigned)lm.height);
            return RR_ERR_FORMAT;
        }
        if ((int32_t)lm.width > g_caps.max_texture_size ||
            (int32_t)lm.height > g_caps.max_texture_size) {
            rr__set_error(
                "%s: lightmap %u (%ux%u) exceeds GL_MAX_TEXTURE_SIZE %d", fn,
                (unsigned)i, (unsigned)lm.width, (unsigned)lm.height,
                (int)g_caps.max_texture_size);
            return RR_ERR_BUDGET;
        }
        if (lm.format == 1u) {
            expected = (uint64_t)(lm.width / 4u) *
                       (uint64_t)(lm.height / 4u) * 8ull;
        } else {
            expected = (uint64_t)lm.width * (uint64_t)lm.height * 2ull;
        }
        if ((uint64_t)lm.data_size != expected || !lm.data) {
            rr__set_error("%s: lightmap %u data_size mismatch", fn,
                          (unsigned)i);
            return RR_ERR_FORMAT;
        }
        if (pre->lm_bytes > RR_CORE_MAX_TEXTURE_BYTES ||
            expected > RR_CORE_MAX_TEXTURE_BYTES - pre->lm_bytes) {
            rr__set_error("%s: level lightmap bytes exceed budget", fn);
            return RR_ERR_BUDGET;
        }
        pre->lm_bytes += expected;
    }
    return RR_OK;
}

static void destroy_level_objects(uint32_t tex_count, uint32_t mesh_count,
                                  uint32_t lm_count) {
    uint32_t i;
    if (g_gl_bound) {
        for (i = 0u; i < tex_count && i < RR_CORE_MAX_LEVEL_TEXTURES; i++) {
            if (g_lvl_textures[i].gl_tex != 0u) {
                rr_gl_uint t = g_lvl_textures[i].gl_tex;
                g_gl.delete_textures(1, &t);
                g_lvl_textures[i].gl_tex = 0u;
            }
        }
        for (i = 0u; i < lm_count && i < RR_CORE_MAX_LEVEL_LIGHTMAPS; i++) {
            if (g_lvl_lightmaps[i].gl_tex != 0u) {
                rr_gl_uint t = g_lvl_lightmaps[i].gl_tex;
                g_gl.delete_textures(1, &t);
                g_lvl_lightmaps[i].gl_tex = 0u;
            }
        }
        for (i = 0u; i < mesh_count && i < RR_CORE_MAX_LEVEL_MESHES; i++) {
            rr_gl_uint del[2];
            rr_gl_sizei n = 0;
            if (g_lvl_meshes[i].vbo != 0u) del[n++] = g_lvl_meshes[i].vbo;
            if (g_lvl_meshes[i].ibo != 0u) del[n++] = g_lvl_meshes[i].ibo;
            if (n > 0) g_gl.delete_buffers(n, del);
            g_lvl_meshes[i].vbo = 0u;
            g_lvl_meshes[i].ibo = 0u;
            g_lvl_meshes[i].has_gl = 0u;
        }
    }
    if (tex_count > RR_CORE_MAX_LEVEL_TEXTURES) {
        tex_count = RR_CORE_MAX_LEVEL_TEXTURES;
    }
    if (mesh_count > RR_CORE_MAX_LEVEL_MESHES) {
        mesh_count = RR_CORE_MAX_LEVEL_MESHES;
    }
    if (lm_count > RR_CORE_MAX_LEVEL_LIGHTMAPS) {
        lm_count = RR_CORE_MAX_LEVEL_LIGHTMAPS;
    }
    if (tex_count > 0u) {
        memset(g_lvl_textures, 0,
               sizeof(g_lvl_textures[0]) * tex_count);
    }
    if (mesh_count > 0u) {
        memset(g_lvl_meshes, 0,
               sizeof(g_lvl_meshes[0]) * mesh_count);
    }
    if (lm_count > 0u) {
        memset(g_lvl_lightmaps, 0,
               sizeof(g_lvl_lightmaps[0]) * lm_count);
    }
}

static void release_active_level(int count_unload) {
    if (!g_level_loaded) return;
    merge_release_level();
    destroy_level_objects(g_level_texture_count, g_level_mesh_count,
                          g_level_lightmap_count);
    if (g_level_owned) {
        rr_level_free(g_level_owned);
        g_level_owned = NULL;
    }
    g_level_src = NULL;
    g_level_loaded = 0;
    g_level_id_value = 0u;
    g_level_texture_count = 0u;
    g_level_mesh_count = 0u;
    g_level_lightmap_count = 0u;
    if (g_tex_bytes_total >= g_level_tex_bytes) {
        g_tex_bytes_total -= g_level_tex_bytes;
    } else {
        g_tex_bytes_total = 0u;
    }
    if (g_buf_bytes_total >= g_level_buf_bytes) {
        g_buf_bytes_total -= g_level_buf_bytes;
    } else {
        g_buf_bytes_total = 0u;
    }
    g_level_tex_bytes = 0u;
    g_level_buf_bytes = 0u;
    if (count_unload) g_level_unloads++;
    sync_resource_stats();
}

static void release_all_public_resources(void) {
    uint32_t i;
    for (i = 0u; i < RR_CORE_MAX_TEXTURES; i++) {
        rr_tex_slot* s = &g_tex_slots[i];
        if (!s->alive) continue;
        if (g_gl_bound && s->gl_tex != 0u) {
            rr_gl_uint t = s->gl_tex;
            g_gl.delete_textures(1, &t);
        }
        if (s->cpu_copy) free(s->cpu_copy);
        s->alive = 0u;
        s->owns_cpu = 0u;
        s->gl_tex = 0u;
        s->width = 0u;
        s->height = 0u;
        s->format = 0u;
        s->flags = 0u;
        s->mip_count = 0u;
        s->bytes = 0u;
        s->cpu_copy = NULL;
        s->cpu_copy_size = 0u;
        if (g_live_textures > 0u) g_live_textures--;
        g_tex_releases++;
    }
    for (i = 0u; i < RR_CORE_MAX_MESHES; i++) {
        rr_mesh_slot* s = &g_mesh_slots[i];
        if (!s->alive) continue;
        if (g_gl_bound) {
            rr_gl_uint del[2];
            rr_gl_sizei n = 0;
            if (s->vbo != 0u) del[n++] = s->vbo;
            if (s->ibo != 0u) del[n++] = s->ibo;
            if (n > 0) g_gl.delete_buffers(n, del);
        }
        s->alive = 0u;
        s->vbo = 0u;
        s->ibo = 0u;
        s->format = 0u;
        s->vertex_count = 0u;
        s->index_count = 0u;
        s->vertex_bytes = 0u;
        s->index_bytes = 0u;
        for (uint32_t ax = 0u; ax < 3u; ax++) {
            s->aabb_min[ax] = 0.0f;
            s->aabb_max[ax] = 0.0f;
        }
        s->lod_next = 0u;
        s->lod_distance_m = 0.0f;
        if (g_live_meshes > 0u) g_live_meshes--;
        g_mesh_releases++;
    }
    g_tex_bytes_total = 0u;
    g_buf_bytes_total = 0u;
    sync_resource_stats();
}

mt_status rr_upload_level(const rr_level_gpu* lvl) {
    rr_level_preflight pre;
    rr_status st;
    rr_level_gpu* copy = NULL;
    uint64_t base_tex;
    uint64_t base_buf;
    uint64_t new_tex;
    uint64_t merged_bytes = 0ull;
    uint32_t i;

    rr__clear_error();
    if (!lvl) {
        rr__set_error("rr_upload_level: NULL level");
        return (mt_status)RR_ERR_INVALID;
    }
    st = require_renderer("rr_upload_level");
    if (st != RR_OK) return (mt_status)st;
    if (!lvl->image || lvl->size == 0u) {
        rr__set_error("rr_upload_level: invalid level handle");
        return (mt_status)RR_ERR_INVALID;
    }
    if (g_level_loaded && g_level_src == lvl) {
        rr__clear_error();
        return (mt_status)RR_OK;
    }
    st = level_preflight(lvl, "rr_upload_level", &pre);
    if (st != RR_OK) return (mt_status)st;
    if (pre.tex_bytes > RR_CORE_MAX_TEXTURE_BYTES ||
        pre.lm_bytes > RR_CORE_MAX_TEXTURE_BYTES - pre.tex_bytes) {
        rr__set_error("rr_upload_level: level texture bytes exceed budget");
        return (mt_status)RR_ERR_BUDGET;
    }
    new_tex = pre.tex_bytes + pre.lm_bytes;
    base_tex = (g_tex_bytes_total >= g_level_tex_bytes)
                   ? (g_tex_bytes_total - g_level_tex_bytes)
                   : 0u;
    base_buf = (g_buf_bytes_total >= g_level_buf_bytes)
                   ? (g_buf_bytes_total - g_level_buf_bytes)
                   : 0u;
    if (base_tex > RR_CORE_MAX_TEXTURE_BYTES ||
        new_tex > RR_CORE_MAX_TEXTURE_BYTES - base_tex) {
        rr__set_error("rr_upload_level: total texture memory budget exceeded");
        return (mt_status)RR_ERR_BUDGET;
    }
    if (base_buf > RR_CORE_MAX_GEOMETRY_BYTES ||
        pre.geom_bytes > RR_CORE_MAX_GEOMETRY_BYTES - base_buf) {
        rr__set_error("rr_upload_level: total geometry memory budget exceeded");
        return (mt_status)RR_ERR_BUDGET;
    }
    st = (rr_status)rr_level_load(lvl->image, lvl->size, &copy);
    if (st != RR_OK) return (mt_status)st;
    if (g_level_loaded) release_active_level(1);

    memset(g_lvl_textures, 0, sizeof(g_lvl_textures));
    memset(g_lvl_meshes, 0, sizeof(g_lvl_meshes));
    memset(g_lvl_lightmaps, 0, sizeof(g_lvl_lightmaps));
    g_level_texture_count = pre.tex_count;
    g_level_mesh_count = pre.mesh_count;
    g_level_lightmap_count = pre.lm_count;

    for (i = 0u; i < pre.tex_count; i++) {
        rr__texture_view tv;
        rr_fmt_kind kind;
        rr_fmt_spec spec;
        rr_gl_uint gl_tex = 0u;
        if (!rr__level_texture_get(copy, i, &tv) ||
            !map_level_texture_format(tv.format, &kind) ||
            !get_fmt_spec(kind, &spec)) {
            rr__set_error("rr_upload_level: texture %u descriptor mismatch",
                          (unsigned)i);
            st = RR_ERR_FORMAT;
            goto fail;
        }
        st = gl_upload_texture("rr_upload_level", &spec, tv.width, tv.height,
                               tv.mip_count, tv.flags, tv.data, tv.data_size,
                               0u, &gl_tex);
        if (st != RR_OK) goto fail;
        g_lvl_textures[i].gl_tex = gl_tex;
        g_lvl_textures[i].width = tv.width;
        g_lvl_textures[i].height = tv.height;
        g_lvl_textures[i].format = tv.format;
        g_lvl_textures[i].flags = tv.flags;
        g_lvl_textures[i].mip_count = tv.mip_count;
        g_lvl_textures[i].bytes = tv.data_size;
    }
    for (i = 0u; i < pre.mesh_count; i++) {
        rr__mesh_view mv;
        uint64_t stride;
        uint64_t vbytes;
        uint64_t ibytes;
        rr_gl_uint vbo = 0u;
        rr_gl_uint ibo = 0u;
        if (!rr__level_mesh_get(copy, i, &mv)) {
            rr__set_error("rr_upload_level: mesh %u descriptor mismatch",
                          (unsigned)i);
            st = RR_ERR_FORMAT;
            goto fail;
        }
        stride = (mv.vertex_format == 2u) ? 20ull : 32ull;
        vbytes = (uint64_t)mv.vertex_count * stride;
        ibytes = (uint64_t)mv.index_count * 2ull;
        if (mv.vertex_count > 0u) {
            st = gl_create_mesh_buffers("rr_upload_level", mv.index_count,
                                        mv.vertices, vbytes, mv.indices,
                                        ibytes, &vbo, &ibo);
            if (st != RR_OK) goto fail;
        } else if (mv.index_count > 0u) {
            rr__set_error("rr_upload_level: mesh %u has indices without vertices",
                          (unsigned)i);
            st = RR_ERR_FORMAT;
            goto fail;
        }
        g_lvl_meshes[i].valid = 1u;
        g_lvl_meshes[i].has_gl = (vbo != 0u) ? 1u : 0u;
        g_lvl_meshes[i].vbo = vbo;
        g_lvl_meshes[i].ibo = ibo;
        g_lvl_meshes[i].format = mv.vertex_format;
        g_lvl_meshes[i].vertex_count = mv.vertex_count;
        g_lvl_meshes[i].index_count = mv.index_count;
        g_lvl_meshes[i].vertex_bytes = vbytes;
        g_lvl_meshes[i].index_bytes = ibytes;
        for (uint32_t ax = 0u; ax < 3u; ax++) {
            g_lvl_meshes[i].aabb_min[ax] = mv.aabb_min[ax];
            g_lvl_meshes[i].aabb_max[ax] = mv.aabb_max[ax];
        }
        g_lvl_meshes[i].lod_next_index = mv.lod_next;
        g_lvl_meshes[i].lod_distance_m = mv.lod_distance_m;
    }
    for (i = 0u; i < pre.lm_count; i++) {
        rr__lightmap_view lm;
        rr_fmt_kind kind;
        rr_fmt_spec spec;
        rr_gl_uint gl_tex = 0u;
        if (!rr__level_lightmap_get(copy, i, &lm) ||
            !map_level_lightmap_format(lm.format, &kind) ||
            !get_fmt_spec(kind, &spec)) {
            rr__set_error("rr_upload_level: lightmap %u descriptor mismatch",
                          (unsigned)i);
            st = RR_ERR_FORMAT;
            goto fail;
        }
        st = gl_upload_texture("rr_upload_level", &spec, lm.width, lm.height,
                               1u, RR_TEX_WRAP_CLAMP, lm.data, lm.data_size,
                               0u, &gl_tex);
        if (st != RR_OK) goto fail;
        g_lvl_lightmaps[i].gl_tex = gl_tex;
        g_lvl_lightmaps[i].page_id = lm.page_id;
        g_lvl_lightmaps[i].width = lm.width;
        g_lvl_lightmaps[i].height = lm.height;
        g_lvl_lightmaps[i].format = lm.format;
        g_lvl_lightmaps[i].overbright_scale_q8 = lm.overbright_scale_q8;
        g_lvl_lightmaps[i].bytes = lm.data_size;
    }

    st = merge_build_level(copy, "rr_upload_level", &merged_bytes);
    if (st != RR_OK) goto fail;

    g_level_owned = copy;
    g_level_src = lvl;
    g_level_loaded = 1;
    g_level_id_value = compute_level_id(copy->info.content_hash);
    g_level_tex_bytes = new_tex;
    g_level_buf_bytes = pre.geom_bytes + merged_bytes;
    g_tex_bytes_total += g_level_tex_bytes;
    g_buf_bytes_total += g_level_buf_bytes;
    g_level_uploads++;
    sync_resource_stats();
    rr__clear_error();
    return (mt_status)RR_OK;

fail:
    merge_release_level();
    destroy_level_objects(pre.tex_count, pre.mesh_count, pre.lm_count);
    g_level_texture_count = 0u;
    g_level_mesh_count = 0u;
    g_level_lightmap_count = 0u;
    g_level_loaded = 0;
    g_level_src = NULL;
    g_level_owned = NULL;
    g_level_id_value = 0u;
    if (copy) rr_level_free(copy);
    sync_resource_stats();
    return (mt_status)st;
}

void rr_level_unload(void) {
    if (g_level_loaded) release_active_level(1);
    rr__clear_error();
}

uint32_t rr_level_id(void) {
    return g_level_loaded ? g_level_id_value : 0u;
}

static uint32_t default_scale_pct(rr_quality q) {
    switch (q) {
        case RR_QUALITY_LOW: return 75u;
        case RR_QUALITY_MEDIUM: return 100u;
        case RR_QUALITY_HIGH: return 125u;
        default: return 100u;
    }
}

static uint32_t default_backbuffer_dim(rr_quality q, int is_height) {
    if (q == RR_QUALITY_LOW) return is_height ? 540u : 960u;
    return is_height ? 720u : 1280u;
}

static uint32_t scale_dim(uint32_t base, uint32_t pct) {
    uint64_t v = (uint64_t)base * (uint64_t)pct;
    uint32_t r = (uint32_t)((v + 50u) / 100u);
    if (r == 0u) r = 1u;
    return r;
}

static uint32_t rt_vram_kb(uint32_t w, uint32_t h) {
    /* Base RT estimate: scene + postA (2xRGBA8) + D16. The lazy full-res
     * postB target of T-081 (+4 B/px) is not part of this arithmetic estimate. */
    uint64_t bytes = (uint64_t)w * (uint64_t)h * 10u;
    return (uint32_t)((bytes + 1023u) / 1024u);
}

static int has_substr(const char* hay, const char* needle) {
    if (!hay || !needle) return 0;
    return strstr(hay, needle) != NULL;
}

static void parse_version(const char* s, int* major, int* minor) {
    int m = 0;
    int n = 0;
    *major = 0;
    *minor = 0;
    if (!s) return;
    while (*s != '\0' && (*s < '0' || *s > '9')) s++;
    while (*s >= '0' && *s <= '9') {
        m = m * 10 + (int)(*s - '0');
        s++;
    }
    if (*s == '.') {
        s++;
        while (*s >= '0' && *s <= '9') {
            n = n * 10 + (int)(*s - '0');
            s++;
        }
    }
    *major = m;
    *minor = n;
}

static int version_ge(int major, int minor, int want_major, int want_minor) {
    if (major != want_major) return major > want_major;
    return minor >= want_minor;
}

static void copy_field(char* dst, size_t cap, const char* src) {
    size_t i = 0;
    if (!dst || cap == 0u) return;
    memset(dst, 0, cap);
    if (!src) return;
    while (i + 1u < cap && src[i] != '\0') {
        dst[i] = src[i];
        i++;
    }
}

static rr_status read_gl_limit(rr_gl_enum pname, const char* name,
                               int32_t* out) {
    rr_gl_int v = 0;
    g_gl.get_integer(pname, &v);
    if (v <= 0) {
        rr__set_error("rr_init: GL query %s failed (value %d)", name, (int)v);
        return RR_ERR_GL;
    }
    *out = (int32_t)v;
    return RR_OK;
}

static rr_status fill_caps(rr_shader_dialect dialect, rr_caps* caps) {
    const char* s;
    const char* ext;
    rr_gl_int v;
    int major = 0;
    int minor = 0;
    int tmp = 0;

    memset(caps, 0, sizeof(*caps));
    caps->struct_size = (uint32_t)sizeof(rr_caps);
    caps->max_aniso = 1;

    s = g_gl.get_string(RR_GL_RENDERER);
    copy_field(caps->renderer, sizeof(caps->renderer), s ? s : "unknown");
    s = g_gl.get_string(RR_GL_VERSION);
    copy_field(caps->gl_version, sizeof(caps->gl_version), s ? s : "");
    parse_version(caps->gl_version, &major, &minor);
    s = g_gl.get_string(RR_GL_SHADING_LANGUAGE_VERSION);
    copy_field(caps->glsl_version, sizeof(caps->glsl_version), s ? s : "");

    if (read_gl_limit(RR_GL_MAX_TEXTURE_SIZE, "GL_MAX_TEXTURE_SIZE",
                      &caps->max_texture_size) != RR_OK) {
        return RR_ERR_GL;
    }
    if (read_gl_limit(RR_GL_MAX_TEXTURE_IMAGE_UNITS,
                      "GL_MAX_TEXTURE_IMAGE_UNITS",
                      &caps->max_texture_units) != RR_OK) {
        return RR_ERR_GL;
    }
    if (read_gl_limit(RR_GL_MAX_VERTEX_ATTRIBS, "GL_MAX_VERTEX_ATTRIBS",
                      &caps->max_vertex_attribs) != RR_OK) {
        return RR_ERR_GL;
    }
    if (read_gl_limit(RR_GL_MAX_VARYING_FLOATS, "GL_MAX_VARYING_FLOATS",
                      &tmp) != RR_OK) {
        return RR_ERR_GL;
    }
    if (tmp < 4) {
        rr__set_error("rr_init: GL_MAX_VARYING_FLOATS too small (%d)", (int)tmp);
        return RR_ERR_GL;
    }
    caps->max_varyings_vec4 = tmp / 4;
    if (read_gl_limit(RR_GL_MAX_VERTEX_UNIFORM_COMPONENTS,
                      "GL_MAX_VERTEX_UNIFORM_COMPONENTS", &tmp) != RR_OK) {
        return RR_ERR_GL;
    }
    if (tmp < 4) {
        rr__set_error("rr_init: GL_MAX_VERTEX_UNIFORM_COMPONENTS too small (%d)",
                      (int)tmp);
        return RR_ERR_GL;
    }
    caps->max_vertex_uniform_vec4 = tmp / 4;
    if (read_gl_limit(RR_GL_MAX_FRAGMENT_UNIFORM_COMPONENTS,
                      "GL_MAX_FRAGMENT_UNIFORM_COMPONENTS", &tmp) != RR_OK) {
        return RR_ERR_GL;
    }
    if (tmp < 4) {
        rr__set_error(
            "rr_init: GL_MAX_FRAGMENT_UNIFORM_COMPONENTS too small (%d)",
            (int)tmp);
        return RR_ERR_GL;
    }
    caps->max_fragment_uniform_vec4 = tmp / 4;

    ext = g_gl.get_string(RR_GL_EXTENSIONS);
    if (!ext) ext = "";

    if (version_ge(major, minor, 2, 0) ||
        has_substr(ext, "framebuffer_object") ||
        dialect == RR_SHADER_ES100) {
        caps->flags |= RR_CAP_FBO;
    }
    if (has_substr(ext, "vertex_array_object") ||
        version_ge(major, minor, 3, 0)) {
        caps->flags |= RR_CAP_VAO;
    }
    if (has_substr(ext, "s3tc")) caps->flags |= RR_CAP_S3TC;
    if (has_substr(ext, "ETC1")) caps->flags |= RR_CAP_ETC1;
    if (has_substr(ext, "compression_astc")) caps->flags |= RR_CAP_ASTC;
    if (has_substr(ext, "texture_filter_anisotropic")) {
        v = 0;
        g_gl.get_integer(RR_GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT, &v);
        if (v > 1) {
            caps->max_aniso = (int32_t)v;
            caps->flags |= RR_CAP_ANISO;
        }
    }
    if (has_substr(ext, "timer_query")) caps->flags |= RR_CAP_TIMER_QUERY;
    if (version_ge(major, minor, 2, 0) ||
        has_substr(ext, "texture_non_power_of_two") ||
        has_substr(ext, "OES_texture_npot")) {
        caps->flags |= RR_CAP_NPOT;
    }
    if (has_substr(ext, "texture_float") ||
        has_substr(ext, "texture_half_float")) {
        caps->flags |= RR_CAP_FLOAT_TEXTURE;
    }
    if (version_ge(major, minor, 1, 3) ||
        has_substr(ext, "texture_cube_map")) {
        caps->flags |= RR_CAP_CUBE_MAP;
    }
    if (dialect == RR_SHADER_ES100 ||
        has_substr(caps->gl_version, "OpenGL ES")) {
        caps->flags |= RR_CAP_WEBGL;
    }
    if (has_substr(ext, "vertex_half_float") ||
        has_substr(ext, "half_float_vertex")) {
        caps->flags |= RR_CAP_HALF_FLOAT_VBO;
    }
    return RR_OK;
}

static void destroy_arrays(const rr_gl_uint ids[3],
                           const rr_gl_uint fbos[2]) {
    rr_gl_uint live_tex[3];
    rr_gl_uint live_fbo[2];
    rr_gl_sizei nt = 0;
    rr_gl_sizei nf = 0;
    int i;
    for (i = 0; i < 3; i++) {
        if (ids[i] != 0u) live_tex[nt++] = ids[i];
    }
    for (i = 0; i < 2; i++) {
        if (fbos[i] != 0u) live_fbo[nf++] = fbos[i];
    }
    if (nf > 0) g_gl.delete_framebuffers(nf, live_fbo);
    if (nt > 0) g_gl.delete_textures(nt, live_tex);
}

static void destroy_rt(const rr_rt* rt) {
    rr_gl_uint ids[3];
    rr_gl_uint fbos[2];
    ids[0] = rt->tex.color[0];
    ids[1] = rt->tex.color[1];
    ids[2] = rt->tex.depth;
    fbos[0] = rt->fbo.scene;
    fbos[1] = rt->fbo.post;
    g_gl.bind_framebuffer(RR_GL_FRAMEBUFFER, 0u);
    destroy_arrays(ids, fbos);
}

static void setup_color_texture(rr_gl_uint id, uint32_t w, uint32_t h) {
    g_gl.bind_texture(RR_GL_TEXTURE_2D, id);
    g_gl.tex_image2d(RR_GL_TEXTURE_2D, 0, (rr_gl_int)RR_GL_RGBA8,
                     (rr_gl_sizei)w, (rr_gl_sizei)h, 0,
                     (rr_gl_enum)RR_GL_RGBA, (rr_gl_enum)RR_GL_UNSIGNED_BYTE,
                     NULL);
    g_gl.tex_parameteri(RR_GL_TEXTURE_2D, RR_GL_TEXTURE_MIN_FILTER,
                        (rr_gl_int)RR_GL_LINEAR);
    g_gl.tex_parameteri(RR_GL_TEXTURE_2D, RR_GL_TEXTURE_MAG_FILTER,
                        (rr_gl_int)RR_GL_LINEAR);
    g_gl.tex_parameteri(RR_GL_TEXTURE_2D, RR_GL_TEXTURE_WRAP_S,
                        (rr_gl_int)RR_GL_CLAMP_TO_EDGE);
    g_gl.tex_parameteri(RR_GL_TEXTURE_2D, RR_GL_TEXTURE_WRAP_T,
                        (rr_gl_int)RR_GL_CLAMP_TO_EDGE);
}

static void setup_depth_texture(rr_gl_uint id, uint32_t w, uint32_t h) {
    g_gl.bind_texture(RR_GL_TEXTURE_2D, id);
    g_gl.tex_image2d(RR_GL_TEXTURE_2D, 0, (rr_gl_int)RR_GL_DEPTH_COMPONENT16,
                     (rr_gl_sizei)w, (rr_gl_sizei)h, 0,
                     (rr_gl_enum)RR_GL_DEPTH_COMPONENT,
                     (rr_gl_enum)RR_GL_UNSIGNED_SHORT, NULL);
    g_gl.tex_parameteri(RR_GL_TEXTURE_2D, RR_GL_TEXTURE_MIN_FILTER,
                        (rr_gl_int)RR_GL_NEAREST);
    g_gl.tex_parameteri(RR_GL_TEXTURE_2D, RR_GL_TEXTURE_MAG_FILTER,
                        (rr_gl_int)RR_GL_NEAREST);
    g_gl.tex_parameteri(RR_GL_TEXTURE_2D, RR_GL_TEXTURE_WRAP_S,
                        (rr_gl_int)RR_GL_CLAMP_TO_EDGE);
    g_gl.tex_parameteri(RR_GL_TEXTURE_2D, RR_GL_TEXTURE_WRAP_T,
                        (rr_gl_int)RR_GL_CLAMP_TO_EDGE);
}

static rr_status create_rt(uint32_t w, uint32_t h, rr_rt* out) {
    rr_gl_uint ids[3] = {0u, 0u, 0u};
    rr_gl_uint fbos[2] = {0u, 0u};
    rr_gl_enum status;
    rr_gl_enum err;

    memset(out, 0, sizeof(*out));
    g_gl.gen_textures(3, ids);
    if (ids[0] == 0u || ids[1] == 0u || ids[2] == 0u) {
        g_gl.bind_framebuffer(RR_GL_FRAMEBUFFER, 0u);
        destroy_arrays(ids, fbos);
        rr__set_error("rr_core: gen_textures returned zero id");
        return RR_ERR_GL;
    }
    setup_color_texture(ids[0], w, h);
    setup_color_texture(ids[1], w, h);
    setup_depth_texture(ids[2], w, h);
    g_gl.bind_texture(RR_GL_TEXTURE_2D, 0u);

    g_gl.gen_framebuffers(2, fbos);
    if (fbos[0] == 0u || fbos[1] == 0u) {
        g_gl.bind_framebuffer(RR_GL_FRAMEBUFFER, 0u);
        destroy_arrays(ids, fbos);
        rr__set_error("rr_core: gen_framebuffers returned zero id");
        return RR_ERR_GL;
    }

    g_gl.bind_framebuffer(RR_GL_FRAMEBUFFER, fbos[0]);
    g_gl.framebuffer_texture2d(RR_GL_FRAMEBUFFER, RR_GL_COLOR_ATTACHMENT0,
                               RR_GL_TEXTURE_2D, ids[0], 0);
    g_gl.framebuffer_texture2d(RR_GL_FRAMEBUFFER, RR_GL_DEPTH_ATTACHMENT,
                               RR_GL_TEXTURE_2D, ids[2], 0);
    status = g_gl.check_framebuffer_status(RR_GL_FRAMEBUFFER);
    if (status != (rr_gl_enum)RR_GL_FRAMEBUFFER_COMPLETE) {
        g_gl.bind_framebuffer(RR_GL_FRAMEBUFFER, 0u);
        destroy_arrays(ids, fbos);
        rr__set_error("rr_core: scene framebuffer incomplete (status 0x%04x)",
                      (unsigned)status);
        return RR_ERR_GL;
    }

    g_gl.bind_framebuffer(RR_GL_FRAMEBUFFER, fbos[1]);
    g_gl.framebuffer_texture2d(RR_GL_FRAMEBUFFER, RR_GL_COLOR_ATTACHMENT0,
                               RR_GL_TEXTURE_2D, ids[1], 0);
    status = g_gl.check_framebuffer_status(RR_GL_FRAMEBUFFER);
    g_gl.bind_framebuffer(RR_GL_FRAMEBUFFER, 0u);
    if (status != (rr_gl_enum)RR_GL_FRAMEBUFFER_COMPLETE) {
        destroy_arrays(ids, fbos);
        rr__set_error("rr_core: post framebuffer incomplete (status 0x%04x)",
                      (unsigned)status);
        return RR_ERR_GL;
    }

    err = g_gl.get_error();
    if (err != 0u) {
        destroy_arrays(ids, fbos);
        rr__set_error("rr_core: GL error 0x%04x after render target setup",
                      (unsigned)err);
        return RR_ERR_GL;
    }

    out->tex.color[0] = ids[0];
    out->tex.color[1] = ids[1];
    out->tex.depth = ids[2];
    out->fbo.scene = fbos[0];
    out->fbo.post = fbos[1];
    out->width = w;
    out->height = h;
    return RR_OK;
}

static void reset_state(uint32_t w, uint32_t h) {
    memset(g_roll_cache, 0, sizeof(g_roll_cache));
    g_gl.viewport(0, 0, (rr_gl_int)w, (rr_gl_int)h);
    g_gl.enable(RR_GL_DEPTH_TEST);
    g_gl.depth_func(RR_GL_LEQUAL);
    g_gl.depth_mask(RR_GL_TRUE);
    g_gl.enable(RR_GL_CULL_FACE);
    g_gl.cull_face(RR_GL_BACK);
    g_gl.front_face(RR_GL_CCW);
    g_gl.disable(RR_GL_BLEND);
    g_gl.blend_func(RR_GL_SRC_ALPHA, RR_GL_ONE_MINUS_SRC_ALPHA);
    g_gl.clear_color(0.0f, 0.0f, 0.0f, 1.0f);
    g_gl.clear_depth(1.0f);
    g_gl.color_mask(RR_GL_TRUE, RR_GL_TRUE, RR_GL_TRUE, RR_GL_TRUE);
    g_gl.bind_framebuffer(RR_GL_FRAMEBUFFER, 0u);
}

static rr_status validate_config(const rr_config* cfg, uint32_t* out_w,
                                 uint32_t* out_h, uint32_t* out_scale) {
    int w;
    int h;
    uint32_t scale;
    if (!cfg) {
        rr__set_error("rr_init: NULL cfg");
        return RR_ERR_INVALID;
    }
    if (cfg->struct_size != (uint32_t)sizeof(rr_config)) {
        rr__set_error("rr_init: bad rr_config.struct_size %u (want %u)",
                      (unsigned)cfg->struct_size,
                      (unsigned)sizeof(rr_config));
        return RR_ERR_INVALID;
    }
    if ((uint32_t)cfg->dialect != (uint32_t)RR_SHADER_GLSL120 &&
        (uint32_t)cfg->dialect != (uint32_t)RR_SHADER_ES100) {
        rr__set_error("rr_init: unsupported dialect %d", (int)cfg->dialect);
        return RR_ERR_INVALID;
    }
    if ((int)cfg->quality < (int)RR_QUALITY_LOW ||
        (int)cfg->quality > (int)RR_QUALITY_HIGH) {
        rr__set_error("rr_init: invalid quality %d", (int)cfg->quality);
        return RR_ERR_INVALID;
    }
    if (cfg->width < 0 || cfg->height < 0 ||
        cfg->width > RR_CORE_MAX_DIM || cfg->height > RR_CORE_MAX_DIM) {
        rr__set_error("rr_init: invalid width/height %d x %d of %d",
                      (int)cfg->width, (int)cfg->height, RR_CORE_MAX_DIM);
        return RR_ERR_INVALID;
    }
    w = cfg->width;
    h = cfg->height;
    if (w == 0 && h == 0) {
        w = (int)default_backbuffer_dim(cfg->quality, 0);
        h = (int)default_backbuffer_dim(cfg->quality, 1);
    } else if (w == 0) {
        w = (h * 16 + 8) / 9;
        if (w <= 0) w = 1;
    } else if (h == 0) {
        h = (w * 9 + 8) / 16;
        if (h <= 0) h = 1;
    }
    if (w <= 0 || h <= 0 || w > RR_CORE_MAX_DIM || h > RR_CORE_MAX_DIM) {
        rr__set_error("rr_init: invalid width/height %d x %d of %d", w, h,
                      RR_CORE_MAX_DIM);
        return RR_ERR_INVALID;
    }
    scale = (uint32_t)cfg->internal_scale_pct;
    if (cfg->internal_scale_pct == 0) {
        scale = default_scale_pct(cfg->quality);
    } else if (cfg->internal_scale_pct < RR_CORE_MIN_SCALE ||
               cfg->internal_scale_pct > RR_CORE_MAX_SCALE) {
        rr__set_error(
            "rr_init: invalid internal_scale_pct %d (want 0 or %d..%d)",
            (int)cfg->internal_scale_pct, RR_CORE_MIN_SCALE,
            RR_CORE_MAX_SCALE);
        return RR_ERR_INVALID;
    }
    *out_w = (uint32_t)w;
    *out_h = (uint32_t)h;
    *out_scale = scale;
    return RR_OK;
}

static rr_status replace_rt(uint32_t bb_w, uint32_t bb_h, uint32_t scale,
                            int update_viewport) {
    uint32_t rt_w = scale_dim(bb_w, scale);
    uint32_t rt_h = scale_dim(bb_h, scale);
    rr_rt new_rt;
    rr_status st;
    if ((int32_t)rt_w > g_caps.max_texture_size ||
        (int32_t)rt_h > g_caps.max_texture_size) {
        rr__set_error(
            "render target %ux%u exceeds GL_MAX_TEXTURE_SIZE %d",
            (unsigned)rt_w, (unsigned)rt_h, (int)g_caps.max_texture_size);
        return RR_ERR_UNSUPPORTED;
    }
    g_gl.pixel_storei(RR_GL_UNPACK_ALIGNMENT, 1);
    st = create_rt(rt_w, rt_h, &new_rt);
    if (st != RR_OK) return st;
    destroy_rt(&g_rt);
    destroy_post_target_b();
    g_rt = new_rt;
    g_bb_w = bb_w;
    g_bb_h = bb_h;
    g_internal_scale_pct = scale;
    g_capture_valid = 0;
    g_frame_vp[0] = 0u;
    g_frame_vp[1] = 0u;
    g_frame_vp[2] = rt_w;
    g_frame_vp[3] = rt_h;
    g_stats.vram_estimate_kb = rt_vram_kb(rt_w, rt_h);
    if (update_viewport) {
        g_gl.viewport(0, 0, (rr_gl_int)bb_w, (rr_gl_int)bb_h);
    }
    return RR_OK;
}

static void ui_reset_state(void);
static void destroy_ui_resources(void);

mt_status rr_init(const rr_config* cfg) {
    uint32_t bb_w = 0;
    uint32_t bb_h = 0;
    uint32_t scale = 0;
    uint32_t rt_w;
    uint32_t rt_h;
    rr_status st;
    rr_caps caps;
    rr_rt new_rt;

    st = validate_config(cfg, &bb_w, &bb_h, &scale);
    if (st != RR_OK) return (mt_status)st;
    if (g_initialized) {
        rr__set_error("rr_init: renderer already initialized");
        return (mt_status)RR_ERR_STATE;
    }
    if (!g_gl_bound) {
        rr__set_error(
            "rr_init: no GL API table bound (call rr__core_bind_gl first)");
        return (mt_status)RR_ERR_GL;
    }
    st = fill_caps(cfg->dialect, &caps);
    if (st != RR_OK) return (mt_status)st;
    rt_w = scale_dim(bb_w, scale);
    rt_h = scale_dim(bb_h, scale);
    if ((int32_t)rt_w > caps.max_texture_size ||
        (int32_t)rt_h > caps.max_texture_size) {
        rr__set_error(
            "rr_init: render target %ux%u exceeds GL_MAX_TEXTURE_SIZE %d",
            (unsigned)rt_w, (unsigned)rt_h, (int)caps.max_texture_size);
        return (mt_status)RR_ERR_UNSUPPORTED;
    }
    st = rr_shader_init(&g_gl, cfg->dialect);
    if (st != RR_OK) return (mt_status)st;

    g_gl.pixel_storei(RR_GL_UNPACK_ALIGNMENT, 1);
    st = create_rt(rt_w, rt_h, &new_rt);
    if (st != RR_OK) {
        char msg[256];
        size_t n = strlen(rr__get_error());
        if (n >= sizeof(msg)) n = sizeof(msg) - 1u;
        memcpy(msg, rr__get_error(), n);
        msg[n] = '\0';
        rr_shader_shutdown();
        if (msg[0] != '\0') {
            rr__set_error("%s", msg);
        } else {
            rr__set_error("rr_init: render target setup failed");
        }
        return (mt_status)st;
    }
    reset_state(bb_w, bb_h);

    g_dialect = cfg->dialect;
    g_quality = cfg->quality;
    g_flags = cfg->flags;
    g_debug_flags = 0u;
    g_bb_w = bb_w;
    g_bb_h = bb_h;
    g_internal_scale_pct = scale;
    g_caps = caps;
    g_rt = new_rt;
    memset(&g_stats, 0, sizeof(g_stats));
    g_stats.struct_size = (uint32_t)sizeof(rr_stats);
    g_stats.vram_estimate_kb = rt_vram_kb(rt_w, rt_h);
    g_capture_valid = 0;
    g_capture_source_post = 0;
    g_draw_overflow_pending = 0u;
    g_frame_vp[0] = 0u;
    g_frame_vp[1] = 0u;
    g_frame_vp[2] = rt_w;
    g_frame_vp[3] = rt_h;
    osd_reset_state();
    ui_reset_state();
    g_post_legacy_final = 0;
    g_initialized = 1;
    rr__clear_error();
    return (mt_status)RR_OK;
}

void rr_shutdown(void) {
    rr__ui_font_reset();
    if (!g_initialized) {
        rr__draw_list_reset();
        g_draw_overflow_pending = 0u;
        g_capture_source_post = 0;
        destroy_ui_resources();
        osd_reset_state();
        post_controls_set_defaults(&g_post_controls);
        visibility_controls_set_defaults(&g_visibility_controls);
        g_post_legacy_final = 0;
        rr__clear_error();
        return;
    }
    release_all_public_resources();
    if (g_level_loaded) release_active_level(1);
    g_tex_bytes_total = 0u;
    g_buf_bytes_total = 0u;
    g_level_tex_bytes = 0u;
    g_level_buf_bytes = 0u;
    g_tex_uploads = 0u;
    g_tex_releases = 0u;
    g_mesh_uploads = 0u;
    g_mesh_releases = 0u;
    g_level_uploads = 0u;
    g_level_unloads = 0u;
    destroy_osd_resources();
    destroy_ui_resources();
    destroy_post_resources();
    destroy_rt(&g_rt);
    memset(&g_rt, 0, sizeof(g_rt));
    rr_shader_shutdown();
    rr__draw_list_reset();
    g_draw_overflow_pending = 0u;
    g_capture_source_post = 0;
    g_initialized = 0;
    memset(&g_caps, 0, sizeof(g_caps));
    g_flags = 0u;
    g_debug_flags = 0u;
    g_bb_w = 0u;
    g_bb_h = 0u;
    g_internal_scale_pct = 100u;
    g_quality = RR_QUALITY_MEDIUM;
    g_dialect = RR_SHADER_GLSL120;
    post_controls_set_defaults(&g_post_controls);
    visibility_controls_set_defaults(&g_visibility_controls);
    g_post_legacy_final = 0;
    g_capture_valid = 0;
    g_capture_source_post = 0;
    g_frame_vp[0] = 0u;
    g_frame_vp[1] = 0u;
    g_frame_vp[2] = 0u;
    g_frame_vp[3] = 0u;
    memset(&g_stats, 0, sizeof(g_stats));
    g_stats.struct_size = (uint32_t)sizeof(rr_stats);
    memset(g_roll_cache, 0, sizeof(g_roll_cache));
    osd_reset_state();
    rr__clear_error();
}

mt_status rr_resize(int width, int height) {
    rr_status st;
    if (!g_initialized) {
        rr__set_error("rr_resize: renderer not initialized");
        return (mt_status)RR_ERR_STATE;
    }
    if (width <= 0 || height <= 0 || width > RR_CORE_MAX_DIM ||
        height > RR_CORE_MAX_DIM) {
        rr__set_error("rr_resize: invalid dimensions %d x %d of %d", width,
                      height, RR_CORE_MAX_DIM);
        return (mt_status)RR_ERR_INVALID;
    }
    st = replace_rt((uint32_t)width, (uint32_t)height, g_internal_scale_pct, 1);
    if (st != RR_OK) return (mt_status)st;
    rr__clear_error();
    return (mt_status)RR_OK;
}

void rr_set_quality(rr_quality q) {
    rr_status st;
    if ((int)q < (int)RR_QUALITY_LOW || (int)q > (int)RR_QUALITY_HIGH) {
        rr__set_error("rr_set_quality: invalid quality %d", (int)q);
        return;
    }
    if (!g_initialized) {
        g_quality = q;
        rr__clear_error();
        return;
    }
    if (q == g_quality) {
        rr__clear_error();
        return;
    }
    st = replace_rt(g_bb_w, g_bb_h, default_scale_pct(q), 0);
    if (st != RR_OK) return;
    g_quality = q;
    rr__clear_error();
}

rr_quality rr_get_quality(void) {
    return g_quality;
}

rr_status rr__core_graphics_apply(rr_quality q, int32_t internal_scale_pct) {
    rr_status st;
    if ((int)q < (int)RR_QUALITY_LOW || (int)q > (int)RR_QUALITY_HIGH) {
        rr__set_error("rr__core_graphics_apply: invalid quality %d", (int)q);
        return RR_ERR_INVALID;
    }
    if (internal_scale_pct < (int32_t)RR_CORE_MIN_SCALE ||
        internal_scale_pct > (int32_t)RR_CORE_MAX_SCALE) {
        rr__set_error(
            "rr__core_graphics_apply: invalid internal_scale_pct %d (want %d..%d)",
            (int)internal_scale_pct, RR_CORE_MIN_SCALE, RR_CORE_MAX_SCALE);
        return RR_ERR_INVALID;
    }
    if (!g_initialized) {
        g_quality = q;
        g_internal_scale_pct = (uint32_t)internal_scale_pct;
        rr__clear_error();
        return RR_OK;
    }
    if (q == g_quality &&
        (uint32_t)internal_scale_pct == g_internal_scale_pct) {
        rr__clear_error();
        return RR_OK;
    }
    st = replace_rt(g_bb_w, g_bb_h, (uint32_t)internal_scale_pct, 0);
    if (st != RR_OK) return st;
    g_quality = q;
    rr__clear_error();
    return RR_OK;
}

void rr_set_debug_flags(uint32_t flags) {
    g_debug_flags = flags;
}

mt_status rr_get_caps(rr_caps* out) {
    if (!out || out->struct_size != (uint32_t)sizeof(rr_caps)) {
        rr__set_error("rr_get_caps: invalid out/struct_size");
        return (mt_status)RR_ERR_INVALID;
    }
    if (!g_initialized) {
        rr__set_error("rr_get_caps: renderer not initialized");
        return (mt_status)RR_ERR_STATE;
    }
    *out = g_caps;
    out->struct_size = (uint32_t)sizeof(rr_caps);
    rr__clear_error();
    return (mt_status)RR_OK;
}

void rr_get_stats(rr_stats* out) {
    if (!out || out->struct_size != (uint32_t)sizeof(rr_stats)) {
        rr__set_error("rr_get_stats: invalid out/struct_size");
        return;
    }
    *out = g_stats;
    out->struct_size = (uint32_t)sizeof(rr_stats);
}

void rr_reset_stats(void) {
    memset(&g_stats, 0, sizeof(g_stats));
    g_draw_overflow_pending = 0u;
    g_stats.struct_size = (uint32_t)sizeof(rr_stats);
    if (g_initialized) {
        g_stats.vram_estimate_kb = rt_vram_kb(g_rt.width, g_rt.height);
    }
    sync_resource_stats();
}

void rr_set_stats_enabled(uint8_t enabled) {
    g_stats_enabled = enabled ? 1u : 0u;
    if (!g_stats_enabled) {
        rr_reset_stats();
    }
}

/* ============================================================ T-031 frame
 *
 * Frame slice implemented here (mock-GL verified, no real GL loader yet):
 *   validation -> clear (INFO horizon colour) -> PVS/GRID + 6-plane frustum +
 *   fog.end_m distance cull -> LOD (MESI lod_next/lod_distance_m) ->
 *   deterministic sort by (pass, material, lightmap_page, batch_group) ->
 *   WORLD (lightmap) / PROPS (vertexlit) / ALPHA_TEST -> fullscreen SKY quad
 *   (sky_no_clouds, client array) -> TRANSPARENT (blended, back-to-front).
 * Stage-4 stubs: post A/B, OSD, UI draw list, particles, decals and debug
 * lines are not drawn; RR_FLAG_NO_POST/OSD/UI/DEBUG/WIREFRAME/VSYNC are
 * accepted and ignored.  Lightmap_rect other than the full page, material
 * tint/uv_scale/uv_offset, wind animation and two-sided cull overrides are
 * not applied (the shipped base shaders expose no uniforms for them).
 * No heap allocations: fixed item array + fixed visibility bitsets.
 */

#define RR_FRAME_MAX_ITEMS 1024u
#define RR_FRAME_MAX_VIS_BYTES 1024u  /* up to 8192 grid cells / BSP leaves */
#define RR_FRAME_MAX_SURF_BYTES 2048u /* up to 16384 SURF ranges */
#define RR_FRAME_FLAGS_KNOWN                                                    \
    (RR_FLAG_VSYNC | RR_FLAG_OSD | RR_FLAG_UI | RR_FLAG_DEBUG |                \
     RR_FLAG_NO_POST | RR_FLAG_WIREFRAME | RR_FLAG_CAPTURE |                   \
     RR_FLAG_OSD_READABLE)

typedef struct {
    float fog_start;
    float fog_end;
    float fog_density;
    float fog_color[3];
    float ambient_color[3];
    float ambient_intensity;
    float sun_dir[3];
    float sun_color[3];
    float sun_intensity;
    float zenith[3];
    float horizon[3];
    float cloud_cover;
} rr_frame_env;

typedef struct {
    uint32_t mat_class;
    uint32_t diffuse_tex;
    uint32_t detail_tex;
    uint32_t flags;
    float alpha_ref;
    float tint[4];
    float emissive;
    float uv_scale[2];
    float uv_offset[2];
} rr_mat_info;

typedef struct {
    uint8_t pass;
    uint8_t kind; /* 0 = static SURF (world), 1 = PROP (model matrix) */
    uint8_t material_class;
    uint8_t pad;
    uint16_t material_id;
    uint16_t lightmap_page;
    uint32_t batch_group;
    uint32_t mesh_index;
    uint32_t first_index;
    uint32_t index_count;
    uint32_t mat_flags;
    uint32_t seq;
    uint32_t surf_flags;
    float dist2;
    float lightmap_rect[4];
    float alpha_ref;
    float tint[4];
    float emissive;
    float uv_scale[2];
    float uv_offset[2];
    float model[16];
    float normal[9];
    uint32_t merge_chunk;
    uint32_t merge_instance;
} rr_frame_item;

typedef struct {
    const rr_level_gpu* lv;
    rr_frame_env env;
    float vp[16];
    float frustum[6][4];
    float cam_pos[3];
    uint32_t surf_count;
    uint8_t surf_vis[RR_FRAME_MAX_SURF_BYTES];
    int surf_vis_active;
    uint32_t item_count;
    uint32_t overflow;
    uint32_t objects_culled;
    uint32_t objects_drawn;
    uint32_t pvs_leafs;
    uint32_t visible_leafs;
    uint32_t seq;
} rr_frame_build;

typedef struct {
    rr_shader_program* prog;
    uint8_t m4_valid;
    uint8_t m3_valid;
    rr_shader_uniform m4_which;
    rr_shader_uniform m3_which;
    float m4[16];
    float m3[9];
} rr_frame_mat_cache;

typedef struct {
    float vp[16];
    rr_shader_program* prog;
    int bound_tex[3];
    int active_unit;
    rr_gl_uint bound_vbo;
    rr_gl_uint bound_ibo;
    uint32_t attrib_mask;
    uint32_t state_changes;
    uint32_t draw_calls;
    uint32_t triangles;
    uint32_t batches;
    uint32_t emit_stamp;
    rr_frame_mat_cache mat_cache[RR_MERGE_PROG_CACHE];
} rr_frame_ctx;

static rr_frame_item g_frame_items[RR_FRAME_MAX_ITEMS];

static const float k_frame_sky_quad[12] = {
    -1.0f, -1.0f, 1.0f, -1.0f, 1.0f, 1.0f,
    -1.0f, -1.0f, 1.0f, 1.0f,  -1.0f, 1.0f
};

static float frame_absf(float x) {
    return x < 0.0f ? -x : x;
}

/* T-083: soft clamp for motion/rolling-shutter uniforms (finite values are
 * validated by frame_validate; this bounds the shader math to [-1, 1] NDC). */
static float frame_clamp_unit(float v) {
    if (v < -1.0f) return -1.0f;
    if (v > 1.0f) return 1.0f;
    return v;
}

static void frame_mat4_mul(const float a[16], const float b[16],
                           float out[16]) {
    int col;
    int row;
    for (col = 0; col < 4; col++) {
        for (row = 0; row < 4; row++) {
            float s = 0.0f;
            int k;
            for (k = 0; k < 4; k++) {
                s += a[k * 4 + row] * b[col * 4 + k];
            }
            out[col * 4 + row] = s;
        }
    }
}

/* Column-major 4x4 inverse (gl-matrix formula); returns 0 when singular. */
static int frame_mat4_invert(const float m[16], float out[16]) {
    float a00 = m[0], a01 = m[1], a02 = m[2], a03 = m[3];
    float a10 = m[4], a11 = m[5], a12 = m[6], a13 = m[7];
    float a20 = m[8], a21 = m[9], a22 = m[10], a23 = m[11];
    float a30 = m[12], a31 = m[13], a32 = m[14], a33 = m[15];
    float b00 = a00 * a11 - a01 * a10;
    float b01 = a00 * a12 - a02 * a10;
    float b02 = a00 * a13 - a03 * a10;
    float b03 = a01 * a12 - a02 * a11;
    float b04 = a01 * a13 - a03 * a11;
    float b05 = a02 * a13 - a03 * a12;
    float b06 = a20 * a31 - a21 * a30;
    float b07 = a20 * a32 - a22 * a30;
    float b08 = a20 * a33 - a23 * a30;
    float b09 = a21 * a32 - a22 * a31;
    float b10 = a21 * a33 - a23 * a31;
    float b11 = a22 * a33 - a23 * a32;
    float det = b00 * b11 - b01 * b10 + b02 * b09 + b03 * b08 -
                b04 * b07 + b05 * b06;
    float invdet;
    if (det == 0.0f) return 0;
    invdet = 1.0f / det;
    out[0] = (a11 * b11 - a12 * b10 + a13 * b09) * invdet;
    out[1] = (a02 * b10 - a01 * b11 - a03 * b09) * invdet;
    out[2] = (a31 * b05 - a32 * b04 + a33 * b03) * invdet;
    out[3] = (a22 * b04 - a21 * b05 - a23 * b03) * invdet;
    out[4] = (a12 * b08 - a10 * b11 - a13 * b07) * invdet;
    out[5] = (a00 * b11 - a02 * b08 + a03 * b07) * invdet;
    out[6] = (a32 * b02 - a30 * b05 - a33 * b01) * invdet;
    out[7] = (a20 * b05 - a22 * b02 + a23 * b01) * invdet;
    out[8] = (a10 * b10 - a11 * b08 + a13 * b06) * invdet;
    out[9] = (a01 * b08 - a00 * b10 - a03 * b06) * invdet;
    out[10] = (a30 * b04 - a31 * b02 + a33 * b00) * invdet;
    out[11] = (a21 * b02 - a20 * b04 - a23 * b00) * invdet;
    out[12] = (a11 * b07 - a10 * b09 - a12 * b06) * invdet;
    out[13] = (a00 * b09 - a01 * b07 + a02 * b06) * invdet;
    out[14] = (a31 * b01 - a30 * b03 - a32 * b00) * invdet;
    out[15] = (a20 * b03 - a21 * b01 + a22 * b00) * invdet;
    return 1;
}

static void frame_build_frustum(const float m[16], float planes[6][4]) {
    float r0[4] = {m[0], m[4], m[8], m[12]};
    float r1[4] = {m[1], m[5], m[9], m[13]};
    float r2[4] = {m[2], m[6], m[10], m[14]};
    float r3[4] = {m[3], m[7], m[11], m[15]};
    int i;
    for (i = 0; i < 4; i++) {
        planes[0][i] = r3[i] + r0[i]; /* left */
        planes[1][i] = r3[i] - r0[i]; /* right */
        planes[2][i] = r3[i] + r1[i]; /* bottom */
        planes[3][i] = r3[i] - r1[i]; /* top */
        planes[4][i] = r3[i] + r2[i]; /* near */
        planes[5][i] = r3[i] - r2[i]; /* far */
    }
}

static int frame_aabb_visible(const float planes[6][4], const float c[3],
                              const float e[3]) {
    int i;
    for (i = 0; i < 6; i++) {
        float s = planes[i][0] * c[0] + planes[i][1] * c[1] +
                  planes[i][2] * c[2] + planes[i][3];
        float r = frame_absf(planes[i][0]) * e[0] +
                  frame_absf(planes[i][1]) * e[1] +
                  frame_absf(planes[i][2]) * e[2];
        if (s + r < 0.0f) return 0;
    }
    return 1;
}

static int frame_distance_culled(const rr_frame_env* env, const float cam[3],
                                 const float c[3], float maxext) {
    float dx;
    float dy;
    float dz;
    float dist2;
    float lim;
    if (!(env->fog_end > 0.0f)) return 0;
    dx = c[0] - cam[0];
    dy = c[1] - cam[1];
    dz = c[2] - cam[2];
    dist2 = dx * dx + dy * dy + dz * dz;
    /* 2 * max extent is a conservative upper bound for the AABB half-diagonal. */
    lim = env->fog_end + 2.0f * maxext;
    if (lim < 0.0f) lim = 0.0f;
    return dist2 > lim * lim;
}

static float frame_dist2(const float cam[3], const float c[3]) {
    float dx = c[0] - cam[0];
    float dy = c[1] - cam[1];
    float dz = c[2] - cam[2];
    return dx * dx + dy * dy + dz * dz;
}

static void frame_read_env(const rr_level_gpu* lv, rr_frame_env* env) {
    const rr_sec* sec;
    const uint8_t* p;
    memset(env, 0, sizeof(*env));
    if (!lv || !lv->image) return;
    sec = rr__find_section(lv, "INFO");
    if (!sec) return;
    p = lv->image + (size_t)sec->offset;
    env->fog_start = rr__rd_f32(p + 44);
    env->fog_end = rr__rd_f32(p + 48);
    env->fog_density = rr__rd_f32(p + 52);
    env->fog_color[0] = rr__rd_f32(p + 56);
    env->fog_color[1] = rr__rd_f32(p + 60);
    env->fog_color[2] = rr__rd_f32(p + 64);
    env->ambient_color[0] = rr__rd_f32(p + 68);
    env->ambient_color[1] = rr__rd_f32(p + 72);
    env->ambient_color[2] = rr__rd_f32(p + 76);
    env->ambient_intensity = rr__rd_f32(p + 80);
    env->sun_dir[0] = rr__rd_f32(p + 84);
    env->sun_dir[1] = rr__rd_f32(p + 88);
    env->sun_dir[2] = rr__rd_f32(p + 92);
    env->sun_color[0] = rr__rd_f32(p + 96);
    env->sun_color[1] = rr__rd_f32(p + 100);
    env->sun_color[2] = rr__rd_f32(p + 104);
    env->sun_intensity = rr__rd_f32(p + 108);
    env->zenith[0] = rr__rd_f32(p + 132);
    env->zenith[1] = rr__rd_f32(p + 136);
    env->zenith[2] = rr__rd_f32(p + 140);
    env->horizon[0] = rr__rd_f32(p + 144);
    env->horizon[1] = rr__rd_f32(p + 148);
    env->horizon[2] = rr__rd_f32(p + 152);
    env->cloud_cover = rr__rd_f32(p + 156);
}

static int frame_read_mat(const rr_level_gpu* lv, uint32_t id,
                          rr_mat_info* out) {
    const rr_sec* sec;
    const uint8_t* p;
    memset(out, 0, sizeof(*out));
    if (!lv || !lv->image) return 0;
    sec = rr__find_section(lv, "MATL");
    if (!sec || id >= sec->count) return 0;
    p = lv->image + (size_t)(sec->offset + 64ull * (uint64_t)id);
    out->mat_class = rr__rd_u32(p + 4);
    out->diffuse_tex = rr__rd_u32(p + 8);
    out->detail_tex = rr__rd_u32(p + 12);
    out->flags = rr__rd_u32(p + 16);
    out->alpha_ref = rr__rd_f32(p + 20);
    out->tint[0] = rr__rd_f32(p + 24);
    out->tint[1] = rr__rd_f32(p + 28);
    out->tint[2] = rr__rd_f32(p + 32);
    out->tint[3] = rr__rd_f32(p + 36);
    out->emissive = rr__rd_f32(p + 40);
    out->uv_scale[0] = rr__rd_f32(p + 44);
    out->uv_scale[1] = rr__rd_f32(p + 48);
    out->uv_offset[0] = rr__rd_f32(p + 52);
    out->uv_offset[1] = rr__rd_f32(p + 56);
    return 1;
}

static int frame_floor_int(float v) {
    int i;
    if (!(v > -1000000.0f)) return -1000000;
    if (!(v < 1000000.0f)) return 1000000;
    i = (int)v;
    if ((float)i > v) i--;
    return i;
}

static uint32_t frame_popcount8(uint8_t b) {
    uint32_t v = (uint32_t)b;
    uint32_t c = 0u;
    while (v != 0u) {
        c += v & 1u;
        v >>= 1u;
    }
    return c;
}

static uint32_t frame_bits_popcount(const uint8_t* bits, uint32_t count) {
    uint32_t bytes = (count + 7u) / 8u;
    uint32_t full = count / 8u;
    uint32_t total = 0u;
    uint32_t i;
    for (i = 0u; i < full && i < bytes; i++) {
        total += frame_popcount8(bits[i]);
    }
    if ((count & 7u) != 0u && full < bytes) {
        uint8_t mask = (uint8_t)((1u << (count & 7u)) - 1u);
        total += frame_popcount8((uint8_t)(bits[full] & mask));
    }
    return total;
}

static int frame_surf_visible(const rr_frame_build* fb, uint32_t surf_index) {
    if (!fb->surf_vis_active) return 1;
    if (surf_index >= fb->surf_count) return 0;
    return (fb->surf_vis[surf_index >> 3] >> (surf_index & 7u)) & 1u;
}

static void frame_mark_surf_range(rr_frame_build* fb, uint32_t first,
                                  uint32_t count) {
    uint32_t i;
    if (!fb->surf_vis_active) return;
    if ((uint64_t)first + (uint64_t)count > (uint64_t)fb->surf_count) return;
    for (i = 0u; i < count; i++) {
        uint32_t s = first + i;
        fb->surf_vis[s >> 3] |= (uint8_t)(1u << (s & 7u));
    }
}

static int frame_find_camera_leaf(const rr_level_gpu* lv, const float pos[3],
                                  uint32_t leaf_count) {
    uint32_t bsp_count = rr__level_bsp_count(lv);
    uint32_t node = 0u;
    uint32_t step;
    if (bsp_count == 0u) return -1;
    for (step = 0u; step <= bsp_count; step++) {
        rr__bsp_view bv;
        float d;
        int32_t next;
        if (!rr__level_bsp_get(lv, node, &bv)) return -1;
        if (bv.leaf_index != 0xFFFFFFFFu) {
            return (bv.leaf_index < leaf_count) ? (int)bv.leaf_index : -1;
        }
        d = bv.plane[0] * pos[0] + bv.plane[1] * pos[1] +
            bv.plane[2] * pos[2] + bv.plane[3];
        next = (d >= 0.0f) ? bv.front : bv.back;
        if (next < 0) return -1;
        node = (uint32_t)next;
    }
    return -1;
}

static void frame_build_surf_visibility(rr_frame_build* fb) {
    const rr_level_gpu* lv = fb->lv;
    uint8_t bits[RR_FRAME_MAX_VIS_BYTES];
    uint32_t count = 0u;
    int cam_index = -1;
    int expanded = 0;
    int is_grid = rr__level_geometry_is_grid(lv);

    fb->surf_vis_active = 0;
    fb->surf_count = rr__level_surf_count(lv);
    fb->pvs_leafs = 0u;
    fb->visible_leafs = 0u;

    if (is_grid) {
        rr__grid_view gv;
        uint32_t cells;
        uint32_t i;
        if (!rr__level_grid_get(lv, &gv) || gv.cell_count == 0u) return;
        cells = gv.cell_count;
        fb->pvs_leafs = cells;
        if (cells > RR_FRAME_MAX_VIS_BYTES * 8u) {
            fb->visible_leafs = cells; /* conservative fallback: all visible */
            return;
        }
        if (gv.cell_size_m > 0.0f) {
            int cx = frame_floor_int((fb->cam_pos[0] - gv.origin_x) /
                                     gv.cell_size_m);
            int cz = frame_floor_int((fb->cam_pos[2] - gv.origin_z) /
                                     gv.cell_size_m);
            for (i = 0u; i < cells; i++) {
                rr__grid_cell_view cv;
                if (!rr__level_grid_cell_get(lv, i, &cv)) continue;
                if ((int)cv.cx == cx && (int)cv.cz == cz) {
                    cam_index = (int)i;
                    break;
                }
            }
        }
        count = cells;
        if (cam_index >= 0 &&
            rr__level_grid_vis_expand(lv, (uint32_t)cam_index, bits,
                                      sizeof(bits))) {
            expanded = 1;
        }
    } else if (rr__level_geometry_is_bsp(lv)) {
        uint32_t leaves = rr__level_leaf_count(lv);
        if (leaves == 0u) return;
        fb->pvs_leafs = leaves;
        if (leaves > RR_FRAME_MAX_VIS_BYTES * 8u) {
            fb->visible_leafs = leaves;
            return;
        }
        cam_index = frame_find_camera_leaf(lv, fb->cam_pos, leaves);
        count = leaves;
        if (cam_index >= 0 &&
            rr__level_leaf_pvs_expand(lv, (uint32_t)cam_index, bits,
                                      sizeof(bits))) {
            expanded = 1;
        }
    } else {
        return;
    }

    if (!expanded) {
        fb->visible_leafs = count; /* conservative fallback: all visible */
        return;
    }
    fb->visible_leafs = frame_bits_popcount(bits, count);

    if (fb->surf_count == 0u ||
        fb->surf_count > RR_FRAME_MAX_SURF_BYTES * 8u) {
        return;
    }
    {
        uint64_t total = 0ull;
        uint32_t j;
        for (j = 0u; j < count; j++) {
            if (is_grid) {
                rr__grid_cell_view cv;
                if (rr__level_grid_cell_get(lv, j, &cv)) total += cv.surf_count;
            } else {
                rr__leaf_view lvleaf;
                if (rr__level_leaf_get(lv, j, &lvleaf)) {
                    total += lvleaf.surface_count;
                }
            }
        }
        if (total == 0ull) return; /* legacy all-empty bindings: keep all */
        if (total > (uint64_t)fb->surf_count) return;
        memset(fb->surf_vis, 0, sizeof(fb->surf_vis));
        fb->surf_vis_active = 1;
        for (j = 0u; j < count; j++) {
            int vis = (bits[j >> 3] >> (j & 7u)) & 1u;
            if (!vis) continue;
            if (is_grid) {
                rr__grid_cell_view cv;
                if (rr__level_grid_cell_get(lv, j, &cv)) {
                    frame_mark_surf_range(fb, cv.first_surf, cv.surf_count);
                }
            } else {
                rr__leaf_view lf;
                if (rr__level_leaf_get(lv, j, &lf)) {
                    frame_mark_surf_range(fb, lf.first_surface,
                                          lf.surface_count);
                }
            }
        }
        /* Conservative PVS: a SURF whose mesh AABB extends outside its
         * cell/leaf (e.g. world-space static geometry with a single anchor,
         * D-35) is never culled by cell visibility. */
        {
            rr__grid_view gridv;
            int have_grid;
            memset(&gridv, 0, sizeof(gridv));
            have_grid = is_grid ? rr__level_grid_get(lv, &gridv) : 0;
            for (j = 0u; j < count; j++) {
                uint32_t first = 0u;
                uint32_t sc = 0u;
                float bmin0 = 0.0f, bmin2 = 0.0f, bmax0 = 0.0f, bmax2 = 0.0f;
                int have_bounds = 0;
                if (is_grid) {
                    rr__grid_cell_view cv;
                    if (have_grid && gridv.cell_size_m > 0.0f &&
                        rr__level_grid_cell_get(lv, j, &cv)) {
                        first = cv.first_surf;
                        sc = cv.surf_count;
                        bmin0 = gridv.origin_x + (float)cv.cx * gridv.cell_size_m;
                        bmin2 = gridv.origin_z + (float)cv.cz * gridv.cell_size_m;
                        bmax0 = bmin0 + gridv.cell_size_m;
                        bmax2 = bmin2 + gridv.cell_size_m;
                        have_bounds = 1;
                    }
                } else {
                    rr__leaf_view lf;
                    if (rr__level_leaf_get(lv, j, &lf)) {
                        first = lf.first_surface;
                        sc = lf.surface_count;
                        bmin0 = lf.mins[0];
                        bmin2 = lf.mins[2];
                        bmax0 = lf.maxs[0];
                        bmax2 = lf.maxs[2];
                        have_bounds = 1;
                    }
                }
                if (!have_bounds || sc == 0u) continue;
                for (uint32_t si = 0u; si < sc; si++) {
                    uint32_t s = first + si;
                    rr__surf_view sv;
                    const rr_level_mesh_slot* m;
                    if (s >= fb->surf_count) break;
                    if ((fb->surf_vis[s >> 3] >> (s & 7u)) & 1u) continue;
                    if (!rr__level_surf_get(lv, s, &sv)) continue;
                    if (sv.mesh_id >= g_level_mesh_count) continue;
                    m = &g_lvl_meshes[sv.mesh_id];
                    if (!m->valid || !m->has_gl || m->vertex_count == 0u) continue;
                    if (m->aabb_min[0] < bmin0 - 1.0e-3f ||
                        m->aabb_max[0] > bmax0 + 1.0e-3f ||
                        m->aabb_min[2] < bmin2 - 1.0e-3f ||
                        m->aabb_max[2] > bmax2 + 1.0e-3f) {
                        fb->surf_vis[s >> 3] |= (uint8_t)(1u << (s & 7u));
                    }
                }
            }
        }
    }
}

static uint32_t frame_select_lod(uint32_t mesh_index, float dist2) {
    uint32_t step;
    for (step = 0u; step < 64u; step++) {
        const rr_level_mesh_slot* m;
        float lod;
        if (mesh_index >= g_level_mesh_count) break;
        m = &g_lvl_meshes[mesh_index];
        if (m->lod_next_index == 0xFFFFFFFFu ||
            m->lod_next_index >= g_level_mesh_count) {
            break;
        }
        lod = m->lod_distance_m;
        if (!(lod > 0.0f)) break;
        if (dist2 > lod * lod) {
            if (m->lod_next_index == mesh_index) break;
            mesh_index = m->lod_next_index;
        } else {
            break;
        }
    }
    return mesh_index;
}

static void frame_prop_model(const rr__prop_view* pv, float model[16],
                             float normal[9]) {
    float qx = pv->rotation[0];
    float qy = pv->rotation[1];
    float qz = pv->rotation[2];
    float qw = pv->rotation[3];
    float xx = qx * qx;
    float yy = qy * qy;
    float zz = qz * qz;
    float xy = qx * qy;
    float xz = qx * qz;
    float yz = qy * qz;
    float wx = qw * qx;
    float wy = qw * qy;
    float wz = qw * qz;
    float r00 = 1.0f - 2.0f * (yy + zz);
    float r10 = 2.0f * (xy + wz);
    float r20 = 2.0f * (xz - wy);
    float r01 = 2.0f * (xy - wz);
    float r11 = 1.0f - 2.0f * (xx + zz);
    float r21 = 2.0f * (yz + wx);
    float r02 = 2.0f * (xz + wy);
    float r12 = 2.0f * (yz - wx);
    float r22 = 1.0f - 2.0f * (xx + yy);
    float sx = pv->scale[0];
    float sy = pv->scale[1];
    float sz = pv->scale[2];
    float isx = (frame_absf(sx) > 1e-8f) ? (1.0f / sx) : 1.0f;
    float isy = (frame_absf(sy) > 1e-8f) ? (1.0f / sy) : 1.0f;
    float isz = (frame_absf(sz) > 1e-8f) ? (1.0f / sz) : 1.0f;

    memset(model, 0, sizeof(float) * 16u);
    model[0] = r00 * sx;
    model[1] = r10 * sx;
    model[2] = r20 * sx;
    model[4] = r01 * sy;
    model[5] = r11 * sy;
    model[6] = r21 * sy;
    model[8] = r02 * sz;
    model[9] = r12 * sz;
    model[10] = r22 * sz;
    model[12] = pv->position[0];
    model[13] = pv->position[1];
    model[14] = pv->position[2];
    model[15] = 1.0f;

    /* Inverse-transpose of R*diag(scale) for an orthonormal quaternion. */
    normal[0] = r00 * isx;
    normal[1] = r10 * isx;
    normal[2] = r20 * isx;
    normal[3] = r01 * isy;
    normal[4] = r11 * isy;
    normal[5] = r21 * isy;
    normal[6] = r02 * isz;
    normal[7] = r12 * isz;
    normal[8] = r22 * isz;
}

static void frame_transform_aabb(const float model[16],
                                 const float mn[3], const float mx[3],
                                 float c[3], float e[3]) {
    float lx = (mn[0] + mx[0]) * 0.5f;
    float ly = (mn[1] + mx[1]) * 0.5f;
    float lz = (mn[2] + mx[2]) * 0.5f;
    float ex = (mx[0] - mn[0]) * 0.5f;
    float ey = (mx[1] - mn[1]) * 0.5f;
    float ez = (mx[2] - mn[2]) * 0.5f;
    c[0] = model[0] * lx + model[4] * ly + model[8] * lz + model[12];
    c[1] = model[1] * lx + model[5] * ly + model[9] * lz + model[13];
    c[2] = model[2] * lx + model[6] * ly + model[10] * lz + model[14];
    e[0] = frame_absf(model[0]) * ex + frame_absf(model[4]) * ey +
           frame_absf(model[8]) * ez;
    e[1] = frame_absf(model[1]) * ex + frame_absf(model[5]) * ey +
           frame_absf(model[9]) * ez;
    e[2] = frame_absf(model[2]) * ex + frame_absf(model[6]) * ey +
           frame_absf(model[10]) * ez;
}

static int frame_pass_for_class(uint32_t cls) {
    switch (cls) {
        case 0u: return RR_PASS_WORLD;
        case 1u:
        case 3u: return RR_PASS_PROPS;
        case 2u: return RR_PASS_ALPHA_TEST;
        case 5u: return RR_PASS_TRANSPARENT;
        default: return -1;
    }
}

/* ------------------------------------------------- T-059 static merge build */

static int merge_key_equal(const rr_merge_key* a, const rr_merge_key* b) {
    return a->pass == b->pass && a->material_class == b->material_class &&
           a->material_id == b->material_id &&
           a->lightmap_page == b->lightmap_page &&
           a->batch_group == b->batch_group && a->mat_flags == b->mat_flags;
}

static uint16_t merge_read_u16(const uint8_t* p, uint32_t i) {
    const uint8_t* q = p + (size_t)i * 2u;
    return (uint16_t)((uint16_t)q[0] | ((uint16_t)q[1] << 8));
}

static float merge_norm_component(uint8_t b) {
    int v = (int)(int8_t)b;
    float f = (float)v * (1.0f / 127.0f);
    if (f < -1.0f) f = -1.0f;
    if (f > 1.0f) f = 1.0f;
    return f;
}

/* Offline-only (level upload) normal length: libm is forbidden in
 * render_retro by the module contract (check_deps), so use IEEE-754
 * integer-exact bit extraction + one Newton step. The result is rounded to
 * i8 anyway; no per-frame work depends on it. */
static float merge_sqrtf(float x) {
    uint32_t u;
    float approx;
    int i;
    if (!(x > 0.0f)) return 0.0f;
    memcpy(&u, &x, sizeof(u));
    /* Seed: 2^(floor(exp/2)) via bit trick (max relative error ~6 %). */
    u = (u >> 1) + 0x1FC00000u;
    memcpy(&approx, &u, sizeof(approx));
    for (i = 0; i < 3; i++) {
        approx = 0.5f * (approx + x / approx);
    }
    return approx;
}

static uint8_t merge_quant_norm(float v) {
    float s = v * 127.0f;
    int q = (int)(s + (s >= 0.0f ? 0.5f : -0.5f));
    if (q < -127) q = -127;
    if (q > 127) q = 127;
    return (uint8_t)(int8_t)q;
}

static int merge_prop_translation_only(const rr__prop_view* pv) {
    if (pv->rotation[0] != 0.0f || pv->rotation[1] != 0.0f ||
        pv->rotation[2] != 0.0f) {
        return 0;
    }
    if (pv->rotation[3] != 1.0f && pv->rotation[3] != -1.0f) return 0;
    if (pv->scale[0] != 1.0f || pv->scale[1] != 1.0f ||
        pv->scale[2] != 1.0f) {
        return 0;
    }
    return 1;
}

static void merge_transform_vertex(const float model[16], const float normal[9],
                                   int translation_only, const uint8_t* src,
                                   uint8_t* dst) {
    float x = rr__rd_f32(src + 0);
    float y = rr__rd_f32(src + 4);
    float z = rr__rd_f32(src + 8);
    float wx = model[0] * x + model[4] * y + model[8] * z + model[12];
    float wy = model[1] * x + model[5] * y + model[9] * z + model[13];
    float wz = model[2] * x + model[6] * y + model[10] * z + model[14];
    memcpy(dst + 0, &wx, sizeof(float));
    memcpy(dst + 4, &wy, sizeof(float));
    memcpy(dst + 8, &wz, sizeof(float));
    if (translation_only) {
        dst[12] = src[12];
        dst[13] = src[13];
        dst[14] = src[14];
    } else {
        float nx = merge_norm_component(src[12]);
        float ny = merge_norm_component(src[13]);
        float nz = merge_norm_component(src[14]);
        float rx = normal[0] * nx + normal[3] * ny + normal[6] * nz;
        float ry = normal[1] * nx + normal[4] * ny + normal[7] * nz;
        float rz = normal[2] * nx + normal[5] * ny + normal[8] * nz;
        float len2 = rx * rx + ry * ry + rz * rz;
        if (len2 > 1.0e-20f) {
            float inv = 1.0f / merge_sqrtf(len2);
            rx *= inv;
            ry *= inv;
            rz *= inv;
        } else {
            rx = 0.0f;
            ry = 1.0f;
            rz = 0.0f;
        }
        dst[12] = merge_quant_norm(rx);
        dst[13] = merge_quant_norm(ry);
        dst[14] = merge_quant_norm(rz);
    }
    dst[15] = 0u;
    dst[16] = src[16];
    dst[17] = src[17];
    dst[18] = src[18];
    dst[19] = src[19];
    memcpy(dst + 20, src + 20, 8u);
    dst[28] = 0u;
    dst[29] = 0u;
    dst[30] = 0u;
    dst[31] = 0u;
}

static int merge_surf_key_collision(const rr_level_gpu* lv,
                                    const rr_merge_key* k) {
    uint32_t sc = rr__level_surf_count(lv);
    uint32_t s;
    for (s = 0u; s < sc; s++) {
        rr__surf_view sv;
        rr_mat_info mi;
        rr_merge_key sk;
        int p;
        if (!rr__level_surf_get(lv, s, &sv)) continue;
        if (!frame_read_mat(lv, sv.material_id, &mi)) continue;
        p = frame_pass_for_class(mi.mat_class);
        if (p < 0) continue;
        sk.pass = (uint32_t)p;
        sk.material_class = mi.mat_class;
        sk.material_id = sv.material_id;
        sk.lightmap_page = sv.lightmap_page;
        sk.batch_group = sv.batch_group;
        sk.mat_flags = mi.flags;
        if (mi.mat_class == 0u && mi.detail_tex < g_level_texture_count) {
            sk.mat_flags |= RR_SHADER_MATF_DETAIL;
        }
        if (merge_key_equal(k, &sk)) return 1;
    }
    return 0;
}

static int merge_eligible(const rr_level_gpu* lv, uint32_t prop_index,
                          rr__prop_view* pv, rr__mesh_view* mv,
                          rr_mat_info* mi, rr_merge_key* key) {
    int p;
    if (!rr__level_prop_get(lv, prop_index, pv)) return 0;
    if ((pv->flags & 1u) == 0u || (pv->flags & 4u) != 0u) return 0;
    if (pv->anim_kind != 0u) return 0;
    if (pv->mesh_id >= g_level_mesh_count ||
        pv->mesh_id >= rr__level_mesh_count(lv)) {
        return 0;
    }
    if (!g_lvl_meshes[pv->mesh_id].valid ||
        !g_lvl_meshes[pv->mesh_id].has_gl ||
        g_lvl_meshes[pv->mesh_id].lod_next_index != 0xFFFFFFFFu) {
        return 0;
    }
    if (!rr__level_mesh_get(lv, pv->mesh_id, mv)) return 0;
    if (mv->vertex_format != (uint32_t)RR_VF_PROP) return 0;
    if (mv->vertex_count == 0u || mv->index_count == 0u ||
        mv->vertex_count > RR_MERGE_MAX_CHUNK_VERTS) {
        return 0;
    }
    if (!mv->vertices || !mv->indices) return 0;
    if (!frame_read_mat(lv, pv->material_id, mi)) return 0;
    p = frame_pass_for_class(mi->mat_class);
    if (p != (int)RR_PASS_PROPS && p != (int)RR_PASS_ALPHA_TEST) return 0;
    key->pass = (uint32_t)p;
    key->material_class = mi->mat_class;
    key->material_id = pv->material_id;
    key->lightmap_page = 0xFFFFu;
    key->batch_group = pv->batch_group;
    key->mat_flags = mi->flags;
    if (merge_surf_key_collision(lv, key)) return 0;
    return 1;
}

static rr_status merge_build_level(const rr_level_gpu* lv, const char* fn,
                                   uint64_t* out_bytes) {
    uint32_t prop_count = rr__level_prop_count(lv);
    uint32_t i;
    uint32_t ci;
    uint64_t vbytes_total = 0ull;
    uint64_t ibytes_total = 0ull;
    uint64_t merged_bytes;
    uint32_t max_index_count = 0u;

    if (out_bytes) *out_bytes = 0ull;
    merge_release_level();
    if (prop_count == 0u || prop_count > 65535u) return RR_OK;

    g_merge.chunks =
        (rr_merge_chunk*)calloc((size_t)prop_count, sizeof(rr_merge_chunk));
    g_merge.insts =
        (rr_merge_inst*)calloc((size_t)prop_count, sizeof(rr_merge_inst));
    g_merge.prop_to_inst =
        (uint32_t*)malloc(sizeof(uint32_t) * (size_t)prop_count);
    if (!g_merge.chunks || !g_merge.insts || !g_merge.prop_to_inst) {
        merge_release_level();
        rr__set_error("%s: out of memory building static merge", fn);
        return RR_ERR_NOMEM;
    }
    g_merge.chunk_capacity = prop_count;
    g_merge.inst_capacity = prop_count;
    g_merge.prop_count = prop_count;
    for (i = 0u; i < prop_count; i++) g_merge.prop_to_inst[i] = 0xFFFFFFFFu;

    /* Pass 1: classify static props into batch chunks (deterministic PROP order). */
    for (i = 0u; i < prop_count; i++) {
        rr__prop_view pv;
        rr__mesh_view mv;
        rr_mat_info mi;
        rr_merge_key key;
        uint32_t chunk_idx = 0xFFFFFFFFu;
        uint32_t c;
        rr_merge_chunk* ch;
        rr_merge_inst* in;
        if (!merge_eligible(lv, i, &pv, &mv, &mi, &key)) continue;
        for (c = 0u; c < g_merge.chunk_count; c++) {
            if (merge_key_equal(&g_merge.chunks[c].key, &key) &&
                g_merge.chunks[c].vertex_count + mv.vertex_count <=
                    RR_MERGE_MAX_CHUNK_VERTS) {
                chunk_idx = c;
                break;
            }
        }
        if (chunk_idx == 0xFFFFFFFFu) {
            if (g_merge.chunk_count >= g_merge.chunk_capacity) continue;
            chunk_idx = g_merge.chunk_count++;
            ch = &g_merge.chunks[chunk_idx];
            memset(ch, 0, sizeof(*ch));
            ch->key = key;
        }
        ch = &g_merge.chunks[chunk_idx];
        in = &g_merge.insts[g_merge.inst_count];
        memset(in, 0, sizeof(*in));
        in->chunk = chunk_idx;
        in->vertex_base = ch->vertex_count;
        in->vertex_count = mv.vertex_count;
        in->index_count = mv.index_count;
        in->prop_index = i;
        in->vertices = mv.vertices;
        in->indices = mv.indices;
        ch->vertex_count += mv.vertex_count;
        ch->index_count += mv.index_count;
        g_merge.prop_to_inst[i] = g_merge.inst_count;
        g_merge.inst_count++;
    }
    if (g_merge.chunk_count == 0u) {
        merge_release_level();
        return RR_OK;
    }

    for (ci = 0u; ci < g_merge.chunk_count; ci++) {
        vbytes_total += (uint64_t)g_merge.chunks[ci].vertex_count * 32ull;
        ibytes_total += (uint64_t)g_merge.chunks[ci].index_count * 2ull;
        if (g_merge.chunks[ci].index_count > max_index_count) {
            max_index_count = g_merge.chunks[ci].index_count;
        }
    }
    merged_bytes = vbytes_total + ibytes_total;
    if (merged_bytes > RR_CORE_MAX_GEOMETRY_BYTES ||
        g_buf_bytes_total > RR_CORE_MAX_GEOMETRY_BYTES - merged_bytes) {
        merge_release_level();
        return RR_OK;
    }
    g_merge.scratch_indices =
        (uint16_t*)malloc(sizeof(uint16_t) * (size_t)max_index_count);
    g_merge.scratch_order =
        (uint32_t*)malloc(sizeof(uint32_t) * (size_t)g_merge.inst_count);
    if (!g_merge.scratch_indices || !g_merge.scratch_order) {
        merge_release_level();
        rr__set_error("%s: out of memory building static merge", fn);
        return RR_ERR_NOMEM;
    }
    g_merge.scratch_capacity = max_index_count;
    g_merge.scratch_order_capacity = g_merge.inst_count;

    /* Pass 2: bake world-space vertices (RR_VF_PROP layout) and upload. */
    for (ci = 0u; ci < g_merge.chunk_count; ci++) {
        rr_merge_chunk* ch = &g_merge.chunks[ci];
        uint64_t vbytes = (uint64_t)ch->vertex_count * 32ull;
        uint8_t* staging = (uint8_t*)malloc((size_t)vbytes);
        uint32_t cursor = 0u;
        rr_gl_uint ids[2] = {0u, 0u};
        rr_gl_enum err;
        if (!staging) {
            merge_release_level();
            rr__set_error("%s: out of memory building static merge", fn);
            return RR_ERR_NOMEM;
        }
        ch->last_order = (uint32_t*)malloc(sizeof(uint32_t) *
                                           (size_t)g_merge.inst_count);
        if (!ch->last_order) {
            free(staging);
            merge_release_level();
            rr__set_error("%s: out of memory building static merge", fn);
            return RR_ERR_NOMEM;
        }
        ch->last_order_capacity = g_merge.inst_count;
        for (i = 0u; i < g_merge.inst_count; i++) {
            rr_merge_inst* in = &g_merge.insts[i];
            rr__prop_view pv;
            float model[16];
            float normal[9];
            uint32_t k;
            int translation_only;
            if (in->chunk != ci) continue;
            if (!rr__level_prop_get(lv, in->prop_index, &pv)) continue;
            frame_prop_model(&pv, model, normal);
            translation_only = merge_prop_translation_only(&pv);
            for (k = 0u; k < in->vertex_count; k++) {
                merge_transform_vertex(
                    model, normal, translation_only,
                    in->vertices + (size_t)k * 32u,
                    staging + (size_t)(cursor + k) * 32u);
            }
            cursor += in->vertex_count;
        }
        if (cursor != ch->vertex_count) {
            free(staging);
            merge_release_level();
            rr__set_error("%s: static merge vertex count mismatch", fn);
            return RR_ERR_FORMAT;
        }
        g_gl.gen_buffers(2, ids);
        if (ids[0] == 0u || ids[1] == 0u) {
            free(staging);
            if (ids[0] != 0u) {
                rr_gl_uint t = ids[0];
                g_gl.delete_buffers(1, &t);
            }
            if (ids[1] != 0u) {
                rr_gl_uint t = ids[1];
                g_gl.delete_buffers(1, &t);
            }
            merge_release_level();
            rr__set_error("%s: gen_buffers returned zero id", fn);
            return RR_ERR_GL;
        }
        g_gl.bind_buffer(RR_GL_ARRAY_BUFFER, ids[0]);
        g_gl.buffer_data(RR_GL_ARRAY_BUFFER, (rr_gl_sizeiptr)vbytes, staging,
                         RR_GL_STATIC_DRAW);
        g_gl.bind_buffer(RR_GL_ELEMENT_ARRAY_BUFFER, ids[1]);
        g_gl.buffer_data(RR_GL_ELEMENT_ARRAY_BUFFER, 0, NULL,
                         RR_GL_DYNAMIC_DRAW);
        g_gl.bind_buffer(RR_GL_ARRAY_BUFFER, 0u);
        g_gl.bind_buffer(RR_GL_ELEMENT_ARRAY_BUFFER, 0u);
        free(staging);
        ch->vbo = ids[0];
        ch->ibo = ids[1];
        err = g_gl.get_error();
        if (err != 0u) {
            merge_release_level();
            rr__set_error("%s: GL error 0x%04x building static merge", fn,
                          (unsigned)err);
            return RR_ERR_GL;
        }
    }
    if (out_bytes) *out_bytes = merged_bytes;
    return RR_OK;
}

static int frame_add_item(rr_frame_build* fb, const rr_frame_item* item) {
    if (fb->item_count >= RR_FRAME_MAX_ITEMS) {
        fb->overflow++;
        return 0;
    }
    g_frame_items[fb->item_count] = *item;
    fb->item_count++;
    fb->objects_drawn++;
    return 1;
}

static void frame_build_items(rr_frame_build* fb) {
    const rr_level_gpu* lv = fb->lv;
    uint32_t surf_count = rr__level_surf_count(lv);
    uint32_t prop_count = rr__level_prop_count(lv);
    uint32_t i;

    for (i = 0u; i < surf_count; i++) {
        rr__surf_view sv;
        rr_mat_info mi;
        rr_frame_item it;
        const rr_level_mesh_slot* mesh;
        float c[3];
        float e[3];
        uint32_t pass;
        uint32_t lod_idx;
        uint32_t first;
        uint32_t count;
        float dist2;

        if (!frame_surf_visible(fb, i)) {
            fb->objects_culled++;
            continue;
        }
        if (!rr__level_surf_get(lv, i, &sv)) {
            fb->objects_culled++;
            continue;
        }
        if (!frame_read_mat(lv, sv.material_id, &mi)) {
            fb->objects_culled++;
            continue;
        }
        {
            int p = frame_pass_for_class(mi.mat_class);
            if (p < 0) {
                fb->objects_culled++;
                continue;
            }
            pass = (uint32_t)p;
        }
        if (sv.mesh_id >= g_level_mesh_count) {
            fb->objects_culled++;
            continue;
        }
        mesh = &g_lvl_meshes[sv.mesh_id];
        if (!mesh->valid || !mesh->has_gl || mesh->vertex_count == 0u) {
            continue; /* empty/degenerate geometry: nothing to draw */
        }
        c[0] = (mesh->aabb_min[0] + mesh->aabb_max[0]) * 0.5f;
        c[1] = (mesh->aabb_min[1] + mesh->aabb_max[1]) * 0.5f;
        c[2] = (mesh->aabb_min[2] + mesh->aabb_max[2]) * 0.5f;
        e[0] = (mesh->aabb_max[0] - mesh->aabb_min[0]) * 0.5f;
        e[1] = (mesh->aabb_max[1] - mesh->aabb_min[1]) * 0.5f;
        e[2] = (mesh->aabb_max[2] - mesh->aabb_min[2]) * 0.5f;
        if (!frame_aabb_visible(fb->frustum, c, e)) {
            fb->objects_culled++;
            continue;
        }
        {
            float maxext = e[0];
            if (e[1] > maxext) maxext = e[1];
            if (e[2] > maxext) maxext = e[2];
            if (frame_distance_culled(&fb->env, fb->cam_pos, c, maxext)) {
                fb->objects_culled++;
                continue;
            }
        }
        dist2 = frame_dist2(fb->cam_pos, c);
        lod_idx = frame_select_lod(sv.mesh_id, dist2);
        {
            const rr_level_mesh_slot* lodm = &g_lvl_meshes[lod_idx];
            if (!lodm->valid || !lodm->has_gl || lodm->vertex_count == 0u) {
                continue;
            }
            if (lod_idx == sv.mesh_id && sv.index_count > 0u) {
                first = sv.first_index;
                count = sv.index_count;
                if (first > lodm->index_count ||
                    count > lodm->index_count - first) {
                    continue;
                }
            } else {
                first = 0u;
                count = lodm->index_count;
            }
            if (count == 0u && lodm->vertex_count == 0u) continue;
        }
        memset(&it, 0, sizeof(it));
        it.pass = (uint8_t)pass;
        it.kind = 0u;
        it.material_class = (uint8_t)mi.mat_class;
        it.material_id = sv.material_id;
        it.lightmap_page = sv.lightmap_page;
        it.batch_group = sv.batch_group;
        it.mesh_index = lod_idx;
        it.first_index = first;
        it.index_count = count;
        it.mat_flags = mi.flags;
        /* T-060: the detail variant is selected when the world material has a
         * valid detail_tex (real levels carry it on world materials) and/or
         * SURF.flags bit 0 (detail); the flag without a detail texture cannot
         * run the shader (it would sample an unbound texture), so data-less
         * levels keep the base variant unchanged. */
        if (mi.mat_class == 0u && mi.detail_tex < g_level_texture_count) {
            it.mat_flags |= RR_SHADER_MATF_DETAIL;
        }
        it.seq = fb->seq++;
        it.surf_flags = sv.flags;
        it.dist2 = dist2;
        it.lightmap_rect[0] = sv.lightmap_rect[0];
        it.lightmap_rect[1] = sv.lightmap_rect[1];
        it.lightmap_rect[2] = sv.lightmap_rect[2];
        it.lightmap_rect[3] = sv.lightmap_rect[3];
        it.alpha_ref = mi.alpha_ref;
        it.tint[0] = mi.tint[0];
        it.tint[1] = mi.tint[1];
        it.tint[2] = mi.tint[2];
        it.tint[3] = mi.tint[3];
        it.emissive = mi.emissive;
        it.uv_scale[0] = mi.uv_scale[0];
        it.uv_scale[1] = mi.uv_scale[1];
        it.uv_offset[0] = mi.uv_offset[0];
        it.uv_offset[1] = mi.uv_offset[1];
        (void)frame_add_item(fb, &it);
    }

    for (i = 0u; i < prop_count; i++) {
        rr__prop_view pv;
        rr_mat_info mi;
        rr_frame_item it;
        const rr_level_mesh_slot* mesh;
        float model[16];
        float normal[9];
        float c[3];
        float e[3];
        uint32_t pass;
        uint32_t lod_idx;
        uint32_t count;
        float dist2;

        if (!rr__level_prop_get(lv, i, &pv)) {
            fb->objects_culled++;
            continue;
        }
        if (!frame_read_mat(lv, pv.material_id, &mi)) {
            fb->objects_culled++;
            continue;
        }
        {
            int p = frame_pass_for_class(mi.mat_class);
            if (p < 0) {
                fb->objects_culled++;
                continue;
            }
            pass = (uint32_t)p;
        }
        if (pv.mesh_id >= g_level_mesh_count) {
            fb->objects_culled++;
            continue;
        }
        mesh = &g_lvl_meshes[pv.mesh_id];
        if (!mesh->valid || !mesh->has_gl || mesh->vertex_count == 0u) {
            continue;
        }
        frame_prop_model(&pv, model, normal);
        frame_transform_aabb(model, mesh->aabb_min, mesh->aabb_max, c, e);
        if (!frame_aabb_visible(fb->frustum, c, e)) {
            fb->objects_culled++;
            continue;
        }
        {
            float maxext = e[0];
            if (e[1] > maxext) maxext = e[1];
            if (e[2] > maxext) maxext = e[2];
            if (frame_distance_culled(&fb->env, fb->cam_pos, c, maxext)) {
                fb->objects_culled++;
                continue;
            }
        }
        dist2 = frame_dist2(fb->cam_pos, c);
        lod_idx = frame_select_lod(pv.mesh_id, dist2);
        {
            const rr_level_mesh_slot* lodm = &g_lvl_meshes[lod_idx];
            if (!lodm->valid || !lodm->has_gl || lodm->vertex_count == 0u) {
                continue;
            }
            count = lodm->index_count;
        }
        {
            uint32_t merge_inst = 0xFFFFFFFFu;
            if (i < g_merge.prop_count && g_merge.prop_to_inst != NULL) {
                merge_inst = g_merge.prop_to_inst[i];
            }
            memset(&it, 0, sizeof(it));
            it.pass = (uint8_t)pass;
            it.material_class = (uint8_t)mi.mat_class;
            it.material_id = pv.material_id;
            it.lightmap_page = 0xFFFFu;
            it.batch_group = pv.batch_group;
            it.mesh_index = lod_idx;
            it.first_index = 0u;
            it.index_count = count;
            it.mat_flags = mi.flags;
            if (mi.mat_class == 0u &&
                mi.detail_tex < g_level_texture_count &&
                mi.detail_tex != 0xFFFFFFFFu) {
                it.mat_flags |= RR_SHADER_MATF_DETAIL;
            }
            it.seq = fb->seq++;
            it.dist2 = dist2;
            it.alpha_ref = mi.alpha_ref;
            it.tint[0] = mi.tint[0];
            it.tint[1] = mi.tint[1];
            it.tint[2] = mi.tint[2];
            it.tint[3] = mi.tint[3];
            it.emissive = mi.emissive;
            it.uv_scale[0] = mi.uv_scale[0];
            it.uv_scale[1] = mi.uv_scale[1];
            it.uv_offset[0] = mi.uv_offset[0];
            it.uv_offset[1] = mi.uv_offset[1];
            if (merge_inst != 0xFFFFFFFFu &&
                merge_inst < g_merge.inst_count) {
                const rr_merge_inst* minst = &g_merge.insts[merge_inst];
                it.kind = 2u;
                it.merge_chunk = minst->chunk;
                it.merge_instance = merge_inst;
                it.index_count = minst->index_count;
            } else {
                it.kind = 1u;
                memcpy(it.model, model, sizeof(float) * 16u);
                memcpy(it.normal, normal, sizeof(float) * 9u);
            }
        }
        (void)frame_add_item(fb, &it);
    }
}

static int frame_item_less(const rr_frame_item* a, const rr_frame_item* b) {
    if (a->pass != b->pass) return a->pass < b->pass;
    if (a->material_id != b->material_id) return a->material_id < b->material_id;
    if (a->lightmap_page != b->lightmap_page) {
        return a->lightmap_page < b->lightmap_page;
    }
    if (a->batch_group != b->batch_group) return a->batch_group < b->batch_group;
    if (a->material_class != b->material_class) {
        return a->material_class < b->material_class;
    }
    if (a->dist2 != b->dist2) {
        if (a->pass == (uint8_t)RR_PASS_TRANSPARENT) {
            return a->dist2 > b->dist2;
        }
        return a->dist2 < b->dist2;
    }
    return a->seq < b->seq;
}

static void frame_sort_items(uint32_t count) {
    uint32_t gap = count / 2u;
    while (gap > 0u) {
        uint32_t i;
        for (i = gap; i < count; i++) {
            rr_frame_item tmp = g_frame_items[i];
            uint32_t j = i;
            while (j >= gap &&
                   frame_item_less(&tmp, &g_frame_items[j - gap])) {
                g_frame_items[j] = g_frame_items[j - gap];
                j -= gap;
            }
            g_frame_items[j] = tmp;
        }
        gap /= 2u;
    }
}

static int frame_same_batch(const rr_frame_item* a, const rr_frame_item* b) {
    return a->pass == b->pass && a->material_class == b->material_class &&
           a->material_id == b->material_id &&
           a->lightmap_page == b->lightmap_page &&
           a->batch_group == b->batch_group &&
           a->mat_flags == b->mat_flags;
}

/* ---------------------------------------------------- GL state/uniform helpers */

static int frame_uni_loc(rr_shader_program* prog, rr_shader_uniform which) {
    int loc = -1;
    if (rr_shader_uniform_loc(prog, which, &loc) != RR_OK) return -1;
    return loc;
}

static void frame_u1i(rr_shader_program* prog, rr_shader_uniform which,
                      rr_gl_int v) {
    int loc = frame_uni_loc(prog, which);
    if (loc >= 0) g_gl.uniform1i((rr_gl_int)loc, v);
}

static void frame_u4f(rr_shader_program* prog, rr_shader_uniform which,
                      float x, float y, float z, float w) {
    int loc = frame_uni_loc(prog, which);
    if (loc >= 0) g_gl.uniform4f((rr_gl_int)loc, x, y, z, w);
}

/* T-083: upload u_roll only when a nonzero shear/shift is active, or once to
 * clear a previously uploaded value back to zero. Zero-roll frames therefore
 * keep the exact pre-T-083 GL event stream (no getUniformLocation/uniform4f). */
static void frame_upload_roll(rr_shader_program* prog, int active, float shear,
                              float shift) {
    rr_frame_roll_slot* slot = NULL;
    uint32_t i;
    for (i = 0u; i < RR_FRAME_ROLL_CACHE; i++) {
        if (g_roll_cache[i].used && g_roll_cache[i].prog == prog) {
            slot = &g_roll_cache[i];
            break;
        }
    }
    if (active) {
        if (!slot) {
            for (i = 0u; i < RR_FRAME_ROLL_CACHE; i++) {
                if (!g_roll_cache[i].used) {
                    slot = &g_roll_cache[i];
                    slot->used = 1u;
                    slot->prog = prog;
                    slot->x = 0.0f;
                    slot->y = 0.0f;
                    break;
                }
            }
            if (!slot) return;
        }
        if (slot->x == shear && slot->y == shift) return;
        frame_u4f(prog, RR_UNIFORM_ROLL, shear, shift, 0.0f, 0.0f);
        slot->x = shear;
        slot->y = shift;
    } else if (slot && (slot->x != 0.0f || slot->y != 0.0f)) {
        frame_u4f(prog, RR_UNIFORM_ROLL, 0.0f, 0.0f, 0.0f, 0.0f);
        slot->x = 0.0f;
        slot->y = 0.0f;
    }
}

static rr_frame_mat_cache* frame_mat_cache_slot(rr_frame_ctx* ctx,
                                                 rr_shader_program* prog) {
    uint32_t slot;
    for (slot = 0u; slot < RR_MERGE_PROG_CACHE; slot++) {
        if (ctx->mat_cache[slot].prog == prog) return &ctx->mat_cache[slot];
    }
    for (slot = 0u; slot < RR_MERGE_PROG_CACHE; slot++) {
        if (ctx->mat_cache[slot].prog == NULL) {
            ctx->mat_cache[slot].prog = prog;
            return &ctx->mat_cache[slot];
        }
    }
    return NULL;
}

static void frame_mat4(rr_frame_ctx* ctx, rr_shader_program* prog,
                       rr_shader_uniform which, const float m[16]) {
    int loc = frame_uni_loc(prog, which);
    rr_frame_mat_cache* c;
    if (loc < 0) return;
    c = frame_mat_cache_slot(ctx, prog);
    if (c != NULL && c->m4_valid && c->m4_which == which &&
        memcmp(c->m4, m, sizeof(float) * 16u) == 0) {
        return;
    }
    g_gl.uniform_matrix4fv((rr_gl_int)loc, 1, RR_GL_FALSE, m);
    ctx->state_changes++;
    if (c != NULL) {
        c->m4_valid = 1u;
        c->m4_which = which;
        memcpy(c->m4, m, sizeof(float) * 16u);
    }
}

static void frame_mat3(rr_frame_ctx* ctx, rr_shader_program* prog,
                       rr_shader_uniform which, const float m[9]) {
    int loc = frame_uni_loc(prog, which);
    rr_frame_mat_cache* c;
    if (loc < 0) return;
    c = frame_mat_cache_slot(ctx, prog);
    if (c != NULL && c->m3_valid && c->m3_which == which &&
        memcmp(c->m3, m, sizeof(float) * 9u) == 0) {
        return;
    }
    g_gl.uniform_matrix3fv((rr_gl_int)loc, 1, RR_GL_FALSE, m);
    ctx->state_changes++;
    if (c != NULL) {
        c->m3_valid = 1u;
        c->m3_which = which;
        memcpy(c->m3, m, sizeof(float) * 9u);
    }
}

static void frame_bind_tex(rr_frame_ctx* ctx, uint32_t unit, rr_gl_uint tex) {
    if (unit >= 3u) return;
    if (ctx->bound_tex[unit] != (int)tex) {
        if (ctx->active_unit != (int)unit) {
            g_gl.active_texture((rr_gl_enum)(RR_GL_TEXTURE0 + unit));
            ctx->active_unit = (int)unit;
        }
        g_gl.bind_texture(RR_GL_TEXTURE_2D, tex);
        ctx->bound_tex[unit] = (int)tex;
        ctx->state_changes++;
    }
}

static void frame_set_attribs_format(rr_frame_ctx* ctx, uint32_t format) {
    rr_gl_sizei stride = (format == (uint32_t)RR_VF_SPRITE) ? 20 : 32;
    uint32_t desired;
    uint32_t i;
    if (format == (uint32_t)RR_VF_WORLD) {
        /* slot 4 carries world_lightmap's a_ca: the RR_VF_WORLD "ca u8"
         * byte at offset 12 + 3 (D-22). */
        desired = (1u << 0) | (1u << 1) | (1u << 2) | (1u << 3) | (1u << 4);
    } else if (format == (uint32_t)RR_VF_PROP) {
        desired = (1u << 0) | (1u << 1) | (1u << 2) | (1u << 4);
    } else {
        desired = (1u << 0) | (1u << 2);
    }
    for (i = 0u; i < 5u; i++) {
        int on = (int)((ctx->attrib_mask >> i) & 1u);
        int want = (int)((desired >> i) & 1u);
        rr_gl_int size;
        rr_gl_enum type;
        rr_gl_boolean norm;
        rr_gl_int off;
        if (want && !on) {
            g_gl.enable_vertex_attrib_array(i);
            ctx->attrib_mask |= (1u << i);
        } else if (!want && on) {
            g_gl.disable_vertex_attrib_array(i);
            ctx->attrib_mask &= ~(1u << i);
        }
        if (!want) continue;
        if (i == 0u) {
            size = 3;
            type = RR_GL_FLOAT;
            norm = RR_GL_FALSE;
            off = 0;
        } else if (i == 1u) {
            size = 3;
            type = RR_GL_BYTE;
            norm = RR_GL_TRUE;
            off = 12;
        } else if (i == 2u) {
            size = 2;
            type = RR_GL_FLOAT;
            norm = RR_GL_FALSE;
            /* RR_VF_PROP: pos 12 + nrm 4 + color 4 -> uv0 at offset 20. */
            off = (format == (uint32_t)RR_VF_SPRITE)
                      ? 12
                      : ((format == (uint32_t)RR_VF_PROP) ? 20 : 16);
        } else if (i == 3u) {
            size = 2;
            type = RR_GL_FLOAT;
            norm = RR_GL_FALSE;
            off = 24;
        } else {
            if (format == (uint32_t)RR_VF_PROP) {
                size = 4;
                type = RR_GL_UNSIGNED_BYTE;
                norm = RR_GL_TRUE;
                off = 16;
            } else if (format == (uint32_t)RR_VF_WORLD) {
                size = 1;
                type = RR_GL_UNSIGNED_BYTE;
                norm = RR_GL_TRUE;
                off = 15;
            } else {
                continue;
            }
        }
        g_gl.vertex_attrib_pointer(i, size, type, norm, stride,
                                   (const void*)(uintptr_t)off);
    }
}

static void frame_set_sky_attribs(rr_frame_ctx* ctx, const void* quad) {
    uint32_t i;
    for (i = 1u; i < 5u; i++) {
        if ((ctx->attrib_mask >> i) & 1u) {
            g_gl.disable_vertex_attrib_array(i);
            ctx->attrib_mask &= ~(1u << i);
        }
    }
    if (!((ctx->attrib_mask >> 0) & 1u)) {
        g_gl.enable_vertex_attrib_array(0u);
        ctx->attrib_mask |= 1u;
    }
    g_gl.vertex_attrib_pointer(0u, 2, RR_GL_FLOAT, RR_GL_FALSE, 0, quad);
}

static void frame_disable_all_attribs(rr_frame_ctx* ctx) {
    uint32_t i;
    for (i = 0u; i < 5u; i++) {
        if ((ctx->attrib_mask >> i) & 1u) {
            g_gl.disable_vertex_attrib_array(i);
            ctx->attrib_mask &= ~(1u << i);
        }
    }
}

static float frame_fog_mode(const rr_frame_env* env) {
    if (env->fog_end > 0.0f && env->fog_end > env->fog_start) return 1.0f;
    return 0.0f;
}

static void frame_set_batch_uniforms(rr_shader_program* prog,
                                     const rr_frame_item* first,
                                     const rr_frame_env* env, float time_s,
                                     const rr_frame_desc* f, int post_enabled) {
    uint32_t cls = first->material_class;
    float fog_mode = frame_fog_mode(env);
    int roll_active = 0;
    float roll_shear = 0.0f;
    float roll_shift = 0.0f;
    if (cls == 0u) {
        float overbright = 1.0f;
        float rx = 0.0f;
        float ry = 0.0f;
        float rz = 1.0f;
        float rw = 1.0f;
        float uvs_x = 1.0f;
        float uvs_y = 1.0f;
        float uvo_x = 0.0f;
        float uvo_y = 0.0f;
        if (first->lightmap_rect[2] > first->lightmap_rect[0] &&
            first->lightmap_rect[3] > first->lightmap_rect[1]) {
            rx = first->lightmap_rect[0];
            ry = first->lightmap_rect[1];
            rz = first->lightmap_rect[2];
            rw = first->lightmap_rect[3];
        }
        if (first->kind == 0u) {
            uvs_x = first->uv_scale[0];
            uvs_y = first->uv_scale[1];
            uvo_x = first->uv_offset[0];
            uvo_y = first->uv_offset[1];
        }
        frame_u1i(prog, RR_UNIFORM_DIFFUSE, 0);
        frame_u1i(prog, RR_UNIFORM_LIGHTMAP, 1);
        frame_u1i(prog, RR_UNIFORM_DETAIL, 2);
        frame_u4f(prog, RR_UNIFORM_TINT, first->tint[0], first->tint[1],
                  first->tint[2], 1.0f);
        frame_u4f(prog, RR_UNIFORM_UV, uvs_x, uvs_y, uvo_x, uvo_y);
        frame_u4f(prog, RR_UNIFORM_LM_RECT, rx, ry, rz, rw);
        frame_u4f(prog, RR_UNIFORM_FOG, env->fog_start, env->fog_end,
                  env->fog_density, fog_mode);
        frame_u4f(prog, RR_UNIFORM_AMBIENT, env->ambient_color[0],
                  env->ambient_color[1], env->ambient_color[2],
                  env->ambient_intensity);
        if (first->lightmap_page != 0xFFFFu &&
            first->lightmap_page < g_level_lightmap_count) {
            overbright = (float)g_lvl_lightmaps[first->lightmap_page]
                             .overbright_scale_q8 *
                         (1.0f / 256.0f);
        }
        frame_u4f(prog, RR_UNIFORM_LM, overbright, 1.0f, 0.0f, 0.0f);
        frame_u4f(prog, RR_UNIFORM_FOG_COLOR, env->fog_color[0],
                  env->fog_color[1], env->fog_color[2], 1.0f);
    } else if (cls == 1u || cls == 3u) {
        frame_u1i(prog, RR_UNIFORM_ALBEDO, 0);
        frame_u4f(prog, RR_UNIFORM_TINT, first->tint[0], first->tint[1],
                  first->tint[2], 1.0f);
        frame_u4f(prog, RR_UNIFORM_STATIC,
                  (first->kind == 0u) ? 1.0f : 0.0f, 0.0f, 0.0f, 0.0f);
        frame_u4f(prog, RR_UNIFORM_FOG, env->fog_start, env->fog_end,
                  env->fog_density, fog_mode);
        frame_u4f(prog, RR_UNIFORM_SUN, env->sun_dir[0], env->sun_dir[1],
                  env->sun_dir[2], env->sun_intensity);
        frame_u4f(prog, RR_UNIFORM_SUN_COLOR, env->sun_color[0],
                  env->sun_color[1], env->sun_color[2], 1.0f);
        frame_u4f(prog, RR_UNIFORM_AMBIENT, env->ambient_color[0],
                  env->ambient_color[1], env->ambient_color[2],
                  env->ambient_intensity);
        frame_u4f(prog, RR_UNIFORM_FOG_COLOR, env->fog_color[0],
                  env->fog_color[1], env->fog_color[2], 1.0f);
        if (cls == 3u ||
            (first->mat_flags & RR_SHADER_MATF_EMISSIVE) != 0u) {
            float em = (first->emissive > 0.0f) ? first->emissive : 1.0f;
            frame_u4f(prog, RR_UNIFORM_EMISSIVE, 1.0f, 1.0f, 1.0f, em);
        }
    } else if (cls == 2u) {
        frame_u1i(prog, RR_UNIFORM_ALBEDO, 0);
        frame_u4f(prog, RR_UNIFORM_TINT, first->tint[0], first->tint[1],
                  first->tint[2], 1.0f);
        frame_u4f(prog, RR_UNIFORM_FOG, env->fog_start, env->fog_end,
                  env->fog_density, fog_mode);
        frame_u4f(prog, RR_UNIFORM_SUN, env->sun_dir[0], env->sun_dir[1],
                  env->sun_dir[2], env->sun_intensity);
        frame_u4f(prog, RR_UNIFORM_SUN_COLOR, env->sun_color[0],
                  env->sun_color[1], env->sun_color[2], 1.0f);
        frame_u4f(prog, RR_UNIFORM_AMBIENT, env->ambient_color[0],
                  env->ambient_color[1], env->ambient_color[2],
                  env->ambient_intensity);
        frame_u4f(prog, RR_UNIFORM_FOG_COLOR, env->fog_color[0],
                  env->fog_color[1], env->fog_color[2], 1.0f);
        frame_u4f(prog, RR_UNIFORM_WIND, 0.0f, 0.0f, 0.0f, 0.0f);
        frame_u4f(prog, RR_UNIFORM_TIME, time_s, 1.0f, first->alpha_ref, 1.0f);
        frame_u4f(prog, RR_UNIFORM_ALPHA, first->alpha_ref, 1.0f, 0.0f, 0.0f);
    } else if (cls == 5u) {
        frame_u1i(prog, RR_UNIFORM_ATLAS, 0);
        frame_u4f(prog, RR_UNIFORM_FADE, env->fog_start, env->fog_end, 0.0f,
                  0.0f);
        frame_u4f(prog, RR_UNIFORM_TINT, 1.0f, 1.0f, 1.0f, 1.0f);
        frame_u4f(prog, RR_UNIFORM_PARAMS, 1.0f, 0.01f, 0.0f, 0.0f);
    }
    /* T-083 / ADR-036: rolling-shutter shear in the scene vertex shaders
     * (world/props/alpha/transparent scene geometry; sky quad is exempt).
     * NO_POST, analog == NULL, flag 0 or zero coefficients leave u_roll off. */
    if (cls != 4u && f && post_enabled && f->analog &&
        (f->analog->flags & MT_POSTF_ROLLING_SHUT) != 0u) {
        roll_shear = frame_clamp_unit(f->roll_shear);
        roll_shift = frame_clamp_unit(f->roll_shift_y);
        if (roll_shear != 0.0f || roll_shift != 0.0f) roll_active = 1;
    }
    frame_upload_roll(prog, roll_active, roll_shear, roll_shift);
}

static rr_status frame_emit_merged_chunk(rr_frame_ctx* ctx,
                                         rr_shader_program* prog, uint32_t cls,
                                         uint32_t chunk_idx, uint32_t bstart,
                                         uint32_t bend) {
    static const float k_identity3[9] = { 1.0f, 0.0f, 0.0f,
                                          0.0f, 1.0f, 0.0f,
                                          0.0f, 0.0f, 1.0f };
    rr_merge_chunk* ch;
    uint16_t* dst;
    uint32_t n = 0u;
    uint32_t j;
    uint64_t h;
    uint32_t order_count = 0u;
    int same_order = 1;
    if (chunk_idx >= g_merge.chunk_count || g_merge.scratch_indices == NULL ||
        g_merge.scratch_order == NULL) {
        return RR_OK;
    }
    ch = &g_merge.chunks[chunk_idx];
    dst = g_merge.scratch_indices;
    for (j = bstart; j < bend; j++) {
        const rr_frame_item* nx = &g_frame_items[j];
        if (nx->kind != 2u || nx->merge_chunk != chunk_idx) continue;
        if (nx->merge_instance >= g_merge.inst_count) continue;
        if (order_count < g_merge.scratch_order_capacity) {
            g_merge.scratch_order[order_count++] = nx->merge_instance;
        }
    }
    if (order_count == 0u) return RR_OK;
    if (ch->last_order != NULL && ch->last_order_count == order_count) {
        uint32_t q;
        for (q = 0u; q < order_count; q++) {
            if (ch->last_order[q] != g_merge.scratch_order[q]) {
                same_order = 0;
                break;
            }
        }
    } else {
        same_order = 0;
    }
    if (same_order && ch->has_upload && ch->last_order_count == order_count) {
        n = ch->last_index_count;
    } else {
        uint32_t q;
        for (q = 0u; q < order_count; q++) {
            const rr_merge_inst* in =
                &g_merge.insts[g_merge.scratch_order[q]];
            uint32_t k;
            for (k = 0u; k < in->index_count; k++) {
                if (n >= g_merge.scratch_capacity) break;
                dst[n++] = (uint16_t)((uint32_t)merge_read_u16(in->indices,
                                                               k) +
                                      in->vertex_base);
            }
        }
        if (n == 0u) return RR_OK;
        h = rr__xxh64(dst, (size_t)n * 2u, 0ull);
        if (!ch->has_upload || ch->last_hash != h ||
            ch->last_index_count != n) {
            if (ctx->bound_ibo != ch->ibo) {
                g_gl.bind_buffer(RR_GL_ELEMENT_ARRAY_BUFFER, ch->ibo);
                ctx->bound_ibo = ch->ibo;
            }
            g_gl.buffer_data(RR_GL_ELEMENT_ARRAY_BUFFER,
                             (rr_gl_sizeiptr)((uint64_t)n * 2ull), dst,
                             RR_GL_DYNAMIC_DRAW);
            ch->last_hash = h;
            ch->last_index_count = n;
            ch->has_upload = 1u;
        }
        for (q = 0u; q < order_count && q < ch->last_order_capacity; q++) {
            ch->last_order[q] = g_merge.scratch_order[q];
        }
        ch->last_order_count = order_count;
    }
    if (ctx->bound_ibo != ch->ibo) {
        g_gl.bind_buffer(RR_GL_ELEMENT_ARRAY_BUFFER, ch->ibo);
        ctx->bound_ibo = ch->ibo;
    }
    if (ctx->bound_vbo != ch->vbo) {
        g_gl.bind_buffer(RR_GL_ARRAY_BUFFER, ch->vbo);
        ctx->bound_vbo = ch->vbo;
    }
    frame_set_attribs_format(ctx, (uint32_t)RR_VF_PROP);
    frame_mat4(ctx, prog, RR_UNIFORM_MVP, ctx->vp);
    if (cls == 1u || cls == 3u || cls == 2u) {
        frame_mat3(ctx, prog, RR_UNIFORM_NORMAL, k_identity3);
    }
    g_gl.draw_elements(RR_GL_TRIANGLES, (rr_gl_sizei)n, RR_GL_UNSIGNED_SHORT,
                       (const void*)0);
    ctx->draw_calls++;
    ctx->triangles += n / 3u;
    return RR_OK;
}

static rr_status frame_emit_batch(rr_frame_ctx* ctx, const rr_frame_build* fb,
                                  const rr_frame_desc* f,
                                  const rr_frame_env* env, uint32_t start,
                                  uint32_t end) {
    const rr_frame_item* first = &g_frame_items[start];
    rr_shader_program* prog = NULL;
    rr_mat_info mi;
    uint32_t cls = first->material_class;
    rr_gl_uint diff_gl = 0u;
    uint32_t i;
    rr_status st;

    st = rr_shader_use_material(cls, first->mat_flags, &prog);
    if (st != RR_OK) return st;
    ctx->prog = prog;
    ctx->batches++;

    if (frame_read_mat(fb->lv, first->material_id, &mi)) {
        if (mi.diffuse_tex < g_level_texture_count) {
            diff_gl = g_lvl_textures[mi.diffuse_tex].gl_tex;
        }
    }
    frame_bind_tex(ctx, 0u, diff_gl);
    if (cls == 0u) {
        rr_gl_uint lm_gl = 0u;
        if (first->lightmap_page != 0xFFFFu &&
            first->lightmap_page < g_level_lightmap_count) {
            lm_gl = g_lvl_lightmaps[first->lightmap_page].gl_tex;
        }
        frame_bind_tex(ctx, 1u, lm_gl);
        {
            rr_gl_uint det_gl = 0u;
            if (mi.detail_tex < g_level_texture_count) {
                det_gl = g_lvl_textures[mi.detail_tex].gl_tex;
            }
            frame_bind_tex(ctx, 2u, det_gl);
        }
    }
    frame_set_batch_uniforms(prog, first, env, f->time_s, f,
                             (f->flags & RR_FLAG_NO_POST) == 0u);

    i = start;
    while (i < end) {
        const rr_frame_item* it = &g_frame_items[i];
        const rr_level_mesh_slot* m;
        uint32_t draw_first = it->first_index;
        uint32_t draw_count = it->index_count;
        uint32_t j = i + 1u;
        int merged = 0;

        if (it->kind == 2u) {
            uint32_t chunk_idx = it->merge_chunk;
            if (chunk_idx < g_merge.chunk_count) {
                rr_merge_chunk* ch = &g_merge.chunks[chunk_idx];
                if (ch->emitted_stamp != ctx->emit_stamp) {
                    ch->emitted_stamp = ctx->emit_stamp;
                    st = frame_emit_merged_chunk(ctx, prog, cls, chunk_idx,
                                                 start, end);
                    if (st != RR_OK) return st;
                }
            }
            i++;
            continue;
        }

        if (it->kind == 0u && draw_count > 0u) {
            while (j < end) {
                const rr_frame_item* nx = &g_frame_items[j];
                if (nx->kind != 0u || nx->mesh_index != it->mesh_index ||
                    nx->index_count == 0u) {
                    break;
                }
                if (nx->first_index != draw_first + draw_count) break;
                if ((uint64_t)draw_count + (uint64_t)nx->index_count >
                    0xFFFFFFFFull) {
                    break;
                }
                draw_count += nx->index_count;
                j++;
                merged = 1;
            }
        }
        if (it->mesh_index >= g_level_mesh_count) {
            i = merged ? j : i + 1u;
            continue;
        }
        m = &g_lvl_meshes[it->mesh_index];
        if (!m->valid || !m->has_gl || m->vbo == 0u) {
            i = merged ? j : i + 1u;
            continue;
        }
        if (draw_count > 0u && m->ibo == 0u) {
            i = merged ? j : i + 1u;
            continue;
        }
        if (ctx->bound_vbo != m->vbo) {
            g_gl.bind_buffer(RR_GL_ARRAY_BUFFER, m->vbo);
            ctx->bound_vbo = m->vbo;
        }
        if (draw_count > 0u && ctx->bound_ibo != m->ibo) {
            g_gl.bind_buffer(RR_GL_ELEMENT_ARRAY_BUFFER, m->ibo);
            ctx->bound_ibo = m->ibo;
        }
        frame_set_attribs_format(ctx, m->format);

        if (it->kind == 0u) {
            static const float k_identity3[9] = { 1.0f, 0.0f, 0.0f,
                                                  0.0f, 1.0f, 0.0f,
                                                  0.0f, 0.0f, 1.0f };
            frame_mat4(ctx, prog, RR_UNIFORM_MVP, ctx->vp);
            if (cls == 1u || cls == 3u || cls == 2u) {
                frame_mat3(ctx, prog, RR_UNIFORM_NORMAL, k_identity3);
            }
        } else {
            float mvp[16];
            frame_mat4_mul(ctx->vp, it->model, mvp);
            frame_mat4(ctx, prog, RR_UNIFORM_MVP, mvp);
            if (cls == 1u || cls == 3u || cls == 2u) {
                frame_mat3(ctx, prog, RR_UNIFORM_NORMAL, it->normal);
            }
        }
        if (cls == 5u) {
            frame_u4f(prog, RR_UNIFORM_COLOR, it->tint[0], it->tint[1],
                      it->tint[2], it->tint[3]);
        }

        if (draw_count > 0u) {
            g_gl.draw_elements(RR_GL_TRIANGLES, (rr_gl_sizei)draw_count,
                               RR_GL_UNSIGNED_SHORT,
                               (const void*)(uintptr_t)((uint64_t)draw_first *
                                                        2ull));
            ctx->draw_calls++;
            ctx->triangles += draw_count / 3u;
        } else if (m->vertex_count > 0u) {
            g_gl.draw_arrays(RR_GL_TRIANGLES, 0,
                             (rr_gl_sizei)m->vertex_count);
            ctx->draw_calls++;
            ctx->triangles += m->vertex_count / 3u;
        }
        i = merged ? j : i + 1u;
    }
    return RR_OK;
}

static rr_status frame_emit_pass(rr_frame_ctx* ctx, const rr_frame_build* fb,
                                 const rr_frame_desc* f,
                                 const rr_frame_env* env, uint32_t pass,
                                 uint32_t* pos) {
    uint32_t count = fb->item_count;
    while (*pos < count && g_frame_items[*pos].pass < pass) (*pos)++;
    while (*pos < count && g_frame_items[*pos].pass == pass) {
        uint32_t bstart = *pos;
        uint32_t bend = bstart + 1u;
        rr_status st;
        while (bend < count &&
               frame_same_batch(&g_frame_items[bstart],
                                &g_frame_items[bend])) {
            bend++;
        }
        st = frame_emit_batch(ctx, fb, f, env, bstart, bend);
        if (st != RR_OK) return st;
        *pos = bend;
    }
    return RR_OK;
}

static rr_status frame_emit_sky(rr_frame_ctx* ctx, const rr_frame_desc* f,
                                const rr_frame_env* env,
                                const float inv_vp[16]) {
    rr_shader_program* prog = NULL;
    rr_status st = rr_shader_use_named("sky", "no_clouds", &prog);
    if (st != RR_OK) return st;
    if (ctx->bound_vbo != 0u) {
        g_gl.bind_buffer(RR_GL_ARRAY_BUFFER, 0u);
        ctx->bound_vbo = 0u;
    }
    frame_set_sky_attribs(ctx, k_frame_sky_quad);
    g_gl.disable(RR_GL_CULL_FACE);
    g_gl.depth_mask(RR_GL_FALSE);
    frame_u4f(prog, RR_UNIFORM_CAM_POS, f->cam.pos.x, f->cam.pos.y,
              f->cam.pos.z, f->time_s);
    frame_u4f(prog, RR_UNIFORM_SUN, env->sun_dir[0], env->sun_dir[1],
              env->sun_dir[2], env->sun_intensity);
    frame_u4f(prog, RR_UNIFORM_SUN_COLOR, env->sun_color[0], env->sun_color[1],
              env->sun_color[2], env->cloud_cover);
    frame_u4f(prog, RR_UNIFORM_ZENITH, env->zenith[0], env->zenith[1],
              env->zenith[2], 0.0f);
    frame_u4f(prog, RR_UNIFORM_HORIZON, env->horizon[0], env->horizon[1],
              env->horizon[2], 0.0f);
    frame_mat4(ctx, prog, RR_UNIFORM_INV_VP, inv_vp);
    g_gl.draw_arrays(RR_GL_TRIANGLES, 0, 6);
    ctx->draw_calls++;
    ctx->triangles += 2u;
    ctx->batches++;
    g_gl.depth_mask(RR_GL_TRUE);
    g_gl.enable(RR_GL_CULL_FACE);
    g_gl.cull_face(RR_GL_BACK);
    return RR_OK;
}

/* ------------------------------------------------ T-070 post / UI passes */

static const uint8_t k_post_bayer8[64] = {
    2u, 130u, 34u, 162u, 10u, 138u, 42u, 170u,
    194u, 66u, 226u, 98u, 202u, 74u, 234u, 106u,
    50u, 178u, 18u, 146u, 58u, 186u, 26u, 154u,
    242u, 114u, 210u, 82u, 250u, 122u, 218u, 90u,
    14u, 142u, 46u, 174u, 6u, 134u, 38u, 166u,
    206u, 78u, 238u, 110u, 198u, 70u, 230u, 102u,
    62u, 190u, 30u, 158u, 54u, 182u, 22u, 150u,
    254u, 126u, 222u, 94u, 246u, 118u, 214u, 86u
};

static float frame_clampf(float v, float lo, float hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static rr_status post_ensure_resources(const char* fn) {
    rr_gl_uint ids[3] = { 0u, 0u, 0u };
    uint8_t white[4] = { 255u, 255u, 255u, 255u };
    int i;
    if (g_post_res_ready) return RR_OK;
    g_gl.gen_textures(3, ids);
    if (ids[0] == 0u || ids[1] == 0u || ids[2] == 0u) {
        rr_gl_uint live[3];
        rr_gl_sizei n = 0;
        for (i = 0; i < 3; i++) {
            if (ids[i] != 0u) live[n++] = ids[i];
        }
        if (n > 0) g_gl.delete_textures(n, live);
        rr__set_error("%s: post resource allocation failed", fn);
        return RR_ERR_GL;
    }
    for (i = 0; i < 256; i++) g_post_lut_data[i] = (uint8_t)i;
    g_gl.active_texture(RR_GL_TEXTURE0);
    g_gl.bind_texture(RR_GL_TEXTURE_2D, ids[0]);
    g_gl.tex_image2d(RR_GL_TEXTURE_2D, 0, (rr_gl_int)RR_GL_LUMINANCE, 256,
                     1, 0, (rr_gl_enum)RR_GL_LUMINANCE,
                     (rr_gl_enum)RR_GL_UNSIGNED_BYTE, g_post_lut_data);
    g_gl.tex_parameteri(RR_GL_TEXTURE_2D, RR_GL_TEXTURE_MIN_FILTER,
                        (rr_gl_int)RR_GL_LINEAR);
    g_gl.tex_parameteri(RR_GL_TEXTURE_2D, RR_GL_TEXTURE_MAG_FILTER,
                        (rr_gl_int)RR_GL_LINEAR);
    g_gl.tex_parameteri(RR_GL_TEXTURE_2D, RR_GL_TEXTURE_WRAP_S,
                        (rr_gl_int)RR_GL_CLAMP_TO_EDGE);
    g_gl.tex_parameteri(RR_GL_TEXTURE_2D, RR_GL_TEXTURE_WRAP_T,
                        (rr_gl_int)RR_GL_CLAMP_TO_EDGE);

    g_gl.bind_texture(RR_GL_TEXTURE_2D, ids[1]);
    g_gl.tex_image2d(RR_GL_TEXTURE_2D, 0, (rr_gl_int)RR_GL_LUMINANCE, 8, 8,
                     0, (rr_gl_enum)RR_GL_LUMINANCE,
                     (rr_gl_enum)RR_GL_UNSIGNED_BYTE, k_post_bayer8);
    g_gl.tex_parameteri(RR_GL_TEXTURE_2D, RR_GL_TEXTURE_MIN_FILTER,
                        (rr_gl_int)RR_GL_NEAREST);
    g_gl.tex_parameteri(RR_GL_TEXTURE_2D, RR_GL_TEXTURE_MAG_FILTER,
                        (rr_gl_int)RR_GL_NEAREST);
    g_gl.tex_parameteri(RR_GL_TEXTURE_2D, RR_GL_TEXTURE_WRAP_S,
                        (rr_gl_int)RR_GL_REPEAT);
    g_gl.tex_parameteri(RR_GL_TEXTURE_2D, RR_GL_TEXTURE_WRAP_T,
                        (rr_gl_int)RR_GL_REPEAT);

    g_gl.bind_texture(RR_GL_TEXTURE_2D, ids[2]);
    g_gl.tex_image2d(RR_GL_TEXTURE_2D, 0, (rr_gl_int)RR_GL_RGBA8, 1, 1, 0,
                     (rr_gl_enum)RR_GL_RGBA, (rr_gl_enum)RR_GL_UNSIGNED_BYTE,
                     white);
    g_gl.tex_parameteri(RR_GL_TEXTURE_2D, RR_GL_TEXTURE_MIN_FILTER,
                        (rr_gl_int)RR_GL_NEAREST);
    g_gl.tex_parameteri(RR_GL_TEXTURE_2D, RR_GL_TEXTURE_MAG_FILTER,
                        (rr_gl_int)RR_GL_NEAREST);
    g_gl.tex_parameteri(RR_GL_TEXTURE_2D, RR_GL_TEXTURE_WRAP_S,
                        (rr_gl_int)RR_GL_CLAMP_TO_EDGE);
    g_gl.tex_parameteri(RR_GL_TEXTURE_2D, RR_GL_TEXTURE_WRAP_T,
                        (rr_gl_int)RR_GL_CLAMP_TO_EDGE);
    g_gl.bind_texture(RR_GL_TEXTURE_2D, 0u);

    g_post_lut_tex = ids[0];
    g_post_dither_tex = ids[1];
    g_post_white_tex = ids[2];
    g_post_res_ready = 1;
    g_post_lut_valid = 1;
    g_post_lut_k1 = 0.0f;
    g_post_lut_k2 = 0.0f;
    return RR_OK;
}

/* T-081: lazily create/recreate the pass 2 -> pass 3 target (FBO postB). */
static rr_status post_ensure_target_b(const char* fn) {
    rr_gl_uint tex = 0u;
    rr_gl_uint fbo = 0u;
    rr_gl_enum status;
    if (g_post_b_ready && g_post_tex_b != 0u && g_post_fbo_b != 0u &&
        g_post_b_w == g_rt.width && g_post_b_h == g_rt.height) {
        return RR_OK;
    }
    destroy_post_target_b();
    if (g_rt.width == 0u || g_rt.height == 0u) {
        rr__set_error("%s: empty render target for post pass 2", fn);
        return RR_ERR_STATE;
    }
    g_gl.gen_textures(1, &tex);
    if (tex == 0u) {
        rr__set_error("%s: post target B texture allocation failed", fn);
        return RR_ERR_GL;
    }
    setup_color_texture(tex, g_rt.width, g_rt.height);
    g_gl.bind_texture(RR_GL_TEXTURE_2D, 0u);
    g_gl.gen_framebuffers(1, &fbo);
    if (fbo == 0u) {
        g_gl.delete_textures(1, &tex);
        rr__set_error("%s: post target B framebuffer allocation failed", fn);
        return RR_ERR_GL;
    }
    g_gl.bind_framebuffer(RR_GL_FRAMEBUFFER, fbo);
    g_gl.framebuffer_texture2d(RR_GL_FRAMEBUFFER, RR_GL_COLOR_ATTACHMENT0,
                               RR_GL_TEXTURE_2D, tex, 0);
    status = g_gl.check_framebuffer_status(RR_GL_FRAMEBUFFER);
    g_gl.bind_framebuffer(RR_GL_FRAMEBUFFER, 0u);
    if (status != (rr_gl_enum)RR_GL_FRAMEBUFFER_COMPLETE) {
        rr_gl_uint fid = fbo;
        g_gl.delete_framebuffers(1, &fid);
        g_gl.delete_textures(1, &tex);
        rr__set_error("%s: post target B framebuffer incomplete (status 0x%04x)",
                      fn, (unsigned)status);
        return RR_ERR_GL;
    }
    g_post_tex_b = tex;
    g_post_fbo_b = fbo;
    g_post_b_w = g_rt.width;
    g_post_b_h = g_rt.height;
    g_post_b_ready = 1;
    return RR_OK;
}

/* Newton inverse of r_d = r_u (1 + k1 r_u^2 + k2 r_u^4), 256x1 R8 LUT
 * (r_distorted -> r_undistorted normalized to the screen corner). */
static rr_status post_update_lut(float k1, float k2) {
    int i;
    if (g_post_lut_valid && g_post_lut_k1 == k1 && g_post_lut_k2 == k2) {
        return RR_OK;
    }
    /* Cold LUT rebuild (only when k1/k2 change). Guarded pragma works around a
     * pathological loop-vectorize compile time in clang 23.x when FP
     * contraction is disabled; GCC/MSVC must not see the clang pragma. */
#if defined(__clang__)
#pragma clang loop vectorize(disable) interleave(disable)
#endif
    for (i = 0; i < 256; i++) {
        float rd = (float)i * (1.0f / 255.0f);
        float ru = rd;
        int it;
        int q;
        for (it = 0; it < 6; it++) {
            float r2 = ru * ru;
            float f = ru * (1.0f + k1 * r2 + k2 * r2 * r2) - rd;
            float df = 1.0f + 3.0f * k1 * r2 + 5.0f * k2 * r2 * r2;
            if (df < 0.001f) df = 0.001f;
            ru -= f / df;
            if (ru < 0.0f) ru = 0.0f;
            if (ru > 1.0f) ru = 1.0f;
        }
        q = (int)(ru * 255.0f + 0.5f);
        if (q < 0) q = 0;
        if (q > 255) q = 255;
        g_post_lut_data[i] = (uint8_t)q;
    }
    g_gl.active_texture(RR_GL_TEXTURE0);
    g_gl.bind_texture(RR_GL_TEXTURE_2D, g_post_lut_tex);
    g_gl.tex_image2d(RR_GL_TEXTURE_2D, 0, (rr_gl_int)RR_GL_LUMINANCE, 256, 1,
                     0, (rr_gl_enum)RR_GL_LUMINANCE,
                     (rr_gl_enum)RR_GL_UNSIGNED_BYTE, g_post_lut_data);
    g_gl.bind_texture(RR_GL_TEXTURE_2D, 0u);
    g_post_lut_valid = 1;
    g_post_lut_k1 = k1;
    g_post_lut_k2 = k2;
    return RR_OK;
}

static void frame_fullscreen_attribs(rr_frame_ctx* ctx, const void* quad) {
    if (ctx->bound_vbo != 0u) {
        g_gl.bind_buffer(RR_GL_ARRAY_BUFFER, 0u);
        ctx->bound_vbo = 0u;
    }
    if (ctx->bound_ibo != 0u) {
        g_gl.bind_buffer(RR_GL_ELEMENT_ARRAY_BUFFER, 0u);
        ctx->bound_ibo = 0u;
    }
    frame_set_sky_attribs(ctx, quad);
}

static int frame_analog_all_finite(const mt_analog_params* a) {
    if (!a) return 1;
    return core_f32_finite(a->noise) && core_f32_finite(a->snow) &&
           core_f32_finite(a->chroma_bleed) &&
           core_f32_finite(a->ringing) && core_f32_finite(a->ghost) &&
           core_f32_finite(a->ghost_offset_px) &&
           core_f32_finite(a->sync_jitter) && core_f32_finite(a->tear) &&
           core_f32_finite(a->roll_lines_s) &&
           core_f32_finite(a->saturation) &&
           core_f32_finite(a->vignette) &&
           core_f32_finite(a->chroma_shift_px) &&
           core_f32_finite(a->dirt) && core_f32_finite(a->agc_gain) &&
           core_f32_finite(a->interlace) &&
           core_f32_finite(a->noise_seed);
}

/* T-115: presented viewport on the default framebuffer for the final post
 * pass (post_grade or the last enabled pass). Same rounding as T-081 grade. */
static rr_status frame_compute_present_vp(const uint32_t vp[4],
                                          uint32_t out_present_vp[4]) {
    uint64_t bx, by, bw, bh;
    if (g_rt.width == 0u || g_rt.height == 0u || g_bb_w == 0u ||
        g_bb_h == 0u) {
        rr__set_error("rr_render_frame: empty render target for post pass 3");
        return RR_ERR_STATE;
    }
    bx = ((uint64_t)vp[0] * (uint64_t)g_bb_w) / (uint64_t)g_rt.width;
    by = ((uint64_t)vp[1] * (uint64_t)g_bb_h) / (uint64_t)g_rt.height;
    bw = ((uint64_t)vp[2] * (uint64_t)g_bb_w) / (uint64_t)g_rt.width;
    bh = ((uint64_t)vp[3] * (uint64_t)g_bb_h) / (uint64_t)g_rt.height;
    if (bw == 0ull) bw = 1ull;
    if (bh == 0ull) bh = 1ull;
    if (bx + bw > (uint64_t)g_bb_w) bw = (uint64_t)g_bb_w - bx;
    if (by + bh > (uint64_t)g_bb_h) bh = (uint64_t)g_bb_h - by;
    out_present_vp[0] = (uint32_t)bx;
    out_present_vp[1] = (uint32_t)by;
    out_present_vp[2] = (uint32_t)bw;
    out_present_vp[3] = (uint32_t)bh;
    return RR_OK;
}

/* Pass 1 (ADR-035): sensor optics only — radial distortion LUT, CA, lens
 * vignette. Scene color[0] -> FBO postA (color[1]); T-115: directly to the
 * default framebuffer at present_vp when optics is the last enabled pass. */
static rr_status frame_emit_post_optics(rr_frame_ctx* ctx,
                                        const rr_frame_desc* f,
                                        int to_default,
                                        const uint32_t present_vp[4]) {
    rr_shader_program* prog = NULL;
    const mt_analog_params* a = f->analog;
    uint32_t af = a ? a->flags : 0u;
    uint32_t effects = g_post_controls.effects;
    float aspect = (g_rt.height > 0u)
                       ? ((float)g_rt.width / (float)g_rt.height)
                       : 1.0f;
    float lens_vig = (g_quality == RR_QUALITY_LOW)
                         ? 0.0f
                         : ((g_quality == RR_QUALITY_MEDIUM) ? 0.20f : 0.30f);
    float rmax = 0.5f * merge_sqrtf(aspect * aspect + 1.0f);
    float ca_px = 0.0f;
    float ca_scale = 0.0f;
    int ca_flag = (af & MT_POSTF_CA) ? 1 : 0;
    int motion_active = 0;
    float motion_x = 0.0f;
    float motion_y = 0.0f;
    rr_status st;
    const char* variant;
    int vis_active = 0;

    if ((effects & RR__POST_FX_VIGNETTE) == 0u) lens_vig = 0.0f;
    if (a && (af & MT_POSTF_CA) && g_quality != RR_QUALITY_LOW &&
        g_rt.width > 0u) {
        ca_px = frame_clampf(a->chroma_shift_px, 0.0f, 64.0f);
        if ((effects & RR__POST_FX_CA) != 0u && ca_px > 0.0f) {
            ca_scale = ca_px / (float)g_rt.width;
        }
    }
    /* T-083 / ADR-036: motion blur only when analog != NULL, the flag is set
     * and the NDC motion vector is non-zero; otherwise the exact T-081 variant
     * and uniform stream are used. */
    if (a && (af & MT_POSTF_MOTION_BLUR) != 0u) {
        motion_x = frame_clamp_unit(f->motion_x);
        motion_y = frame_clamp_unit(f->motion_y);
        if (motion_x != 0.0f || motion_y != 0.0f) motion_active = 1;
    }
    /* T-115: CA variants are chosen by whether CA is actually active (flag,
     * quality, nonzero shift, effect switch), not only by RR_QUALITY_LOW.
     * T-116: visibility prep (contrast/presharp) is folded into the
     * compile-time post_optics variant; it runs at internal RT resolution
     * before OSD burn-in and before the bilinear upscale in post_grade. */
    {
        uint32_t vis_fx = rr__core_visibility_effective_fx();
        variant = rr__core_post_select_optics_variant_vis(
            (g_quality == RR_QUALITY_LOW) ? 1 : 0, ca_flag, ca_px,
            motion_active, effects, vis_fx);
        vis_active = (int)vis_fx;
    }

    st = rr_shader_use_named("post_optics", variant, &prog);
    if (st != RR_OK) return st;
    ctx->prog = prog;
    ctx->batches++;

    if (to_default) {
        g_gl.bind_framebuffer(RR_GL_FRAMEBUFFER, 0u);
        g_gl.viewport((rr_gl_int)present_vp[0], (rr_gl_int)present_vp[1],
                      (rr_gl_int)present_vp[2], (rr_gl_int)present_vp[3]);
    } else {
        g_gl.bind_framebuffer(RR_GL_FRAMEBUFFER, g_rt.fbo.post);
        g_gl.viewport(0, 0, (rr_gl_int)g_rt.width, (rr_gl_int)g_rt.height);
    }
    g_gl.disable(RR_GL_DEPTH_TEST);
    g_gl.depth_mask(RR_GL_FALSE);
    g_gl.disable(RR_GL_CULL_FACE);
    g_gl.disable(RR_GL_BLEND);

    frame_bind_tex(ctx, 0u, g_rt.tex.color[0]);
    frame_bind_tex(ctx, 1u, g_post_lut_tex);
    frame_u1i(prog, RR_UNIFORM_SCENE, 0);
    frame_u1i(prog, RR_UNIFORM_LENS_LUT, 1);
    frame_u4f(prog, RR_UNIFORM_LENS, ca_scale, lens_vig, rmax, 0.0f);
    frame_u4f(prog, RR_UNIFORM_ASPECT, aspect, 0.0f, 0.0f, 0.0f);
    if (motion_active) {
        frame_u4f(prog, RR_UNIFORM_MOTION, motion_x, motion_y, 0.0f, 0.0f);
    }
    if (vis_active) {
        float inv_w = (g_rt.width > 0u) ? (1.0f / (float)g_rt.width) : 0.0f;
        float inv_h = (g_rt.height > 0u) ? (1.0f / (float)g_rt.height) : 0.0f;
        frame_u4f(prog, RR_UNIFORM_VIS, g_visibility_controls.contrast_strength,
                  g_visibility_controls.presharp_strength, inv_w, inv_h);
    }

    frame_fullscreen_attribs(ctx, k_frame_sky_quad);
    g_gl.draw_arrays(RR_GL_TRIANGLES, 0, 6);
    ctx->draw_calls++;
    ctx->triangles += 2u;
    return RR_OK;
}

/* T-118: shared VTX parameter normalization for the fused final pass. Returns
 * the post_vtx variant selected by the same CPU rules as frame_emit_post_vtx
 * and the vignette/AGC/interlace values the post_final variants consume. */
static const char* frame_vtx_variant_for(const rr_frame_desc* f,
                                         float* out_vig, float* out_agc,
                                         float* out_interlace) {
    const mt_analog_params* a = f->analog;
    uint32_t af = a ? a->flags : 0u;
    uint32_t effects = g_post_controls.effects;
    float saturation = 1.0f;
    float vig = 0.0f;
    float agc = 1.0f;
    float interlace = 0.0f;
    if (a) {
        saturation = frame_clampf(a->saturation, 0.0f, 1.0f);
        vig = frame_clampf(a->vignette, 0.0f, 1.0f);
        agc = frame_clampf(a->agc_gain, 0.2f, 4.0f);
        interlace = frame_clampf(a->interlace, 0.0f, 1.0f);
        if ((effects & RR__POST_FX_SATURATION) == 0u) saturation = 1.0f;
    }
    if (out_vig) *out_vig = vig;
    if (out_agc) *out_agc = agc;
    if (out_interlace) *out_interlace = interlace;
    return rr__core_post_select_vtx_variant(af, saturation, agc, effects);
}

/* Pass 2 (ADR-035): analog VTX channel. Source is postA (color[1], with the
 * realistic OSD burned in) when optics ran, otherwise the scene RT (color[0]).
 * Writes FBO postB when post_grade follows, otherwise the default framebuffer
 * at present_vp. T-115: the variant is selected on the CPU by active
 * effects/params; base remains the fallback for every other combination. */
static rr_status frame_emit_post_vtx(rr_frame_ctx* ctx,
                                     const rr_frame_desc* f,
                                     rr_gl_uint src_tex, int to_default,
                                     const uint32_t present_vp[4]) {
    rr_shader_program* prog = NULL;
    const mt_analog_params* a = f->analog;
    uint32_t af = a ? a->flags : 0u;
    uint32_t effects = g_post_controls.effects;
    uint32_t eff_flags = rr__core_post_effective_vtx_flags(af, effects);
    float noise = 0.0f, snow = 0.0f, chroma = 0.0f, ringing = 0.0f;
    float ghost = 0.0f, ghost_px = 0.0f, sync_j = 0.0f, tear = 0.0f;
    float roll = 0.0f, saturation = 1.0f, vig = 0.0f, ca_px = 0.0f;
    float dirt = 0.0f, agc = 1.0f, interlace = 0.0f, seed = 0.0f;
    float feat1[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
    float feat2[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
    float feat3[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
    const char* variant;
    rr_status st;

    if (a) {
        noise = frame_clampf(a->noise, 0.0f, 1.0f);
        snow = frame_clampf(a->snow, 0.0f, 1.0f);
        chroma = frame_clampf(a->chroma_bleed, 0.0f, 1.0f);
        ringing = frame_clampf(a->ringing, 0.0f, 1.0f);
        ghost = frame_clampf(a->ghost, 0.0f, 1.0f);
        ghost_px = frame_clampf(a->ghost_offset_px, 0.0f, 64.0f);
        sync_j = frame_clampf(a->sync_jitter, 0.0f, 1.0f);
        tear = frame_clampf(a->tear, 0.0f, 1.0f);
        roll = frame_clampf(a->roll_lines_s, 0.0f, 400.0f);
        saturation = frame_clampf(a->saturation, 0.0f, 1.0f);
        vig = frame_clampf(a->vignette, 0.0f, 1.0f);
        ca_px = frame_clampf(a->chroma_shift_px, 0.0f, 64.0f);
        dirt = frame_clampf(a->dirt, 0.0f, 1.0f);
        agc = frame_clampf(a->agc_gain, 0.2f, 4.0f);
        interlace = frame_clampf(a->interlace, 0.0f, 1.0f);
        seed = frame_clampf(a->noise_seed, 0.0f, 1.0f);

        if ((effects & RR__POST_FX_SATURATION) == 0u) saturation = 1.0f;
        feat1[0] = (eff_flags & MT_POSTF_CHROMA) ? 1.0f : 0.0f;
        feat1[1] = (eff_flags & MT_POSTF_RINGING) ? 1.0f : 0.0f;
        feat1[2] = (eff_flags & MT_POSTF_GHOST) ? 1.0f : 0.0f;
        feat1[3] = (eff_flags & MT_POSTF_CA) ? 1.0f : 0.0f;
        feat2[0] = (eff_flags & MT_POSTF_NOISE) ? 1.0f : 0.0f;
        feat2[1] = (eff_flags & MT_POSTF_SNOW) ? 1.0f : 0.0f;
        feat2[2] = (eff_flags & MT_POSTF_SYNC) ? 1.0f : 0.0f;
        feat2[3] = (eff_flags & MT_POSTF_VIGNETTE) ? 1.0f : 0.0f;
        feat3[0] = (eff_flags & MT_POSTF_DIRT) ? 1.0f : 0.0f;
        feat3[1] = (eff_flags & MT_POSTF_INTERLACE) ? 1.0f : 0.0f;
        feat3[2] = (eff_flags & MT_POSTF_AGC) ? 1.0f : 0.0f;
    }
    variant = rr__core_post_select_vtx_variant(af, saturation, agc, effects);

    st = rr_shader_use_named("post_vtx", variant, &prog);
    if (st != RR_OK) return st;
    ctx->prog = prog;
    ctx->batches++;

    if (to_default) {
        g_gl.bind_framebuffer(RR_GL_FRAMEBUFFER, 0u);
        g_gl.viewport((rr_gl_int)present_vp[0], (rr_gl_int)present_vp[1],
                      (rr_gl_int)present_vp[2], (rr_gl_int)present_vp[3]);
    } else {
        g_gl.bind_framebuffer(RR_GL_FRAMEBUFFER, g_post_fbo_b);
        g_gl.viewport(0, 0, (rr_gl_int)g_rt.width, (rr_gl_int)g_rt.height);
    }
    g_gl.disable(RR_GL_DEPTH_TEST);
    g_gl.depth_mask(RR_GL_FALSE);
    g_gl.disable(RR_GL_CULL_FACE);
    g_gl.disable(RR_GL_BLEND);

    frame_bind_tex(ctx, 0u, src_tex);
    frame_u1i(prog, RR_UNIFORM_SCENE, 0);
    frame_u4f(prog, RR_UNIFORM_SIG, noise, snow, chroma, ringing);
    frame_u4f(prog, RR_UNIFORM_GHOST, ghost, ghost_px, sync_j, tear);
    frame_u4f(prog, RR_UNIFORM_LOOK, saturation, vig, ca_px, dirt);
    frame_u4f(prog, RR_UNIFORM_DISP, roll, agc, 0.0f, interlace);
    frame_u4f(prog, RR_UNIFORM_FEAT, feat1[0], feat1[1], feat1[2],
              feat1[3]);
    frame_u4f(prog, RR_UNIFORM_FEAT2, feat2[0], feat2[1], feat2[2],
              feat2[3]);
    frame_u4f(prog, RR_UNIFORM_FEAT3, feat3[0], feat3[1], feat3[2],
              feat3[3]);
    frame_u4f(prog, RR_UNIFORM_ANIM, (float)g_rt.width,
              (float)g_rt.height, f->time_s, seed);

    frame_fullscreen_attribs(ctx, k_frame_sky_quad);
    g_gl.draw_arrays(RR_GL_TRIANGLES, 0, 6);
    ctx->draw_calls++;
    ctx->triangles += 2u;
    return RR_OK;
}

/* T-118: hardware upscale fast path (glBlitFramebuffer). Used when the last
 * enabled post operation is a pure bilinear upscale of the source target:
 * clean VTX and identity grade with scanlines and dither both off. Replaces
 * the full 1080p shader pass; readable OSD/UI are drawn afterwards as usual.
 * Only called when g_gl.blit_framebuffer is non-NULL. */
static rr_status frame_emit_post_blit(rr_frame_ctx* ctx,
                                      rr_gl_uint src_fbo,
                                      const uint32_t present_vp[4]) {
    if (g_rt.width == 0u || g_rt.height == 0u || g_bb_w == 0u ||
        g_bb_h == 0u) {
        rr__set_error("rr_render_frame: empty render target for post blit");
        return RR_ERR_STATE;
    }
    g_gl.disable(RR_GL_DEPTH_TEST);
    g_gl.depth_mask(RR_GL_FALSE);
    g_gl.disable(RR_GL_CULL_FACE);
    g_gl.disable(RR_GL_BLEND);
    g_gl.color_mask(RR_GL_TRUE, RR_GL_TRUE, RR_GL_TRUE, RR_GL_TRUE);
    g_gl.bind_framebuffer(RR_GL_READ_FRAMEBUFFER, src_fbo);
    g_gl.bind_framebuffer(RR_GL_DRAW_FRAMEBUFFER, 0u);
    g_gl.blit_framebuffer(0, 0, (rr_gl_int)g_rt.width,
                          (rr_gl_int)g_rt.height,
                          (rr_gl_int)present_vp[0], (rr_gl_int)present_vp[1],
                          (rr_gl_int)(present_vp[0] + present_vp[2]),
                          (rr_gl_int)(present_vp[1] + present_vp[3]),
                          (rr_gl_bitfield)RR_GL_COLOR_BUFFER_BIT,
                          (rr_gl_enum)RR_GL_LINEAR);
    g_gl.bind_framebuffer(RR_GL_FRAMEBUFFER, 0u);
    (void)ctx;
    return RR_OK;
}

/* T-118: fused final composite (post_vtx/clean + identity post_grade in one
 * 1080p pass). Source is postA/scene with the realistic OSD already burned
 * in; writes the default framebuffer at the presented viewport. Scanlines
 * and dither are compile-time variants, so there is no postB target and no
 * runtime branch in the hot pass. VTX effects (vignette/interlace/AGC) are
 * NOT fused: on the 9600 GT evaluating them at 1080p measured +3..+7 ms
 * versus the internal-RT post_vtx pass, so those configs keep the legacy
 * post_vtx -> postB -> post_grade chain (also kept by the legacy hook). */
static rr_status frame_emit_post_final(rr_frame_ctx* ctx,
                                       const rr_frame_desc* f,
                                       rr_gl_uint src_tex,
                                       const uint32_t present_vp[4]) {
    rr_shader_program* prog = NULL;
    uint32_t effects = g_post_controls.effects;
    int scanlines = (g_quality == RR_QUALITY_HIGH) &&
                    ((effects & RR__POST_FX_CRT) != 0u);
    int dither = (effects & RR__POST_FX_DITHER) != 0u;
    const char* variant =
        rr__core_post_select_final_variant("clean", scanlines, dither);
    rr_status st;

    if (!variant) {
        rr__set_error("rr_render_frame: no fused final variant");
        return RR_ERR_STATE;
    }
    if (g_rt.width == 0u || g_rt.height == 0u || g_bb_w == 0u ||
        g_bb_h == 0u) {
        rr__set_error("rr_render_frame: empty render target for post final");
        return RR_ERR_STATE;
    }

    st = rr_shader_use_named("post_final", variant, &prog);
    if (st != RR_OK) return st;
    ctx->prog = prog;
    ctx->batches++;

    g_gl.bind_framebuffer(RR_GL_FRAMEBUFFER, 0u);
    g_gl.viewport((rr_gl_int)present_vp[0], (rr_gl_int)present_vp[1],
                  (rr_gl_int)present_vp[2], (rr_gl_int)present_vp[3]);
    g_gl.disable(RR_GL_DEPTH_TEST);
    g_gl.depth_mask(RR_GL_FALSE);
    g_gl.disable(RR_GL_CULL_FACE);
    g_gl.disable(RR_GL_BLEND);

    frame_bind_tex(ctx, 0u, src_tex);
    if (dither) frame_bind_tex(ctx, 1u, g_post_dither_tex);
    frame_u1i(prog, RR_UNIFORM_SCENE, 0);
    if (dither) frame_u1i(prog, RR_UNIFORM_DITHER, 1);
    if (scanlines) {
        frame_u4f(prog, RR_UNIFORM_SCAN, 0.15f, 2.0f, 0.0f, f->time_s);
    }
    if (dither) {
        frame_u4f(prog, RR_UNIFORM_DITHER_PARAMS, 1.0f / 255.0f,
                  (float)present_vp[2] * 0.125f,
                  (float)present_vp[3] * 0.125f, 0.0f);
        frame_u4f(prog, RR_UNIFORM_OSD_PARAMS, 0.0f,
                  (float)present_vp[0] * 0.125f,
                  (float)present_vp[1] * 0.125f, 0.0f);
    }

    frame_fullscreen_attribs(ctx, k_frame_sky_quad);
    g_gl.draw_arrays(RR_GL_TRIANGLES, 0, 6);
    ctx->draw_calls++;
    ctx->triangles += 2u;
    return RR_OK;
}

/* Pass 3 (ADR-035): grade/display — lift/gamma/gain, scanlines (HIGH only),
 * 8x8 Bayer dither. Source is postB when vtx ran, else postA/scene; always
 * renders into the default framebuffer. T-115: identity-grade variant is
 * selected when lift=0/gamma=1/gain=1/contrast=1/saturation=1 (no pow/mix);
 * scanlines (FX_CRT) and dither (FX_DITHER) are separate compile-time
 * variants; base remains the fallback for non-identity parameters. The core
 * currently feeds constant identity grade parameters. T-118: the core always
 * passes u_osd_params.x = 0, so it selects the RR_GRADE_NO_OSD variants
 * (no runtime OSD branch in the 1080p pass; the T-115 variants stay for the
 * public selector and fallback). */
static rr_status frame_emit_post_grade(rr_frame_ctx* ctx,
                                       const rr_frame_desc* f,
                                       rr_gl_uint src_tex,
                                       const uint32_t present_vp[4]) {
    rr_shader_program* prog = NULL;
    uint32_t effects = g_post_controls.effects;
    int scanlines = (g_quality == RR_QUALITY_HIGH) &&
                    ((effects & RR__POST_FX_CRT) != 0u);
    int dither = (effects & RR__POST_FX_DITHER) != 0u;
    const char* variant =
        rr__core_post_select_grade_variant_ex(1, scanlines, dither, 0);
    rr_status st;

    if (g_rt.width == 0u || g_rt.height == 0u || g_bb_w == 0u ||
        g_bb_h == 0u) {
        rr__set_error("rr_render_frame: empty render target for post pass 3");
        return RR_ERR_STATE;
    }

    st = rr_shader_use_named("post_grade", variant, &prog);
    if (st != RR_OK) return st;
    ctx->prog = prog;
    ctx->batches++;

    g_gl.bind_framebuffer(RR_GL_FRAMEBUFFER, 0u);
    g_gl.viewport((rr_gl_int)present_vp[0], (rr_gl_int)present_vp[1],
                  (rr_gl_int)present_vp[2], (rr_gl_int)present_vp[3]);
    g_gl.disable(RR_GL_DEPTH_TEST);
    g_gl.depth_mask(RR_GL_FALSE);
    g_gl.disable(RR_GL_CULL_FACE);
    g_gl.disable(RR_GL_BLEND);

    frame_bind_tex(ctx, 0u, src_tex);
    frame_bind_tex(ctx, 1u, g_post_white_tex);
    frame_bind_tex(ctx, 2u, g_post_dither_tex);
    frame_u1i(prog, RR_UNIFORM_SCENE, 0);
    frame_u1i(prog, RR_UNIFORM_OSD, 1);
    frame_u1i(prog, RR_UNIFORM_DITHER, 2);
    frame_u4f(prog, RR_UNIFORM_LIFT, 0.0f, 0.0f, 0.0f, 1.0f);
    frame_u4f(prog, RR_UNIFORM_GAMMA, 1.0f, 1.0f, 1.0f, 1.0f);
    frame_u4f(prog, RR_UNIFORM_GAIN, 1.0f, 1.0f, 1.0f, 1.0f);
    frame_u4f(prog, RR_UNIFORM_SCAN, scanlines ? 0.15f : 0.0f, 2.0f, 0.0f,
              f->time_s);
    frame_u4f(prog, RR_UNIFORM_OSD_PARAMS, 0.0f,
              (float)present_vp[0] * 0.125f,
              (float)present_vp[1] * 0.125f, 0.0f);
    frame_u4f(prog, RR_UNIFORM_DITHER_PARAMS, dither ? (1.0f / 255.0f) : 0.0f,
              (float)present_vp[2] * 0.125f,
              (float)present_vp[3] * 0.125f, 0.0f);

    frame_fullscreen_attribs(ctx, k_frame_sky_quad);
    g_gl.draw_arrays(RR_GL_TRIANGLES, 0, 6);
    ctx->draw_calls++;
    ctx->triangles += 2u;
    return RR_OK;
}

/* ------------------------------------------------------- T-071 OSD pass */

static int frame_osd_visible(const rr_frame_desc* f) {
    if (!f || (f->flags & RR_FLAG_OSD) == 0u || !f->osd) return 0;
    if (!g_osd.enabled || !g_osd.font_loaded || !g_osd.have_frame) return 0;
    if (g_osd.atlas_tex == 0u) return 0;
    return 1;
}

static void frame_osd_set_attribs_vbo(rr_frame_ctx* ctx) {
    uint32_t i;
    for (i = 0u; i < 5u; i++) {
        int want = (i == 0u || i == 2u || i == 4u);
        int on = (int)((ctx->attrib_mask >> i) & 1u);
        if (want && !on) {
            g_gl.enable_vertex_attrib_array(i);
            ctx->attrib_mask |= (1u << i);
        } else if (!want && on) {
            g_gl.disable_vertex_attrib_array(i);
            ctx->attrib_mask &= ~(1u << i);
        }
    }
    g_gl.vertex_attrib_pointer(0u, 2, RR_GL_FLOAT, RR_GL_FALSE,
                               (rr_gl_sizei)(RR_OSD_FLOATS_PER_VERT *
                                             sizeof(float)),
                               (const void*)0);
    g_gl.vertex_attrib_pointer(2u, 2, RR_GL_FLOAT, RR_GL_FALSE,
                               (rr_gl_sizei)(RR_OSD_FLOATS_PER_VERT *
                                             sizeof(float)),
                               (const void*)(uintptr_t)8u);
    g_gl.vertex_attrib_pointer(4u, 4, RR_GL_FLOAT, RR_GL_FALSE,
                               (rr_gl_sizei)(RR_OSD_FLOATS_PER_VERT *
                                             sizeof(float)),
                               (const void*)(uintptr_t)16u);
}

static rr_status frame_emit_osd(rr_frame_ctx* ctx, rr_gl_uint fbo,
                                uint32_t vx, uint32_t vy, uint32_t vw,
                                uint32_t vh) {
    rr_shader_program* prog = NULL;
    rr_status st;
    float fg[4];
    float bg[4];
    float inv_global;
    uint32_t i;

    if (!g_osd.enabled || !g_osd.font_loaded || !g_osd.have_frame ||
        g_osd.atlas_tex == 0u) {
        return RR_OK;
    }
    if (g_osd.vbo_dirty) {
        st = osd_rebuild_vbo();
        if (st != RR_OK) return st;
    }
    if (g_osd.batch_count == 0u || g_osd.vbo == 0u) return RR_OK;

    st = rr_shader_use_named("osd_glyph", "base", &prog);
    if (st != RR_OK) return st;
    ctx->prog = prog;

    g_gl.bind_framebuffer(RR_GL_FRAMEBUFFER, fbo);
    g_gl.viewport((rr_gl_int)vx, (rr_gl_int)vy, (rr_gl_int)vw, (rr_gl_int)vh);
    g_gl.disable(RR_GL_DEPTH_TEST);
    g_gl.depth_mask(RR_GL_FALSE);
    g_gl.disable(RR_GL_CULL_FACE);
    g_gl.enable(RR_GL_BLEND);
    g_gl.blend_func(RR_GL_SRC_ALPHA, RR_GL_ONE_MINUS_SRC_ALPHA);

    frame_bind_tex(ctx, 0u, g_osd.atlas_tex);
    frame_u1i(prog, RR_UNIFORM_ATLAS, 0);
    frame_u4f(prog, RR_UNIFORM_ORTHO,
              2.0f / (float)MT_FPV_RASTER_W,
              -2.0f / (float)MT_FPV_RASTER_H, -1.0f, 1.0f);
    osd_unpack_rgba(g_osd.palette_fg, fg);
    osd_unpack_rgba(g_osd.palette_bg, bg);
    frame_u4f(prog, RR_UNIFORM_FG, fg[0], fg[1], fg[2], fg[3]);
    frame_u4f(prog, RR_UNIFORM_BG, bg[0], bg[1], bg[2], bg[3]);

    if (ctx->bound_ibo != 0u) {
        g_gl.bind_buffer(RR_GL_ELEMENT_ARRAY_BUFFER, 0u);
        ctx->bound_ibo = 0u;
    }
    if (ctx->bound_vbo != g_osd.vbo) {
        g_gl.bind_buffer(RR_GL_ARRAY_BUFFER, g_osd.vbo);
        ctx->bound_vbo = g_osd.vbo;
    }
    frame_osd_set_attribs_vbo(ctx);

    inv_global = (g_osd.invert != 0u ||
                  (g_osd.frame.flags & FC_OSD_FLAG_INVERT) != 0u)
                     ? 1.0f
                     : 0.0f;
    for (i = 0u; i < g_osd.batch_count; i++) {
        const rr_osd_batch* b = &g_osd.batches[i];
        float inv = inv_global;
        float font = (float)b->font;
        if (b->inv_attr != 0u) inv = 1.0f - inv;
        if (b->font >= 2u) inv = 1.0f - inv;
        frame_u4f(prog, RR_UNIFORM_OPTS, inv, font, 0.0f, 0.0f);
        g_gl.draw_arrays(RR_GL_TRIANGLES, (rr_gl_int)b->first,
                         (rr_gl_sizei)b->count);
        ctx->draw_calls++;
        ctx->triangles += b->count / 3u;
        ctx->batches++;
    }

    g_gl.disable(RR_GL_BLEND);
    g_gl.enable(RR_GL_DEPTH_TEST);
    g_gl.depth_mask(RR_GL_TRUE);
    g_gl.enable(RR_GL_CULL_FACE);
    g_gl.cull_face(RR_GL_BACK);
    return RR_OK;
}

/* T-119: UI draw-list batching. Consecutive UI commands that share the same
 * state (ui_quad program variant, resolved texture, primitive kind) are
 * accumulated in one static staging buffer and submitted as a single indexed
 * draw_elements (triangles) or draw_arrays (lines). Each quad keeps the exact
 * 4-corner order/values of the pre-T-119 path and the index buffer is the
 * fixed 0,1,2,0,2,3 pattern, so rasterised pixels and painter order are
 * identical; only the number of GL draw calls/state binds drops. No heap use:
 * the staging buffer, index pattern and GPU buffers are fixed per renderer. */
#define RR_UI_BATCH_QUADS 2048u
#define RR_UI_VERT_FLOATS 9u
#define RR_UI_VERT_BYTES (RR_UI_VERT_FLOATS * (uint32_t)sizeof(float))
#define RR_UI_BATCH_VERTS (RR_UI_BATCH_QUADS * 4u)
#define RR_UI_BATCH_INDICES (RR_UI_BATCH_QUADS * 6u)
#define RR_UI_MAX_BATCHES 4096u

typedef struct {
    rr_gl_uint vbo;
    rr_gl_uint ibo;
    uint8_t ibo_uploaded;
    uint16_t indices[RR_UI_BATCH_INDICES];
} rr_ui_gl_state;

typedef struct {
    rr_frame_ctx* ctx;
    rr_shader_program* cur_prog;
    int cur_variant;
    int attr_mode;
    float vw;
    float vh;
} rr_ui_emit_state;

typedef struct {
    uint32_t first_vert;
    uint32_t first_quad;
    uint32_t vert_count;
    uint32_t quads;
    int variant; /* 0 solid, 1 textured */
    int prim;    /* 0 triangles, 1 lines */
    rr_gl_uint tex;
} rr_ui_batch;

typedef struct {
    uint32_t verts;
    uint32_t quads;
    uint32_t batch_count;
    rr_ui_batch batches[RR_UI_MAX_BATCHES];
} rr_ui_stream;

static rr_ui_gl_state g_ui_gl;
static float g_ui_verts[RR_UI_BATCH_VERTS * RR_UI_VERT_FLOATS];

static void ui_reset_state(void) { memset(&g_ui_gl, 0, sizeof(g_ui_gl)); }

static void destroy_ui_resources(void) {
    if (g_gl_bound) {
        if (g_ui_gl.vbo != 0u) {
            rr_gl_uint id = g_ui_gl.vbo;
            g_gl.delete_buffers(1, &id);
        }
        if (g_ui_gl.ibo != 0u) {
            rr_gl_uint id = g_ui_gl.ibo;
            g_gl.delete_buffers(1, &id);
        }
    }
    ui_reset_state();
}

static void ui_rgba(uint32_t c, float out[4]) {
    out[0] = (float)(c & 0xFFu) * (1.0f / 255.0f);
    out[1] = (float)((c >> 8) & 0xFFu) * (1.0f / 255.0f);
    out[2] = (float)((c >> 16) & 0xFFu) * (1.0f / 255.0f);
    out[3] = (float)((c >> 24) & 0xFFu) * (1.0f / 255.0f);
}

static void ui_put_vert(uint32_t idx, float x, float y, float u, float v,
                        const float col[4]) {
    float* p = &g_ui_verts[idx * RR_UI_VERT_FLOATS];
    p[0] = x;
    p[1] = y;
    p[2] = 0.0f;
    p[3] = u;
    p[4] = v;
    p[5] = col[0];
    p[6] = col[1];
    p[7] = col[2];
    p[8] = col[3];
}

#define RR_UI_OSD_BATCH_CELLS 64u
static float g_ui_osd_pos[RR_UI_OSD_BATCH_CELLS * 6u * 2u];
static float g_ui_osd_uv[RR_UI_OSD_BATCH_CELLS * 6u * 2u];
static float g_ui_osd_col[RR_UI_OSD_BATCH_CELLS * 6u * 4u];

static void ui_osd_quad(uint32_t cell, float x0, float y0, float x1, float y1,
                        uint32_t glyph, const float col[4]) {
    static const int order[6] = { 0, 1, 2, 0, 2, 3 };
    float xs[4] = { x0, x0, x1, x1 };
    float ys[4] = { y0, y1, y1, y0 };
    float u0;
    float v0;
    float u1;
    float v1;
    float us[4];
    float vs[4];
    int k;
    osd_glyph_uv(glyph, &u0, &v0, &u1, &v1);
    us[0] = u0; us[1] = u0; us[2] = u1; us[3] = u1;
    vs[0] = v0; vs[1] = v1; vs[2] = v1; vs[3] = v0;
    for (k = 0; k < 6; k++) {
        int q = order[k];
        uint32_t idx = cell * 6u + (uint32_t)k;
        g_ui_osd_pos[idx * 2u + 0u] = xs[q];
        g_ui_osd_pos[idx * 2u + 1u] = ys[q];
        g_ui_osd_uv[idx * 2u + 0u] = us[q];
        g_ui_osd_uv[idx * 2u + 1u] = vs[q];
        g_ui_osd_col[idx * 4u + 0u] = col[0];
        g_ui_osd_col[idx * 4u + 1u] = col[1];
        g_ui_osd_col[idx * 4u + 2u] = col[2];
        g_ui_osd_col[idx * 4u + 3u] = col[3];
    }
}

static void osd_client_attribs(rr_frame_ctx* ctx, const float* pos,
                               const float* uv, const float* col) {
    uint32_t i;
    for (i = 0u; i < 5u; i++) {
        int want = (i == 0u || i == 2u || i == 4u);
        int on = (int)((ctx->attrib_mask >> i) & 1u);
        if (want && !on) {
            g_gl.enable_vertex_attrib_array(i);
            ctx->attrib_mask |= (1u << i);
        } else if (!want && on) {
            g_gl.disable_vertex_attrib_array(i);
            ctx->attrib_mask &= ~(1u << i);
        }
    }
    if (ctx->bound_vbo != 0u) {
        g_gl.bind_buffer(RR_GL_ARRAY_BUFFER, 0u);
        ctx->bound_vbo = 0u;
    }
    if (ctx->bound_ibo != 0u) {
        g_gl.bind_buffer(RR_GL_ELEMENT_ARRAY_BUFFER, 0u);
        ctx->bound_ibo = 0u;
    }
    g_gl.vertex_attrib_pointer(0u, 2, RR_GL_FLOAT, RR_GL_FALSE, 0, pos);
    g_gl.vertex_attrib_pointer(2u, 2, RR_GL_FLOAT, RR_GL_FALSE, 0, uv);
    g_gl.vertex_attrib_pointer(4u, 4, RR_GL_FLOAT, RR_GL_FALSE, 0, col);
}

static rr_status ui_osd_use(rr_frame_ctx* ctx, rr_shader_program** cur_prog,
                            int* cur_variant, float vw, float vh, float inv) {
    rr_shader_program* prog = NULL;
    float fg[4];
    float bg[4];
    rr_status st = rr_shader_use_named("osd_glyph", "base", &prog);
    if (st != RR_OK) return st;
    *cur_prog = prog;
    *cur_variant = -2;
    ctx->prog = prog;
    frame_u4f(prog, RR_UNIFORM_ORTHO, 2.0f / vw, -2.0f / vh, -1.0f, 1.0f);
    osd_unpack_rgba(g_osd.palette_fg, fg);
    osd_unpack_rgba(g_osd.palette_bg, bg);
    frame_u4f(prog, RR_UNIFORM_FG, fg[0], fg[1], fg[2], fg[3]);
    frame_u4f(prog, RR_UNIFORM_BG, bg[0], bg[1], bg[2], bg[3]);
    frame_u4f(prog, RR_UNIFORM_OPTS, inv, 0.0f, 0.0f, 0.0f);
    frame_u1i(prog, RR_UNIFORM_ATLAS, 0);
    frame_bind_tex(ctx, 0u, g_osd.atlas_tex);
    return RR_OK;
}

static void ui_osd_flush(rr_frame_ctx* ctx, uint32_t cells) {
    if (cells == 0u) return;
    g_gl.draw_arrays(RR_GL_TRIANGLES, 0, (rr_gl_sizei)(cells * 6u));
    ctx->draw_calls++;
    ctx->triangles += cells * 2u;
    ctx->batches++;
}

static rr_status frame_ui_use(rr_frame_ctx* ctx, int textured,
                              rr_shader_program** cur_prog, int* cur_variant,
                              float vw, float vh) {
    rr_status st;
    if (*cur_variant == textured) return RR_OK;
    st = rr_shader_use_named("ui_quad", textured ? "textured" : "solid",
                             cur_prog);
    if (st != RR_OK) return st;
    *cur_variant = textured;
    ctx->prog = *cur_prog;
    frame_u4f(*cur_prog, RR_UNIFORM_ORTHO, 2.0f / vw, -2.0f / vh, -1.0f, 1.0f);
    frame_u4f(*cur_prog, RR_UNIFORM_TINT, 1.0f, 1.0f, 1.0f, 1.0f);
    frame_u4f(*cur_prog, RR_UNIFORM_PARAMS, 1.0f, 0.0f, 0.0f, 0.0f);
    if (textured) frame_u1i(*cur_prog, RR_UNIFORM_TEX, 0);
    return RR_OK;
}

static rr_status ui_batch_flush(rr_ui_emit_state* s, rr_ui_stream* b) {
    uint32_t i;
    rr_status st;
    if (b->batch_count == 0u) {
        b->verts = 0u;
        b->quads = 0u;
        return RR_OK;
    }
    if (g_ui_gl.vbo == 0u) {
        rr_gl_uint ids[1] = { 0u };
        g_gl.gen_buffers(1, ids);
        if (ids[0] == 0u) {
            rr__set_error("rr_render_frame: UI VBO allocation failed");
            return RR_ERR_GL;
        }
        g_ui_gl.vbo = ids[0];
    }
    if (g_ui_gl.ibo == 0u) {
        rr_gl_uint ids[1] = { 0u };
        g_gl.gen_buffers(1, ids);
        if (ids[0] == 0u) {
            rr__set_error("rr_render_frame: UI IBO allocation failed");
            return RR_ERR_GL;
        }
        g_ui_gl.ibo = ids[0];
        g_ui_gl.ibo_uploaded = 0u;
    }
    if (s->ctx->bound_vbo != g_ui_gl.vbo) {
        g_gl.bind_buffer(RR_GL_ARRAY_BUFFER, g_ui_gl.vbo);
        s->ctx->bound_vbo = g_ui_gl.vbo;
    }
    if (s->ctx->bound_ibo != g_ui_gl.ibo) {
        g_gl.bind_buffer(RR_GL_ELEMENT_ARRAY_BUFFER, g_ui_gl.ibo);
        s->ctx->bound_ibo = g_ui_gl.ibo;
    }
    if (!g_ui_gl.ibo_uploaded) {
        uint32_t q;
        for (q = 0u; q < RR_UI_BATCH_QUADS; q++) {
            uint16_t* ix = &g_ui_gl.indices[q * 6u];
            uint16_t base = (uint16_t)(q * 4u);
            ix[0] = (uint16_t)(base + 0u);
            ix[1] = (uint16_t)(base + 1u);
            ix[2] = (uint16_t)(base + 2u);
            ix[3] = (uint16_t)(base + 0u);
            ix[4] = (uint16_t)(base + 2u);
            ix[5] = (uint16_t)(base + 3u);
        }
        g_gl.buffer_data(
            RR_GL_ELEMENT_ARRAY_BUFFER,
            (rr_gl_sizeiptr)(RR_UI_BATCH_INDICES * sizeof(uint16_t)),
            g_ui_gl.indices, RR_GL_STATIC_DRAW);
        g_ui_gl.ibo_uploaded = 1u;
    }
    for (i = 0u; i < 5u; i++) {
        int want = (i == 0u || i == 2u || i == 4u);
        int on = (int)((s->ctx->attrib_mask >> i) & 1u);
        if (want && !on) {
            g_gl.enable_vertex_attrib_array(i);
            s->ctx->attrib_mask |= (1u << i);
        } else if (!want && on) {
            g_gl.disable_vertex_attrib_array(i);
            s->ctx->attrib_mask &= ~(1u << i);
        }
    }
    g_gl.vertex_attrib_pointer(0u, 3, RR_GL_FLOAT, RR_GL_FALSE,
                               (rr_gl_sizei)RR_UI_VERT_BYTES, (const void*)0);
    g_gl.vertex_attrib_pointer(
        2u, 2, RR_GL_FLOAT, RR_GL_FALSE, (rr_gl_sizei)RR_UI_VERT_BYTES,
        (const void*)(uintptr_t)(3u * sizeof(float)));
    g_gl.vertex_attrib_pointer(
        4u, 4, RR_GL_FLOAT, RR_GL_FALSE, (rr_gl_sizei)RR_UI_VERT_BYTES,
        (const void*)(uintptr_t)(5u * sizeof(float)));
    s->attr_mode = 0;
    g_gl.buffer_data(RR_GL_ARRAY_BUFFER,
                     (rr_gl_sizeiptr)(b->verts * RR_UI_VERT_BYTES), g_ui_verts,
                     RR_GL_DYNAMIC_DRAW);
    for (i = 0u; i < b->batch_count; i++) {
        const rr_ui_batch* bt = &b->batches[i];
        st = frame_ui_use(s->ctx, bt->variant, &s->cur_prog, &s->cur_variant,
                          s->vw, s->vh);
        if (st != RR_OK) return st;
        if (bt->variant) frame_bind_tex(s->ctx, 0u, bt->tex);
        if (bt->prim == 0) {
            g_gl.draw_elements(
                RR_GL_TRIANGLES, (rr_gl_sizei)(bt->quads * 6u),
                RR_GL_UNSIGNED_SHORT,
                (const void*)(uintptr_t)(bt->first_quad * 6u *
                                         sizeof(uint16_t)));
            s->ctx->triangles += bt->quads * 2u;
        } else {
            g_gl.draw_arrays(RR_GL_LINES, (rr_gl_int)bt->first_vert,
                             (rr_gl_sizei)bt->vert_count);
        }
        s->ctx->draw_calls++;
        s->ctx->batches++;
    }
    b->verts = 0u;
    b->quads = 0u;
    b->batch_count = 0u;
    return RR_OK;
}

static rr_status ui_batch_use(rr_ui_emit_state* s, rr_ui_stream* b,
                              int variant, rr_gl_uint tex, int prim,
                              uint32_t need_verts) {
    rr_status st;
    int same = 0;
    rr_ui_batch* bt;
    if (b->batch_count > 0u) {
        const rr_ui_batch* last = &b->batches[b->batch_count - 1u];
        same = (last->variant == variant && last->tex == tex &&
                last->prim == prim);
    }
    if (b->verts + need_verts > RR_UI_BATCH_VERTS ||
        (!same && b->batch_count >= RR_UI_MAX_BATCHES)) {
        st = ui_batch_flush(s, b);
        if (st != RR_OK) return st;
        same = 0;
    }
    if (!same) {
        if (b->batch_count >= RR_UI_MAX_BATCHES) {
            rr__set_error("rr_render_frame: UI batch overflow");
            return RR_ERR_BUDGET;
        }
        bt = &b->batches[b->batch_count++];
        bt->first_vert = b->verts;
        bt->first_quad = b->quads;
        bt->vert_count = 0u;
        bt->quads = 0u;
        bt->variant = variant;
        bt->prim = prim;
        bt->tex = tex;
    }
    return RR_OK;
}

static rr_status ui_batch_quad(rr_ui_emit_state* s, rr_ui_stream* b,
                               int variant, rr_gl_uint tex, float x0, float y0,
                               float x1, float y1, float u0, float v0,
                               float u1, float v1, const float col[4]) {
    uint32_t base;
    rr_ui_batch* bt;
    rr_status st = ui_batch_use(s, b, variant, tex, 0, 4u);
    if (st != RR_OK) return st;
    base = b->verts;
    ui_put_vert(base + 0u, x0, y0, u0, v0, col);
    ui_put_vert(base + 1u, x1, y0, u1, v0, col);
    ui_put_vert(base + 2u, x1, y1, u1, v1, col);
    ui_put_vert(base + 3u, x0, y1, u0, v1, col);
    b->verts += 4u;
    b->quads += 1u;
    bt = &b->batches[b->batch_count - 1u];
    bt->vert_count += 4u;
    bt->quads += 1u;
    return RR_OK;
}

static rr_status ui_batch_line(rr_ui_emit_state* s, rr_ui_stream* b, float x0,
                               float y0, float x1, float y1,
                               const float col[4]) {
    uint32_t base;
    rr_ui_batch* bt;
    rr_status st = ui_batch_use(s, b, 0, 0u, 1, 2u);
    if (st != RR_OK) return st;
    base = b->verts;
    ui_put_vert(base + 0u, x0, y0, 0.0f, 0.0f, col);
    ui_put_vert(base + 1u, x1, y1, 0.0f, 0.0f, col);
    b->verts += 2u;
    bt = &b->batches[b->batch_count - 1u];
    bt->vert_count += 2u;
    return RR_OK;
}

static rr_status ui_batch_box(rr_ui_emit_state* s, rr_ui_stream* b, float x0,
                              float y0, float x1, float y1, const float col[4]) {
    return ui_batch_quad(s, b, 0, 0u, x0, y0, x1, y1, 0.0f, 0.0f, 1.0f, 1.0f,
                         col);
}

/* T-076: UI font strikes (R8 atlases uploaded by mt_app). Private extension:
 * RR_CMD_TEXT with material != 0 uses the registered strike metrics; material
 * 0 keeps the legacy OSD-atlas text path and existing golden results. */
#define RR_UI_FONT_MAX 16
static rr_ui_font_strike g_ui_fonts[RR_UI_FONT_MAX];
static int g_ui_font_count = 0;

int rr__ui_font_register(const rr_ui_font_strike *strikes, int count) {
    int i;
    if (!strikes || count < 0 || count > RR_UI_FONT_MAX) {
        rr__set_error("rr__ui_font_register: invalid table");
        return -1;
    }
    for (i = 0; i < count; i++) {
        const rr_ui_font_strike *s = &strikes[i];
        if (s->texture == 0u || s->atlas_w <= 0 || s->atlas_h <= 0 || s->cell_w <= 0 ||
            s->cell_h <= 0 || !s->charset || s->charset_count == 0u || !s->advance || !s->col ||
            !s->row) {
            rr__set_error("rr__ui_font_register: invalid strike %d", i);
            return -1;
        }
    }
    g_ui_font_count = count;
    for (i = 0; i < count; i++)
        g_ui_fonts[i] = strikes[i];
    rr__clear_error();
    return 0;
}

void rr__ui_font_reset(void) {
    g_ui_font_count = 0;
}

static const rr_ui_font_strike *ui_font_find(mt_id_t tex) {
    int i;
    if (tex == 0u)
        return NULL;
    for (i = 0; i < g_ui_font_count; i++) {
        if (g_ui_fonts[i].texture == tex)
            return &g_ui_fonts[i];
    }
    return NULL;
}

static int ui_font_glyph(const rr_ui_font_strike *s, uint32_t cp) {
    int lo = 0;
    int hi = (int)s->charset_count - 1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        uint32_t c = s->charset[mid];
        if (c == cp)
            return mid;
        if (c < cp)
            lo = mid + 1;
        else
            hi = mid - 1;
    }
    return -1;
}

static uint32_t ui_font_utf8(const char *text, uint32_t off, uint32_t len, uint32_t *p) {
    uint32_t i = *p;
    uint32_t b0 = (uint8_t)text[off + i];
    uint32_t cp = b0;
    uint32_t step = 1u;
    if (b0 >= 0xF0u && i + 3u < len) {
        cp = ((b0 & 0x07u) << 18) | (((uint32_t)(uint8_t)text[off + i + 1u] & 0x3Fu) << 12) |
             (((uint32_t)(uint8_t)text[off + i + 2u] & 0x3Fu) << 6) |
             ((uint32_t)(uint8_t)text[off + i + 3u] & 0x3Fu);
        step = 4u;
    } else if (b0 >= 0xE0u && i + 2u < len) {
        cp = ((b0 & 0x0Fu) << 12) | (((uint32_t)(uint8_t)text[off + i + 1u] & 0x3Fu) << 6) |
             ((uint32_t)(uint8_t)text[off + i + 2u] & 0x3Fu);
        step = 3u;
    } else if (b0 >= 0xC0u && i + 1u < len) {
        cp = ((b0 & 0x1Fu) << 6) | ((uint32_t)(uint8_t)text[off + i + 1u] & 0x3Fu);
        step = 2u;
    }
    *p = i + step;
    return cp;
}

static rr_status ui_emit_font_text(rr_ui_emit_state *s, rr_ui_stream *b,
                                   const rr_draw_cmd *cmd,
                                   const rr_ui_font_strike *fs, rr_gl_uint tex,
                                   const char *text, const float col[4]) {
    uint32_t off = cmd->text_offset;
    uint32_t len = cmd->text_len;
    uint32_t p = 0u;
    uint32_t glyph_n = 0u;
    float x = cmd->rect[0];
    float y = cmd->rect[1];
    float advw = (float)fs->atlas_w;
    float advh = (float)fs->atlas_h;
    rr_status st;
    while (p < len) {
        uint32_t cp = ui_font_utf8(text, off, len, &p);
        int gi;
        uint32_t adv;
        if (cp == (uint32_t)'\r')
            continue;
        if (cp == (uint32_t)'\n') {
            x = cmd->rect[0];
            y += (float)fs->line_height;
            glyph_n = 0u;
            continue;
        }
        if (glyph_n > 0u)
            x += (float)fs->letter_spacing_px;
        gi = ui_font_glyph(fs, cp);
        if (gi < 0) {
            x += (float)(fs->cell_w / 2 > 0 ? fs->cell_w / 2 : 4);
            glyph_n++;
            continue;
        }
        adv = (uint32_t)fs->advance[gi];
        if (cp > 0x20u) {
            float gx = x - (float)fs->origin_x;
            float u0 = (float)((int)fs->col[gi] * fs->cell_w) / advw;
            float v0 = (float)((int)fs->row[gi] * fs->cell_h) / advh;
            float u1 = (float)(((int)fs->col[gi] + 1) * fs->cell_w) / advw;
            float v1 = (float)(((int)fs->row[gi] + 1) * fs->cell_h) / advh;
            st = ui_batch_quad(s, b, 1, tex, gx, y, gx + (float)fs->cell_w,
                               y + (float)fs->cell_h, u0, v0, u1, v1, col);
            if (st != RR_OK)
                return st;
        }
        x += (float)adv;
        glyph_n++;
    }
    return RR_OK;
}

static rr_status frame_emit_ui(rr_frame_ctx* ctx, uint32_t vp_w,
                               uint32_t vp_h) {
    uint32_t count = rr__draw_list_count();
    const char* text = rr__draw_list_text_bytes();
    rr_ui_emit_state s;
    rr_ui_stream b;
    uint32_t i;
    rr_status st;

    if (count == 0u || vp_w == 0u || vp_h == 0u) return RR_OK;
    memset(&s, 0, sizeof(s));
    memset(&b, 0, sizeof(b));
    s.ctx = ctx;
    s.cur_variant = -1;
    s.attr_mode = -1;
    s.vw = (float)vp_w;
    s.vh = (float)vp_h;

    g_gl.enable(RR_GL_BLEND);
    g_gl.blend_func(RR_GL_SRC_ALPHA, RR_GL_ONE_MINUS_SRC_ALPHA);
    g_gl.disable(RR_GL_DEPTH_TEST);
    g_gl.depth_mask(RR_GL_FALSE);
    g_gl.disable(RR_GL_CULL_FACE);

    for (i = 0u; i < count; i++) {
        const rr_draw_cmd* cmd = rr__draw_list_cmd(i);
        float col[4];
        if (!cmd) continue;
        ui_rgba(cmd->color, col);
        if (cmd->kind == (uint32_t)RR_CMD_QUAD) {
            int textured = (cmd->material != 0u);
            rr_gl_uint tex = 0u;
            if (textured) {
                tex = public_texture_gl(cmd->material);
                if (tex == 0u) tex = g_post_white_tex;
            }
            st = ui_batch_quad(&s, &b, textured, tex, cmd->rect[0],
                               cmd->rect[1], cmd->rect[0] + cmd->rect[2],
                               cmd->rect[1] + cmd->rect[3], cmd->uv[0],
                               cmd->uv[1], cmd->uv[2], cmd->uv[3], col);
            if (st != RR_OK) return st;
        } else if (cmd->kind == (uint32_t)RR_CMD_LINE) {
            st = ui_batch_line(&s, &b, cmd->rect[0], cmd->rect[1],
                               cmd->rect[2], cmd->rect[3], col);
            if (st != RR_OK) return st;
        } else if (cmd->kind == (uint32_t)RR_CMD_GLYPH) {
            /* T-071: glyph index in color>>8; needs a loaded OSD atlas. */
            if (g_osd.font_loaded && g_osd.atlas_tex != 0u) {
                float x0 = cmd->rect[0];
                float y0 = cmd->rect[1];
                float x1 = x0 + cmd->rect[2];
                float y1 = y0 + cmd->rect[3];
                if (x1 > x0 && y1 > y0) {
                    uint32_t glyph = (cmd->color >> 8) & 0xFFu;
                    float white[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
                    float inv = (g_osd.invert != 0u ||
                                 (g_osd.frame.flags & FC_OSD_FLAG_INVERT) != 0u)
                                    ? 1.0f
                                    : 0.0f;
                    st = ui_batch_flush(&s, &b);
                    if (st != RR_OK) return st;
                    st = ui_osd_use(ctx, &s.cur_prog, &s.cur_variant, s.vw,
                                    s.vh, inv);
                    if (st != RR_OK) return st;
                    if (s.attr_mode != 2) {
                        osd_client_attribs(ctx, g_ui_osd_pos, g_ui_osd_uv,
                                           g_ui_osd_col);
                        s.attr_mode = 2;
                    }
                    ui_osd_quad(0u, x0, y0, x1, y1, glyph, white);
                    ui_osd_flush(ctx, 1u);
                }
            }
        } else if (cmd->kind == (uint32_t)RR_CMD_TEXT) {
            uint32_t off = cmd->text_offset;
            uint32_t len = cmd->text_len;
            uint32_t p = 0u;
            uint32_t cells = 0u;
            float cell_h = (cmd->rect[3] > 0.0f) ? cmd->rect[3] : 12.0f;
            float cell_w = cell_h * 0.6f;
            float x = cmd->rect[0];
            float y = cmd->rect[1];
            float max_x = (cmd->rect[2] > 0.0f) ? (x + cmd->rect[2]) : 1.0e30f;
            const rr_ui_font_strike *fstrike = ui_font_find(cmd->material);
            rr_gl_uint ftex = fstrike ? public_texture_gl(fstrike->texture) : 0u;
            if (cell_w < 1.0f)
                cell_w = 1.0f;
            if (len > 0u && text && off <= RR_MAX_TEXT_BYTES && len <= RR_MAX_TEXT_BYTES - off) {
                if (fstrike && ftex != 0u) {
                    st = ui_emit_font_text(&s, &b, cmd, fstrike, ftex, text,
                                           col);
                    if (st != RR_OK)
                        return st;
                } else if (g_osd.font_loaded && g_osd.atlas_tex != 0u) {
                    float inv =
                        (g_osd.invert != 0u || (g_osd.frame.flags & FC_OSD_FLAG_INVERT) != 0u)
                            ? 1.0f
                            : 0.0f;
                    st = ui_batch_flush(&s, &b);
                    if (st != RR_OK) return st;
                    cell_w = cell_h * (2.0f / 3.0f);
                    if (cell_w < 1.0f) cell_w = 1.0f;
                    while (p < len) {
                        uint32_t b0 = (uint8_t)text[off + p];
                        uint32_t cp = b0;
                        uint32_t step = 1u;
                        if (b0 >= 0xF0u && p + 3u < len) {
                            cp = ((b0 & 0x07u) << 18) |
                                 (((uint32_t)(uint8_t)text[off + p + 1u] &
                                   0x3Fu) << 12) |
                                 (((uint32_t)(uint8_t)text[off + p + 2u] &
                                   0x3Fu) << 6) |
                                 ((uint32_t)(uint8_t)text[off + p + 3u] &
                                  0x3Fu);
                            step = 4u;
                        } else if (b0 >= 0xE0u && p + 2u < len) {
                            cp = ((b0 & 0x0Fu) << 12) |
                                 (((uint32_t)(uint8_t)text[off + p + 1u] &
                                   0x3Fu) << 6) |
                                 ((uint32_t)(uint8_t)text[off + p + 2u] &
                                  0x3Fu);
                            step = 3u;
                        } else if (b0 >= 0xC0u && p + 1u < len) {
                            cp = ((b0 & 0x1Fu) << 6) |
                                 ((uint32_t)(uint8_t)text[off + p + 1u] &
                                  0x3Fu);
                            step = 2u;
                        }
                        p += step;
                        if (cp == (uint32_t)'\n') {
                            x = cmd->rect[0];
                            y += cell_h;
                            continue;
                        }
                        if (cp == (uint32_t)'\r') continue;
                        if (cp <= 0x20u) {
                            x += cell_w;
                            continue;
                        }
                        if (x + cell_w > max_x) break;
                        ui_osd_quad(cells, x, y, x + cell_w, y + cell_h,
                                    (cp <= 0xFFu) ? cp : 0x3Fu, col);
                        cells++;
                        x += cell_w;
                        if (cells >= RR_UI_OSD_BATCH_CELLS) {
                            st = ui_osd_use(ctx, &s.cur_prog, &s.cur_variant,
                                            s.vw, s.vh, inv);
                            if (st != RR_OK) return st;
                            if (s.attr_mode != 2) {
                                osd_client_attribs(ctx, g_ui_osd_pos,
                                                   g_ui_osd_uv, g_ui_osd_col);
                                s.attr_mode = 2;
                            }
                            ui_osd_flush(ctx, cells);
                            cells = 0u;
                        }
                    }
                    if (cells > 0u) {
                        st = ui_osd_use(ctx, &s.cur_prog, &s.cur_variant,
                                        s.vw, s.vh, inv);
                        if (st != RR_OK) return st;
                        if (s.attr_mode != 2) {
                            osd_client_attribs(ctx, g_ui_osd_pos, g_ui_osd_uv,
                                               g_ui_osd_col);
                            s.attr_mode = 2;
                        }
                        ui_osd_flush(ctx, cells);
                    }
                } else {
                    while (p < len) {
                        uint32_t b0 = (uint8_t)text[off + p];
                        uint32_t cp = b0;
                        uint32_t step = 1u;
                        if (b0 >= 0xF0u && p + 3u < len) {
                            cp = ((b0 & 0x07u) << 18) |
                                 (((uint32_t)(uint8_t)text[off + p + 1u] &
                                   0x3Fu) << 12) |
                                 (((uint32_t)(uint8_t)text[off + p + 2u] &
                                   0x3Fu) << 6) |
                                 ((uint32_t)(uint8_t)text[off + p + 3u] &
                                  0x3Fu);
                            step = 4u;
                        } else if (b0 >= 0xE0u && p + 2u < len) {
                            cp = ((b0 & 0x0Fu) << 12) |
                                 (((uint32_t)(uint8_t)text[off + p + 1u] &
                                   0x3Fu) << 6) |
                                 ((uint32_t)(uint8_t)text[off + p + 2u] &
                                  0x3Fu);
                            step = 3u;
                        } else if (b0 >= 0xC0u && p + 1u < len) {
                            cp = ((b0 & 0x1Fu) << 6) |
                                 ((uint32_t)(uint8_t)text[off + p + 1u] &
                                  0x3Fu);
                            step = 2u;
                        }
                        p += step;
                        if (cp == (uint32_t)'\n') {
                            x = cmd->rect[0];
                            y += cell_h;
                            continue;
                        }
                        if (cp == (uint32_t)'\r') continue;
                        if (cp <= 0x20u) {
                            x += cell_w;
                            continue;
                        }
                        if (x + cell_w > max_x) break;
                        st = ui_batch_box(&s, &b, x, y,
                                          x + cell_w - 1.0f,
                                          y + cell_h - 1.0f, col);
                        if (st != RR_OK) return st;
                        x += cell_w;
                    }
                }
            }
        }
    }
    st = ui_batch_flush(&s, &b);
    if (st != RR_OK) return st;
    g_gl.disable(RR_GL_BLEND);
    g_gl.enable(RR_GL_DEPTH_TEST);
    g_gl.depth_mask(RR_GL_TRUE);
    g_gl.enable(RR_GL_CULL_FACE);
    g_gl.cull_face(RR_GL_BACK);
    return RR_OK;
}

static int frame_all_finite(const float* v, uint32_t count) {
    uint32_t i;
    for (i = 0u; i < count; i++) {
        if (!core_f32_finite(v[i])) return 0;
    }
    return 1;
}

static int frame_matrix_nonzero(const float* m, uint32_t count) {
    uint32_t i;
    for (i = 0u; i < count; i++) {
        if (m[i] != 0.0f) return 1;
    }
    return 0;
}

static rr_status frame_validate(const rr_frame_desc* f, uint32_t* out_vp) {
    uint32_t rt_w = g_rt.width;
    uint32_t rt_h = g_rt.height;
    if (!f || f->struct_size != (uint32_t)sizeof(rr_frame_desc)) {
        rr__set_error("rr_render_frame: invalid frame descriptor");
        return RR_ERR_INVALID;
    }
    if (!g_gl_bound) {
        rr__set_error("rr_render_frame: no GL API table bound");
        return RR_ERR_GL;
    }
    if (!g_initialized) {
        rr__set_error("rr_render_frame: renderer not initialized");
        return RR_ERR_STATE;
    }
    if (!g_level_loaded || !g_level_owned) {
        rr__set_error("rr_render_frame: no active level (call rr_upload_level)");
        return RR_ERR_STATE;
    }
    if (f->level_id != g_level_id_value || f->level_id == 0u) {
        rr__set_error(
            "rr_render_frame: level_id 0x%08x does not match active 0x%08x",
            (unsigned)f->level_id, (unsigned)g_level_id_value);
        return RR_ERR_INVALID;
    }
    if (f->state_count < 0) {
        rr__set_error("rr_render_frame: negative state_count");
        return RR_ERR_INVALID;
    }
    if (f->states) {
        if (f->state_count < 1) {
            rr__set_error(
                "rr_render_frame: states is non-NULL with state_count < 1");
            return RR_ERR_INVALID;
        }
    } else if (f->state_count != 0) {
        rr__set_error("rr_render_frame: states is NULL with state_count %d",
                      f->state_count);
        return RR_ERR_INVALID;
    }
    if (!core_f32_finite(f->alpha) || f->alpha < 0.0f || f->alpha > 1.0f) {
        rr__set_error("rr_render_frame: invalid alpha");
        return RR_ERR_INVALID;
    }
    if (!frame_all_finite(f->cam.view, 16u) ||
        !frame_all_finite(f->cam.proj, 16u) ||
        !frame_matrix_nonzero(f->cam.view, 16u) ||
        !frame_matrix_nonzero(f->cam.proj, 16u)) {
        rr__set_error("rr_render_frame: camera view/proj is zero or non-finite");
        return RR_ERR_INVALID;
    }
    if (!frame_all_finite(&f->cam.pos.x, 3u) ||
        !frame_all_finite(&f->cam.forward.x, 3u)) {
        rr__set_error("rr_render_frame: camera pos/forward is non-finite");
        return RR_ERR_INVALID;
    }
    if (!core_f32_finite(f->cam.fov_deg) ||
        !core_f32_finite(f->cam.cam_tilt_deg) ||
        !core_f32_finite(f->cam.lens_k1) ||
        !core_f32_finite(f->cam.lens_k2) ||
        !core_f32_finite(f->cam.near_m) ||
        !core_f32_finite(f->cam.far_m) ||
        !core_f32_finite(f->cam.aspect)) {
        rr__set_error("rr_render_frame: camera parameters are non-finite");
        return RR_ERR_INVALID;
    }
    if (f->cam.near_m < 0.0f || f->cam.far_m < 0.0f ||
        (f->cam.far_m > 0.0f && f->cam.near_m > f->cam.far_m)) {
        rr__set_error("rr_render_frame: invalid near/far planes");
        return RR_ERR_INVALID;
    }
    if (!core_f32_finite(f->time_of_day) || f->time_of_day < 0.0f ||
        f->time_of_day > 24.0f) {
        rr__set_error("rr_render_frame: invalid time_of_day");
        return RR_ERR_INVALID;
    }
    if (!core_f32_finite(f->time_s) || f->time_s < 0.0f) {
        rr__set_error("rr_render_frame: invalid time_s");
        return RR_ERR_INVALID;
    }
    if ((f->flags & ~RR_FRAME_FLAGS_KNOWN) != 0u) {
        rr__set_error("rr_render_frame: unknown flags 0x%08x",
                      (unsigned)(f->flags & ~RR_FRAME_FLAGS_KNOWN));
        return RR_ERR_INVALID;
    }
    if (!frame_analog_all_finite(f->analog)) {
        rr__set_error("rr_render_frame: analog parameters are non-finite");
        return RR_ERR_INVALID;
    }
    if (!core_f32_finite(f->motion_x) || !core_f32_finite(f->motion_y) ||
        !core_f32_finite(f->roll_shear) ||
        !core_f32_finite(f->roll_shift_y)) {
        rr__set_error(
            "rr_render_frame: motion/rolling shutter parameters are "
            "non-finite");
        return RR_ERR_INVALID;
    }
    if (f->viewport[0] == 0u && f->viewport[1] == 0u &&
        f->viewport[2] == 0u && f->viewport[3] == 0u) {
        out_vp[0] = 0u;
        out_vp[1] = 0u;
        out_vp[2] = rt_w;
        out_vp[3] = rt_h;
    } else {
        uint64_t x = f->viewport[0];
        uint64_t y = f->viewport[1];
        uint64_t w = f->viewport[2];
        uint64_t h = f->viewport[3];
        if (w == 0ull || h == 0ull || x + w > (uint64_t)rt_w ||
            y + h > (uint64_t)rt_h) {
            rr__set_error(
                "rr_render_frame: viewport %u,%u %ux%u outside RT %ux%u",
                (unsigned)f->viewport[0], (unsigned)f->viewport[1],
                (unsigned)f->viewport[2], (unsigned)f->viewport[3],
                (unsigned)rt_w, (unsigned)rt_h);
            return RR_ERR_INVALID;
        }
        out_vp[0] = f->viewport[0];
        out_vp[1] = f->viewport[1];
        out_vp[2] = f->viewport[2];
        out_vp[3] = f->viewport[3];
    }
    return RR_OK;
}

mt_status rr_render_frame(const rr_frame_desc* f) {
    rr_frame_build fb;
    rr_frame_ctx ctx;
    rr_frame_env* env;
    uint32_t vp[4] = {0u, 0u, 0u, 0u};
    uint32_t present_vp[4] = {0u, 0u, 0u, 0u};
    float inv_vp[16];
    rr_status st;
    rr_gl_enum err;
    uint32_t pos = 0u;
    uint32_t i;
    uint32_t post_passes = 0u;
    int post_enabled;
    int post_optics = 0;
    int post_vtx = 0;
    int post_grade = 0;
    int post_fused = 0;
    int post_blit = 0;
    int ui_drawn = 0;

    rr__clear_error();
    st = frame_validate(f, vp);
    if (st != RR_OK) return (mt_status)st;
    /* T-115: master switch, per-pass and per-effect controls. A disabled
     * master or empty pass mask is the exact NO_POST fast path; RR_FLAG_NO_POST
     * still overrides per frame. */
    post_enabled = ((f->flags & RR_FLAG_NO_POST) == 0u &&
                    g_post_controls.enabled != 0u &&
                    (g_post_controls.passes &
                     (uint32_t)RR__POST_PASS_ALL) != 0u)
                       ? 1
                       : 0;
    if (post_enabled) {
        post_passes = g_post_controls.passes &
                      (uint32_t)RR__POST_PASS_ALL;
        post_optics = (post_passes & RR__POST_PASS_OPTICS) != 0u;
        post_vtx = (post_passes & RR__POST_PASS_VTX) != 0u;
        post_grade = (post_passes & RR__POST_PASS_GRADE) != 0u;
        if (post_vtx || post_grade) {
            int scanlines = (g_quality == RR_QUALITY_HIGH) &&
                            ((g_post_controls.effects & RR__POST_FX_CRT) !=
                             0u);
            int dither = (g_post_controls.effects & RR__POST_FX_DITHER) !=
                         0u;
            const char* vtx_variant =
                frame_vtx_variant_for(f, NULL, NULL, NULL);
            int vtx_clean = strcmp(vtx_variant, "clean") == 0;
            int final_clean = 0;
            if (post_grade) {
                final_clean = !scanlines && !dither &&
                              (!post_vtx || vtx_clean);
            } else if (post_vtx) {
                final_clean = vtx_clean;
            }
            /* T-118: the fused clean composite and the hardware upscale fast
             * path share the blit-capable final policy (GL 3.0 /
             * EXT_framebuffer_blit). Contexts without blit (WebGL1, plain GL
             * 2.1) keep the two-pass chain with the RR_GRADE_NO_OSD variant. */
            if (final_clean && g_gl.blit_framebuffer != NULL &&
                !g_post_legacy_final) {
                post_blit = 1;
            } else if (post_vtx && post_grade && !g_post_legacy_final &&
                       vtx_clean && g_gl.blit_framebuffer != NULL) {
                post_fused = 1;
            }
        }
        if (post_optics || (post_grade && !post_blit)) {
            st = post_ensure_resources("rr_render_frame");
            if (st != RR_OK) return (mt_status)st;
        }
        if (post_vtx && post_grade && !post_fused && !post_blit) {
            st = post_ensure_target_b("rr_render_frame");
            if (st != RR_OK) return (mt_status)st;
        }
        if (post_optics) {
            st = post_update_lut(f->cam.lens_k1, f->cam.lens_k2);
            if (st != RR_OK) return (mt_status)st;
        }
        st = frame_compute_present_vp(vp, present_vp);
        if (st != RR_OK) return (mt_status)st;
    }

    memset(&fb, 0, sizeof(fb));
    fb.lv = g_level_owned;
    frame_read_env(g_level_owned, &fb.env);
    env = &fb.env;
    frame_mat4_mul(f->cam.proj, f->cam.view, fb.vp);
    frame_build_frustum(fb.vp, fb.frustum);
    fb.cam_pos[0] = f->cam.pos.x;
    fb.cam_pos[1] = f->cam.pos.y;
    fb.cam_pos[2] = f->cam.pos.z;
    frame_build_surf_visibility(&fb);
    frame_build_items(&fb);
    frame_sort_items(fb.item_count);

    if (!frame_mat4_invert(fb.vp, inv_vp)) {
        memset(inv_vp, 0, sizeof(inv_vp));
        inv_vp[0] = 1.0f;
        inv_vp[5] = 1.0f;
        inv_vp[10] = 1.0f;
        inv_vp[15] = 1.0f;
    }

    memset(&ctx, 0, sizeof(ctx));
    memcpy(ctx.vp, fb.vp, sizeof(float) * 16u);
    ctx.bound_tex[0] = -1;
    ctx.bound_tex[1] = -1;
    ctx.bound_tex[2] = -1;
    ctx.active_unit = -1;
    g_merge.stamp++;
    if (g_merge.stamp == 0u) g_merge.stamp = 1u;
    ctx.emit_stamp = g_merge.stamp;

    /* Fixed frame prologue: deterministic state, clear, and known GL defaults. */
    g_gl.bind_framebuffer(RR_GL_FRAMEBUFFER, g_rt.fbo.scene);
    g_gl.viewport((rr_gl_int)vp[0], (rr_gl_int)vp[1], (rr_gl_int)vp[2],
                  (rr_gl_int)vp[3]);
    g_gl.enable(RR_GL_DEPTH_TEST);
    g_gl.depth_func(RR_GL_LEQUAL);
    g_gl.depth_mask(RR_GL_TRUE);
    g_gl.enable(RR_GL_CULL_FACE);
    g_gl.cull_face(RR_GL_BACK);
    g_gl.front_face(RR_GL_CCW);
    g_gl.disable(RR_GL_BLEND);
    g_gl.blend_func(RR_GL_SRC_ALPHA, RR_GL_ONE_MINUS_SRC_ALPHA);
    g_gl.color_mask(RR_GL_TRUE, RR_GL_TRUE, RR_GL_TRUE, RR_GL_TRUE);
    g_gl.clear_color(env->horizon[0], env->horizon[1], env->horizon[2], 1.0f);
    g_gl.clear_depth(1.0f);
    g_gl.clear(RR_GL_COLOR_BUFFER_BIT | RR_GL_DEPTH_BUFFER_BIT);
    for (i = 0u; i < 5u; i++) {
        g_gl.disable_vertex_attrib_array(i);
    }
    ctx.attrib_mask = 0u;
    g_gl.bind_buffer(RR_GL_ARRAY_BUFFER, 0u);
    g_gl.bind_buffer(RR_GL_ELEMENT_ARRAY_BUFFER, 0u);
    ctx.bound_vbo = 0u;
    ctx.bound_ibo = 0u;
    g_gl.active_texture(RR_GL_TEXTURE0);
    g_gl.bind_texture(RR_GL_TEXTURE_2D, 0u);
    g_gl.active_texture((rr_gl_enum)(RR_GL_TEXTURE0 + 1u));
    g_gl.bind_texture(RR_GL_TEXTURE_2D, 0u);
    g_gl.active_texture((rr_gl_enum)(RR_GL_TEXTURE0 + 2u));
    g_gl.bind_texture(RR_GL_TEXTURE_2D, 0u);
    g_gl.active_texture(RR_GL_TEXTURE0);
    ctx.bound_tex[0] = 0;
    ctx.bound_tex[1] = 0;
    ctx.bound_tex[2] = 0;
    ctx.active_unit = 0;

    for (i = 0u; i <= (uint32_t)RR_PASS_ALPHA_TEST; i++) {
        int has_pass = (pos < fb.item_count &&
                        g_frame_items[pos].pass == (uint8_t)i);
        if (!has_pass) {
            st = frame_emit_pass(&ctx, &fb, f, env, i, &pos);
            if (st != RR_OK) {
                frame_disable_all_attribs(&ctx);
                g_gl.bind_framebuffer(RR_GL_FRAMEBUFFER, 0u);
                return (mt_status)st;
            }
            continue;
        }
        if (i == (uint32_t)RR_PASS_ALPHA_TEST) {
            g_gl.disable(RR_GL_CULL_FACE);
        }
        st = frame_emit_pass(&ctx, &fb, f, env, i, &pos);
        if (st != RR_OK) {
            frame_disable_all_attribs(&ctx);
            g_gl.bind_framebuffer(RR_GL_FRAMEBUFFER, 0u);
            return (mt_status)st;
        }
        if (i == (uint32_t)RR_PASS_ALPHA_TEST) {
            g_gl.enable(RR_GL_CULL_FACE);
            g_gl.cull_face(RR_GL_BACK);
        }
    }

    st = frame_emit_sky(&ctx, f, env, inv_vp);
    if (st != RR_OK) {
        frame_disable_all_attribs(&ctx);
        g_gl.bind_framebuffer(RR_GL_FRAMEBUFFER, 0u);
        return (mt_status)st;
    }

    if (pos < fb.item_count &&
        g_frame_items[pos].pass == (uint8_t)RR_PASS_TRANSPARENT) {
        g_gl.disable(RR_GL_CULL_FACE);
        g_gl.enable(RR_GL_BLEND);
        g_gl.blend_func(RR_GL_SRC_ALPHA, RR_GL_ONE_MINUS_SRC_ALPHA);
        g_gl.depth_mask(RR_GL_FALSE);
        st = frame_emit_pass(&ctx, &fb, f, env, (uint32_t)RR_PASS_TRANSPARENT,
                             &pos);
        g_gl.disable(RR_GL_BLEND);
        g_gl.depth_mask(RR_GL_TRUE);
        g_gl.enable(RR_GL_CULL_FACE);
        g_gl.cull_face(RR_GL_BACK);
        if (st != RR_OK) {
            frame_disable_all_attribs(&ctx);
            g_gl.bind_framebuffer(RR_GL_FRAMEBUFFER, 0u);
            return (mt_status)st;
        }
    }

    /* T-081 / ADR-035 + T-115: three fullscreen post passes, individually
     * switchable:
     *   1) post_optics scene -> FBO postA (color[1]);
     *   realistic OSD burned into the current target after optics;
     *   2) post_vtx   postA/scene -> FBO postB (g_post_tex_b);
     *   3) post_grade postB/postA/scene -> default framebuffer (presented rect).
     * The last enabled pass renders directly into the default framebuffer.
     * RR_FLAG_NO_POST / disabled master / empty pass mask bypass all three
     * bit-exactly. */
    if (post_enabled) {
        int burn_in = (frame_osd_visible(f) &&
                       (f->flags & RR_FLAG_OSD_READABLE) == 0u)
                          ? 1
                          : 0;
        if (post_optics) {
            int to_default = (post_vtx || post_grade) ? 0 : 1;
            st = frame_emit_post_optics(&ctx, f, to_default, present_vp);
            if (st != RR_OK) {
                frame_disable_all_attribs(&ctx);
                g_gl.bind_framebuffer(RR_GL_FRAMEBUFFER, 0u);
                return (mt_status)st;
            }
        }
        /* ADR-035: realistic (burn-in) OSD goes into the current intermediate
         * target (postA after optics, scene when optics is off) before the
         * next enabled pass, so it is not lens-warped but receives the
         * remaining VTX/grade effects. If only optics is enabled it is drawn
         * into the default framebuffer after optics. */
        if (burn_in) {
            if (post_vtx || post_grade) {
                if (post_optics) {
                    st = frame_emit_osd(&ctx, g_rt.fbo.post, 0u, 0u,
                                        g_rt.width, g_rt.height);
                } else {
                    st = frame_emit_osd(&ctx, g_rt.fbo.scene, vp[0], vp[1],
                                        vp[2], vp[3]);
                }
            } else {
                st = frame_emit_osd(&ctx, 0u, present_vp[0], present_vp[1],
                                    present_vp[2], present_vp[3]);
            }
            if (st != RR_OK) {
                frame_disable_all_attribs(&ctx);
                g_gl.bind_framebuffer(RR_GL_FRAMEBUFFER, 0u);
                return (mt_status)st;
            }
        }
        if (post_blit) {
            rr_gl_uint src_fbo =
                post_optics ? g_rt.fbo.post : g_rt.fbo.scene;
            st = frame_emit_post_blit(&ctx, src_fbo, present_vp);
            if (st != RR_OK) {
                frame_disable_all_attribs(&ctx);
                g_gl.bind_framebuffer(RR_GL_FRAMEBUFFER, 0u);
                return (mt_status)st;
            }
        } else if (post_fused) {
            rr_gl_uint src_tex =
                post_optics ? g_rt.tex.color[1] : g_rt.tex.color[0];
            st = frame_emit_post_final(&ctx, f, src_tex, present_vp);
            if (st != RR_OK) {
                frame_disable_all_attribs(&ctx);
                g_gl.bind_framebuffer(RR_GL_FRAMEBUFFER, 0u);
                return (mt_status)st;
            }
        } else {
            if (post_vtx) {
                rr_gl_uint src_tex =
                    post_optics ? g_rt.tex.color[1] : g_rt.tex.color[0];
                st = frame_emit_post_vtx(&ctx, f, src_tex, post_grade ? 0 : 1,
                                         present_vp);
                if (st != RR_OK) {
                    frame_disable_all_attribs(&ctx);
                    g_gl.bind_framebuffer(RR_GL_FRAMEBUFFER, 0u);
                    return (mt_status)st;
                }
            }
            if (post_grade) {
                rr_gl_uint src_tex =
                    post_vtx ? g_post_tex_b
                             : (post_optics ? g_rt.tex.color[1]
                                            : g_rt.tex.color[0]);
                st = frame_emit_post_grade(&ctx, f, src_tex, present_vp);
                if (st != RR_OK) {
                    frame_disable_all_attribs(&ctx);
                    g_gl.bind_framebuffer(RR_GL_FRAMEBUFFER, 0u);
                    return (mt_status)st;
                }
            }
        }
    }

    /* T-071 / ADR-033: readable OSD after post B in the default framebuffer;
     * under RR_FLAG_NO_POST (and the realistic NO_POST path) after the scene
     * passes in the scene target, before RR_PASS_UI. */
    if (frame_osd_visible(f) &&
        (!post_enabled || (f->flags & RR_FLAG_OSD_READABLE) != 0u)) {
        if (post_enabled) {
            st = frame_emit_osd(&ctx, 0u, present_vp[0], present_vp[1],
                                present_vp[2], present_vp[3]);
        } else {
            st = frame_emit_osd(&ctx, g_rt.fbo.scene, vp[0], vp[1], vp[2],
                                vp[3]);
        }
        if (st != RR_OK) {
            frame_disable_all_attribs(&ctx);
            g_gl.bind_framebuffer(RR_GL_FRAMEBUFFER, 0u);
            return (mt_status)st;
        }
    }

    if ((f->flags & RR_FLAG_UI) != 0u && rr__draw_list_ready(RR_PASS_UI)) {
        uint32_t ui_w;
        uint32_t ui_h;
        if (post_enabled) {
            g_gl.bind_framebuffer(RR_GL_FRAMEBUFFER, 0u);
            g_gl.viewport((rr_gl_int)present_vp[0], (rr_gl_int)present_vp[1],
                          (rr_gl_int)present_vp[2], (rr_gl_int)present_vp[3]);
            ui_w = present_vp[2];
            ui_h = present_vp[3];
        } else {
            g_gl.bind_framebuffer(RR_GL_FRAMEBUFFER, g_rt.fbo.scene);
            g_gl.viewport((rr_gl_int)vp[0], (rr_gl_int)vp[1],
                          (rr_gl_int)vp[2], (rr_gl_int)vp[3]);
            ui_w = vp[2];
            ui_h = vp[3];
        }
        st = frame_emit_ui(&ctx, ui_w, ui_h);
        if (st != RR_OK) {
            frame_disable_all_attribs(&ctx);
            g_gl.bind_framebuffer(RR_GL_FRAMEBUFFER, 0u);
            return (mt_status)st;
        }
        ui_drawn = 1;
        (void)ui_drawn;
    }

    if (post_enabled) {
        g_gl.enable(RR_GL_DEPTH_TEST);
        g_gl.depth_mask(RR_GL_TRUE);
        g_gl.enable(RR_GL_CULL_FACE);
        g_gl.cull_face(RR_GL_BACK);
        g_gl.disable(RR_GL_BLEND);
    }
    frame_disable_all_attribs(&ctx);
    g_gl.bind_buffer(RR_GL_ARRAY_BUFFER, 0u);
    g_gl.bind_buffer(RR_GL_ELEMENT_ARRAY_BUFFER, 0u);
    ctx.bound_vbo = 0u;
    ctx.bound_ibo = 0u;
    g_gl.bind_framebuffer(RR_GL_FRAMEBUFFER, 0u);

    err = g_gl.get_error();
    if (err != 0u) {
        g_capture_valid = 0;
        rr__set_error("rr_render_frame: GL error 0x%04x", (unsigned)err);
        return (mt_status)RR_ERR_GL;
    }

    if (post_enabled) {
        g_frame_vp[0] = present_vp[0];
        g_frame_vp[1] = present_vp[1];
        g_frame_vp[2] = present_vp[2];
        g_frame_vp[3] = present_vp[3];
        g_capture_source_post = 1;
    } else {
        g_frame_vp[0] = vp[0];
        g_frame_vp[1] = vp[1];
        g_frame_vp[2] = vp[2];
        g_frame_vp[3] = vp[3];
        g_capture_source_post = 0;
    }
    g_capture_valid = ((f->flags & RR_FLAG_CAPTURE) != 0u) ? 1 : 0;

    if (g_stats_enabled) {
        g_stats.draw_calls = ctx.draw_calls;
        g_stats.triangles = ctx.triangles;
        g_stats.batches = ctx.batches;
        g_stats.state_changes = ctx.state_changes;
        g_stats.pvs_leafs = fb.pvs_leafs;
        g_stats.visible_leafs = fb.visible_leafs;
        g_stats.objects_culled = fb.objects_culled;
        g_stats.objects_drawn = fb.objects_drawn;
        g_stats.overflow_cmds = g_draw_overflow_pending + fb.overflow;
        g_draw_overflow_pending = 0u;
        /* T-071: deterministic path has no wall-clock/timer queries; the
         * OSD CPU/GPU time fields stay 0.0 (same as cpu_ms/gpu_ms). */
        g_stats.gpu_ms_osd = 0.0f;
        g_stats.cpu_ms_osd = 0.0f;
    }
    rr__clear_error();
    return (mt_status)RR_OK;
}

/* T-148: UI-only frame for menus. No level/scene passes, no sky, no post, no
 * OSD: just clear the default framebuffer and draw RR_PASS_UI. */
mt_status rr_render_ui_only(const rr_frame_desc* f) {
    rr_frame_ctx ctx;
    rr_status st = RR_OK;
    rr_gl_enum err;
    uint32_t i;
    uint32_t vp[4];

    if (!f || f->struct_size != (uint32_t)sizeof(rr_frame_desc)) {
        rr__set_error("rr_render_ui_only: invalid frame descriptor");
        return (mt_status)RR_ERR_INVALID;
    }
    if (!g_gl_bound) {
        rr__set_error("rr_render_ui_only: no GL API table bound");
        return (mt_status)RR_ERR_GL;
    }
    if (!g_initialized) {
        rr__set_error("rr_render_ui_only: renderer not initialized");
        return (mt_status)RR_ERR_STATE;
    }
    if (g_bb_w == 0u || g_bb_h == 0u) {
        rr__set_error("rr_render_ui_only: empty backbuffer");
        return (mt_status)RR_ERR_STATE;
    }
    if ((f->flags & ~(RR_FLAG_VSYNC | RR_FLAG_UI | RR_FLAG_CAPTURE)) != 0u) {
        rr__set_error("rr_render_ui_only: unknown flags 0x%08x",
                      (unsigned)(f->flags &
                                 ~(RR_FLAG_VSYNC | RR_FLAG_UI | RR_FLAG_CAPTURE)));
        return (mt_status)RR_ERR_INVALID;
    }
    rr__clear_error();
    vp[0] = 0u;
    vp[1] = 0u;
    vp[2] = g_bb_w;
    vp[3] = g_bb_h;
    memset(&ctx, 0, sizeof(ctx));
    ctx.bound_tex[0] = -1;
    ctx.bound_tex[1] = -1;
    ctx.bound_tex[2] = -1;
    ctx.active_unit = -1;
    g_merge.stamp++;
    if (g_merge.stamp == 0u) g_merge.stamp = 1u;
    ctx.emit_stamp = g_merge.stamp;

    g_gl.bind_framebuffer(RR_GL_FRAMEBUFFER, 0u);
    g_gl.viewport((rr_gl_int)vp[0], (rr_gl_int)vp[1], (rr_gl_int)vp[2],
                  (rr_gl_int)vp[3]);
    g_gl.disable(RR_GL_DEPTH_TEST);
    g_gl.depth_mask(RR_GL_FALSE);
    g_gl.disable(RR_GL_CULL_FACE);
    g_gl.disable(RR_GL_BLEND);
    g_gl.blend_func(RR_GL_SRC_ALPHA, RR_GL_ONE_MINUS_SRC_ALPHA);
    g_gl.color_mask(RR_GL_TRUE, RR_GL_TRUE, RR_GL_TRUE, RR_GL_TRUE);
    /* UI theme background (#050a0c); the UI screens also draw their own
     * opaque background where needed. */
    g_gl.clear_color(0.02f, 0.04f, 0.047f, 1.0f);
    g_gl.clear_depth(1.0f);
    g_gl.clear(RR_GL_COLOR_BUFFER_BIT | RR_GL_DEPTH_BUFFER_BIT);
    for (i = 0u; i < 5u; i++)
        g_gl.disable_vertex_attrib_array(i);
    ctx.attrib_mask = 0u;
    g_gl.bind_buffer(RR_GL_ARRAY_BUFFER, 0u);
    g_gl.bind_buffer(RR_GL_ELEMENT_ARRAY_BUFFER, 0u);
    g_gl.active_texture(RR_GL_TEXTURE0);
    g_gl.bind_texture(RR_GL_TEXTURE_2D, 0u);
    g_gl.active_texture((rr_gl_enum)(RR_GL_TEXTURE0 + 1u));
    g_gl.bind_texture(RR_GL_TEXTURE_2D, 0u);
    g_gl.active_texture((rr_gl_enum)(RR_GL_TEXTURE0 + 2u));
    g_gl.bind_texture(RR_GL_TEXTURE_2D, 0u);
    g_gl.active_texture(RR_GL_TEXTURE0);
    ctx.bound_tex[0] = 0;
    ctx.bound_tex[1] = 0;
    ctx.bound_tex[2] = 0;
    ctx.active_unit = 0;

    if ((f->flags & RR_FLAG_UI) != 0u && rr__draw_list_ready(RR_PASS_UI))
        st = frame_emit_ui(&ctx, vp[2], vp[3]);
    if (st != RR_OK) {
        frame_disable_all_attribs(&ctx);
        g_gl.bind_framebuffer(RR_GL_FRAMEBUFFER, 0u);
        return (mt_status)st;
    }
    frame_disable_all_attribs(&ctx);
    g_gl.bind_buffer(RR_GL_ARRAY_BUFFER, 0u);
    g_gl.bind_buffer(RR_GL_ELEMENT_ARRAY_BUFFER, 0u);
    ctx.bound_vbo = 0u;
    ctx.bound_ibo = 0u;
    g_gl.bind_framebuffer(RR_GL_FRAMEBUFFER, 0u);

    err = g_gl.get_error();
    if (err != 0u) {
        g_capture_valid = 0;
        rr__set_error("rr_render_ui_only: GL error 0x%04x", (unsigned)err);
        return (mt_status)RR_ERR_GL;
    }
    g_frame_vp[0] = vp[0];
    g_frame_vp[1] = vp[1];
    g_frame_vp[2] = vp[2];
    g_frame_vp[3] = vp[3];
    g_capture_source_post = 1;
    g_capture_valid = ((f->flags & RR_FLAG_CAPTURE) != 0u) ? 1 : 0;
    if (g_stats_enabled) {
        g_stats.draw_calls = ctx.draw_calls;
        g_stats.triangles = ctx.triangles;
        g_stats.batches = ctx.batches;
        g_stats.state_changes = ctx.state_changes;
        g_stats.pvs_leafs = 0u;
        g_stats.visible_leafs = 0u;
        g_stats.objects_culled = 0u;
        g_stats.objects_drawn = 0u;
        g_stats.overflow_cmds = g_draw_overflow_pending;
        g_draw_overflow_pending = 0u;
        g_stats.gpu_ms_osd = 0.0f;
        g_stats.cpu_ms_osd = 0.0f;
    } else {
        g_draw_overflow_pending = 0u;
    }
    rr__clear_error();
    return (mt_status)RR_OK;
}

mt_status rr_capture(const rr_image* img) {
    uint32_t bpp;
    uint64_t need;
    uint32_t w;
    uint32_t h;
    uint32_t y;
    uint32_t stride;
    uint8_t* dst;
    rr_gl_enum err;

    rr__clear_error();
    if (!img || img->struct_size != (uint32_t)sizeof(rr_image)) {
        rr__set_error("rr_capture: invalid image descriptor");
        return (mt_status)RR_ERR_INVALID;
    }
    if (img->format > 1u) {
        rr__set_error("rr_capture: unsupported image format %u",
                      (unsigned)img->format);
        return (mt_status)RR_ERR_INVALID;
    }
    if (img->width <= 0 || img->height <= 0) {
        rr__set_error("rr_capture: image size must be positive");
        return (mt_status)RR_ERR_INVALID;
    }
    if (!img->data) {
        rr__set_error("rr_capture: image data is NULL");
        return (mt_status)RR_ERR_INVALID;
    }
    bpp = (img->format == 0u) ? 4u : 3u;
    w = (uint32_t)img->width;
    h = (uint32_t)img->height;
    if (w > RR_CORE_MAX_DIM || h > RR_CORE_MAX_DIM) {
        rr__set_error("rr_capture: image exceeds renderer limits");
        return (mt_status)RR_ERR_INVALID;
    }
    if (img->stride < 0 ||
        (uint64_t)(uint32_t)img->stride < (uint64_t)w * (uint64_t)bpp) {
        rr__set_error("rr_capture: stride too small for width");
        return (mt_status)RR_ERR_INVALID;
    }
    stride = (uint32_t)img->stride;
    need = (uint64_t)stride * (uint64_t)(h - 1u) + (uint64_t)w * (uint64_t)bpp;
    if (img->capacity < need) {
        rr__set_error("rr_capture: image capacity %llu < required %llu",
                      (unsigned long long)img->capacity,
                      (unsigned long long)need);
        return (mt_status)RR_ERR_INVALID;
    }
    if (!g_initialized) {
        rr__set_error("rr_capture: renderer not initialized");
        return (mt_status)RR_ERR_STATE;
    }
    if (!g_capture_valid) {
        rr__set_error(
            "rr_capture: no captured frame (render with RR_FLAG_CAPTURE first)");
        return (mt_status)RR_ERR_STATE;
    }
    if (w > g_frame_vp[2] || h > g_frame_vp[3]) {
        rr__set_error("rr_capture: image %ux%u exceeds captured viewport %ux%u",
                      (unsigned)w, (unsigned)h, (unsigned)g_frame_vp[2],
                      (unsigned)g_frame_vp[3]);
        return (mt_status)RR_ERR_INVALID;
    }

    g_gl.bind_framebuffer(RR_GL_FRAMEBUFFER,
                          g_capture_source_post ? 0u : g_rt.fbo.scene);
    g_gl.pixel_storei(RR_GL_PACK_ALIGNMENT, 1);
    /* GL readback is bottom-up; read one GL row per output row in reverse so
     * the output has the rr_ref orientation: top image row first. */
    for (y = 0u; y < h; y++) {
        rr_gl_int gl_y = (rr_gl_int)g_frame_vp[1] +
                         (rr_gl_int)(h - 1u - y);
        g_gl.read_pixels((rr_gl_int)g_frame_vp[0], gl_y, (rr_gl_int)w, 1,
                         RR_GL_RGBA, RR_GL_UNSIGNED_BYTE, g_capture_row);
        dst = img->data + (size_t)y * (size_t)stride;
        if (img->format == 0u) {
            memcpy(dst, g_capture_row, (size_t)w * 4u);
        } else {
            uint32_t x;
            for (x = 0u; x < w; x++) {
                dst[x * 3u] = g_capture_row[x * 4u];
                dst[x * 3u + 1u] = g_capture_row[x * 4u + 1u];
                dst[x * 3u + 2u] = g_capture_row[x * 4u + 2u];
            }
        }
    }
    g_gl.bind_framebuffer(RR_GL_FRAMEBUFFER, 0u);
    err = g_gl.get_error();
    if (err != 0u) {
        rr__set_error("rr_capture: GL error 0x%04x", (unsigned)err);
        return (mt_status)RR_ERR_GL;
    }
    rr__clear_error();
    return (mt_status)RR_OK;
}
