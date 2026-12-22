/* test_rr_core.c — mock-GL unit test for the render_retro GL core slice 1
 * (T-024).
 *
 * No OpenGL library/headers are used: a mock rr_gl_api table records every
 * call, validates handles/arguments, counts live objects and exposes
 * injectable failures (get_integer limits, check_framebuffer_status,
 * get_error, zero ids). Covers lifecycle, caps mapping, RT/FBO creation,
 * resize, quality profiles, error cleanup, shader-runtime integration and a
 * deterministic call sequence.
 */
#include "rr_core.h"
#include "rr_draw.h"
#include "rr_hash.h"
#include "rr_shader.h"
#include "rr_ui_font.h"

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int checks = 0;
static int fails = 0;

#define CHECK(cond, msg)                                                        \
    do {                                                                        \
        checks++;                                                               \
        if (!(cond)) {                                                          \
            printf("FAIL: %s (%s:%d)\n", msg, __FILE__, __LINE__);              \
            fails++;                                                            \
        }                                                                       \
    } while (0)

static void fetch_stats(rr_stats* out) {
    memset(out, 0, sizeof(*out));
    out->struct_size = (uint32_t)sizeof(*out);
    rr_get_stats(out);
}

#define MOCK_MAX_TEX 64
#define MOCK_MAX_FBO 32
#define MOCK_MAX_BUF 64
#define MOCK_MAX_SHADERS 16
#define MOCK_MAX_PROGRAMS 16
#define MOCK_MAX_EVENTS 4096
#define MOCK_MAX_OVERRIDES 8
#define MOCK_MAX_MIPS 12

enum {
    EV_CREATE_SHADER = 1,
    EV_SHADER_SOURCE,
    EV_COMPILE_SHADER,
    EV_GET_SHADER_IV,
    EV_GET_SHADER_INFO_LOG,
    EV_DELETE_SHADER,
    EV_CREATE_PROGRAM,
    EV_ATTACH_SHADER,
    EV_BIND_ATTRIB,
    EV_LINK_PROGRAM,
    EV_GET_PROGRAM_IV,
    EV_GET_PROGRAM_INFO_LOG,
    EV_USE_PROGRAM,
    EV_DELETE_PROGRAM,
    EV_GET_UNIFORM_LOCATION,
    EV_ENABLE,
    EV_DISABLE,
    EV_VIEWPORT,
    EV_CLEAR_COLOR,
    EV_CLEAR_DEPTH,
    EV_CLEAR,
    EV_DEPTH_FUNC,
    EV_DEPTH_MASK,
    EV_CULL_FACE,
    EV_FRONT_FACE,
    EV_BLEND_FUNC,
    EV_COLOR_MASK,
    EV_PIXEL_STOREI,
    EV_READ_PIXELS,
    EV_GET_ERROR,
    EV_GEN_TEXTURES,
    EV_BIND_TEXTURE,
    EV_TEX_IMAGE2D,
    EV_TEX_PARAMETERI,
    EV_DELETE_TEXTURES,
    EV_GEN_FRAMEBUFFERS,
    EV_BIND_FRAMEBUFFER,
    EV_FRAMEBUFFER_TEXTURE2D,
    EV_CHECK_FBO_STATUS,
    EV_DELETE_FRAMEBUFFERS,
    EV_GEN_BUFFERS,
    EV_BIND_BUFFER,
    EV_BUFFER_DATA,
    EV_DELETE_BUFFERS,
    EV_GET_STRING,
    EV_GET_INTEGER,
    EV_COMPRESSED_TEX_IMAGE2D,
    EV_VERTEX_ATTRIB_POINTER,
    EV_ENABLE_ATTRIB,
    EV_DISABLE_ATTRIB,
    EV_DRAW_ELEMENTS,
    EV_DRAW_ARRAYS,
    EV_ACTIVE_TEXTURE,
    EV_UNIFORM1I,
    EV_UNIFORM1F,
    EV_UNIFORM2F,
    EV_UNIFORM3F,
    EV_UNIFORM4F,
    EV_UNIFORM1FV,
    EV_UNIFORM2FV,
    EV_UNIFORM3FV,
    EV_UNIFORM4FV,
    EV_UNIFORM_MATRIX3FV,
    EV_UNIFORM_MATRIX4FV,
    EV_BLIT_FRAMEBUFFER,
    EV_COUNT
};

#define MOCK_MAX_DRAWS 256
#define MOCK_MAX_ATTRIBS 8
#define MOCK_MAX_TEX_UNITS 16

typedef struct {
    int kind; /* 0 = draw_elements, 1 = draw_arrays */
    int count;
    int vbo;
    int ibo;
    int offset;
    int first;
    int fbo;
    int vp_x;
    int vp_y;
    int vp_w;
    int vp_h;
    int program;
} mock_draw;

typedef struct {
    int kind;
    int a;
    int b;
} mock_event;

typedef struct {
    int alive;
    int width;
    int height;
    int internalformat;
    int format;
    int type;
    int level;
    int border;
    int pixels_null;
    int compressed;
    int max_level;
    int levels_seen;
    int level_width[MOCK_MAX_MIPS];
    int level_height[MOCK_MAX_MIPS];
    int level_size[MOCK_MAX_MIPS];
    unsigned char level_sample[MOCK_MAX_MIPS][8];
    unsigned char row7_sample[8];
    int level_sample_len[MOCK_MAX_MIPS];
    int min_filter;
    int mag_filter;
    int wrap_s;
    int wrap_t;
    int params_set;
} mock_tex;

typedef struct {
    int alive;
    int color_tex;
    int depth_tex;
} mock_fbo;

typedef struct {
    int alive;
    int target;
    int size;
    int data_nonnull;
} mock_buf;

/* T-119: capture the last UI/buffer payloads uploaded per target so the
 * batching test can verify vertex/index layouts byte for byte. */
#define MOCK_MAX_ARRAY_CAPTURE 327680
#define MOCK_MAX_INDEX_CAPTURE 32768
static unsigned char mock_cap_array[MOCK_MAX_ARRAY_CAPTURE];
static int mock_cap_array_size;
static unsigned char mock_cap_index[MOCK_MAX_INDEX_CAPTURE];
static int mock_cap_index_size;

#define MOCK_TRAIT_OPTICS          (1u << 0)
#define MOCK_TRAIT_OPTICS_CA       (1u << 1)
#define MOCK_TRAIT_OPTICS_NOCA     (1u << 2)
#define MOCK_TRAIT_OPTICS_MOTION   (1u << 3)
#define MOCK_TRAIT_VTX             (1u << 4)
#define MOCK_TRAIT_VTX_BASE        (1u << 5)
#define MOCK_TRAIT_VTX_CLEAN       (1u << 6)
#define MOCK_TRAIT_VTX_SPEC        (1u << 7)
#define MOCK_TRAIT_VTX_SPEC_VIG    (1u << 8)
#define MOCK_TRAIT_VTX_SPEC_INTER  (1u << 9)
#define MOCK_TRAIT_VTX_SPEC_AGC    (1u << 10)
#define MOCK_TRAIT_GRADE           (1u << 11)
#define MOCK_TRAIT_GRADE_ID        (1u << 12)
#define MOCK_TRAIT_GRADE_NONID     (1u << 13)
#define MOCK_TRAIT_GRADE_SCAN      (1u << 14)
#define MOCK_TRAIT_GRADE_DITHER    (1u << 15)
#define MOCK_TRAIT_OPTICS_VIS_CONTRAST (1u << 16)
#define MOCK_TRAIT_OPTICS_VIS_PRESHARP (1u << 17)
#define MOCK_TRAIT_FINAL (1u << 18)

typedef struct {
    int alive;
    int type;
    unsigned int traits;
} mock_shader;

typedef struct {
    int alive;
    int attached;
    int linked;
    unsigned int traits;
} mock_program;

static mock_event mock_events[MOCK_MAX_EVENTS];
static int mock_event_count;
static int mock_calls[EV_COUNT];
static mock_tex mock_textures[MOCK_MAX_TEX];
static mock_fbo mock_fbos[MOCK_MAX_FBO];
static mock_buf mock_buffers[MOCK_MAX_BUF];
static mock_shader mock_shaders[MOCK_MAX_SHADERS];
static mock_program mock_programs[MOCK_MAX_PROGRAMS];
static int mock_live_tex;
static int mock_live_fbo;
static int mock_live_buf;
static int mock_live_shaders;
static int mock_live_programs;
static int mock_saw_detail_shader;
static int mock_saw_motion_shader;
static int mock_saw_roll_shader;
/* T-115: detected post shader variants in compiled mock sources. */
static int mock_saw_optics_ca;
static int mock_saw_optics_no_ca;
static int mock_saw_optics_motion_ca;
static int mock_saw_optics_motion_no_ca;
static int mock_saw_vtx_base;
static int mock_saw_vtx_clean;
static int mock_saw_vtx_spec;
static int mock_saw_vtx_spec_vignette;
static int mock_saw_vtx_spec_interlace;
static int mock_saw_vtx_spec_agc;
static int mock_saw_grade_identity;
static int mock_saw_grade_nonidentity;
static int mock_saw_grade_scan;
static int mock_saw_grade_dither;
/* T-115: traits of the last program used per post stage in the current frame. */
static unsigned int mock_last_optics_traits;
static unsigned int mock_last_vtx_traits;
static unsigned int mock_last_grade_traits;
static unsigned int mock_last_final_traits;
static int mock_cur_tex;
static int mock_cur_fbo;
static int mock_read_fbo;
static int mock_draw_fbo;
static int mock_cur_buf;
#ifndef __EMSCRIPTEN__
static int mock_blit_calls;
static int mock_blit_read_fbo;
static int mock_blit_draw_fbo;
static int mock_blit_src[4];
static int mock_blit_dst[4];
static int mock_blit_mask;
static int mock_blit_filter;
#endif
static int mock_cur_program;
static int mock_protocol_errors;
static int mock_active_unit;
static int mock_bound_tex_units[MOCK_MAX_TEX_UNITS];
static int mock_bound_vbo;
static int mock_bound_ibo;
static int mock_attrib_enabled[MOCK_MAX_ATTRIBS];
static int mock_attrib_size[MOCK_MAX_ATTRIBS];
static int mock_attrib_type[MOCK_MAX_ATTRIBS];
static int mock_attrib_norm[MOCK_MAX_ATTRIBS];
static int mock_attrib_stride[MOCK_MAX_ATTRIBS];
static int mock_attrib_offset[MOCK_MAX_ATTRIBS];
#ifndef __EMSCRIPTEN__
static int mock_saw_world_ca_attrib;
static int mock_saw_prop_uv_attrib;
#endif
static mock_draw mock_draws[MOCK_MAX_DRAWS];
static int mock_draw_count;
static float mock_last_m4[16];
static float mock_last_m3[9];
static float mock_last_u4[4];
static int mock_last_u1i;
static int mock_read_pixels_calls;
static int mock_read_pixels_last_x;
static int mock_read_pixels_last_y;
static int mock_read_pixels_last_w;
static int mock_read_pixels_last_h;
static int mock_read_pixels_fbo;
static float mock_u4_by_loc[256][4];
static int mock_u4_seen[256];
static int mock_saw_lines_draw;

static const char* mock_renderer;
static const char* mock_version;
static const char* mock_glsl;
static const char* mock_extensions;
static rr_gl_enum mock_error_code;
static int mock_fail_status_at;
static int mock_fail_gen_tex;
static int mock_fail_gen_fbo;
static int mock_fail_gen_buf;
static int mock_override_pname[MOCK_MAX_OVERRIDES];
static int mock_override_value[MOCK_MAX_OVERRIDES];
static int mock_override_count;

static int mock_num_override_pname;
static int mock_num_override_value;
static int mock_num_override_active;

static int mock_depth_test;
static int mock_cull;
static int mock_blend;
static int mock_vp_x;
static int mock_vp_y;
static int mock_vp_w;
static int mock_vp_h;
static float mock_cc[4];
static float mock_cd;
static int mock_depth_func_val;
static int mock_depth_mask_val;
static int mock_cull_face_val;
static int mock_front_face_val;
static int mock_blend_sf;
static int mock_blend_df;
static int mock_cmask[4];
static int mock_pixel_store_pname;
static int mock_pixel_store_param;
static int mock_pixel_store_calls;

static void log_call(int kind, int a, int b) {
    if (kind > 0 && kind < EV_COUNT) mock_calls[kind]++;
    if (mock_event_count >= MOCK_MAX_EVENTS) {
        mock_protocol_errors++;
        return;
    }
    mock_events[mock_event_count].kind = kind;
    mock_events[mock_event_count].a = a;
    mock_events[mock_event_count].b = b;
    mock_event_count++;
}

static void reset_mock(void) {
    memset(mock_events, 0, sizeof(mock_events));
    memset(mock_calls, 0, sizeof(mock_calls));
    memset(mock_textures, 0, sizeof(mock_textures));
    memset(mock_fbos, 0, sizeof(mock_fbos));
    memset(mock_buffers, 0, sizeof(mock_buffers));
    memset(mock_shaders, 0, sizeof(mock_shaders));
    memset(mock_programs, 0, sizeof(mock_programs));
    mock_event_count = 0;
    mock_live_tex = 0;
    mock_live_fbo = 0;
    mock_live_buf = 0;
    mock_live_shaders = 0;
    mock_live_programs = 0;
    mock_saw_detail_shader = 0;
    mock_saw_motion_shader = 0;
    mock_saw_roll_shader = 0;
    mock_saw_optics_ca = 0;
    mock_saw_optics_no_ca = 0;
    mock_saw_optics_motion_ca = 0;
    mock_saw_optics_motion_no_ca = 0;
    mock_saw_vtx_base = 0;
    mock_saw_vtx_clean = 0;
    mock_saw_vtx_spec = 0;
    mock_saw_vtx_spec_vignette = 0;
    mock_saw_vtx_spec_interlace = 0;
    mock_saw_vtx_spec_agc = 0;
    mock_saw_grade_identity = 0;
    mock_saw_grade_nonidentity = 0;
    mock_saw_grade_scan = 0;
    mock_saw_grade_dither = 0;
    mock_last_optics_traits = 0u;
    mock_last_vtx_traits = 0u;
    mock_last_grade_traits = 0u;
    mock_last_final_traits = 0u;
    mock_cur_tex = 0;
    mock_cur_fbo = 0;
    mock_read_fbo = 0;
    mock_draw_fbo = 0;
#ifndef __EMSCRIPTEN__
    mock_blit_calls = 0;
    mock_blit_read_fbo = 0;
    mock_blit_draw_fbo = 0;
    memset(mock_blit_src, 0, sizeof(mock_blit_src));
    memset(mock_blit_dst, 0, sizeof(mock_blit_dst));
    mock_blit_mask = 0;
    mock_blit_filter = 0;
#endif
    mock_cur_buf = 0;
    mock_cur_program = 0;
    mock_protocol_errors = 0;
    mock_active_unit = (int)RR_GL_TEXTURE0;
    memset(mock_bound_tex_units, 0, sizeof(mock_bound_tex_units));
    mock_bound_vbo = 0;
    mock_bound_ibo = 0;
    memset(mock_attrib_enabled, 0, sizeof(mock_attrib_enabled));
    memset(mock_attrib_size, 0, sizeof(mock_attrib_size));
    memset(mock_attrib_type, 0, sizeof(mock_attrib_type));
    memset(mock_attrib_norm, 0, sizeof(mock_attrib_norm));
    memset(mock_attrib_stride, 0, sizeof(mock_attrib_stride));
    memset(mock_attrib_offset, 0, sizeof(mock_attrib_offset));
#ifndef __EMSCRIPTEN__
    mock_saw_world_ca_attrib = 0;
    mock_saw_prop_uv_attrib = 0;
#endif
    memset(mock_draws, 0, sizeof(mock_draws));
    mock_draw_count = 0;
    memset(mock_last_m4, 0, sizeof(mock_last_m4));
    memset(mock_last_m3, 0, sizeof(mock_last_m3));
    memset(mock_last_u4, 0, sizeof(mock_last_u4));
    mock_last_u1i = 0;
    mock_read_pixels_calls = 0;
    mock_read_pixels_last_x = 0;
    mock_read_pixels_last_y = 0;
    mock_read_pixels_last_w = 0;
    mock_read_pixels_last_h = 0;
    /* Read once so clang-cl/WASM builds without the fixture-backed T-031
     * tests do not flag these test-only counters as set-but-unused. */
    (void)mock_last_u1i;
    (void)mock_read_pixels_calls;
    (void)mock_read_pixels_last_x;
    (void)mock_read_pixels_last_y;
    (void)mock_read_pixels_last_w;
    (void)mock_read_pixels_last_h;
    mock_renderer = "MultiTool MockGL";
    mock_version = "2.1 MockGL 1.0";
    mock_glsl = "1.20";
    mock_extensions =
        "GL_EXT_framebuffer_object GL_ARB_vertex_array_object "
        "GL_EXT_texture_filter_anisotropic "
        "GL_KHR_texture_compression_astc "
        "GL_OES_compressed_ETC1_RGB8_texture "
        "GL_EXT_texture_compression_s3tc";
    mock_error_code = 0u;
    mock_fail_status_at = 0;
    mock_fail_gen_tex = 0;
    mock_fail_gen_fbo = 0;
    mock_fail_gen_buf = 0;
    mock_cap_array_size = 0;
    mock_cap_index_size = 0;
    mock_override_count = 0;
    mock_num_override_pname = 0;
    mock_num_override_value = 0;
    mock_num_override_active = 0;
    mock_depth_test = 0;
    mock_cull = 0;
    mock_blend = 0;
    mock_vp_x = 0;
    mock_vp_y = 0;
    mock_vp_w = 0;
    mock_vp_h = 0;
    memset(mock_cc, 0, sizeof(mock_cc));
    mock_cd = 0.0f;
    mock_depth_func_val = 0;
    mock_depth_mask_val = -1;
    mock_cull_face_val = 0;
    mock_front_face_val = 0;
    mock_blend_sf = 0;
    mock_blend_df = 0;
    memset(mock_cmask, 0, sizeof(mock_cmask));
    mock_pixel_store_pname = 0;
    mock_pixel_store_param = 0;
    mock_pixel_store_calls = 0;
}

static void mock_override_int(int pname, int value) {
    if (mock_override_count < MOCK_MAX_OVERRIDES) {
        mock_override_pname[mock_override_count] = pname;
        mock_override_value[mock_override_count] = value;
        mock_override_count++;
    }
}

/* ---- shader mocks (minimal, enough for shader-runtime integration) ---- */

static rr_gl_uint mock_create_shader(rr_gl_enum type) {
    int i;
    rr_gl_uint id = 0u;
    log_call(EV_CREATE_SHADER, (int)type, 0);
    for (i = 0; i < MOCK_MAX_SHADERS; i++) {
        if (!mock_shaders[i].alive) {
            mock_shaders[i].alive = 1;
            mock_shaders[i].type = (int)type;
            mock_shaders[i].traits = 0u;
            mock_live_shaders++;
            id = (rr_gl_uint)(i + 1);
            break;
        }
    }
    if (id == 0u) mock_protocol_errors++;
    return id;
}

static int mock_src_has(const rr_gl_char* s, rr_gl_int len,
                        const char* needle) {
    size_t nlen = strlen(needle);
    if (!s || len < (rr_gl_int)nlen) return 0;
    for (rr_gl_int i = 0; i + (rr_gl_int)nlen <= len; i++) {
        if (memcmp(s + i, needle, nlen) == 0) return 1;
    }
    return 0;
}

static void mock_shader_source(rr_gl_uint shader, rr_gl_sizei count,
                               const rr_gl_char* const* string,
                               const rr_gl_int* length) {
    unsigned int traits = 0u;
    log_call(EV_SHADER_SOURCE, (int)shader, (int)count);
    if (shader == 0u || shader > MOCK_MAX_SHADERS ||
        !mock_shaders[shader - 1u].alive || !string || !length) {
        mock_protocol_errors++;
        return;
    }
    for (rr_gl_sizei i = 0u; i < count; i++) {
        const rr_gl_char* s = string[i];
        rr_gl_int len = length[i];
        if (s && len > 0 && mock_src_has(s, len, "u_detail")) {
            mock_saw_detail_shader = 1;
        }
        if (s && len > 0 && mock_src_has(s, len, "muv = u_motion")) {
            mock_saw_motion_shader = 1;
        }
        if (s && len > 0 && mock_src_has(s, len, "u_roll")) {
            mock_saw_roll_shader = 1;
        }
        if (!s || len <= 0) continue;
        /* T-115 variant detection from preprocessed shader text. */
        if (mock_src_has(s, len, "u_lens_lut")) {
            traits |= MOCK_TRAIT_OPTICS;
            if (mock_src_has(s, len, "texture2D(u_scene, uv + d)")) {
                traits |= MOCK_TRAIT_OPTICS_CA;
                mock_saw_optics_ca = 1;
            }
            if (mock_src_has(s, len, "vec3 c0 = texture2D(u_scene, uv).rgb;")) {
                traits |= MOCK_TRAIT_OPTICS_NOCA;
                mock_saw_optics_no_ca = 1;
            }
            if (mock_src_has(s, len, "vec2 muv = u_motion.xy * 0.5;")) {
                traits |= MOCK_TRAIT_OPTICS_MOTION;
                if (traits & MOCK_TRAIT_OPTICS_CA) {
                    mock_saw_optics_motion_ca = 1;
                }
                if (traits & MOCK_TRAIT_OPTICS_NOCA) {
                    mock_saw_optics_motion_no_ca = 1;
                }
            }
            /* T-116 visibility prep compile-time branches. */
            if (mock_src_has(s, len, "0.08 * u_vis.x")) {
                traits |= MOCK_TRAIT_OPTICS_VIS_CONTRAST;
            }
            if (mock_src_has(s, len, "0.5 * u_vis.y")) {
                traits |= MOCK_TRAIT_OPTICS_VIS_PRESHARP;
            }
        }
        if (mock_src_has(s, len, "u_feat3")) {
            traits |= MOCK_TRAIT_VTX;
            if (mock_src_has(s, len, "if (u_feat2.z > 0.5)")) {
                traits |= MOCK_TRAIT_VTX_BASE;
                mock_saw_vtx_base = 1;
            } else if (mock_src_has(s, len,
                                    "gl_FragColor = vec4(texture2D(u_scene, v_uv).rgb, 1.0);")) {
                traits |= MOCK_TRAIT_VTX_CLEAN;
                mock_saw_vtx_clean = 1;
            } else if (mock_src_has(s, len,
                                    "u_look.y * dot(vv, vv) * 3.2")) {
                traits |= MOCK_TRAIT_VTX_SPEC | MOCK_TRAIT_VTX_SPEC_VIG;
                mock_saw_vtx_spec = 1;
                mock_saw_vtx_spec_vignette = 1;
                if (mock_src_has(s, len, "u_disp.w * abs(field - par)")) {
                    traits |= MOCK_TRAIT_VTX_SPEC_INTER;
                    mock_saw_vtx_spec_interlace = 1;
                }
                if (mock_src_has(s, len, "pow(1.0 - rgbv")) {
                    traits |= MOCK_TRAIT_VTX_SPEC_AGC;
                    mock_saw_vtx_spec_agc = 1;
                }
            }
        }
        if (mock_src_has(s, len, "u_dither_params") &&
            mock_src_has(s, len, "u_lift")) {
            /* post_grade (T-115 variants and T-118 RR_GRADE_NO_OSD). */
            traits |= MOCK_TRAIT_GRADE;
            if (mock_src_has(s, len, "pow(max(c * u_gain.rgb")) {
                traits |= MOCK_TRAIT_GRADE_NONID;
                mock_saw_grade_nonidentity = 1;
            } else {
                traits |= MOCK_TRAIT_GRADE_ID;
                mock_saw_grade_identity = 1;
            }
            if (mock_src_has(s, len, "sin(gl_FragCoord.y * 6.2831853")) {
                traits |= MOCK_TRAIT_GRADE_SCAN;
                mock_saw_grade_scan = 1;
            }
            if (mock_src_has(s, len,
                             "texture2D(u_dither, gl_FragCoord.xy * 0.125)") ||
                mock_src_has(s, len,
                             "v_uv * u_dither_params.yz + u_osd_params.yz")) {
                traits |= MOCK_TRAIT_GRADE_DITHER;
                mock_saw_grade_dither = 1;
            }
        }
        if (mock_src_has(s, len, "u_scene") &&
            !mock_src_has(s, len, "u_lift") &&
            !mock_src_has(s, len, "u_feat3") &&
            !mock_src_has(s, len, "u_lens_lut")) {
            /* T-118 fused post_final (clean VTX + identity grade). */
            traits |= MOCK_TRAIT_FINAL | MOCK_TRAIT_GRADE_ID;
            mock_saw_grade_identity = 1;
            if (mock_src_has(s, len, "sin(gl_FragCoord.y * 6.2831853")) {
                traits |= MOCK_TRAIT_GRADE_SCAN;
                mock_saw_grade_scan = 1;
            }
            if (mock_src_has(s, len,
                             "v_uv * u_dither_params.yz + u_osd_params.yz")) {
                traits |= MOCK_TRAIT_GRADE_DITHER;
                mock_saw_grade_dither = 1;
            }
        }
    }
    mock_shaders[shader - 1u].traits |= traits;
}

static void mock_compile_shader(rr_gl_uint shader) {
    log_call(EV_COMPILE_SHADER, (int)shader, 0);
    if (shader == 0u || shader > MOCK_MAX_SHADERS ||
        !mock_shaders[shader - 1u].alive) {
        mock_protocol_errors++;
    }
}

static void mock_get_shader_iv(rr_gl_uint shader, rr_gl_enum pname,
                               rr_gl_int* params) {
    log_call(EV_GET_SHADER_IV, (int)shader, (int)pname);
    if (!params) {
        mock_protocol_errors++;
        return;
    }
    if (shader == 0u || shader > MOCK_MAX_SHADERS ||
        !mock_shaders[shader - 1u].alive) {
        mock_protocol_errors++;
        *params = 0;
        return;
    }
    if (pname == RR_GL_COMPILE_STATUS) {
        *params = (rr_gl_int)RR_GL_TRUE;
    } else if (pname == RR_GL_INFO_LOG_LENGTH) {
        *params = 1;
    } else {
        *params = 0;
    }
}

static void mock_get_shader_info_log(rr_gl_uint shader, rr_gl_sizei buf_size,
                                     rr_gl_sizei* length, rr_gl_char* info_log) {
    log_call(EV_GET_SHADER_INFO_LOG, (int)shader, (int)buf_size);
    if (shader == 0u || shader > MOCK_MAX_SHADERS ||
        !mock_shaders[shader - 1u].alive) {
        mock_protocol_errors++;
        return;
    }
    if (info_log && buf_size > 0) info_log[0] = '\0';
    if (length) *length = 0;
}

static void mock_delete_shader(rr_gl_uint shader) {
    log_call(EV_DELETE_SHADER, (int)shader, 0);
    if (shader == 0u || shader > MOCK_MAX_SHADERS ||
        !mock_shaders[shader - 1u].alive) {
        mock_protocol_errors++;
        return;
    }
    mock_shaders[shader - 1u].alive = 0;
    mock_live_shaders--;
}

static rr_gl_uint mock_create_program(void) {
    int i;
    rr_gl_uint id = 0u;
    log_call(EV_CREATE_PROGRAM, 0, 0);
    for (i = 0; i < MOCK_MAX_PROGRAMS; i++) {
        if (!mock_programs[i].alive) {
            mock_programs[i].alive = 1;
            mock_programs[i].attached = 0;
            mock_programs[i].linked = 0;
            mock_programs[i].traits = 0u;
            mock_live_programs++;
            id = (rr_gl_uint)(i + 1);
            break;
        }
    }
    if (id == 0u) mock_protocol_errors++;
    return id;
}

static void mock_attach_shader(rr_gl_uint program, rr_gl_uint shader) {
    log_call(EV_ATTACH_SHADER, (int)program, (int)shader);
    if (program == 0u || program > MOCK_MAX_PROGRAMS ||
        !mock_programs[program - 1u].alive || shader == 0u ||
        shader > MOCK_MAX_SHADERS || !mock_shaders[shader - 1u].alive) {
        mock_protocol_errors++;
        return;
    }
    mock_programs[program - 1u].attached++;
    mock_programs[program - 1u].traits |= mock_shaders[shader - 1u].traits;
}

static void mock_bind_attrib_location(rr_gl_uint program, rr_gl_uint index,
                                      const rr_gl_char* name) {
    log_call(EV_BIND_ATTRIB, (int)program, (int)index);
    if (program == 0u || program > MOCK_MAX_PROGRAMS ||
        !mock_programs[program - 1u].alive || !name || index >= 8u) {
        mock_protocol_errors++;
    }
}

static void mock_link_program(rr_gl_uint program) {
    log_call(EV_LINK_PROGRAM, (int)program, 0);
    if (program == 0u || program > MOCK_MAX_PROGRAMS ||
        !mock_programs[program - 1u].alive) {
        mock_protocol_errors++;
        return;
    }
    if (mock_programs[program - 1u].attached != 2) {
        mock_protocol_errors++;
        return;
    }
    mock_programs[program - 1u].linked = 1;
}

static void mock_get_program_iv(rr_gl_uint program, rr_gl_enum pname,
                                rr_gl_int* params) {
    log_call(EV_GET_PROGRAM_IV, (int)program, (int)pname);
    if (!params) {
        mock_protocol_errors++;
        return;
    }
    if (program == 0u || program > MOCK_MAX_PROGRAMS ||
        !mock_programs[program - 1u].alive) {
        mock_protocol_errors++;
        *params = 0;
        return;
    }
    if (pname == RR_GL_LINK_STATUS) {
        *params = mock_programs[program - 1u].linked ? (rr_gl_int)RR_GL_TRUE
                                                     : (rr_gl_int)RR_GL_FALSE;
    } else if (pname == RR_GL_INFO_LOG_LENGTH) {
        *params = 1;
    } else {
        *params = 0;
    }
}

static void mock_get_program_info_log(rr_gl_uint program, rr_gl_sizei buf_size,
                                      rr_gl_sizei* length,
                                      rr_gl_char* info_log) {
    log_call(EV_GET_PROGRAM_INFO_LOG, (int)program, (int)buf_size);
    if (program == 0u || program > MOCK_MAX_PROGRAMS ||
        !mock_programs[program - 1u].alive) {
        mock_protocol_errors++;
        return;
    }
    if (info_log && buf_size > 0) info_log[0] = '\0';
    if (length) *length = 0;
}

static void mock_use_program(rr_gl_uint program) {
    log_call(EV_USE_PROGRAM, (int)program, 0);
    if (program != 0u && (program > MOCK_MAX_PROGRAMS ||
                          !mock_programs[program - 1u].alive)) {
        mock_protocol_errors++;
        return;
    }
    mock_cur_program = (int)program;
    if (program != 0u) {
        unsigned int t = mock_programs[program - 1u].traits;
        if (t & MOCK_TRAIT_OPTICS) mock_last_optics_traits = t;
        if (t & MOCK_TRAIT_VTX) mock_last_vtx_traits = t;
        if (t & MOCK_TRAIT_GRADE) mock_last_grade_traits = t;
        if (t & MOCK_TRAIT_FINAL) mock_last_final_traits = t;
    }
}

static void mock_delete_program(rr_gl_uint program) {
    log_call(EV_DELETE_PROGRAM, (int)program, 0);
    if (program == 0u || program > MOCK_MAX_PROGRAMS ||
        !mock_programs[program - 1u].alive) {
        mock_protocol_errors++;
        return;
    }
    if (mock_cur_program == (int)program) mock_cur_program = 0;
    mock_programs[program - 1u].alive = 0;
    mock_live_programs--;
}

static int mock_loc_of(const char* name) {
    const unsigned char* p = (const unsigned char*)name;
    int h = 17;
    /* T-083: keep u_motion distinct from u_feat2 (both hash to 75). */
    if (name && strcmp(name, "u_motion") == 0) return 250;
    /* T-116: keep u_vis distinct from all other uniform locations. */
    if (name && strcmp(name, "u_vis") == 0) return 249;
    while (*p) {
        h = (h * 31 + (int)*p) % 251;
        p++;
    }
    return h + 1;
}

static rr_gl_int mock_get_uniform_location(rr_gl_uint program,
                                           const rr_gl_char* name) {
    log_call(EV_GET_UNIFORM_LOCATION, (int)program, 0);
    if (program == 0u || program > MOCK_MAX_PROGRAMS ||
        !mock_programs[program - 1u].alive || !name) {
        mock_protocol_errors++;
        return -1;
    }
    return (rr_gl_int)mock_loc_of(name);
}

/* ---- state mocks ---- */

static void mock_enable(rr_gl_enum cap) {
    log_call(EV_ENABLE, (int)cap, 0);
    if (cap == RR_GL_DEPTH_TEST) {
        mock_depth_test = 1;
    } else if (cap == RR_GL_CULL_FACE) {
        mock_cull = 1;
    } else if (cap == RR_GL_BLEND) {
        mock_blend = 1;
    } else {
        mock_protocol_errors++;
    }
}

static void mock_disable(rr_gl_enum cap) {
    log_call(EV_DISABLE, (int)cap, 0);
    if (cap == RR_GL_DEPTH_TEST) {
        mock_depth_test = 0;
    } else if (cap == RR_GL_CULL_FACE) {
        mock_cull = 0;
    } else if (cap == RR_GL_BLEND) {
        mock_blend = 0;
    } else {
        mock_protocol_errors++;
    }
}

static void mock_viewport(rr_gl_int x, rr_gl_int y, rr_gl_int w, rr_gl_int h) {
    log_call(EV_VIEWPORT, (int)w, (int)h);
    if (w <= 0 || h <= 0) mock_protocol_errors++;
    mock_vp_x = (int)x;
    mock_vp_y = (int)y;
    mock_vp_w = (int)w;
    mock_vp_h = (int)h;
}

static void mock_clear_color(rr_gl_float r, rr_gl_float g, rr_gl_float b,
                             rr_gl_float a) {
    log_call(EV_CLEAR_COLOR, 0, 0);
    mock_cc[0] = r;
    mock_cc[1] = g;
    mock_cc[2] = b;
    mock_cc[3] = a;
}

static void mock_clear_depth(rr_gl_float depth) {
    log_call(EV_CLEAR_DEPTH, 0, 0);
    mock_cd = depth;
}

static void mock_clear(rr_gl_bitfield mask) {
    log_call(EV_CLEAR, (int)mask, 0);
}

static void mock_depth_func(rr_gl_enum func) {
    log_call(EV_DEPTH_FUNC, (int)func, 0);
    mock_depth_func_val = (int)func;
}

static void mock_depth_mask(rr_gl_boolean flag) {
    log_call(EV_DEPTH_MASK, (int)flag, 0);
    mock_depth_mask_val = (int)flag;
}

static void mock_cull_face(rr_gl_enum mode) {
    log_call(EV_CULL_FACE, (int)mode, 0);
    mock_cull_face_val = (int)mode;
}

static void mock_front_face(rr_gl_enum mode) {
    log_call(EV_FRONT_FACE, (int)mode, 0);
    mock_front_face_val = (int)mode;
}

static void mock_blend_func(rr_gl_enum sfactor, rr_gl_enum dfactor) {
    log_call(EV_BLEND_FUNC, (int)sfactor, (int)dfactor);
    mock_blend_sf = (int)sfactor;
    mock_blend_df = (int)dfactor;
}

static void mock_color_mask(rr_gl_boolean r, rr_gl_boolean g, rr_gl_boolean b,
                            rr_gl_boolean a) {
    log_call(EV_COLOR_MASK, 0, 0);
    mock_cmask[0] = (int)r;
    mock_cmask[1] = (int)g;
    mock_cmask[2] = (int)b;
    mock_cmask[3] = (int)a;
}

static void mock_pixel_storei(rr_gl_enum pname, rr_gl_int param) {
    log_call(EV_PIXEL_STOREI, (int)pname, (int)param);
    mock_pixel_store_pname = (int)pname;
    mock_pixel_store_param = (int)param;
    mock_pixel_store_calls++;
}

static void mock_read_pixels(rr_gl_int x, rr_gl_int y, rr_gl_int w,
                             rr_gl_int h, rr_gl_enum format, rr_gl_enum type,
                             void* pixels) {
    int row;
    int col;
    unsigned char* out = (unsigned char*)pixels;
    log_call(EV_READ_PIXELS, (int)w, (int)h);
    mock_read_pixels_calls++;
    mock_read_pixels_last_x = (int)x;
    mock_read_pixels_last_y = (int)y;
    mock_read_pixels_last_w = (int)w;
    mock_read_pixels_last_h = (int)h;
    mock_read_pixels_fbo = mock_cur_fbo;
    if (w <= 0 || h <= 0 || !pixels || x < 0 || y < 0 ||
        format != RR_GL_RGBA || type != RR_GL_UNSIGNED_BYTE) {
        mock_protocol_errors++;
        return;
    }
    if (mock_cur_fbo != 0) {
        if (mock_cur_fbo < 0 || mock_cur_fbo > MOCK_MAX_FBO ||
            !mock_fbos[mock_cur_fbo - 1].alive) {
            mock_protocol_errors++;
            return;
        }
        {
            int ctex = mock_fbos[mock_cur_fbo - 1].color_tex;
            if (ctex <= 0 || ctex > MOCK_MAX_TEX ||
                !mock_textures[ctex - 1].alive ||
                x + w > mock_textures[ctex - 1].width ||
                y + h > mock_textures[ctex - 1].height) {
                mock_protocol_errors++;
                return;
            }
        }
    }
    /* Deterministic pixel pattern keyed by GL (bottom-up) coordinates. */
    for (row = 0; row < h; row++) {
        for (col = 0; col < w; col++) {
            int gx = (int)x + col;
            int gy = (int)y + row;
            unsigned char* p = out + ((size_t)row * (size_t)w + (size_t)col) * 4u;
            p[0] = (unsigned char)((gx + 11) & 0xFF);
            p[1] = (unsigned char)((gy + 29) & 0xFF);
            p[2] = (unsigned char)((gx * 3 + gy * 5 + 7) & 0xFF);
            p[3] = 200u;
        }
    }
}

static rr_gl_enum mock_get_error(void) {
    log_call(EV_GET_ERROR, (int)mock_error_code, 0);
    return mock_error_code;
}

/* ---- texture / FBO mocks ---- */

static void mock_gen_textures(rr_gl_sizei n, rr_gl_uint* textures) {
    rr_gl_sizei i;
    log_call(EV_GEN_TEXTURES, (int)n, 0);
    if (!textures || n <= 0 || n > MOCK_MAX_TEX) {
        mock_protocol_errors++;
        return;
    }
    for (i = 0; i < n; i++) {
        int j;
        rr_gl_uint id = 0u;
        if (mock_fail_gen_tex) {
            textures[i] = 0u;
            continue;
        }
        for (j = 0; j < MOCK_MAX_TEX; j++) {
            if (!mock_textures[j].alive) {
                memset(&mock_textures[j], 0, sizeof(mock_textures[j]));
                mock_textures[j].alive = 1;
                mock_live_tex++;
                id = (rr_gl_uint)(j + 1);
                break;
            }
        }
        if (id == 0u) mock_protocol_errors++;
        textures[i] = id;
    }
}

static void mock_bind_texture(rr_gl_enum target, rr_gl_uint texture) {
    log_call(EV_BIND_TEXTURE, (int)target, (int)texture);
    if (target != RR_GL_TEXTURE_2D) {
        mock_protocol_errors++;
        return;
    }
    if (texture != 0u && (texture > MOCK_MAX_TEX ||
                          !mock_textures[texture - 1u].alive)) {
        mock_protocol_errors++;
        return;
    }
    mock_cur_tex = (int)texture;
    if (mock_active_unit >= (int)RR_GL_TEXTURE0 &&
        mock_active_unit < (int)RR_GL_TEXTURE0 + MOCK_MAX_TEX_UNITS) {
        mock_bound_tex_units[mock_active_unit - (int)RR_GL_TEXTURE0] =
            (int)texture;
    } else {
        mock_protocol_errors++;
    }
}

static void mock_tex_image2d(rr_gl_enum target, rr_gl_int level,
                             rr_gl_int internalformat, rr_gl_sizei width,
                             rr_gl_sizei height, rr_gl_int border,
                             rr_gl_enum format, rr_gl_enum type,
                             const void* pixels) {
    mock_tex* t;
    log_call(EV_TEX_IMAGE2D, (int)width, (int)height);
    if (target != RR_GL_TEXTURE_2D || mock_cur_tex <= 0 ||
        mock_cur_tex > MOCK_MAX_TEX || !mock_textures[mock_cur_tex - 1].alive) {
        mock_protocol_errors++;
        return;
    }
    if (level < 0 || level >= MOCK_MAX_MIPS || border != 0 || width <= 0 ||
        height <= 0) {
        mock_protocol_errors++;
        return;
    }
    t = &mock_textures[mock_cur_tex - 1];
    t->level = (int)level;
    t->border = (int)border;
    t->internalformat = (int)internalformat;
    t->width = (int)width;
    t->height = (int)height;
    t->format = (int)format;
    t->type = (int)type;
    t->pixels_null = (pixels == NULL);
    t->level_width[level] = (int)width;
    t->level_height[level] = (int)height;
    t->level_sample_len[level] = 0;
    if (pixels) {
        memcpy(t->level_sample[level], pixels, 8);
        if (width >= 8 && height > 7) {
            memcpy(t->row7_sample,
                   (const unsigned char*)pixels + (size_t)7u * (size_t)width,
                   8u);
        }
        t->level_sample_len[level] = 8;
    }
    t->levels_seen |= (1 << (int)level);
    if ((int)level > t->max_level) t->max_level = (int)level;
}

static void mock_compressed_tex_image2d(rr_gl_enum target, rr_gl_int level,
                                        rr_gl_enum internalformat,
                                        rr_gl_sizei width, rr_gl_sizei height,
                                        rr_gl_int border,
                                        rr_gl_sizei image_size,
                                        const void* data) {
    mock_tex* t;
    log_call(EV_COMPRESSED_TEX_IMAGE2D, (int)width, (int)height);
    if (target != RR_GL_TEXTURE_2D || mock_cur_tex <= 0 ||
        mock_cur_tex > MOCK_MAX_TEX || !mock_textures[mock_cur_tex - 1].alive) {
        mock_protocol_errors++;
        return;
    }
    if (level < 0 || level >= MOCK_MAX_MIPS || border != 0 || width <= 0 ||
        height <= 0 || image_size <= 0 || !data) {
        mock_protocol_errors++;
        return;
    }
    t = &mock_textures[mock_cur_tex - 1];
    t->level = (int)level;
    t->border = (int)border;
    t->internalformat = (int)internalformat;
    t->width = (int)width;
    t->height = (int)height;
    t->pixels_null = 0;
    t->compressed = 1;
    t->level_width[level] = (int)width;
    t->level_height[level] = (int)height;
    t->level_size[level] = (int)image_size;
    t->levels_seen |= (1 << (int)level);
    if ((int)level > t->max_level) t->max_level = (int)level;
}

static void mock_tex_parameteri(rr_gl_enum target, rr_gl_enum pname,
                                rr_gl_int param) {
    mock_tex* t;
    log_call(EV_TEX_PARAMETERI, (int)pname, (int)param);
    if (target != RR_GL_TEXTURE_2D || mock_cur_tex <= 0 ||
        mock_cur_tex > MOCK_MAX_TEX || !mock_textures[mock_cur_tex - 1].alive) {
        mock_protocol_errors++;
        return;
    }
    t = &mock_textures[mock_cur_tex - 1];
    if (pname == RR_GL_TEXTURE_MIN_FILTER) {
        t->min_filter = (int)param;
    } else if (pname == RR_GL_TEXTURE_MAG_FILTER) {
        t->mag_filter = (int)param;
    } else if (pname == RR_GL_TEXTURE_WRAP_S) {
        t->wrap_s = (int)param;
    } else if (pname == RR_GL_TEXTURE_WRAP_T) {
        t->wrap_t = (int)param;
    } else {
        mock_protocol_errors++;
        return;
    }
    t->params_set++;
}

static void mock_delete_textures(rr_gl_sizei n, const rr_gl_uint* textures) {
    rr_gl_sizei i;
    log_call(EV_DELETE_TEXTURES, (int)n, 0);
    if (!textures || n <= 0 || n > MOCK_MAX_TEX) {
        mock_protocol_errors++;
        return;
    }
    for (i = 0; i < n; i++) {
        rr_gl_uint id = textures[i];
        if (id == 0u || id > MOCK_MAX_TEX || !mock_textures[id - 1u].alive) {
            mock_protocol_errors++;
            continue;
        }
        mock_textures[id - 1u].alive = 0;
        mock_live_tex--;
        if (mock_cur_tex == (int)id) mock_cur_tex = 0;
    }
}

static void mock_gen_framebuffers(rr_gl_sizei n, rr_gl_uint* framebuffers) {
    rr_gl_sizei i;
    log_call(EV_GEN_FRAMEBUFFERS, (int)n, 0);
    if (!framebuffers || n <= 0 || n > MOCK_MAX_FBO) {
        mock_protocol_errors++;
        return;
    }
    for (i = 0; i < n; i++) {
        int j;
        rr_gl_uint id = 0u;
        if (mock_fail_gen_fbo) {
            framebuffers[i] = 0u;
            continue;
        }
        for (j = 0; j < MOCK_MAX_FBO; j++) {
            if (!mock_fbos[j].alive) {
                memset(&mock_fbos[j], 0, sizeof(mock_fbos[j]));
                mock_fbos[j].alive = 1;
                mock_live_fbo++;
                id = (rr_gl_uint)(j + 1);
                break;
            }
        }
        if (id == 0u) mock_protocol_errors++;
        framebuffers[i] = id;
    }
}

static void mock_bind_framebuffer(rr_gl_enum target, rr_gl_uint framebuffer) {
    log_call(EV_BIND_FRAMEBUFFER, (int)target, (int)framebuffer);
    if (target != RR_GL_FRAMEBUFFER && target != RR_GL_READ_FRAMEBUFFER &&
        target != RR_GL_DRAW_FRAMEBUFFER) {
        mock_protocol_errors++;
        return;
    }
    if (framebuffer != 0u && (framebuffer > MOCK_MAX_FBO ||
                              !mock_fbos[framebuffer - 1u].alive)) {
        mock_protocol_errors++;
        return;
    }
    if (target == RR_GL_FRAMEBUFFER) {
        mock_cur_fbo = (int)framebuffer;
        mock_read_fbo = (int)framebuffer;
        mock_draw_fbo = (int)framebuffer;
    } else if (target == RR_GL_READ_FRAMEBUFFER) {
        mock_read_fbo = (int)framebuffer;
    } else {
        mock_draw_fbo = (int)framebuffer;
    }
}

#ifndef __EMSCRIPTEN__
static void mock_blit_framebuffer(rr_gl_int src_x0, rr_gl_int src_y0,
                                  rr_gl_int src_x1, rr_gl_int src_y1,
                                  rr_gl_int dst_x0, rr_gl_int dst_y0,
                                  rr_gl_int dst_x1, rr_gl_int dst_y1,
                                  rr_gl_bitfield mask, rr_gl_enum filter) {
    log_call(EV_BLIT_FRAMEBUFFER, (int)mask, (int)filter);
    mock_blit_calls++;
    mock_blit_read_fbo = mock_read_fbo;
    mock_blit_draw_fbo = mock_draw_fbo;
    mock_blit_src[0] = (int)src_x0;
    mock_blit_src[1] = (int)src_y0;
    mock_blit_src[2] = (int)src_x1;
    mock_blit_src[3] = (int)src_y1;
    mock_blit_dst[0] = (int)dst_x0;
    mock_blit_dst[1] = (int)dst_y0;
    mock_blit_dst[2] = (int)dst_x1;
    mock_blit_dst[3] = (int)dst_y1;
    mock_blit_mask = (int)mask;
    mock_blit_filter = (int)filter;
    if (mask != (rr_gl_bitfield)RR_GL_COLOR_BUFFER_BIT ||
        filter != (rr_gl_enum)RR_GL_LINEAR) {
        mock_protocol_errors++;
    }
}
#endif

static void mock_framebuffer_texture2d(rr_gl_enum target,
                                       rr_gl_enum attachment,
                                       rr_gl_enum textarget,
                                       rr_gl_uint texture, rr_gl_int level) {
    mock_fbo* f;
    log_call(EV_FRAMEBUFFER_TEXTURE2D, (int)attachment, (int)texture);
    if (target != RR_GL_FRAMEBUFFER || mock_cur_fbo <= 0 ||
        mock_cur_fbo > MOCK_MAX_FBO || !mock_fbos[mock_cur_fbo - 1].alive ||
        textarget != RR_GL_TEXTURE_2D || level != 0 || texture == 0u ||
        texture > MOCK_MAX_TEX || !mock_textures[texture - 1u].alive) {
        mock_protocol_errors++;
        return;
    }
    f = &mock_fbos[mock_cur_fbo - 1];
    if (attachment == RR_GL_COLOR_ATTACHMENT0) {
        if (f->color_tex != 0) mock_protocol_errors++;
        f->color_tex = (int)texture;
    } else if (attachment == RR_GL_DEPTH_ATTACHMENT) {
        if (f->depth_tex != 0) mock_protocol_errors++;
        f->depth_tex = (int)texture;
    } else {
        mock_protocol_errors++;
    }
}

static rr_gl_enum mock_check_framebuffer_status(rr_gl_enum target) {
    int call_index;
    rr_gl_enum result = (rr_gl_enum)RR_GL_FRAMEBUFFER_COMPLETE;
    log_call(EV_CHECK_FBO_STATUS, (int)target, 0);
    call_index = mock_calls[EV_CHECK_FBO_STATUS];
    if (target != RR_GL_FRAMEBUFFER || mock_cur_fbo <= 0 ||
        mock_cur_fbo > MOCK_MAX_FBO || !mock_fbos[mock_cur_fbo - 1].alive) {
        mock_protocol_errors++;
        return 0u;
    }
    if (mock_fail_status_at > 0 && call_index == mock_fail_status_at) {
        result = 0x8CD6u; /* GL_FRAMEBUFFER_INCOMPLETE_ATTACHMENT */
    }
    return result;
}

static void mock_delete_framebuffers(rr_gl_sizei n,
                                     const rr_gl_uint* framebuffers) {
    rr_gl_sizei i;
    log_call(EV_DELETE_FRAMEBUFFERS, (int)n, 0);
    if (!framebuffers || n <= 0 || n > MOCK_MAX_FBO) {
        mock_protocol_errors++;
        return;
    }
    for (i = 0; i < n; i++) {
        rr_gl_uint id = framebuffers[i];
        if (id == 0u || id > MOCK_MAX_FBO || !mock_fbos[id - 1u].alive) {
            mock_protocol_errors++;
            continue;
        }
        mock_fbos[id - 1u].alive = 0;
        mock_live_fbo--;
        if (mock_cur_fbo == (int)id) mock_cur_fbo = 0;
    }
}

/* ---- buffer mocks (unused by slice 1, required to be complete) ---- */

static void mock_gen_buffers(rr_gl_sizei n, rr_gl_uint* buffers) {
    rr_gl_sizei i;
    log_call(EV_GEN_BUFFERS, (int)n, 0);
    if (!buffers || n <= 0 || n > MOCK_MAX_BUF) {
        mock_protocol_errors++;
        return;
    }
    for (i = 0; i < n; i++) {
        int j;
        rr_gl_uint id = 0u;
        if (mock_fail_gen_buf) {
            buffers[i] = 0u;
            continue;
        }
        for (j = 0; j < MOCK_MAX_BUF; j++) {
            if (!mock_buffers[j].alive) {
                memset(&mock_buffers[j], 0, sizeof(mock_buffers[j]));
                mock_buffers[j].alive = 1;
                mock_live_buf++;
                id = (rr_gl_uint)(j + 1);
                break;
            }
        }
        if (id == 0u) mock_protocol_errors++;
        buffers[i] = id;
    }
}

static void mock_bind_buffer(rr_gl_enum target, rr_gl_uint buffer) {
    log_call(EV_BIND_BUFFER, (int)target, (int)buffer);
    if (target != RR_GL_ARRAY_BUFFER &&
        target != RR_GL_ELEMENT_ARRAY_BUFFER) {
        mock_protocol_errors++;
        return;
    }
    if (buffer != 0u && (buffer > MOCK_MAX_BUF ||
                         !mock_buffers[buffer - 1u].alive)) {
        mock_protocol_errors++;
        return;
    }
    mock_cur_buf = (int)buffer;
    if (target == RR_GL_ARRAY_BUFFER) {
        mock_bound_vbo = (int)buffer;
    } else {
        mock_bound_ibo = (int)buffer;
    }
}

static void mock_buffer_data(rr_gl_enum target, rr_gl_sizeiptr size,
                             const void* data, rr_gl_enum usage) {
    int bound = (target == RR_GL_ARRAY_BUFFER) ? mock_bound_vbo : mock_bound_ibo;
    log_call(EV_BUFFER_DATA, (int)size, (int)usage);
    if ((target != RR_GL_ARRAY_BUFFER &&
         target != RR_GL_ELEMENT_ARRAY_BUFFER) ||
        bound <= 0 || bound > MOCK_MAX_BUF ||
        !mock_buffers[bound - 1].alive || size < 0 ||
        (usage != RR_GL_STATIC_DRAW && usage != RR_GL_DYNAMIC_DRAW)) {
        mock_protocol_errors++;
        return;
    }
    mock_buffers[bound - 1].target = (int)target;
    mock_buffers[bound - 1].size = (int)size;
    mock_buffers[bound - 1].data_nonnull = (data != NULL);
    if (target == RR_GL_ARRAY_BUFFER) {
        mock_cap_array_size = 0;
        if (data && size > 0 && size <= MOCK_MAX_ARRAY_CAPTURE) {
            memcpy(mock_cap_array, data, (size_t)size);
            mock_cap_array_size = (int)size;
        }
    } else {
        if (data && size > 0 && size <= MOCK_MAX_INDEX_CAPTURE) {
            memcpy(mock_cap_index, data, (size_t)size);
            mock_cap_index_size = (int)size;
        }
    }
}

static void mock_delete_buffers(rr_gl_sizei n, const rr_gl_uint* buffers) {
    rr_gl_sizei i;
    log_call(EV_DELETE_BUFFERS, (int)n, 0);
    if (!buffers || n <= 0 || n > MOCK_MAX_BUF) {
        mock_protocol_errors++;
        return;
    }
    for (i = 0; i < n; i++) {
        rr_gl_uint id = buffers[i];
        if (id == 0u || id > MOCK_MAX_BUF || !mock_buffers[id - 1u].alive) {
            mock_protocol_errors++;
            continue;
        }
        mock_buffers[id - 1u].alive = 0;
        mock_live_buf--;
        if (mock_cur_buf == (int)id) mock_cur_buf = 0;
        if (mock_bound_vbo == (int)id) mock_bound_vbo = 0;
        if (mock_bound_ibo == (int)id) mock_bound_ibo = 0;
    }
}

/* ---- query mocks ---- */

static const rr_gl_char* mock_get_string(rr_gl_enum name) {
    log_call(EV_GET_STRING, (int)name, 0);
    switch (name) {
        case RR_GL_VENDOR: return "Mock Vendor";
        case RR_GL_RENDERER: return mock_renderer;
        case RR_GL_VERSION: return mock_version;
        case RR_GL_EXTENSIONS: return mock_extensions;
        case RR_GL_SHADING_LANGUAGE_VERSION: return mock_glsl;
        default:
            mock_protocol_errors++;
            return NULL;
    }
}

static void mock_get_integer(rr_gl_enum pname, rr_gl_int* data) {
    rr_gl_int v = 0;
    int i;
    log_call(EV_GET_INTEGER, (int)pname, 0);
    if (!data) {
        mock_protocol_errors++;
        return;
    }
    if (pname == (rr_gl_enum)mock_num_override_pname &&
        mock_num_override_active) {
        v = (rr_gl_int)mock_num_override_value;
    } else {
        int found = 0;
        for (i = 0; i < mock_override_count; i++) {
            if (mock_override_pname[i] == (int)pname) {
                v = (rr_gl_int)mock_override_value[i];
                found = 1;
                break;
            }
        }
        if (!found) {
            switch (pname) {
                case RR_GL_MAX_TEXTURE_SIZE: v = 8192; break;
                case RR_GL_MAX_TEXTURE_IMAGE_UNITS: v = 16; break;
                case RR_GL_MAX_VERTEX_ATTRIBS: v = 16; break;
                case RR_GL_MAX_VARYING_FLOATS: v = 32; break;
                case RR_GL_MAX_VERTEX_UNIFORM_COMPONENTS: v = 512; break;
                case RR_GL_MAX_FRAGMENT_UNIFORM_COMPONENTS: v = 512; break;
                case RR_GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT: v = 16; break;
                default:
                    mock_protocol_errors++;
                    v = 0;
                    break;
            }
        }
    }
    *data = v;
}

/* ---- T-031 draw/uniform/attribute mocks ---- */

static int mock_uniform_ok(int loc) {
    if (loc < 0 || mock_cur_program <= 0 ||
        mock_cur_program > MOCK_MAX_PROGRAMS ||
        !mock_programs[mock_cur_program - 1].alive) {
        mock_protocol_errors++;
        return 0;
    }
    return 1;
}

static void mock_active_texture(rr_gl_enum texture) {
    log_call(EV_ACTIVE_TEXTURE, (int)texture, 0);
    if (texture < RR_GL_TEXTURE0 ||
        texture >= RR_GL_TEXTURE0 + MOCK_MAX_TEX_UNITS) {
        mock_protocol_errors++;
        return;
    }
    mock_active_unit = (int)texture;
}

static void mock_vertex_attrib_pointer(rr_gl_uint index, rr_gl_int size,
                                       rr_gl_enum type,
                                       rr_gl_boolean normalized,
                                       rr_gl_sizei stride,
                                       const void* pointer) {
    log_call(EV_VERTEX_ATTRIB_POINTER, (int)index, (int)size);
    if (index >= MOCK_MAX_ATTRIBS || size < 1 || size > 4 ||
        (type != RR_GL_FLOAT && type != RR_GL_BYTE &&
         type != RR_GL_UNSIGNED_BYTE) ||
        (normalized != RR_GL_FALSE && normalized != RR_GL_TRUE) ||
        stride < 0) {
        mock_protocol_errors++;
        return;
    }
    mock_attrib_size[index] = (int)size;
    mock_attrib_type[index] = (int)type;
    mock_attrib_norm[index] = (int)normalized;
    mock_attrib_stride[index] = (int)stride;
    mock_attrib_offset[index] = (int)(uintptr_t)pointer;
#ifndef __EMSCRIPTEN__
    /* D-22 / T-037 canonical layouts:
     *   RR_VF_WORLD slot 4 = ca u8 at offset 15 (size 1, normalized ubyte)
     *   RR_VF_PROP  a_uv0 at offset 20 (after pos/nrm/color) */
    if (index == 4u && size == 1 && type == RR_GL_UNSIGNED_BYTE &&
        normalized == RR_GL_TRUE && stride == 32 &&
        (uintptr_t)pointer == 15u) {
        mock_saw_world_ca_attrib = 1;
    }
    if (index == 2u && size == 2 && type == RR_GL_FLOAT &&
        normalized == RR_GL_FALSE && stride == 32 &&
        (uintptr_t)pointer == 20u) {
        mock_saw_prop_uv_attrib = 1;
    }
#endif
}

static void mock_enable_vertex_attrib_array(rr_gl_uint index) {
    log_call(EV_ENABLE_ATTRIB, (int)index, 0);
    if (index >= MOCK_MAX_ATTRIBS) {
        mock_protocol_errors++;
        return;
    }
    mock_attrib_enabled[index] = 1;
}

static void mock_disable_vertex_attrib_array(rr_gl_uint index) {
    log_call(EV_DISABLE_ATTRIB, (int)index, 0);
    if (index >= MOCK_MAX_ATTRIBS) {
        mock_protocol_errors++;
        return;
    }
    mock_attrib_enabled[index] = 0;
}

static void mock_draw_elements(rr_gl_enum mode, rr_gl_sizei count,
                               rr_gl_enum type, const void* indices) {
    int offset = (int)(uintptr_t)indices;
    log_call(EV_DRAW_ELEMENTS, (int)count, offset);
    if (mode != RR_GL_TRIANGLES || type != RR_GL_UNSIGNED_SHORT || count <= 0 ||
        !mock_attrib_enabled[0] || mock_bound_ibo <= 0 ||
        mock_bound_ibo > MOCK_MAX_BUF ||
        !mock_buffers[mock_bound_ibo - 1].alive || offset < 0 ||
        (offset & 1) != 0 ||
        (int64_t)offset + (int64_t)count * 2 >
            (int64_t)mock_buffers[mock_bound_ibo - 1].size) {
        mock_protocol_errors++;
        return;
    }
    if (mock_draw_count >= MOCK_MAX_DRAWS) {
        mock_protocol_errors++;
        return;
    }
    mock_draws[mock_draw_count].kind = 0;
    mock_draws[mock_draw_count].count = (int)count;
    mock_draws[mock_draw_count].vbo = mock_bound_vbo;
    mock_draws[mock_draw_count].ibo = mock_bound_ibo;
    mock_draws[mock_draw_count].offset = offset;
    mock_draws[mock_draw_count].first = 0;
    mock_draws[mock_draw_count].fbo = mock_cur_fbo;
    mock_draws[mock_draw_count].vp_x = mock_vp_x;
    mock_draws[mock_draw_count].vp_y = mock_vp_y;
    mock_draws[mock_draw_count].vp_w = mock_vp_w;
    mock_draws[mock_draw_count].vp_h = mock_vp_h;
    mock_draws[mock_draw_count].program = mock_cur_program;
    mock_draw_count++;
}

static void mock_draw_arrays(rr_gl_enum mode, rr_gl_int first,
                             rr_gl_sizei count) {
    log_call(EV_DRAW_ARRAYS, (int)count, (int)first);
    if (first < 0 || count <= 0 || !mock_attrib_enabled[0] ||
        !(mode == RR_GL_TRIANGLES || mode == RR_GL_LINES) ||
        ((mode == RR_GL_TRIANGLES && (count % 3) != 0) ||
         (mode == RR_GL_LINES && (count % 2) != 0))) {
        mock_protocol_errors++;
        return;
    }
    if (mock_draw_count >= MOCK_MAX_DRAWS) {
        mock_protocol_errors++;
        return;
    }
    mock_draws[mock_draw_count].kind = (mode == RR_GL_LINES) ? 2 : 1;
    mock_draws[mock_draw_count].count = (int)count;
    mock_draws[mock_draw_count].vbo = mock_bound_vbo;
    mock_draws[mock_draw_count].ibo = 0;
    mock_draws[mock_draw_count].offset = 0;
    mock_draws[mock_draw_count].first = (int)first;
    mock_draws[mock_draw_count].fbo = mock_cur_fbo;
    mock_draws[mock_draw_count].vp_x = mock_vp_x;
    mock_draws[mock_draw_count].vp_y = mock_vp_y;
    mock_draws[mock_draw_count].vp_w = mock_vp_w;
    mock_draws[mock_draw_count].vp_h = mock_vp_h;
    mock_draws[mock_draw_count].program = mock_cur_program;
    mock_draw_count++;
    if (mode == RR_GL_LINES) mock_saw_lines_draw = 1;
}

static void mock_uniform1i(rr_gl_int location, rr_gl_int v0) {
    log_call(EV_UNIFORM1I, (int)location, (int)v0);
    if (!mock_uniform_ok((int)location)) return;
    mock_last_u1i = (int)v0;
}

static void mock_uniform1f(rr_gl_int location, rr_gl_float v0) {
    log_call(EV_UNIFORM1F, (int)location, (int)v0);
    (void)mock_uniform_ok((int)location);
}

static void mock_uniform2f(rr_gl_int location, rr_gl_float v0,
                           rr_gl_float v1) {
    log_call(EV_UNIFORM2F, (int)location, (int)v0);
    (void)v1;
    (void)mock_uniform_ok((int)location);
}

static void mock_uniform3f(rr_gl_int location, rr_gl_float v0,
                           rr_gl_float v1, rr_gl_float v2) {
    log_call(EV_UNIFORM3F, (int)location, (int)v0);
    (void)v1;
    (void)v2;
    (void)mock_uniform_ok((int)location);
}

static void mock_uniform4f(rr_gl_int location, rr_gl_float v0,
                           rr_gl_float v1, rr_gl_float v2, rr_gl_float v3) {
    log_call(EV_UNIFORM4F, (int)location, (int)v0);
    if (!mock_uniform_ok((int)location)) return;
    mock_last_u4[0] = v0;
    mock_last_u4[1] = v1;
    mock_last_u4[2] = v2;
    mock_last_u4[3] = v3;
    if (location > 0 && location < 256) {
        mock_u4_by_loc[(int)location][0] = v0;
        mock_u4_by_loc[(int)location][1] = v1;
        mock_u4_by_loc[(int)location][2] = v2;
        mock_u4_by_loc[(int)location][3] = v3;
        mock_u4_seen[(int)location] = 1;
    }
}

static void mock_uniform1fv(rr_gl_int location, rr_gl_sizei count,
                            const rr_gl_float* value) {
    log_call(EV_UNIFORM1FV, (int)location, (int)count);
    if (!mock_uniform_ok((int)location) || count <= 0 || !value) {
        mock_protocol_errors++;
    }
}

static void mock_uniform2fv(rr_gl_int location, rr_gl_sizei count,
                            const rr_gl_float* value) {
    log_call(EV_UNIFORM2FV, (int)location, (int)count);
    if (!mock_uniform_ok((int)location) || count <= 0 || !value) {
        mock_protocol_errors++;
    }
}

static void mock_uniform3fv(rr_gl_int location, rr_gl_sizei count,
                            const rr_gl_float* value) {
    log_call(EV_UNIFORM3FV, (int)location, (int)count);
    if (!mock_uniform_ok((int)location) || count <= 0 || !value) {
        mock_protocol_errors++;
    }
}

static void mock_uniform4fv(rr_gl_int location, rr_gl_sizei count,
                            const rr_gl_float* value) {
    log_call(EV_UNIFORM4FV, (int)location, (int)count);
    if (!mock_uniform_ok((int)location) || count <= 0 || !value) {
        mock_protocol_errors++;
    }
}

static void mock_uniform_matrix3fv(rr_gl_int location, rr_gl_sizei count,
                                   rr_gl_boolean transpose,
                                   const rr_gl_float* value) {
    log_call(EV_UNIFORM_MATRIX3FV, (int)location, (int)count);
    (void)transpose;
    if (!mock_uniform_ok((int)location) || count <= 0 || !value) {
        mock_protocol_errors++;
        return;
    }
    if (count == 1) memcpy(mock_last_m3, value, sizeof(mock_last_m3));
}

static void mock_uniform_matrix4fv(rr_gl_int location, rr_gl_sizei count,
                                   rr_gl_boolean transpose,
                                   const rr_gl_float* value) {
    log_call(EV_UNIFORM_MATRIX4FV, (int)location, (int)count);
    (void)transpose;
    if (!mock_uniform_ok((int)location) || count <= 0 || !value) {
        mock_protocol_errors++;
        return;
    }
    if (count == 1) memcpy(mock_last_m4, value, sizeof(mock_last_m4));
}

#ifndef __EMSCRIPTEN__
static void reset_event_log(void) {
    memset(mock_events, 0, sizeof(mock_events));
    memset(mock_calls, 0, sizeof(mock_calls));
    mock_event_count = 0;
    memset(mock_draws, 0, sizeof(mock_draws));
    mock_draw_count = 0;
    mock_cap_array_size = 0;
    mock_cap_index_size = 0;
    mock_read_pixels_calls = 0;
    mock_read_pixels_last_x = 0;
    mock_read_pixels_last_y = 0;
    mock_read_pixels_last_w = 0;
    mock_read_pixels_last_h = 0;
    mock_read_pixels_fbo = 0;
#ifndef __EMSCRIPTEN__
    mock_blit_calls = 0;
    mock_blit_read_fbo = 0;
    mock_blit_draw_fbo = 0;
    memset(mock_blit_src, 0, sizeof(mock_blit_src));
    memset(mock_blit_dst, 0, sizeof(mock_blit_dst));
    mock_blit_mask = 0;
    mock_blit_filter = 0;
#endif
    memset(mock_u4_by_loc, 0, sizeof(mock_u4_by_loc));
    memset(mock_u4_seen, 0, sizeof(mock_u4_seen));
    mock_saw_lines_draw = 0;
    mock_saw_motion_shader = 0;
    mock_saw_roll_shader = 0;
    mock_saw_optics_ca = 0;
    mock_saw_optics_no_ca = 0;
    mock_saw_optics_motion_ca = 0;
    mock_saw_optics_motion_no_ca = 0;
    mock_saw_vtx_base = 0;
    mock_saw_vtx_clean = 0;
    mock_saw_vtx_spec = 0;
    mock_saw_vtx_spec_vignette = 0;
    mock_saw_vtx_spec_interlace = 0;
    mock_saw_vtx_spec_agc = 0;
    mock_saw_grade_identity = 0;
    mock_saw_grade_nonidentity = 0;
    mock_saw_grade_scan = 0;
    mock_saw_grade_dither = 0;
    mock_last_optics_traits = 0u;
    mock_last_vtx_traits = 0u;
    mock_last_grade_traits = 0u;
    mock_last_final_traits = 0u;
}
#endif

static rr_gl_api make_mock_gl(void) {
    rr_gl_api gl;
    memset(&gl, 0, sizeof(gl));
    gl.struct_size = (uint32_t)sizeof(rr_gl_api);
    gl.create_shader = mock_create_shader;
    gl.shader_source = mock_shader_source;
    gl.compile_shader = mock_compile_shader;
    gl.get_shader_iv = mock_get_shader_iv;
    gl.get_shader_info_log = mock_get_shader_info_log;
    gl.delete_shader = mock_delete_shader;
    gl.create_program = mock_create_program;
    gl.attach_shader = mock_attach_shader;
    gl.bind_attrib_location = mock_bind_attrib_location;
    gl.link_program = mock_link_program;
    gl.get_program_iv = mock_get_program_iv;
    gl.get_program_info_log = mock_get_program_info_log;
    gl.use_program = mock_use_program;
    gl.delete_program = mock_delete_program;
    gl.get_uniform_location = mock_get_uniform_location;
    gl.enable = mock_enable;
    gl.disable = mock_disable;
    gl.viewport = mock_viewport;
    gl.clear_color = mock_clear_color;
    gl.clear_depth = mock_clear_depth;
    gl.clear = mock_clear;
    gl.depth_func = mock_depth_func;
    gl.depth_mask = mock_depth_mask;
    gl.cull_face = mock_cull_face;
    gl.front_face = mock_front_face;
    gl.blend_func = mock_blend_func;
    gl.color_mask = mock_color_mask;
    gl.pixel_storei = mock_pixel_storei;
    gl.read_pixels = mock_read_pixels;
    gl.get_error = mock_get_error;
    gl.gen_textures = mock_gen_textures;
    gl.bind_texture = mock_bind_texture;
    gl.tex_image2d = mock_tex_image2d;
    gl.tex_parameteri = mock_tex_parameteri;
    gl.delete_textures = mock_delete_textures;
    gl.gen_framebuffers = mock_gen_framebuffers;
    gl.bind_framebuffer = mock_bind_framebuffer;
    gl.framebuffer_texture2d = mock_framebuffer_texture2d;
    gl.check_framebuffer_status = mock_check_framebuffer_status;
    gl.delete_framebuffers = mock_delete_framebuffers;
    gl.gen_buffers = mock_gen_buffers;
    gl.bind_buffer = mock_bind_buffer;
    gl.buffer_data = mock_buffer_data;
    gl.delete_buffers = mock_delete_buffers;
    gl.get_string = mock_get_string;
    gl.get_integer = mock_get_integer;
    gl.compressed_tex_image2d = mock_compressed_tex_image2d;
    gl.vertex_attrib_pointer = mock_vertex_attrib_pointer;
    gl.enable_vertex_attrib_array = mock_enable_vertex_attrib_array;
    gl.disable_vertex_attrib_array = mock_disable_vertex_attrib_array;
    gl.draw_elements = mock_draw_elements;
    gl.draw_arrays = mock_draw_arrays;
    gl.active_texture = mock_active_texture;
    gl.uniform1i = mock_uniform1i;
    gl.uniform1f = mock_uniform1f;
    gl.uniform2f = mock_uniform2f;
    gl.uniform3f = mock_uniform3f;
    gl.uniform4f = mock_uniform4f;
    gl.uniform1fv = mock_uniform1fv;
    gl.uniform2fv = mock_uniform2fv;
    gl.uniform3fv = mock_uniform3fv;
    gl.uniform4fv = mock_uniform4fv;
    gl.uniform_matrix3fv = mock_uniform_matrix3fv;
    gl.uniform_matrix4fv = mock_uniform_matrix4fv;
    return gl;
}

static void ensure_clean(void) {
    rr_shutdown();
    (void)rr__core_unbind_gl();
    reset_mock();
}

static rr_config make_cfg(int w, int h, rr_quality q, int scale,
                          rr_shader_dialect d) {
    rr_config cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.struct_size = (uint32_t)sizeof(cfg);
    cfg.window = NULL;
    cfg.gl = NULL;
    cfg.dialect = d;
    cfg.quality = q;
    cfg.flags = 0u;
    cfg.width = w;
    cfg.height = h;
    cfg.internal_scale_pct = scale;
    cfg.alloc = NULL;
    return cfg;
}

static int tex_count_alive(void) {
    int i;
    int n = 0;
    for (i = 0; i < MOCK_MAX_TEX; i++) {
        if (mock_textures[i].alive) n++;
    }
    return n;
}

static int fbo_count_alive(void) {
    int i;
    int n = 0;
    for (i = 0; i < MOCK_MAX_FBO; i++) {
        if (mock_fbos[i].alive) n++;
    }
    return n;
}

static int find_alive_tex_with_size(int w, int h) {
    int i;
    int n = 0;
    for (i = 0; i < MOCK_MAX_TEX; i++) {
        if (mock_textures[i].alive && mock_textures[i].width == w &&
            mock_textures[i].height == h) {
            n++;
        }
    }
    return n;
}

static void expect_flags(uint32_t got, uint32_t want, const char* label) {
    char msg[160];
    if (got != want) {
        snprintf(msg, sizeof(msg), "%s: flags 0x%04x want 0x%04x",
                 label, (unsigned)got, (unsigned)want);
        CHECK(0, msg);
    } else {
        CHECK(1, label);
    }
}

/* ---------------------------------------------------------------- tests */

static void test_bind_and_init_success(void) {
    rr_gl_api gl;
    rr_gl_api bad;
    rr_gl_api gl2;
    rr_config cfg;
    rr_caps caps;
    rr_stats st;
    int rw = 0;
    int rh = 0;
    uint32_t expected_flags;

    ensure_clean();
    CHECK(rr__core_bind_gl(NULL) == RR_ERR_INVALID, "bind NULL -> invalid");
    CHECK(strstr(rr_last_error(), "NULL") != NULL, "bind NULL message");
    CHECK(rr__core_gl() == NULL, "no table bound after NULL");

    gl = make_mock_gl();
    bad = gl;
    bad.struct_size = 0u;
    CHECK(rr__core_bind_gl(&bad) == RR_ERR_INVALID,
          "bind bad struct_size -> invalid");
    CHECK(strstr(rr_last_error(), "struct_size") != NULL,
          "bind struct_size message");
    CHECK(rr__core_gl() == NULL, "no table bound after bad struct_size");

    bad = gl;
    bad.create_shader = NULL;
    CHECK(rr__core_bind_gl(&bad) == RR_ERR_INVALID,
          "bind missing create_shader -> invalid");
    CHECK(strstr(rr_last_error(), "create_shader") != NULL,
          "missing create_shader named");
    bad = gl;
    bad.enable = NULL;
    CHECK(rr__core_bind_gl(&bad) == RR_ERR_INVALID, "bind missing enable");
    CHECK(strstr(rr_last_error(), "enable") != NULL, "missing enable named");
    bad = gl;
    bad.clear = NULL;
    CHECK(rr__core_bind_gl(&bad) == RR_ERR_INVALID, "bind missing clear");
    CHECK(strstr(rr_last_error(), "clear") != NULL, "missing clear named");
    bad = gl;
    bad.gen_textures = NULL;
    CHECK(rr__core_bind_gl(&bad) == RR_ERR_INVALID,
          "bind missing gen_textures");
    CHECK(strstr(rr_last_error(), "gen_textures") != NULL,
          "missing gen_textures named");
    bad = gl;
    bad.framebuffer_texture2d = NULL;
    CHECK(rr__core_bind_gl(&bad) == RR_ERR_INVALID,
          "bind missing framebuffer_texture2d");
    CHECK(strstr(rr_last_error(), "framebuffer_texture2d") != NULL,
          "missing framebuffer_texture2d named");
    bad = gl;
    bad.check_framebuffer_status = NULL;
    CHECK(rr__core_bind_gl(&bad) == RR_ERR_INVALID,
          "bind missing check_framebuffer_status");
    CHECK(strstr(rr_last_error(), "check_framebuffer_status") != NULL,
          "missing check_framebuffer_status named");
    bad = gl;
    bad.read_pixels = NULL;
    CHECK(rr__core_bind_gl(&bad) == RR_ERR_INVALID,
          "bind missing read_pixels");
    CHECK(strstr(rr_last_error(), "read_pixels") != NULL,
          "missing read_pixels named");
    bad = gl;
    bad.get_string = NULL;
    CHECK(rr__core_bind_gl(&bad) == RR_ERR_INVALID, "bind missing get_string");
    CHECK(strstr(rr_last_error(), "get_string") != NULL,
          "missing get_string named");
    bad = gl;
    bad.get_integer = NULL;
    CHECK(rr__core_bind_gl(&bad) == RR_ERR_INVALID,
          "bind missing get_integer");
    CHECK(strstr(rr_last_error(), "get_integer") != NULL,
          "missing get_integer named");
    bad = gl;
    bad.vertex_attrib_pointer = NULL;
    CHECK(rr__core_bind_gl(&bad) == RR_ERR_INVALID,
          "bind missing vertex_attrib_pointer");
    CHECK(strstr(rr_last_error(), "vertex_attrib_pointer") != NULL,
          "missing vertex_attrib_pointer named");
    bad = gl;
    bad.draw_elements = NULL;
    CHECK(rr__core_bind_gl(&bad) == RR_ERR_INVALID,
          "bind missing draw_elements");
    CHECK(strstr(rr_last_error(), "draw_elements") != NULL,
          "missing draw_elements named");
    bad = gl;
    bad.uniform_matrix4fv = NULL;
    CHECK(rr__core_bind_gl(&bad) == RR_ERR_INVALID,
          "bind missing uniform_matrix4fv");
    CHECK(strstr(rr_last_error(), "uniform_matrix4fv") != NULL,
          "missing uniform_matrix4fv named");
    CHECK(rr__core_gl() == NULL, "no table bound after missing pointers");

    CHECK(rr__core_bind_gl(&gl) == RR_OK, "bind valid table ok");
    CHECK(rr__core_gl() != NULL, "bound table visible");
    CHECK(rr__core_gl()->struct_size == (uint32_t)sizeof(rr_gl_api),
          "bound table copies struct_size");
    CHECK(rr__core_gl()->enable == mock_enable,
          "bound table copies function pointers");
    CHECK(rr__core_bind_gl(&gl) == RR_ERR_STATE,
          "second bind rejected as state");
    CHECK(rr__core_unbind_gl() == RR_OK, "unbind ok");
    CHECK(rr__core_gl() == NULL, "unbind clears table");
    CHECK(rr__core_unbind_gl() == RR_OK, "double unbind ok");
    CHECK(rr__core_bind_gl(&gl) == RR_OK, "rebind ok");

    reset_mock();
    cfg = make_cfg(1280, 720, RR_QUALITY_MEDIUM, 0, RR_SHADER_GLSL120);
    CHECK(rr_init(&cfg) == (mt_status)RR_OK, "init 1280x720 medium ok");
    CHECK(rr_last_error()[0] == '\0', "successful init clears error");
    CHECK(rr_shader_is_initialized() == 1, "init initializes shader runtime");
    CHECK(rr_get_quality() == RR_QUALITY_MEDIUM, "init stores quality");
    CHECK(rr__core_dialect() == RR_SHADER_GLSL120, "init stores dialect");
    CHECK(rr__core_flags() == 0u, "init stores flags");
    CHECK(rr__core_rt_size(&rw, &rh) == RR_OK && rw == 1280 && rh == 720,
          "rt size 1280x720 for native scale");
    CHECK(rr__core_rt_size(NULL, &rh) == RR_ERR_INVALID,
          "rt_size NULL output -> invalid");

    gl2 = make_mock_gl();
    CHECK(rr__core_bind_gl(&gl2) == RR_ERR_STATE,
          "bind while initialized -> state");
    CHECK(rr__core_unbind_gl() == RR_ERR_STATE,
          "unbind while initialized -> state");
    CHECK(rr__core_gl() != NULL, "table still bound while initialized");

    memset(&caps, 0, sizeof(caps));
    caps.struct_size = (uint32_t)sizeof(caps);
    CHECK(rr_get_caps(&caps) == (mt_status)RR_OK, "get_caps ok");
    CHECK(caps.struct_size == (uint32_t)sizeof(caps), "caps struct_size");
    CHECK(strcmp(caps.renderer, "MultiTool MockGL") == 0, "caps renderer");
    CHECK(strcmp(caps.gl_version, "2.1 MockGL 1.0") == 0, "caps gl_version");
    CHECK(strcmp(caps.glsl_version, "1.20") == 0, "caps glsl_version");
    CHECK(caps.max_texture_size == 8192, "caps max_texture_size");
    CHECK(caps.max_texture_units == 16, "caps max_texture_units");
    CHECK(caps.max_vertex_attribs == 16, "caps max_vertex_attribs");
    CHECK(caps.max_varyings_vec4 == 8, "caps varyings vec4 = floats/4");
    CHECK(caps.max_vertex_uniform_vec4 == 128,
          "caps vertex uniform vec4 = components/4");
    CHECK(caps.max_fragment_uniform_vec4 == 128,
          "caps fragment uniform vec4 = components/4");
    CHECK(caps.max_aniso == 16, "caps max_aniso from extension query");
    expected_flags = RR_CAP_FBO | RR_CAP_VAO | RR_CAP_S3TC | RR_CAP_ETC1 |
                     RR_CAP_ASTC | RR_CAP_ANISO | RR_CAP_NPOT |
                     RR_CAP_CUBE_MAP;
    expect_flags(caps.flags, expected_flags, "default caps flags");
    CHECK((caps.flags & RR_CAP_TIMER_QUERY) == 0u, "no timer_query flag");
    CHECK((caps.flags & RR_CAP_FLOAT_TEXTURE) == 0u, "no float texture flag");
    CHECK((caps.flags & RR_CAP_WEBGL) == 0u, "no webgl flag on desktop");
    CHECK((caps.flags & RR_CAP_HALF_FLOAT_VBO) == 0u, "no half-float VBO flag");
    CHECK(rr_get_caps(NULL) == (mt_status)RR_ERR_INVALID,
          "get_caps NULL -> invalid");
    caps.struct_size = 0u;
    CHECK(rr_get_caps(&caps) == (mt_status)RR_ERR_INVALID,
          "get_caps bad struct_size -> invalid");
    CHECK(strstr(rr_last_error(), "struct_size") != NULL,
          "get_caps struct_size message");

    CHECK(mock_calls[EV_GEN_TEXTURES] == 1, "gen_textures once");
    CHECK(mock_calls[EV_TEX_IMAGE2D] == 3, "three tex_image2d calls");
    CHECK(mock_calls[EV_TEX_PARAMETERI] == 12, "12 tex_parameteri calls");
    CHECK(mock_calls[EV_BIND_TEXTURE] == 4, "3 binds + unbind texture");
    CHECK(mock_calls[EV_GEN_FRAMEBUFFERS] == 1, "gen_framebuffers once");
    CHECK(mock_calls[EV_FRAMEBUFFER_TEXTURE2D] == 3,
          "three framebuffer attachments");
    CHECK(mock_calls[EV_CHECK_FBO_STATUS] == 2, "two FBO status checks");
    CHECK(mock_calls[EV_BIND_FRAMEBUFFER] == 4, "4 framebuffer binds in init");
    CHECK(mock_calls[EV_GET_ERROR] == 1, "get_error once in init");
    CHECK(mock_calls[EV_PIXEL_STOREI] == 1 &&
              mock_pixel_store_calls == 1,
          "pixel_storei once");
    CHECK(mock_live_buf == 0, "no live buffers");
    CHECK(mock_calls[EV_GET_STRING] == 4, "4 GL strings queried");
    CHECK(mock_calls[EV_GET_INTEGER] == 7, "7 GL integers queried");
    CHECK(mock_calls[EV_VIEWPORT] == 1, "viewport set once");
    CHECK(mock_calls[EV_CLEAR] == 0 && mock_calls[EV_READ_PIXELS] == 0,
          "clear/read_pixels not called by init");
    CHECK(mock_calls[EV_GEN_BUFFERS] == 0, "no buffers created by init");
    CHECK(mock_live_tex == 3 && mock_live_fbo == 2,
          "live 3 textures and 2 FBOs");
    CHECK(tex_count_alive() == 3 && fbo_count_alive() == 2,
          "mock slots consistent");
    CHECK(find_alive_tex_with_size(1280, 720) == 3,
          "all RT textures at internal size");
    CHECK(mock_textures[0].alive && mock_textures[1].alive &&
              mock_textures[2].alive,
          "ids 1..3 allocated in order");
    CHECK(mock_textures[0].internalformat == (int)RR_GL_RGBA8 &&
              mock_textures[0].format == (int)RR_GL_RGBA &&
              mock_textures[0].type == (int)RR_GL_UNSIGNED_BYTE,
          "color0 is RGBA8/RGBA/UNSIGNED_BYTE");
    CHECK(mock_textures[1].internalformat == (int)RR_GL_RGBA8 &&
              mock_textures[1].format == (int)RR_GL_RGBA &&
              mock_textures[1].type == (int)RR_GL_UNSIGNED_BYTE,
          "color1 is RGBA8/RGBA/UNSIGNED_BYTE");
    CHECK(mock_textures[2].internalformat == (int)RR_GL_DEPTH_COMPONENT16 &&
              mock_textures[2].format == (int)RR_GL_DEPTH_COMPONENT &&
              mock_textures[2].type == (int)RR_GL_UNSIGNED_SHORT,
          "depth is DEPTH_COMPONENT16/DEPTH_COMPONENT/UNSIGNED_SHORT");
    CHECK(mock_textures[0].pixels_null && mock_textures[1].pixels_null &&
              mock_textures[2].pixels_null,
          "textures allocated with NULL pixels");
    CHECK(mock_textures[0].min_filter == (int)RR_GL_LINEAR &&
              mock_textures[0].mag_filter == (int)RR_GL_LINEAR &&
              mock_textures[0].wrap_s == (int)RR_GL_CLAMP_TO_EDGE &&
              mock_textures[0].wrap_t == (int)RR_GL_CLAMP_TO_EDGE,
          "color0 filtering/wrap");
    CHECK(mock_textures[1].min_filter == (int)RR_GL_LINEAR &&
              mock_textures[1].mag_filter == (int)RR_GL_LINEAR,
          "color1 filtering");
    CHECK(mock_textures[2].min_filter == (int)RR_GL_NEAREST &&
              mock_textures[2].mag_filter == (int)RR_GL_NEAREST &&
              mock_textures[2].wrap_s == (int)RR_GL_CLAMP_TO_EDGE &&
              mock_textures[2].wrap_t == (int)RR_GL_CLAMP_TO_EDGE,
          "depth filtering/wrap");
    CHECK(mock_fbos[0].alive && mock_fbos[1].alive, "two FBOs allocated");
    CHECK(mock_fbos[0].color_tex == 1 && mock_fbos[0].depth_tex == 3,
          "scene FBO attaches color0 + depth");
    CHECK(mock_fbos[1].color_tex == 2 && mock_fbos[1].depth_tex == 0,
          "post FBO attaches color1 without depth");
    CHECK(mock_cur_fbo == 0 && mock_cur_tex == 0,
          "init leaves FBO/texture unbound");
    CHECK(mock_pixel_store_pname == (int)RR_GL_UNPACK_ALIGNMENT &&
              mock_pixel_store_param == 1,
          "pixel_storei unpack alignment 1");
    CHECK(mock_depth_test == 1 && mock_cull == 1 && mock_blend == 0,
          "default state depth/cull on, blend off");
    CHECK(mock_vp_x == 0 && mock_vp_y == 0 && mock_vp_w == 1280 &&
              mock_vp_h == 720,
          "default viewport matches backbuffer");
    CHECK(mock_depth_func_val == (int)RR_GL_LEQUAL, "default depth func LEQUAL");
    CHECK(mock_depth_mask_val == (int)RR_GL_TRUE, "default depth mask true");
    CHECK(mock_cull_face_val == (int)RR_GL_BACK, "default cull face back");
    CHECK(mock_front_face_val == (int)RR_GL_CCW, "default front face CCW");
    CHECK(mock_blend_sf == (int)RR_GL_SRC_ALPHA &&
              mock_blend_df == (int)RR_GL_ONE_MINUS_SRC_ALPHA,
          "default blend func src_alpha/one_minus_src_alpha");
    CHECK(mock_cc[0] == 0.0f && mock_cc[1] == 0.0f &&
              mock_cc[2] == 0.0f && mock_cc[3] == 1.0f,
          "default clear color");
    CHECK(mock_cd == 1.0f, "default clear depth 1");
    CHECK(mock_cmask[0] == 1 && mock_cmask[1] == 1 &&
              mock_cmask[2] == 1 && mock_cmask[3] == 1,
          "default color mask all true");
    CHECK(mock_protocol_errors == 0, "no mock protocol errors in init");

    memset(&st, 0, sizeof(st));
    st.struct_size = (uint32_t)sizeof(st);
    rr_get_stats(&st);
    CHECK(st.struct_size == (uint32_t)sizeof(st), "stats struct_size");
    CHECK(st.vram_estimate_kb == 9000u, "stats vram estimate 9000 KB");
    CHECK(st.draw_calls == 0u && st.triangles == 0u, "stats counters zero");
    rr_get_stats(NULL);
    CHECK(strstr(rr_last_error(), "rr_get_stats") != NULL,
          "get_stats NULL sets error");
    st.struct_size = 0u;
    rr_get_stats(&st);
    CHECK(st.struct_size == 0u, "get_stats bad struct_size leaves out untouched");
    rr_reset_stats();
    st.struct_size = (uint32_t)sizeof(st);
    rr_get_stats(&st);
    CHECK(st.vram_estimate_kb == 9000u && st.struct_size == (uint32_t)sizeof(st),
          "reset_stats preserves vram estimate while initialized");
    rr_set_stats_enabled(0);
    st.struct_size = (uint32_t)sizeof(st);
    rr_get_stats(&st);
    CHECK(st.draw_calls == 0u, "stats disabled still returns zeros");
    rr_set_stats_enabled(1);
    rr_set_debug_flags(0x3u);
    CHECK(rr__core_debug_flags() == 0x3u, "debug flags stored");

    rr_shutdown();
    CHECK(rr_shader_is_initialized() == 0, "shutdown shuts down shader runtime");
    CHECK(mock_live_tex == 0 && mock_live_fbo == 0,
          "shutdown frees textures and FBOs");
    CHECK(mock_calls[EV_DELETE_FRAMEBUFFERS] == 1,
          "shutdown deletes FBOs once");
    CHECK(mock_calls[EV_DELETE_TEXTURES] == 1,
          "shutdown deletes textures once");
    CHECK(mock_cur_fbo == 0, "shutdown leaves FBO unbound");
    CHECK(mock_protocol_errors == 0, "no mock protocol errors after shutdown");
    CHECK(rr__core_unbind_gl() == RR_OK, "unbind after shutdown ok");
}

static void test_shutdown_and_restart(void) {
    rr_gl_api gl;
    rr_config cfg;
    rr_caps caps;
    int rw = 0;
    int rh = 0;

    ensure_clean();
    gl = make_mock_gl();
    CHECK(rr__core_bind_gl(&gl) == RR_OK, "restart bind");
    reset_mock();
    cfg = make_cfg(640, 360, RR_QUALITY_MEDIUM, 100, RR_SHADER_GLSL120);
    CHECK(rr_init(&cfg) == (mt_status)RR_OK, "restart init ok");
    CHECK(rr_init(&cfg) == (mt_status)RR_ERR_STATE, "double init -> state");
    CHECK(strstr(rr_last_error(), "already initialized") != NULL,
          "double init message");
    CHECK(rr_shader_is_initialized() == 1, "shader stays initialized after failed init");
    rr_shutdown();
    CHECK(rr_shader_is_initialized() == 0, "shutdown clears shader init");
    CHECK(mock_live_tex == 0 && mock_live_fbo == 0, "shutdown frees resources");
    CHECK(mock_calls[EV_DELETE_FRAMEBUFFERS] == 1 &&
              mock_calls[EV_DELETE_TEXTURES] == 1,
          "shutdown delete counts");
    CHECK(mock_calls[EV_BIND_FRAMEBUFFER] == 5,
          "init binds 4 + shutdown unbind bind 1");
    caps.struct_size = (uint32_t)sizeof(caps);
    CHECK(rr_get_caps(&caps) == (mt_status)RR_ERR_STATE,
          "get_caps after shutdown -> state");
    CHECK(strstr(rr_last_error(), "not initialized") != NULL,
          "get_caps state message");
    CHECK(rr__core_rt_size(&rw, &rh) == RR_ERR_STATE,
          "rt_size after shutdown -> state");
    CHECK(rr_get_quality() == RR_QUALITY_MEDIUM,
          "quality reset to default after shutdown");
    {
        rr_stats st;
        memset(&st, 0, sizeof(st));
        st.struct_size = (uint32_t)sizeof(st);
        rr_get_stats(&st);
        CHECK(st.vram_estimate_kb == 0u, "shutdown clears stats vram");
    }
    {
        int deletes_f = mock_calls[EV_DELETE_FRAMEBUFFERS];
        int deletes_t = mock_calls[EV_DELETE_TEXTURES];
        int binds = mock_calls[EV_BIND_FRAMEBUFFER];
        rr_shutdown();
        CHECK(mock_calls[EV_DELETE_FRAMEBUFFERS] == deletes_f &&
                  mock_calls[EV_DELETE_TEXTURES] == deletes_t &&
                  mock_calls[EV_BIND_FRAMEBUFFER] == binds,
              "double shutdown is idempotent");
        CHECK(rr_shader_is_initialized() == 0, "double shutdown shader init 0");
    }
    CHECK(rr_init(&cfg) == (mt_status)RR_OK, "re-init after shutdown ok");
    CHECK(rr_shader_is_initialized() == 1, "re-init shader initialized");
    CHECK(mock_live_tex == 3 && mock_live_fbo == 2, "re-init resources live");
    CHECK(rr__core_rt_size(&rw, &rh) == RR_OK && rw == 640 && rh == 360,
          "re-init rt size");
    {
        rr_stats st;
        memset(&st, 0, sizeof(st));
        st.struct_size = (uint32_t)sizeof(st);
        rr_get_stats(&st);
        CHECK(st.vram_estimate_kb == 2250u,
              "640x360 vram estimate 2250 KB");
    }
    rr_shutdown();
    CHECK(mock_live_tex == 0 && mock_live_fbo == 0, "final shutdown frees");
    CHECK(mock_protocol_errors == 0, "restart no protocol errors");
}

static void test_config_defaults_and_quality(void) {
    rr_gl_api gl;
    rr_config cfg;
    int rw = 0;
    int rh = 0;

    ensure_clean();
    gl = make_mock_gl();
    CHECK(rr__core_bind_gl(&gl) == RR_OK, "config tests bind");

    /* LOW defaults: 960x540 backbuffer, scale 75 -> 720x405 internal. */
    reset_mock();
    cfg = make_cfg(0, 0, RR_QUALITY_LOW, 0, RR_SHADER_GLSL120);
    CHECK(rr_init(&cfg) == (mt_status)RR_OK, "LOW defaults init");
    CHECK(rr_get_quality() == RR_QUALITY_LOW, "LOW quality stored");
    CHECK(rr__core_rt_size(&rw, &rh) == RR_OK && rw == 720 && rh == 405,
          "LOW default rt 720x405 (75% of 960x540)");
    CHECK(mock_vp_w == 960 && mock_vp_h == 540,
          "LOW default viewport 960x540");
    CHECK(find_alive_tex_with_size(720, 405) == 3,
          "LOW textures at 720x405");
    rr_shutdown();

    /* MEDIUM defaults: 1280x720, scale 100. */
    reset_mock();
    cfg = make_cfg(0, 0, RR_QUALITY_MEDIUM, 0, RR_SHADER_GLSL120);
    CHECK(rr_init(&cfg) == (mt_status)RR_OK, "MEDIUM defaults init");
    CHECK(rr__core_rt_size(&rw, &rh) == RR_OK && rw == 1280 && rh == 720,
          "MEDIUM default rt 1280x720");
    CHECK(mock_vp_w == 1280 && mock_vp_h == 720,
          "MEDIUM default viewport 1280x720");
    rr_shutdown();

    /* HIGH defaults: 1280x720 backbuffer, scale 125 -> 1600x900 internal. */
    reset_mock();
    cfg = make_cfg(0, 0, RR_QUALITY_HIGH, 0, RR_SHADER_GLSL120);
    CHECK(rr_init(&cfg) == (mt_status)RR_OK, "HIGH defaults init");
    CHECK(rr__core_rt_size(&rw, &rh) == RR_OK && rw == 1600 && rh == 900,
          "HIGH default rt 1600x900 (125% SSAA)");
    CHECK(mock_vp_w == 1280 && mock_vp_h == 720,
          "HIGH default viewport 1280x720");
    CHECK(find_alive_tex_with_size(1600, 900) == 3,
          "HIGH textures at 1600x900");
    rr_shutdown();

    /* Explicit backbuffer + explicit 50% internal scale. */
    reset_mock();
    cfg = make_cfg(800, 600, RR_QUALITY_MEDIUM, 50, RR_SHADER_GLSL120);
    CHECK(rr_init(&cfg) == (mt_status)RR_OK, "explicit 800x600 @50% init");
    CHECK(rr__core_rt_size(&rw, &rh) == RR_OK && rw == 400 && rh == 300,
          "explicit 50% rt 400x300");
    CHECK(mock_vp_w == 800 && mock_vp_h == 600,
          "explicit backbuffer viewport 800x600");
    rr_shutdown();

    /* Partial dimensions derive the missing side (16:9). */
    reset_mock();
    cfg = make_cfg(800, 0, RR_QUALITY_MEDIUM, 100, RR_SHADER_GLSL120);
    CHECK(rr_init(&cfg) == (mt_status)RR_OK, "width-only init");
    CHECK(rr__core_rt_size(&rw, &rh) == RR_OK && rw == 800 && rh == 450,
          "width 800 derives height 450");
    CHECK(mock_vp_w == 800 && mock_vp_h == 450,
          "width-only viewport 800x450");
    rr_shutdown();

    reset_mock();
    cfg = make_cfg(0, 600, RR_QUALITY_MEDIUM, 100, RR_SHADER_GLSL120);
    CHECK(rr_init(&cfg) == (mt_status)RR_OK, "height-only init");
    CHECK(rr__core_rt_size(&rw, &rh) == RR_OK && rw == 1067 && rh == 600,
          "height 600 derives width 1067");
    CHECK(mock_vp_w == 1067 && mock_vp_h == 600,
          "height-only viewport 1067x600");
    rr_shutdown();

    reset_mock();
    cfg = make_cfg(640, 480, RR_QUALITY_MEDIUM, 75, RR_SHADER_GLSL120);
    CHECK(rr_init(&cfg) == (mt_status)RR_OK, "explicit 75% init");
    CHECK(rr__core_rt_size(&rw, &rh) == RR_OK && rw == 480 && rh == 360,
          "explicit 75% rt 480x360");
    rr_shutdown();

    /* Quality setter before init. */
    rr_set_quality(RR_QUALITY_LOW);
    CHECK(rr_get_quality() == RR_QUALITY_LOW, "set_quality before init stores");
    rr_set_quality((rr_quality)99);
    CHECK(rr_get_quality() == RR_QUALITY_LOW, "invalid set_quality ignored");
    CHECK(strstr(rr_last_error(), "quality") != NULL,
          "invalid set_quality error message");
    rr_set_quality((rr_quality)(-1));
    CHECK(rr_get_quality() == RR_QUALITY_LOW,
          "negative set_quality ignored");
    rr_set_quality(RR_QUALITY_MEDIUM);
    CHECK(rr_get_quality() == RR_QUALITY_MEDIUM,
          "set_quality valid again");

    /* Quality change while initialized reallocates RTs. */
    reset_mock();
    cfg = make_cfg(320, 240, RR_QUALITY_HIGH, 0, RR_SHADER_GLSL120);
    CHECK(rr_init(&cfg) == (mt_status)RR_OK, "quality realloc init");
    CHECK(rr_get_quality() == RR_QUALITY_HIGH, "init HIGH quality");
    CHECK(rr__core_rt_size(&rw, &rh) == RR_OK && rw == 400 && rh == 300,
          "HIGH 320x240 -> 400x300 rt");
    {
        int deletes_f = mock_calls[EV_DELETE_FRAMEBUFFERS];
        int deletes_t = mock_calls[EV_DELETE_TEXTURES];
        int gen_t = mock_calls[EV_GEN_TEXTURES];
        CHECK(mock_live_tex == 3 && mock_live_fbo == 2, "HIGH resources live");
        CHECK(mock_textures[0].alive && mock_textures[1].alive &&
                  mock_textures[2].alive,
              "initial HIGH ids 1..3 alive");
        rr_set_quality(RR_QUALITY_MEDIUM);
        CHECK(rr_last_error()[0] == '\0', "set_quality success clears error");
        CHECK(rr_get_quality() == RR_QUALITY_MEDIUM, "quality becomes MEDIUM");
        CHECK(rr__core_rt_size(&rw, &rh) == RR_OK && rw == 320 && rh == 240,
              "MEDIUM 320x240 -> 320x240 rt");
        CHECK(mock_live_tex == 3 && mock_live_fbo == 2,
              "live resources still 3/2 after realloc");
        CHECK(!mock_textures[0].alive && !mock_textures[1].alive &&
                  !mock_textures[2].alive,
              "old HIGH textures deleted");
        CHECK(mock_textures[3].alive && mock_textures[4].alive &&
                  mock_textures[5].alive,
              "new MEDIUM textures allocated before deleting old");
        CHECK(find_alive_tex_with_size(320, 240) == 3,
              "new textures at 320x240");
        CHECK(mock_calls[EV_GEN_TEXTURES] == gen_t + 1,
              "quality change creates new RT");
        CHECK(mock_calls[EV_DELETE_TEXTURES] == deletes_t + 1 &&
                  mock_calls[EV_DELETE_FRAMEBUFFERS] == deletes_f + 1,
              "quality change deletes old RT");
        CHECK(mock_vp_w == 320 && mock_vp_h == 240,
              "quality change keeps backbuffer viewport");
        rr_set_quality(RR_QUALITY_LOW);
        CHECK(rr_get_quality() == RR_QUALITY_LOW, "quality becomes LOW");
        CHECK(rr__core_rt_size(&rw, &rh) == RR_OK && rw == 240 && rh == 180,
              "LOW 320x240 -> 240x180 rt");
        CHECK(mock_live_tex == 3 && mock_live_fbo == 2, "LOW live 3/2");
        CHECK(find_alive_tex_with_size(240, 180) == 3,
              "LOW textures 240x180");
        {
            int gt = mock_calls[EV_GEN_TEXTURES];
            int dt = mock_calls[EV_DELETE_TEXTURES];
            rr_set_quality(RR_QUALITY_LOW);
            CHECK(mock_calls[EV_GEN_TEXTURES] == gt &&
                      mock_calls[EV_DELETE_TEXTURES] == dt,
                  "same quality set is a no-op");
        }
        {
            int gt = mock_calls[EV_GEN_TEXTURES];
            int dt = mock_calls[EV_DELETE_TEXTURES];
            rr_set_quality((rr_quality)42);
            CHECK(rr_get_quality() == RR_QUALITY_LOW,
                  "invalid set_quality after init ignored");
            CHECK(mock_calls[EV_GEN_TEXTURES] == gt &&
                      mock_calls[EV_DELETE_TEXTURES] == dt,
                  "invalid set_quality does not touch RT");
        }
    }
    /* T-114: atomic rr__core_graphics_apply(q, scale) — независимые quality и
     * internal_scale_pct (пресеты Performance 25%/MEDIUM .. True 125%/HIGH). */
    {
        int gt = mock_calls[EV_GEN_TEXTURES];
        rr__core_graphics_apply(RR_QUALITY_MEDIUM, 125);
        CHECK(rr_get_quality() == RR_QUALITY_MEDIUM, "graphics apply sets quality");
        CHECK(rr__core_rt_size(&rw, &rh) == RR_OK && rw == 400 && rh == 300,
              "graphics apply MEDIUM@125 -> 400x300 rt");
        CHECK(mock_calls[EV_GEN_TEXTURES] == gt + 1, "graphics apply reallocs once");
        gt = mock_calls[EV_GEN_TEXTURES];
        CHECK(rr__core_graphics_apply(RR_QUALITY_MEDIUM, 125) == RR_OK,
              "graphics apply same values ok");
        CHECK(mock_calls[EV_GEN_TEXTURES] == gt, "graphics apply same values no realloc");
        CHECK(rr__core_graphics_apply(RR_QUALITY_LOW, 25) == RR_OK, "graphics apply LOW@25 ok");
        CHECK(rr_get_quality() == RR_QUALITY_LOW && rr__core_rt_size(&rw, &rh) == RR_OK &&
                  rw == 80 && rh == 60,
              "graphics apply LOW@25 -> 80x60 rt");
        gt = mock_calls[EV_GEN_TEXTURES];
        CHECK(rr__core_graphics_apply(RR_QUALITY_HIGH, 24) == RR_ERR_INVALID,
              "graphics apply scale<25 rejected");
        CHECK(rr__core_graphics_apply(RR_QUALITY_HIGH, 201) == RR_ERR_INVALID,
              "graphics apply scale>200 rejected");
        CHECK(rr__core_graphics_apply((rr_quality)99, 100) == RR_ERR_INVALID,
              "graphics apply bad quality rejected");
        CHECK(rr_get_quality() == RR_QUALITY_LOW && mock_calls[EV_GEN_TEXTURES] == gt,
              "rejected graphics apply keeps state");
    }
    rr_shutdown();
    CHECK(mock_protocol_errors == 0, "quality tests protocol errors");
}

static void test_caps_extensions_and_webgl(void) {
    rr_gl_api gl;
    rr_config cfg;
    rr_caps caps;
    uint32_t all_flags;

    ensure_clean();
    gl = make_mock_gl();
    CHECK(rr__core_bind_gl(&gl) == RR_OK, "caps bind");
    all_flags = RR_CAP_FBO | RR_CAP_VAO | RR_CAP_S3TC | RR_CAP_ETC1 |
                RR_CAP_ASTC | RR_CAP_ANISO | RR_CAP_TIMER_QUERY |
                RR_CAP_NPOT | RR_CAP_FLOAT_TEXTURE | RR_CAP_CUBE_MAP |
                RR_CAP_HALF_FLOAT_VBO;

    /* GL 2.1, no extensions, desktop dialect. */
    reset_mock();
    mock_version = "2.1";
    mock_extensions = "";
    cfg = make_cfg(320, 240, RR_QUALITY_LOW, 100, RR_SHADER_GLSL120);
    CHECK(rr_init(&cfg) == (mt_status)RR_OK, "caps minimal init");
    memset(&caps, 0, sizeof(caps));
    caps.struct_size = (uint32_t)sizeof(caps);
    CHECK(rr_get_caps(&caps) == (mt_status)RR_OK, "caps minimal get");
    expect_flags(caps.flags, RR_CAP_FBO | RR_CAP_NPOT | RR_CAP_CUBE_MAP,
                 "GL 2.1 no-ext flags");
    CHECK(caps.max_aniso == 1, "max_aniso default 1 without ext");
    CHECK(mock_calls[EV_GET_INTEGER] == 6,
          "no aniso query without extension");
    rr_shutdown();

    /* Full extension set. */
    reset_mock();
    mock_version = "2.1 FullGL";
    mock_extensions =
        "GL_EXT_framebuffer_object GL_ARB_vertex_array_object "
        "GL_EXT_texture_compression_s3tc "
        "GL_OES_compressed_ETC1_RGB8_texture "
        "GL_KHR_texture_compression_astc "
        "GL_EXT_texture_filter_anisotropic GL_EXT_timer_query "
        "GL_ARB_texture_float GL_OES_vertex_half_float";
    CHECK(rr_init(&cfg) == (mt_status)RR_OK, "caps full init");
    caps.struct_size = (uint32_t)sizeof(caps);
    CHECK(rr_get_caps(&caps) == (mt_status)RR_OK, "caps full get");
    expect_flags(caps.flags, all_flags, "all extension flags");
    CHECK(caps.max_aniso == 16, "max_aniso 16 from query");
    CHECK(mock_calls[EV_GET_INTEGER] == 7, "aniso query adds integer call");
    rr_shutdown();

    /* WebGL / OpenGL ES 2.0 dialect. */
    reset_mock();
    mock_version = "OpenGL ES 2.0 (WebGL 1.0)";
    mock_extensions = "GL_OES_compressed_ETC1_RGB8_texture OES_texture_npot "
                      "GL_OES_vertex_array_object";
    cfg = make_cfg(320, 240, RR_QUALITY_LOW, 100, RR_SHADER_ES100);
    CHECK(rr_init(&cfg) == (mt_status)RR_OK, "ES100 init");
    caps.struct_size = (uint32_t)sizeof(caps);
    CHECK(rr_get_caps(&caps) == (mt_status)RR_OK, "ES100 caps get");
    expect_flags(caps.flags,
                 RR_CAP_FBO | RR_CAP_VAO | RR_CAP_ETC1 | RR_CAP_NPOT |
                     RR_CAP_CUBE_MAP | RR_CAP_WEBGL,
                 "ES100 flags");
    CHECK(rr__core_dialect() == RR_SHADER_ES100, "ES100 dialect stored");
    CHECK(mock_calls[EV_GET_INTEGER] == 6,
          "ES100 no aniso query");
    rr_shutdown();

    /* GL 3.0 core profile: VAO/NPOT/CUBE/FBO without extensions. */
    reset_mock();
    mock_version = "3.0 Mock";
    mock_extensions = "";
    cfg = make_cfg(320, 240, RR_QUALITY_LOW, 100, RR_SHADER_GLSL120);
    CHECK(rr_init(&cfg) == (mt_status)RR_OK, "GL 3.0 init");
    caps.struct_size = (uint32_t)sizeof(caps);
    CHECK(rr_get_caps(&caps) == (mt_status)RR_OK, "GL 3.0 caps get");
    expect_flags(caps.flags,
                 RR_CAP_FBO | RR_CAP_VAO | RR_CAP_NPOT | RR_CAP_CUBE_MAP,
                 "GL 3.0 flags");
    rr_shutdown();

    /* Anisotropy extension with max <= 1 disables the flag. */
    reset_mock();
    mock_extensions = "GL_EXT_framebuffer_object "
                      "GL_EXT_texture_filter_anisotropic";
    mock_override_int((int)RR_GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT, 1);
    CHECK(rr_init(&cfg) == (mt_status)RR_OK, "aniso=1 init");
    caps.struct_size = (uint32_t)sizeof(caps);
    CHECK(rr_get_caps(&caps) == (mt_status)RR_OK, "aniso=1 caps");
    CHECK((caps.flags & RR_CAP_ANISO) == 0u,
          "aniso flag off when max == 1");
    CHECK(caps.max_aniso == 1, "max_aniso 1 when query returns 1");
    rr_shutdown();

    reset_mock();
    mock_extensions = "GL_EXT_texture_filter_anisotropic";
    mock_override_int((int)RR_GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT, 0);
    CHECK(rr_init(&cfg) == (mt_status)RR_OK, "aniso=0 init");
    caps.struct_size = (uint32_t)sizeof(caps);
    CHECK(rr_get_caps(&caps) == (mt_status)RR_OK, "aniso=0 caps");
    CHECK((caps.flags & RR_CAP_ANISO) == 0u,
          "aniso flag off when max == 0");
    CHECK(caps.max_aniso == 1, "max_aniso 1 when query returns 0");
    rr_shutdown();

    /* Custom limit mapping. */
    reset_mock();
    mock_extensions = "";
    mock_version = "2.1";
    mock_override_int((int)RR_GL_MAX_TEXTURE_SIZE, 4096);
    mock_override_int((int)RR_GL_MAX_TEXTURE_IMAGE_UNITS, 8);
    mock_override_int((int)RR_GL_MAX_VERTEX_ATTRIBS, 12);
    mock_override_int((int)RR_GL_MAX_VARYING_FLOATS, 20);
    mock_override_int((int)RR_GL_MAX_VERTEX_UNIFORM_COMPONENTS, 64);
    mock_override_int((int)RR_GL_MAX_FRAGMENT_UNIFORM_COMPONENTS, 32);
    cfg = make_cfg(320, 240, RR_QUALITY_LOW, 100, RR_SHADER_GLSL120);
    CHECK(rr_init(&cfg) == (mt_status)RR_OK, "custom limits init");
    caps.struct_size = (uint32_t)sizeof(caps);
    CHECK(rr_get_caps(&caps) == (mt_status)RR_OK, "custom limits caps");
    CHECK(caps.max_texture_size == 4096, "custom max_texture_size");
    CHECK(caps.max_texture_units == 8, "custom max_texture_units");
    CHECK(caps.max_vertex_attribs == 12, "custom max_vertex_attribs");
    CHECK(caps.max_varyings_vec4 == 5, "custom varyings 20/4=5");
    CHECK(caps.max_vertex_uniform_vec4 == 16,
          "custom vertex uniform 64/4=16");
    CHECK(caps.max_fragment_uniform_vec4 == 8,
          "custom fragment uniform 32/4=8");
    rr_shutdown();
    CHECK(mock_protocol_errors == 0, "caps tests protocol errors");
}

static void test_resize(void) {
    rr_gl_api gl;
    rr_config cfg;
    int rw = 0;
    int rh = 0;

    ensure_clean();
    gl = make_mock_gl();
    CHECK(rr__core_bind_gl(&gl) == RR_OK, "resize bind");
    reset_mock();
    cfg = make_cfg(1280, 720, RR_QUALITY_MEDIUM, 100, RR_SHADER_GLSL120);
    CHECK(rr_init(&cfg) == (mt_status)RR_OK, "resize init");

    CHECK(rr_resize(640, 360) == (mt_status)RR_OK, "resize 640x360 ok");
    CHECK(rr_last_error()[0] == '\0', "resize clears error");
    CHECK(rr__core_rt_size(&rw, &rh) == RR_OK && rw == 640 && rh == 360,
          "resize rt size 640x360");
    CHECK(mock_vp_w == 640 && mock_vp_h == 360, "resize updates viewport");
    CHECK(mock_live_tex == 3 && mock_live_fbo == 2, "resize live 3/2");
    CHECK(!mock_textures[0].alive && !mock_textures[1].alive &&
              !mock_textures[2].alive,
          "resize deletes old textures");
    CHECK(!mock_fbos[0].alive && !mock_fbos[1].alive,
          "resize deletes old FBOs");
    CHECK(find_alive_tex_with_size(640, 360) == 3,
          "resize creates textures 640x360");
    CHECK(mock_calls[EV_GEN_TEXTURES] == 2, "resize creates second RT");
    CHECK(mock_calls[EV_DELETE_TEXTURES] == 1 &&
              mock_calls[EV_DELETE_FRAMEBUFFERS] == 1,
          "resize deletes first RT once");
    CHECK(mock_calls[EV_GEN_FRAMEBUFFERS] == 2, "resize creates second FBOs");
    CHECK(mock_calls[EV_CHECK_FBO_STATUS] == 4, "resize checks 2 FBOs");
    CHECK(mock_calls[EV_BIND_FRAMEBUFFER] == 8, "resize create(3)+delete(1)+init(4)");
    CHECK(rr_shader_is_initialized() == 1, "resize keeps shader runtime");
    CHECK(rr_get_quality() == RR_QUALITY_MEDIUM, "resize keeps quality");
    {
        rr_stats st;
        memset(&st, 0, sizeof(st));
        st.struct_size = (uint32_t)sizeof(st);
        rr_get_stats(&st);
        CHECK(st.vram_estimate_kb == 2250u, "resize updates vram estimate");
    }

    /* Invalid dimensions. */
    {
        int gen_t = mock_calls[EV_GEN_TEXTURES];
        int del_t = mock_calls[EV_DELETE_TEXTURES];
        CHECK(rr_resize(0, 360) == (mt_status)RR_ERR_INVALID,
              "resize width 0 -> invalid");
        CHECK(strstr(rr_last_error(), "dimensions") != NULL,
              "resize invalid message");
        CHECK(rr_resize(640, -1) == (mt_status)RR_ERR_INVALID,
              "resize negative height -> invalid");
        CHECK(rr_resize(20000, 100) == (mt_status)RR_ERR_INVALID,
              "resize over max dim -> invalid");
        CHECK(mock_calls[EV_GEN_TEXTURES] == gen_t &&
                  mock_calls[EV_DELETE_TEXTURES] == del_t,
              "invalid resize makes no GL calls");
    }
    CHECK(rr__core_rt_size(&rw, &rh) == RR_OK && rw == 640 && rh == 360,
          "invalid resize keeps old rt");

    /* Exceeds GL_MAX_TEXTURE_SIZE (8192 in mock). */
    {
        int gen_t = mock_calls[EV_GEN_TEXTURES];
        CHECK(rr_resize(9000, 100) == (mt_status)RR_ERR_UNSUPPORTED,
              "resize over max_texture_size -> unsupported");
        CHECK(strstr(rr_last_error(), "MAX_TEXTURE_SIZE") != NULL,
              "resize max_texture_size message");
        CHECK(mock_calls[EV_GEN_TEXTURES] == gen_t,
              "unsupported resize makes no GL calls");
    }
    CHECK(rr__core_rt_size(&rw, &rh) == RR_OK && rw == 640 && rh == 360,
          "unsupported resize keeps old rt");

    /* Failure on scene FBO check: new objects cleaned, old RT intact. */
    {
        int gen_t = mock_calls[EV_GEN_TEXTURES];
        int checks = mock_calls[EV_CHECK_FBO_STATUS];
        int live_before = mock_live_tex;
        mock_fail_status_at = checks + 1;
        CHECK(rr_resize(800, 600) == (mt_status)RR_ERR_GL,
              "resize scene FBO failure -> GL error");
        CHECK(strstr(rr_last_error(), "scene framebuffer incomplete") != NULL,
              "resize scene FBO error message");
        CHECK(mock_calls[EV_GEN_TEXTURES] == gen_t + 1,
              "failed resize attempted RT creation");
        CHECK(mock_live_tex == live_before && mock_live_fbo == 2,
              "failed resize cleaned partial RT");
        CHECK(find_alive_tex_with_size(640, 360) == 3,
              "old RT survives failed resize");
        CHECK(mock_cur_fbo == 0, "failed resize leaves FBO unbound");
        CHECK(rr__core_rt_size(&rw, &rh) == RR_OK && rw == 640 && rh == 360,
              "old rt size reported after failed resize");
        mock_fail_status_at = 0;
    }

    /* Failure on post FBO check. */
    {
        int checks = mock_calls[EV_CHECK_FBO_STATUS];
        mock_fail_status_at = checks + 2;
        CHECK(rr_resize(800, 600) == (mt_status)RR_ERR_GL,
              "resize post FBO failure -> GL error");
        CHECK(strstr(rr_last_error(), "post framebuffer incomplete") != NULL,
              "resize post FBO error message");
        CHECK(mock_live_tex == 3 && mock_live_fbo == 2,
              "post FBO failure cleaned partial RT");
        CHECK(find_alive_tex_with_size(640, 360) == 3,
              "old RT survives post FBO failure");
        mock_fail_status_at = 0;
    }

    /* Failure via get_error during resize. */
    {
        mock_error_code = 0x0500u;
        CHECK(rr_resize(800, 600) == (mt_status)RR_ERR_GL,
              "resize GL error -> GL error");
        CHECK(strstr(rr_last_error(), "GL error 0x0500") != NULL,
              "resize GL error message names code");
        CHECK(mock_live_tex == 3 && mock_live_fbo == 2,
              "resize GL error cleaned partial RT");
        CHECK(find_alive_tex_with_size(640, 360) == 3,
              "old RT survives GL error");
        mock_error_code = 0u;
    }

    CHECK(rr_resize(1024, 576) == (mt_status)RR_OK,
          "resize succeeds after failures");
    CHECK(rr__core_rt_size(&rw, &rh) == RR_OK && rw == 1024 && rh == 576,
          "resize after failures rt size");
    CHECK(mock_live_tex == 3 && mock_live_fbo == 2, "resize after failures live");
    CHECK(mock_protocol_errors == 0, "resize protocol errors");
    rr_shutdown();
    CHECK(rr_resize(640, 360) == (mt_status)RR_ERR_STATE,
          "resize after shutdown -> state");
    CHECK(strstr(rr_last_error(), "not initialized") != NULL,
          "resize state message");
    CHECK(rr__core_unbind_gl() == RR_OK, "resize unbind");
}

static void test_init_errors_and_cleanup(void) {
    rr_gl_api gl;
    rr_config cfg;
    rr_config bad;

    ensure_clean();
    /* Without a bound table rr_init returns RR_ERR_GL (cpu smoke contract). */
    cfg = make_cfg(320, 240, RR_QUALITY_LOW, 100, RR_SHADER_GLSL120);
    CHECK(rr_init(&cfg) == (mt_status)RR_ERR_GL,
          "init without bound GL table -> GL error");
    CHECK(strstr(rr_last_error(), "GL API table") != NULL,
          "init no table message");
    CHECK(rr_shader_is_initialized() == 0,
          "failed init leaves shader runtime uninitialized");

    CHECK(rr__core_bind_gl(&(rr_gl_api){0}) == RR_ERR_INVALID,
          "bind zeroed table -> invalid");
    gl = make_mock_gl();
    CHECK(rr__core_bind_gl(&gl) == RR_OK, "errors bind");

    /* Config validation, no GL calls on bad config. */
    reset_mock();
    CHECK(rr_init(NULL) == (mt_status)RR_ERR_INVALID, "init NULL -> invalid");
    CHECK(strstr(rr_last_error(), "NULL") != NULL, "init NULL message");
    bad = cfg;
    bad.struct_size = 0u;
    CHECK(rr_init(&bad) == (mt_status)RR_ERR_INVALID,
          "init bad struct_size -> invalid");
    CHECK(strstr(rr_last_error(), "struct_size") != NULL,
          "init struct_size message");
    bad = cfg;
    bad.struct_size = (uint32_t)sizeof(cfg) + 4u;
    CHECK(rr_init(&bad) == (mt_status)RR_ERR_INVALID,
          "init oversized struct_size -> invalid");
    bad = cfg;
    bad.dialect = (rr_shader_dialect)99;
    CHECK(rr_init(&bad) == (mt_status)RR_ERR_INVALID,
          "init bad dialect -> invalid");
    CHECK(strstr(rr_last_error(), "dialect") != NULL,
          "init dialect message");
    bad = cfg;
    bad.quality = (rr_quality)99;
    CHECK(rr_init(&bad) == (mt_status)RR_ERR_INVALID,
          "init bad quality -> invalid");
    CHECK(strstr(rr_last_error(), "quality") != NULL,
          "init quality message");
    bad = cfg;
    bad.quality = (rr_quality)(-1);
    CHECK(rr_init(&bad) == (mt_status)RR_ERR_INVALID,
          "init negative quality -> invalid");
    bad = cfg;
    bad.width = -1;
    CHECK(rr_init(&bad) == (mt_status)RR_ERR_INVALID,
          "init negative width -> invalid");
    CHECK(strstr(rr_last_error(), "width/height") != NULL,
          "init negative width message");
    bad = cfg;
    bad.height = -2;
    CHECK(rr_init(&bad) == (mt_status)RR_ERR_INVALID,
          "init negative height -> invalid");
    bad = cfg;
    bad.width = 100000;
    CHECK(rr_init(&bad) == (mt_status)RR_ERR_INVALID,
          "init huge width -> invalid");
    bad = cfg;
    bad.internal_scale_pct = 24;
    CHECK(rr_init(&bad) == (mt_status)RR_ERR_INVALID,
          "init scale 24 -> invalid");
    CHECK(strstr(rr_last_error(), "internal_scale_pct") != NULL,
          "init scale message");
    bad = cfg;
    bad.internal_scale_pct = 201;
    CHECK(rr_init(&bad) == (mt_status)RR_ERR_INVALID,
          "init scale 201 -> invalid");
    bad = cfg;
    bad.internal_scale_pct = -5;
    CHECK(rr_init(&bad) == (mt_status)RR_ERR_INVALID,
          "init scale -5 -> invalid");
    CHECK(mock_event_count == 0, "invalid configs make no GL calls");
    CHECK(!rr_shader_is_initialized(), "invalid configs leave shader uninit");

    /* 25% and 200% scale are accepted. */
    reset_mock();
    bad = make_cfg(400, 200, RR_QUALITY_LOW, 25, RR_SHADER_GLSL120);
    CHECK(rr_init(&bad) == (mt_status)RR_OK, "scale 25 accepted");
    rr_shutdown();
    reset_mock();
    bad = make_cfg(400, 200, RR_QUALITY_LOW, 200, RR_SHADER_GLSL120);
    CHECK(rr_init(&bad) == (mt_status)RR_OK, "scale 200 accepted");
    rr_shutdown();

    /* get_integer failure: max_texture_size 0. */
    reset_mock();
    mock_override_int((int)RR_GL_MAX_TEXTURE_SIZE, 0);
    CHECK(rr_init(&cfg) == (mt_status)RR_ERR_GL,
          "init get_integer 0 -> GL error");
    CHECK(strstr(rr_last_error(), "MAX_TEXTURE_SIZE") != NULL,
          "init get_integer message names limit");
    CHECK(mock_calls[EV_GEN_TEXTURES] == 0 &&
              mock_calls[EV_GEN_FRAMEBUFFERS] == 0,
          "get_integer failure makes no GL objects");
    CHECK(mock_live_tex == 0 && mock_live_fbo == 0,
          "get_integer failure leaves no live objects");
    CHECK(!rr_shader_is_initialized(),
          "get_integer failure leaves shader uninitialized");
    {
        rr_caps caps;
        caps.struct_size = (uint32_t)sizeof(caps);
        CHECK(rr_get_caps(&caps) == (mt_status)RR_ERR_STATE,
              "get_integer failure leaves renderer uninitialized");
    }

    /* get_integer failure on another required limit. */
    reset_mock();
    mock_override_int((int)RR_GL_MAX_VERTEX_ATTRIBS, -3);
    CHECK(rr_init(&cfg) == (mt_status)RR_ERR_GL,
          "init negative vertex attribs -> GL error");
    CHECK(strstr(rr_last_error(), "MAX_VERTEX_ATTRIBS") != NULL,
          "negative limit message");
    CHECK(mock_live_tex == 0 && mock_live_fbo == 0,
          "negative limit no live objects");

    /* get_integer small component count (< 4). */
    reset_mock();
    mock_override_int((int)RR_GL_MAX_VARYING_FLOATS, 3);
    CHECK(rr_init(&cfg) == (mt_status)RR_ERR_GL,
          "init varyings < 4 -> GL error");
    CHECK(strstr(rr_last_error(), "VARYING_FLOATS") != NULL,
          "varyings too small message");

    /* Render target larger than caps.max_texture_size -> unsupported. */
    reset_mock();
    mock_override_int((int)RR_GL_MAX_TEXTURE_SIZE, 64);
    bad = make_cfg(320, 240, RR_QUALITY_LOW, 100, RR_SHADER_GLSL120);
    CHECK(rr_init(&bad) == (mt_status)RR_ERR_UNSUPPORTED,
          "init rt over max_texture_size -> unsupported");
    CHECK(strstr(rr_last_error(), "MAX_TEXTURE_SIZE") != NULL,
          "init rt oversized message");
    CHECK(mock_calls[EV_GEN_TEXTURES] == 0, "oversized rt creates no textures");
    CHECK(!rr_shader_is_initialized(),
          "oversized rt leaves shader uninitialized");

    /* Scene FBO incomplete. */
    reset_mock();
    mock_fail_status_at = 1;
    CHECK(rr_init(&cfg) == (mt_status)RR_ERR_GL,
          "init scene FBO incomplete -> GL error");
    CHECK(strstr(rr_last_error(), "scene framebuffer incomplete") != NULL,
          "scene FBO incomplete message");
    CHECK(mock_calls[EV_GEN_TEXTURES] == 1 &&
              mock_calls[EV_GEN_FRAMEBUFFERS] == 1,
          "scene FBO failure created objects");
    CHECK(mock_live_tex == 0 && mock_live_fbo == 0,
          "scene FBO failure cleaned all objects");
    CHECK(mock_calls[EV_DELETE_TEXTURES] == 1 &&
              mock_calls[EV_DELETE_FRAMEBUFFERS] == 1,
          "scene FBO failure deleted created objects");
    CHECK(!rr_shader_is_initialized(),
          "scene FBO failure shuts down shader runtime");
    CHECK(mock_cur_fbo == 0, "scene FBO failure unbinds framebuffer");
    mock_fail_status_at = 0;
    CHECK(rr_init(&cfg) == (mt_status)RR_OK, "init succeeds after scene failure");
    rr_shutdown();

    /* Post FBO incomplete. */
    reset_mock();
    mock_fail_status_at = 2;
    CHECK(rr_init(&cfg) == (mt_status)RR_ERR_GL,
          "init post FBO incomplete -> GL error");
    CHECK(strstr(rr_last_error(), "post framebuffer incomplete") != NULL,
          "post FBO incomplete message");
    CHECK(mock_live_tex == 0 && mock_live_fbo == 0,
          "post FBO failure cleaned all objects");
    CHECK(!rr_shader_is_initialized(),
          "post FBO failure shuts down shader runtime");
    CHECK(mock_cur_fbo == 0, "post FBO failure unbinds framebuffer");
    mock_fail_status_at = 0;
    CHECK(rr_init(&cfg) == (mt_status)RR_OK, "init succeeds after post failure");
    rr_shutdown();

    /* get_error nonzero during init. */
    reset_mock();
    mock_error_code = 0x0502u;
    CHECK(rr_init(&cfg) == (mt_status)RR_ERR_GL,
          "init GL error -> GL error");
    CHECK(strstr(rr_last_error(), "GL error 0x0502") != NULL,
          "init GL error message");
    CHECK(mock_live_tex == 0 && mock_live_fbo == 0,
          "GL error cleaned all objects");
    CHECK(!rr_shader_is_initialized(),
          "GL error shuts down shader runtime");
    mock_error_code = 0u;
    CHECK(rr_init(&cfg) == (mt_status)RR_OK, "init succeeds after GL error");
    rr_shutdown();

    /* gen_textures zero id. */
    reset_mock();
    mock_fail_gen_tex = 1;
    CHECK(rr_init(&cfg) == (mt_status)RR_ERR_GL,
          "init gen_textures zero -> GL error");
    CHECK(strstr(rr_last_error(), "gen_textures") != NULL,
          "gen_textures zero message");
    CHECK(mock_live_tex == 0 && mock_live_fbo == 0,
          "gen_textures zero leaves no objects");
    CHECK(mock_calls[EV_GEN_FRAMEBUFFERS] == 0,
          "gen_textures zero does not create FBOs");
    CHECK(!rr_shader_is_initialized(),
          "gen_textures zero shuts down shader runtime");
    mock_fail_gen_tex = 0;
    CHECK(rr_init(&cfg) == (mt_status)RR_OK, "init succeeds after gen_tex failure");
    rr_shutdown();

    /* gen_framebuffers zero id. */
    reset_mock();
    mock_fail_gen_fbo = 1;
    CHECK(rr_init(&cfg) == (mt_status)RR_ERR_GL,
          "init gen_framebuffers zero -> GL error");
    CHECK(strstr(rr_last_error(), "gen_framebuffers") != NULL,
          "gen_framebuffers zero message");
    CHECK(mock_live_tex == 0 && mock_live_fbo == 0,
          "gen_framebuffers zero cleans textures");
    CHECK(!rr_shader_is_initialized(),
          "gen_framebuffers zero shuts down shader runtime");
    mock_fail_gen_fbo = 0;
    CHECK(rr_init(&cfg) == (mt_status)RR_OK, "init succeeds after gen_fbo failure");
    rr_shutdown();

    CHECK(rr_shader_is_initialized() == 0, "all error tests leave shader uninit");
    CHECK(rr__core_unbind_gl() == RR_OK, "errors unbind");
    CHECK(mock_protocol_errors == 0, "error tests protocol errors");
}

static void test_shader_integration(void) {
    rr_gl_api gl;
    rr_config cfg;
    rr_shader_program* prog = NULL;

    ensure_clean();
    gl = make_mock_gl();
    CHECK(rr__core_bind_gl(&gl) == RR_OK, "shader integration bind");
    reset_mock();
    cfg = make_cfg(320, 240, RR_QUALITY_MEDIUM, 100, RR_SHADER_GLSL120);
    CHECK(rr_init(&cfg) == (mt_status)RR_OK, "shader integration init");
    CHECK(rr_shader_is_initialized() == 1,
          "rr_init initializes shader runtime");
    CHECK(rr_shader_use_named("ui_quad", "solid", &prog) == RR_OK &&
              prog != NULL,
          "rr_shader compiles via table supplied by rr_init");
    CHECK(mock_live_programs == 1 && mock_live_shaders == 0,
          "shader runtime leaves one program, no shaders");
    CHECK(mock_cur_program == (int)rr_shader_program_gl(prog),
          "shader runtime uses program from table");
    CHECK(rr_capture(NULL) == (mt_status)RR_ERR_INVALID,
          "capture stub still validates descriptor");
    CHECK(rr_render_frame(NULL) == (mt_status)RR_ERR_INVALID,
          "render_frame stub still validates descriptor");
    rr_shutdown();
    CHECK(rr_shader_is_initialized() == 0,
          "rr_shutdown shuts down shader runtime");
    CHECK(mock_live_programs == 0 && mock_live_shaders == 0,
          "rr_shutdown deletes cached shader programs");
    CHECK(mock_cur_program == 0, "rr_shutdown unbinds program");
    CHECK(rr_shader_use_named("ui_quad", "solid", &prog) == RR_ERR_STATE,
          "shader runtime unusable after rr_shutdown");
    CHECK(rr__core_unbind_gl() == RR_OK, "shader integration unbind");
    CHECK(mock_protocol_errors == 0, "shader integration protocol errors");
}

static void test_deterministic_sequence(void) {
    rr_gl_api gl;
    rr_config cfg;
    int run;
    int counts[2][EV_COUNT];
    int events[2];
    static int kinds[2][MOCK_MAX_EVENTS];
    int i;

    ensure_clean();
    gl = make_mock_gl();
    CHECK(rr__core_bind_gl(&gl) == RR_OK, "determinism bind");
    cfg = make_cfg(320, 240, RR_QUALITY_MEDIUM, 100, RR_SHADER_GLSL120);
    for (run = 0; run < 2; run++) {
        reset_mock();
        CHECK(rr_init(&cfg) == (mt_status)RR_OK, "determinism init");
        CHECK(rr_shader_is_initialized() == 1, "determinism shader init");
        events[run] = mock_event_count;
        for (i = 0; i < EV_COUNT; i++) counts[run][i] = mock_calls[i];
        for (i = 0; i < mock_event_count; i++) {
            kinds[run][i] = mock_events[i].kind;
        }
        if (run == 0) {
            CHECK(mock_event_count == 55,
                  "init performs exactly 55 GL calls");
            CHECK(mock_calls[EV_GEN_TEXTURES] == 1, "seq gen_textures");
            CHECK(mock_calls[EV_BIND_TEXTURE] == 4, "seq bind_texture");
            CHECK(mock_calls[EV_TEX_IMAGE2D] == 3, "seq tex_image2d");
            CHECK(mock_calls[EV_TEX_PARAMETERI] == 12, "seq tex_parameteri");
            CHECK(mock_calls[EV_GEN_FRAMEBUFFERS] == 1, "seq gen_framebuffers");
            CHECK(mock_calls[EV_BIND_FRAMEBUFFER] == 4, "seq bind_framebuffer");
            CHECK(mock_calls[EV_FRAMEBUFFER_TEXTURE2D] == 3,
                  "seq framebuffer_texture2d");
            CHECK(mock_calls[EV_CHECK_FBO_STATUS] == 2, "seq check_fbo");
            CHECK(mock_calls[EV_GET_ERROR] == 1, "seq get_error");
            CHECK(mock_calls[EV_PIXEL_STOREI] == 1, "seq pixel_storei");
            CHECK(mock_calls[EV_GET_STRING] == 4, "seq get_string");
            CHECK(mock_calls[EV_GET_INTEGER] == 7, "seq get_integer");
            CHECK(mock_calls[EV_VIEWPORT] == 1, "seq viewport");
            CHECK(mock_calls[EV_ENABLE] == 2, "seq enable");
            CHECK(mock_calls[EV_DISABLE] == 1, "seq disable");
            CHECK(mock_calls[EV_DEPTH_FUNC] == 1 && mock_calls[EV_DEPTH_MASK] == 1,
                  "seq depth func/mask");
            CHECK(mock_calls[EV_CULL_FACE] == 1 && mock_calls[EV_FRONT_FACE] == 1,
                  "seq cull/front face");
            CHECK(mock_calls[EV_BLEND_FUNC] == 1, "seq blend_func");
            CHECK(mock_calls[EV_CLEAR_COLOR] == 1 &&
                      mock_calls[EV_CLEAR_DEPTH] == 1 &&
                      mock_calls[EV_COLOR_MASK] == 1,
                  "seq clear defaults");
            CHECK(mock_calls[EV_CLEAR] == 0 && mock_calls[EV_READ_PIXELS] == 0,
                  "seq no clear/read_pixels");
            CHECK(mock_calls[EV_GEN_BUFFERS] == 0 &&
                      mock_calls[EV_BIND_BUFFER] == 0 &&
                      mock_calls[EV_BUFFER_DATA] == 0 &&
                      mock_calls[EV_DELETE_BUFFERS] == 0,
                  "seq no buffer calls");
            CHECK(mock_events[0].kind == EV_GET_STRING &&
                      mock_events[1].kind == EV_GET_STRING &&
                      mock_events[2].kind == EV_GET_STRING,
                  "seq starts with renderer/version/glsl strings");
            CHECK(mock_events[3].kind == EV_GET_INTEGER &&
                      mock_events[8].kind == EV_GET_INTEGER,
                  "seq six GL limit queries");
            CHECK(mock_events[9].kind == EV_GET_STRING &&
                      mock_events[10].kind == EV_GET_INTEGER,
                  "seq extensions string then aniso query");
            CHECK(mock_events[11].kind == EV_PIXEL_STOREI,
                  "seq pixel_storei before gen_textures");
            CHECK(mock_events[12].kind == EV_GEN_TEXTURES,
                  "seq gen_textures after pixel_storei");
            CHECK(mock_events[13].kind == EV_BIND_TEXTURE &&
                      mock_events[14].kind == EV_TEX_IMAGE2D,
                  "seq first texture bind/image");
            CHECK(mock_events[32].kind == EV_GEN_FRAMEBUFFERS,
                  "seq gen_framebuffers after textures");
            CHECK(mock_events[54].kind == EV_BIND_FRAMEBUFFER,
                  "seq ends with framebuffer unbind from state reset");
        }
        rr_shutdown();
    }
    CHECK(events[0] == events[1], "deterministic event count across runs");
    {
        int same = 1;
        for (i = 0; i < EV_COUNT; i++) {
            if (counts[0][i] != counts[1][i]) same = 0;
        }
        CHECK(same, "deterministic call counts across runs");
    }
    {
        int same = 1;
        for (i = 0; i < events[0] && i < events[1]; i++) {
            if (kinds[0][i] != kinds[1][i]) same = 0;
        }
        CHECK(same, "deterministic event stream shape across runs");
    }
    CHECK(mock_protocol_errors == 0, "determinism protocol errors");
    CHECK(rr__core_unbind_gl() == RR_OK, "determinism unbind");
}

/* ------------------------------------------------- T-028 resource tests */

static float test_nan_f32(void) {
    uint32_t u = 0x7FC00000u;
    float f;
    memcpy(&f, &u, sizeof(f));
    return f;
}

static float test_inf_f32(void) {
    uint32_t u = 0x7F800000u;
    float f;
    memcpy(&f, &u, sizeof(f));
    return f;
}

static mock_tex* find_tex_l0(int w, int h, int internalformat) {
    int i;
    for (i = 0; i < MOCK_MAX_TEX; i++) {
        mock_tex* t = &mock_textures[i];
        if (!t->alive) continue;
        if (t->level_width[0] == w && t->level_height[0] == h &&
            (internalformat == 0 || t->internalformat == internalformat)) {
            return t;
        }
    }
    return NULL;
}

static void make_tex_desc(rr_texture_desc* d, int w, int h, uint32_t fmt,
                          const void* px, size_t size, uint32_t flags,
                          uint32_t mips) {
    memset(d, 0, sizeof(*d));
    d->struct_size = (uint32_t)sizeof(*d);
    d->width = w;
    d->height = h;
    d->format = fmt;
    d->flags = flags;
    d->mip_count = mips;
    d->row_pitch = 0;
    d->pixels = px;
    d->pixels_size = size;
}

static void make_mesh_desc(rr_mesh_desc* d, uint32_t fmt, uint32_t vc,
                           uint32_t ic, const void* verts, size_t vsize,
                           const void* indices, size_t isize) {
    memset(d, 0, sizeof(*d));
    d->struct_size = (uint32_t)sizeof(*d);
    d->format = fmt;
    d->vertex_count = vc;
    d->index_count = ic;
    d->vertices = verts;
    d->indices = indices;
    d->vertices_size = vsize;
    d->indices_size = isize;
    d->aabb_min[0] = -1.0f;
    d->aabb_min[1] = -2.0f;
    d->aabb_min[2] = -3.0f;
    d->aabb_max[0] = 1.0f;
    d->aabb_max[1] = 2.0f;
    d->aabb_max[2] = 3.0f;
    d->lod_next = 0u;
    d->lod_distance_m = 0.0f;
}

static void expect_tex_error(rr_texture_desc* d, rr_status want,
                             const char* label) {
    int ev = mock_event_count;
    mt_id_t id = 0x12345678u;
    rr_status got;
    char msg[256];
    rr_status st = (rr_status)rr_upload_texture(d, &id);
    got = st;
    snprintf(msg, sizeof(msg), "%s: status %d want %d", label, (int)got,
             (int)want);
    CHECK(got == want, msg);
    snprintf(msg, sizeof(msg), "%s: out_id cleared", label);
    CHECK(id == 0u, msg);
    snprintf(msg, sizeof(msg), "%s: no GL calls", label);
    CHECK(mock_event_count == ev, msg);
    snprintf(msg, sizeof(msg), "%s: error text set", label);
    CHECK(rr_last_error()[0] != '\0', msg);
}

static void expect_mesh_error(rr_mesh_desc* d, rr_status want,
                              const char* label) {
    int ev = mock_event_count;
    mt_id_t id = 0x12345678u;
    rr_status got = (rr_status)rr_upload_mesh(d, &id);
    char msg[256];
    snprintf(msg, sizeof(msg), "%s: status %d want %d", label, (int)got,
             (int)want);
    CHECK(got == want, msg);
    snprintf(msg, sizeof(msg), "%s: out_id cleared", label);
    CHECK(id == 0u, msg);
    snprintf(msg, sizeof(msg), "%s: no GL calls", label);
    CHECK(mock_event_count == ev, msg);
    snprintf(msg, sizeof(msg), "%s: error text set", label);
    CHECK(rr_last_error()[0] != '\0', msg);
}

#ifndef __EMSCRIPTEN__
static int fixture_load(const char* rel, unsigned char** out, size_t* out_size) {
    const char* file = __FILE__;
    const char* p = NULL;
    const char* q = file;
    char path[1024];
    size_t prefix;
    size_t need;
    FILE* fp;
    long sz;
    unsigned char* buf;
    size_t rd;
    *out = NULL;
    *out_size = 0;
    while ((q = strstr(q, "tests")) != NULL) {
        if ((q[5] == '/' || q[5] == '\\') && strstr(q, "unit") != NULL) {
            p = q;
        }
        q += 5;
    }
    if (!p) return 0;
    prefix = (size_t)(p - file);
    need = prefix + 1u + strlen(rel) + 1u;
    if (need > sizeof(path)) return 0;
    memcpy(path, file, prefix);
    path[prefix] = '\0';
    if (prefix > 0u && path[prefix - 1u] != '/' &&
        path[prefix - 1u] != '\\') {
        if (prefix + 1u >= sizeof(path)) return 0;
        path[prefix] = '/';
        prefix++;
        path[prefix] = '\0';
    }
    strcpy(path + prefix, rel);
    fp = fopen(path, "rb");
    if (!fp) return 0;
    if (fseek(fp, 0, SEEK_END) != 0) {
        fclose(fp);
        return 0;
    }
    sz = ftell(fp);
    if (sz <= 0 || fseek(fp, 0, SEEK_SET) != 0) {
        fclose(fp);
        return 0;
    }
    buf = (unsigned char*)malloc((size_t)sz);
    if (!buf) {
        fclose(fp);
        return 0;
    }
    rd = fread(buf, 1, (size_t)sz, fp);
    fclose(fp);
    if (rd != (size_t)sz) {
        free(buf);
        return 0;
    }
    *out = buf;
    *out_size = (size_t)sz;
    return 1;
}
#endif /* !__EMSCRIPTEN__ */

static void test_texture_upload_happy(void) {
    rr_gl_api gl;
    rr_config cfg;
    rr_texture_desc d;
    mt_id_t id = 0u;
    mt_id_t id_r8 = 0u;
    mt_id_t id_rgb = 0u;
    mt_id_t id_dxt1 = 0u;
    mt_id_t id_dxt5 = 0u;
    mt_id_t id_etc1 = 0u;
    mt_id_t id_astc = 0u;
    mt_id_t id_mip = 0u;
    mt_id_t id_mip2 = 0u;
    mt_id_t id_pitch = 0u;
    mt_id_t id_own = 0u;
    rr_stats st;
    rr__core_resource_stats rs;
    unsigned char rgba[4 * 4 * 4];
    unsigned char r8[8 * 8];
    unsigned char rgb565[4 * 4 * 2];
    unsigned char dxt1[16 * 16 / 16 * 8];
    unsigned char dxt5[8 * 16 / 16 * 16];
    unsigned char etc1[8 * 4 / 16 * 8];
    unsigned char astc[4 * 12 / 16 * 16];
    unsigned char mipbuf[32 * 32 * 4 + 16 * 16 * 4 + 8 * 8 * 4 + 4 * 4 * 4];
    unsigned char mipbuf2[16 * 8 * 4 + 8 * 4 * 4];
    unsigned char pitchbuf[24];
    mock_tex* t;
    int ti_before;
    int ct_before;

    memset(rgba, 0x11, sizeof(rgba));
    memset(r8, 0x22, sizeof(r8));
    memset(rgb565, 0x33, sizeof(rgb565));
    memset(dxt1, 0x44, sizeof(dxt1));
    memset(dxt5, 0x55, sizeof(dxt5));
    memset(etc1, 0x66, sizeof(etc1));
    memset(astc, 0x77, sizeof(astc));
    memset(mipbuf, 0x88, sizeof(mipbuf));
    memset(mipbuf2, 0x99, sizeof(mipbuf2));
    memset(pitchbuf, 0xAA, sizeof(pitchbuf));
    pitchbuf[0] = 1; pitchbuf[1] = 2; pitchbuf[2] = 3; pitchbuf[3] = 4;
    pitchbuf[4] = 5; pitchbuf[5] = 6; pitchbuf[6] = 7; pitchbuf[7] = 8;

    ensure_clean();
    gl = make_mock_gl();
    CHECK(rr__core_bind_gl(&gl) == RR_OK, "tex happy bind");
    reset_mock();
    cfg = make_cfg(320, 240, RR_QUALITY_MEDIUM, 100, RR_SHADER_GLSL120);
    CHECK(rr_init(&cfg) == (mt_status)RR_OK, "tex happy init");
    CHECK(mock_live_tex == 3 && mock_live_buf == 0, "tex happy initial live");

    make_tex_desc(&d, 4, 4, RR_TEX_RGBA8, rgba, sizeof(rgba), 0u, 1u);
    CHECK(rr_upload_texture(&d, &id) == (mt_status)RR_OK, "RGBA8 upload ok");
    CHECK(id != 0u, "RGBA8 id nonzero");
    CHECK(rr_last_error()[0] == '\0', "RGBA8 clears error");
    CHECK(mock_live_tex == 4, "RGBA8 live texture count");
    t = find_tex_l0(4, 4, (int)RR_GL_RGBA8);
    CHECK(t != NULL, "RGBA8 mock texture found");
    if (t) {
        CHECK(t->format == (int)RR_GL_RGBA && t->type == (int)RR_GL_UNSIGNED_BYTE,
              "RGBA8 format/type");
        CHECK(t->min_filter == (int)RR_GL_LINEAR &&
                  t->mag_filter == (int)RR_GL_LINEAR,
              "RGBA8 default linear filters");
        CHECK(t->wrap_s == (int)RR_GL_REPEAT && t->wrap_t == (int)RR_GL_REPEAT,
              "RGBA8 default repeat wrap");
        CHECK(t->compressed == 0 && t->pixels_null == 0, "RGBA8 uncompressed data");
        CHECK(t->levels_seen == 1, "RGBA8 one mip level");
    }
    fetch_stats(&st);
    CHECK(st.texture_bytes == 64u, "RGBA8 stats bytes");
    CHECK(rr__core_resource_stats_get(&rs) == RR_OK, "resource stats get");
    CHECK(rs.textures_live == 1u && rs.texture_uploads == 1u,
          "resource stats RGBA8 live/upload");

    make_tex_desc(&d, 8, 8, RR_TEX_R8, r8, sizeof(r8),
                  RR_TEX_FILTER_NEAREST | RR_TEX_WRAP_CLAMP, 1u);
    CHECK(rr_upload_texture(&d, &id_r8) == (mt_status)RR_OK, "R8 upload ok");
    t = find_tex_l0(8, 8, (int)RR_GL_LUMINANCE);
    CHECK(t != NULL, "R8 mock texture found");
    if (t) {
        CHECK(t->format == (int)RR_GL_LUMINANCE && t->type == (int)RR_GL_UNSIGNED_BYTE,
              "R8 format/type (GL_LUMINANCE, replicated to RGB like rr_ref)");
        CHECK(t->min_filter == (int)RR_GL_NEAREST &&
                  t->mag_filter == (int)RR_GL_NEAREST,
              "R8 nearest filters");
        CHECK(t->wrap_s == (int)RR_GL_CLAMP_TO_EDGE &&
                  t->wrap_t == (int)RR_GL_CLAMP_TO_EDGE,
              "R8 clamp wrap");
    }

    make_tex_desc(&d, 4, 4, RR_TEX_RGB565, rgb565, sizeof(rgb565),
                  RR_TEX_WRAP_MIRROR, 1u);
    CHECK(rr_upload_texture(&d, &id_rgb) == (mt_status)RR_OK,
          "RGB565 upload ok");
    t = find_tex_l0(4, 4, (int)RR_GL_RGB565);
    CHECK(t != NULL, "RGB565 mock texture found");
    if (t) {
        CHECK(t->format == (int)RR_GL_RGB &&
                  t->type == (int)RR_GL_UNSIGNED_SHORT_5_6_5,
              "RGB565 format/type");
        CHECK(t->wrap_s == (int)RR_GL_MIRRORED_REPEAT &&
                  t->wrap_t == (int)RR_GL_MIRRORED_REPEAT,
              "RGB565 mirror wrap");
    }

    ct_before = mock_calls[EV_COMPRESSED_TEX_IMAGE2D];
    make_tex_desc(&d, 16, 16, RR_TEX_DXT1, dxt1, sizeof(dxt1), 0u, 1u);
    CHECK(rr_upload_texture(&d, &id_dxt1) == (mt_status)RR_OK, "DXT1 upload ok");
    CHECK(mock_calls[EV_COMPRESSED_TEX_IMAGE2D] == ct_before + 1,
          "DXT1 uses compressed_tex_image2d");
    t = find_tex_l0(16, 16, (int)RR_GL_COMPRESSED_RGB_S3TC_DXT1_EXT);
    CHECK(t != NULL, "DXT1 mock texture found");
    if (t) {
        CHECK(t->compressed == 1 && t->level_size[0] == (int)sizeof(dxt1),
              "DXT1 compressed size 128");
    }

    make_tex_desc(&d, 8, 16, RR_TEX_DXT5, dxt5, sizeof(dxt5), 0u, 1u);
    CHECK(rr_upload_texture(&d, &id_dxt5) == (mt_status)RR_OK, "DXT5 upload ok");
    t = find_tex_l0(8, 16, (int)RR_GL_COMPRESSED_RGBA_S3TC_DXT5_EXT);
    CHECK(t != NULL, "DXT5 mock texture found");
    if (t) {
        CHECK(t->compressed == 1 && t->level_size[0] == (int)sizeof(dxt5),
              "DXT5 compressed size 128");
    }

    make_tex_desc(&d, 8, 4, RR_TEX_ETC1, etc1, sizeof(etc1), 0u, 1u);
    CHECK(rr_upload_texture(&d, &id_etc1) == (mt_status)RR_OK, "ETC1 upload ok");
    t = find_tex_l0(8, 4, (int)RR_GL_ETC1_RGB8_OES);
    CHECK(t != NULL, "ETC1 mock texture found");
    if (t) {
        CHECK(t->compressed == 1 && t->level_size[0] == (int)sizeof(etc1),
              "ETC1 compressed size 16");
    }

    make_tex_desc(&d, 4, 12, RR_TEX_ASTC4x4, astc, sizeof(astc), 0u, 1u);
    CHECK(rr_upload_texture(&d, &id_astc) == (mt_status)RR_OK,
          "ASTC4x4 upload ok");
    t = find_tex_l0(4, 12, (int)RR_GL_COMPRESSED_RGBA_ASTC_4x4_KHR);
    CHECK(t != NULL, "ASTC mock texture found");
    if (t) {
        CHECK(t->compressed == 1 && t->level_size[0] == (int)sizeof(astc),
              "ASTC compressed size 48");
    }

    ti_before = mock_calls[EV_TEX_IMAGE2D];
    make_tex_desc(&d, 32, 32, RR_TEX_RGBA8, mipbuf, sizeof(mipbuf),
                  RR_TEX_FILTER_MIPMAP | RR_TEX_FILTER_NEAREST, 4u);
    CHECK(rr_upload_texture(&d, &id_mip) == (mt_status)RR_OK, "mip upload ok");
    CHECK(mock_calls[EV_TEX_IMAGE2D] == ti_before + 4,
          "four mip levels uploaded");
    t = find_tex_l0(32, 32, (int)RR_GL_RGBA8);
    CHECK(t != NULL, "mip mock texture found");
    if (t) {
        CHECK(t->levels_seen == 0x0F && t->max_level == 3,
              "mips levels 0..3 present");
        CHECK(t->level_width[0] == 32 && t->level_width[1] == 16 &&
                  t->level_width[2] == 8 && t->level_width[3] == 4,
              "mips widths 32/16/8/4");
        CHECK(t->level_height[0] == 32 && t->level_height[1] == 16 &&
                  t->level_height[2] == 8 && t->level_height[3] == 4,
              "mips heights 32/16/8/4");
        CHECK(t->min_filter == (int)RR_GL_NEAREST_MIPMAP_NEAREST,
              "mip nearest min filter");
    }

    make_tex_desc(&d, 16, 8, RR_TEX_RGBA8, mipbuf2, sizeof(mipbuf2),
                  RR_TEX_FILTER_MIPMAP, 2u);
    CHECK(rr_upload_texture(&d, &id_mip2) == (mt_status)RR_OK,
          "linear mip upload ok");
    t = find_tex_l0(16, 8, (int)RR_GL_RGBA8);
    CHECK(t != NULL, "linear mip mock texture found");
    if (t) {
        CHECK(t->levels_seen == 0x03, "two mip levels present");
        CHECK(t->min_filter == (int)RR_GL_LINEAR_MIPMAP_LINEAR,
              "linear mip min filter");
    }

    make_tex_desc(&d, 2, 2, RR_TEX_RGBA8, pitchbuf, sizeof(pitchbuf), 0u, 1u);
    d.row_pitch = 12u;
    CHECK(rr_upload_texture(&d, &id_pitch) == (mt_status)RR_OK,
          "row_pitch upload ok");
    t = find_tex_l0(2, 2, (int)RR_GL_RGBA8);
    CHECK(t != NULL, "row_pitch mock texture found");
    if (t) {
        CHECK(t->level_sample_len[0] == 8, "row_pitch mip0 sample stored");
        CHECK(t->level_sample[0][0] == 1 && t->level_sample[0][7] == 8,
              "row_pitch repacked tight rows");
    }

    make_tex_desc(&d, 4, 4, RR_TEX_RGBA8, rgba, sizeof(rgba),
                  RR_TEX_OWN_DATA, 1u);
    CHECK(rr_upload_texture(&d, &id_own) == (mt_status)RR_OK,
          "OWN_DATA upload ok");
    fetch_stats(&st);
    CHECK(st.texture_bytes ==
              (uint32_t)(64 + 64 + 32 + 128 + 128 + 16 + 48 + 5440 + 640 +
                         24 + 64),
          "texture stats sum after uploads");
    CHECK(mock_live_tex == 3 + 11, "eleven uploaded textures live");
    CHECK(rr__core_resource_stats_get(&rs) == RR_OK, "resource stats all");
    CHECK(rs.textures_live == 11u && rs.texture_uploads == 11u,
          "resource stats 11 textures");
    CHECK(mock_protocol_errors == 0, "texture happy protocol errors");

    rr_release_texture(id_own);
    CHECK(rr__core_resource_stats_get(&rs) == RR_OK, "resource stats release");
    CHECK(rs.textures_live == 10u && rs.texture_releases == 1u,
          "release updates counters");
    CHECK(mock_live_tex == 3 + 10, "release deletes GL texture");

    rr_shutdown();
    CHECK(mock_live_tex == 0 && mock_live_buf == 0,
          "shutdown frees uploaded textures");
    CHECK(rr__core_unbind_gl() == RR_OK, "tex happy unbind");
    CHECK(mock_protocol_errors == 0, "tex happy final protocol errors");
}

static void test_texture_validation_and_atomicity(void) {
    rr_gl_api gl;
    rr_config cfg;
    rr_texture_desc d;
    rr_texture_desc base;
    mt_id_t id = 0u;
    rr_stats st;
    rr__core_resource_stats rs;
    unsigned char px[4 * 4 * 4];
    unsigned char big[8];
    unsigned char dxt[8];
    int ev;
    int del_before;
    int ti_before;

    memset(px, 0x5A, sizeof(px));
    memset(big, 0, sizeof(big));
    memset(dxt, 0, sizeof(dxt));
    ensure_clean();

    make_tex_desc(&base, 4, 4, RR_TEX_RGBA8, px, sizeof(px), 0u, 1u);

    /* Uninitialized states: no GL calls. */
    id = 0x1234u;
    CHECK(rr_upload_texture(&base, &id) == (mt_status)RR_ERR_GL,
          "texture upload unbound -> GL error");
    CHECK(id == 0u, "texture unbound clears out_id");
    CHECK(strstr(rr_last_error(), "GL API table") != NULL,
          "texture unbound message");
    CHECK(mock_event_count == 0, "texture unbound no GL calls");
    CHECK(rr_upload_texture(NULL, &id) == (mt_status)RR_ERR_INVALID,
          "texture NULL desc -> invalid");
    CHECK(rr_upload_texture(&base, NULL) == (mt_status)RR_ERR_INVALID,
          "texture NULL out -> invalid");
    gl = make_mock_gl();
    CHECK(rr__core_bind_gl(&gl) == RR_OK, "tex validation bind");
    id = 0x1234u;
    CHECK(rr_upload_texture(&base, &id) == (mt_status)RR_ERR_STATE,
          "texture upload before init -> state");
    CHECK(id == 0u, "texture before init clears out_id");
    CHECK(strstr(rr_last_error(), "not initialized") != NULL,
          "texture before init message");
    CHECK(mock_event_count == 0, "texture before init no GL calls");
    rr_release_texture(0xDEADBEEFu);
    CHECK(mock_event_count == 0, "release unknown id no GL calls");

    reset_mock();
    cfg = make_cfg(320, 240, RR_QUALITY_MEDIUM, 100, RR_SHADER_GLSL120);
    CHECK(rr_init(&cfg) == (mt_status)RR_OK, "tex validation init");

    /* Invalid descriptors make no GL calls. */
    d = base; d.struct_size = 0u;
    expect_tex_error(&d, RR_ERR_INVALID, "texture bad struct_size");
    d = base; d.width = 0;
    expect_tex_error(&d, RR_ERR_INVALID, "texture width 0");
    d = base; d.height = -1;
    expect_tex_error(&d, RR_ERR_INVALID, "texture negative height");
    d = base; d.format = 8u;
    expect_tex_error(&d, RR_ERR_INVALID, "texture format 8");
    d = base; d.flags = 0x80u;
    expect_tex_error(&d, RR_ERR_INVALID, "texture reserved flag bit");
    d = base; d.flags = RR_TEX_WRAP_CLAMP | RR_TEX_WRAP_MIRROR;
    expect_tex_error(&d, RR_ERR_INVALID, "texture clamp+mirror");
    d = base; d.flags = RR_TEX_FILTER_MIPMAP; d.mip_count = 1u;
    expect_tex_error(&d, RR_ERR_INVALID, "texture mipmap flag without mips");
    d = base; d.mip_count = 0u;
    expect_tex_error(&d, RR_ERR_INVALID, "texture mip_count 0");
    d = base; d.width = 8; d.height = 8; d.mip_count = 5u;
    expect_tex_error(&d, RR_ERR_INVALID, "texture mip_count too large");
    d = base; d.pixels = NULL;
    expect_tex_error(&d, RR_ERR_INVALID, "texture NULL pixels");
    d = base; d.pixels_size = 63u;
    expect_tex_error(&d, RR_ERR_INVALID, "texture pixels_size too small");
    d = base; d.format = RR_TEX_DXT1; d.width = 6; d.height = 4;
    d.pixels = dxt; d.pixels_size = sizeof(dxt);
    expect_tex_error(&d, RR_ERR_INVALID, "texture DXT non-multiple of 4");
    d = base; d.format = RR_TEX_ETC1_ALPHA; d.pixels = big;
    d.pixels_size = sizeof(big);
    expect_tex_error(&d, RR_ERR_UNSUPPORTED, "texture ETC1_ALPHA unsupported");
    d = base; d.width = 2; d.height = 2; d.pixels = px; d.pixels_size = sizeof(px);
    d.row_pitch = 4u;
    expect_tex_error(&d, RR_ERR_INVALID, "texture row_pitch too small");
    d = base; d.width = 2; d.height = 2; d.pixels = px; d.pixels_size = 16u;
    d.row_pitch = 12u;
    expect_tex_error(&d, RR_ERR_INVALID, "texture row_pitch payload too small");
    d = base; d.width = 9000; d.height = 4;
    d.pixels = px; d.pixels_size = 9000u * 4u * 4u;
    expect_tex_error(&d, RR_ERR_BUDGET, "texture exceeds max texture size");
    d = base; d.width = 8192; d.height = 8192;
    d.pixels = px; d.pixels_size = 8192u * 8192u * 4u;
    expect_tex_error(&d, RR_ERR_BUDGET, "texture exceeds byte budget");
    CHECK(mock_live_tex == 3, "invalid texture descriptors leave RT only");
    CHECK(rr__core_resource_stats_get(&rs) == RR_OK &&
              rs.textures_live == 0u && rs.texture_uploads == 0u,
          "invalid texture descriptors do not touch counters");

    /* GL error atomicity. */
    del_before = mock_calls[EV_DELETE_TEXTURES];
    mock_error_code = 0x0500u;
    id = 0x55u;
    CHECK(rr_upload_texture(&base, &id) == (mt_status)RR_ERR_GL,
          "texture GL error -> GL");
    CHECK(strstr(rr_last_error(), "GL error 0x0500") != NULL,
          "texture GL error message names code");
    CHECK(id == 0u, "texture GL error clears out_id");
    CHECK(mock_live_tex == 3, "texture GL error deletes created texture");
    CHECK(mock_calls[EV_DELETE_TEXTURES] == del_before + 1,
          "texture GL error uses delete_textures");
    mock_error_code = 0u;
    CHECK(rr__core_resource_stats_get(&rs) == RR_OK &&
              rs.textures_live == 0u && rs.texture_uploads == 0u,
          "failed texture upload not counted");

    /* gen_textures failure. */
    mock_fail_gen_tex = 1;
    id = 0x55u;
    CHECK(rr_upload_texture(&base, &id) == (mt_status)RR_ERR_GL,
          "texture gen_textures zero -> GL");
    CHECK(strstr(rr_last_error(), "gen_textures") != NULL,
          "texture gen_textures message");
    CHECK(id == 0u && mock_live_tex == 3,
          "texture gen_textures zero leaves no live texture");
    mock_fail_gen_tex = 0;

    /* Successful upload after failures, then double release. */
    ev = mock_event_count;
    CHECK(rr_upload_texture(&base, &id) == (mt_status)RR_OK,
          "texture upload succeeds after failures");
    CHECK(id != 0u && mock_live_tex == 4, "texture live after recovery");
    fetch_stats(&st);
    CHECK(st.texture_bytes == 64u, "texture stats updated after recovery");
    del_before = mock_calls[EV_DELETE_TEXTURES];
    rr_release_texture(id);
    CHECK(mock_live_tex == 3, "release deletes uploaded texture");
    CHECK(mock_calls[EV_DELETE_TEXTURES] == del_before + 1,
          "release calls delete_textures once");
    ev = mock_event_count;
    rr_release_texture(id);
    CHECK(mock_event_count == ev, "double release makes no GL calls");
    CHECK(strstr(rr_last_error(), "already released") != NULL ||
              strstr(rr_last_error(), "unknown") != NULL,
          "double release error message");
    CHECK(mock_protocol_errors == 0, "texture validation protocol errors");

    /* Generation/id reuse: same index gets a new generation. */
    {
        mt_id_t a = 0u;
        mt_id_t b = 0u;
        CHECK(rr_upload_texture(&base, &a) == (mt_status)RR_OK,
              "texture generation upload A");
        rr_release_texture(a);
        CHECK(rr_upload_texture(&base, &b) == (mt_status)RR_OK,
              "texture generation upload B");
        CHECK(a != b, "texture id changes after reuse");
        CHECK((a & 0xFFFFu) == (b & 0xFFFFu),
              "texture slot index reused deterministically");
        CHECK((a >> 16) != (b >> 16), "texture generation incremented");
        rr_release_texture(b);
    }

    /* Shutdown with live resource clears it; upload after shutdown -> state. */
    CHECK(rr_upload_texture(&base, &id) == (mt_status)RR_OK,
          "texture before shutdown upload");
    rr_shutdown();
    CHECK(mock_live_tex == 0, "shutdown deletes all textures");
    ev = mock_event_count;
    CHECK(rr_upload_texture(&base, &id) == (mt_status)RR_ERR_STATE,
          "texture upload after shutdown -> state");
    CHECK(mock_event_count == ev, "texture after shutdown no GL calls");
    CHECK(rr__core_unbind_gl() == RR_OK, "tex validation unbind");
    CHECK(mock_protocol_errors == 0, "tex validation final protocol errors");
    (void)ti_before;
}

static void test_texture_caps_and_bind_validation(void) {
    rr_gl_api gl;
    rr_gl_api bad;
    rr_config cfg;
    rr_texture_desc d;
    mt_id_t id = 0u;
    unsigned char rgba[4 * 4 * 4];
    unsigned char dxt[8];
    unsigned char etc[8];
    unsigned char astc[16];
    int ev;

    memset(rgba, 0, sizeof(rgba));
    memset(dxt, 0, sizeof(dxt));
    memset(etc, 0, sizeof(etc));
    memset(astc, 0, sizeof(astc));
    ensure_clean();
    gl = make_mock_gl();
    bad = gl;
    bad.compressed_tex_image2d = NULL;
    CHECK(rr__core_bind_gl(&bad) == RR_ERR_INVALID,
          "bind missing compressed_tex_image2d -> invalid");
    CHECK(strstr(rr_last_error(), "compressed_tex_image2d") != NULL,
          "missing compressed_tex_image2d named");
    CHECK(rr__core_bind_gl(&gl) == RR_OK, "tex caps bind");
    reset_mock();
    mock_extensions = "";
    cfg = make_cfg(320, 240, RR_QUALITY_MEDIUM, 100, RR_SHADER_GLSL120);
    CHECK(rr_init(&cfg) == (mt_status)RR_OK, "tex caps init no compressed ext");

    ev = mock_event_count;
    make_tex_desc(&d, 4, 4, RR_TEX_DXT1, dxt, sizeof(dxt), 0u, 1u);
    CHECK(rr_upload_texture(&d, &id) == (mt_status)RR_ERR_UNSUPPORTED,
          "DXT1 without S3TC -> unsupported");
    CHECK(strstr(rr_last_error(), "DXT1") != NULL ||
              strstr(rr_last_error(), "S3TC") != NULL,
          "DXT1 unsupported message names format/cap");
    make_tex_desc(&d, 4, 4, RR_TEX_ETC1, etc, sizeof(etc), 0u, 1u);
    CHECK(rr_upload_texture(&d, &id) == (mt_status)RR_ERR_UNSUPPORTED,
          "ETC1 without ETC1 cap -> unsupported");
    CHECK(strstr(rr_last_error(), "ETC1") != NULL,
          "ETC1 unsupported message");
    make_tex_desc(&d, 4, 4, RR_TEX_ASTC4x4, astc, sizeof(astc), 0u, 1u);
    CHECK(rr_upload_texture(&d, &id) == (mt_status)RR_ERR_UNSUPPORTED,
          "ASTC without ASTC cap -> unsupported");
    CHECK(strstr(rr_last_error(), "ASTC") != NULL,
          "ASTC unsupported message");
    CHECK(mock_event_count == ev, "unsupported compressed formats make no GL calls");
    CHECK(mock_live_tex == 3, "unsupported formats create no textures");

    make_tex_desc(&d, 4, 4, RR_TEX_RGBA8, rgba, sizeof(rgba), 0u, 1u);
    CHECK(rr_upload_texture(&d, &id) == (mt_status)RR_OK,
          "RGBA8 works without compressed extensions");
    rr_release_texture(id);
    rr_shutdown();
    CHECK(rr__core_unbind_gl() == RR_OK, "tex caps unbind");
    CHECK(mock_protocol_errors == 0, "tex caps protocol errors");
}

static void test_mesh_upload_happy(void) {
    rr_gl_api gl;
    rr_config cfg;
    rr_mesh_desc d;
    mt_id_t id_non = 0u;
    mt_id_t id_idx = 0u;
    mt_id_t id_spr = 0u;
    mt_id_t id_lod = 0u;
    mt_id_t id_lod0 = 0u;
    rr__core_mesh_info info;
    rr__core_resource_stats rs;
    rr_stats st;
    unsigned char v_sprite[3 * 20];
    unsigned char v_world[3 * 32];
    unsigned char v_prop[4 * 32];
    unsigned char indices[6 * 2];
    unsigned char bad_indices[3 * 2];
    mock_buf* vb;
    mock_buf* ib;
    int ev;
    int gen_before;
    int data_before;

    memset(v_sprite, 0x10, sizeof(v_sprite));
    memset(v_world, 0x20, sizeof(v_world));
    memset(v_prop, 0x30, sizeof(v_prop));
    memset(indices, 0, sizeof(indices));
    indices[0] = 0; indices[1] = 0;
    indices[2] = 1; indices[3] = 0;
    indices[4] = 2; indices[5] = 0;
    indices[6] = 0; indices[7] = 0;
    indices[8] = 2; indices[9] = 0;
    indices[10] = 3; indices[11] = 0;
    memset(bad_indices, 0, sizeof(bad_indices));
    bad_indices[4] = 4;

    ensure_clean();
    gl = make_mock_gl();
    CHECK(rr__core_bind_gl(&gl) == RR_OK, "mesh happy bind");
    reset_mock();
    cfg = make_cfg(320, 240, RR_QUALITY_MEDIUM, 100, RR_SHADER_GLSL120);
    CHECK(rr_init(&cfg) == (mt_status)RR_OK, "mesh happy init");

    ev = mock_event_count;
    make_mesh_desc(&d, RR_VF_WORLD, 3u, 0u, v_world, sizeof(v_world), NULL, 0);
    CHECK(rr_upload_mesh(&d, &id_non) == (mt_status)RR_OK,
          "non-indexed mesh upload ok");
    CHECK(id_non != 0u && rr_last_error()[0] == '\0',
          "non-indexed id and cleared error");
    CHECK(mock_live_buf == 1, "mesh uses one mock buffer slot");
    CHECK(rr__core_mesh_info_get(id_non, &info) == RR_OK, "mesh info non-indexed");
    CHECK(info.format == RR_VF_WORLD && info.vertex_count == 3u &&
              info.index_count == 0u && info.vertex_bytes == 96u &&
              info.index_bytes == 0u,
          "mesh metadata non-indexed");
    CHECK(info.ibo == 0u && info.vbo != 0u, "non-indexed has no IBO");
    CHECK(info.aabb_min[0] == -1.0f && info.aabb_max[2] == 3.0f,
          "mesh aabb stored");
    CHECK(info.lod_next == 0u && info.lod_distance_m == 0.0f,
          "mesh lod default stored");
    vb = &mock_buffers[info.vbo - 1u];
    CHECK(vb->alive && vb->size == 96 && vb->target == (int)RR_GL_ARRAY_BUFFER &&
              vb->data_nonnull,
          "non-indexed VBO uploaded 96 bytes");
    fetch_stats(&st);
    CHECK(st.buffer_bytes == 96u, "mesh buffer_bytes stats");
    CHECK(mock_calls[EV_GEN_BUFFERS] == 1, "non-indexed one gen_buffers call");
    CHECK(mock_calls[EV_BUFFER_DATA] == 1, "non-indexed one buffer_data call");
    CHECK(mock_calls[EV_GET_ERROR] >= 1, "mesh upload checks GL error");
    (void)ev;

    gen_before = mock_calls[EV_GEN_BUFFERS];
    data_before = mock_calls[EV_BUFFER_DATA];
    make_mesh_desc(&d, RR_VF_PROP, 4u, 6u, v_prop, sizeof(v_prop),
                   indices, sizeof(indices));
    CHECK(rr_upload_mesh(&d, &id_idx) == (mt_status)RR_OK,
          "indexed mesh upload ok");
    CHECK(mock_live_buf == 3, "indexed mesh creates VBO+IBO");
    CHECK(mock_calls[EV_GEN_BUFFERS] == gen_before + 1,
          "indexed gen_buffers once for two buffers");
    CHECK(mock_calls[EV_BUFFER_DATA] == data_before + 2,
          "indexed two buffer_data calls");
    CHECK(rr__core_mesh_info_get(id_idx, &info) == RR_OK, "mesh info indexed");
    CHECK(info.format == RR_VF_PROP && info.vertex_count == 4u &&
              info.index_count == 6u && info.vertex_bytes == 128u &&
              info.index_bytes == 12u,
          "mesh metadata indexed");
    CHECK(info.vbo != 0u && info.ibo != 0u && info.vbo != info.ibo,
          "indexed has VBO and IBO");
    vb = &mock_buffers[info.vbo - 1u];
    ib = &mock_buffers[info.ibo - 1u];
    CHECK(vb->alive && vb->size == 128 &&
              vb->target == (int)RR_GL_ARRAY_BUFFER,
          "indexed VBO 128 bytes");
    CHECK(ib->alive && ib->size == 12 &&
              ib->target == (int)RR_GL_ELEMENT_ARRAY_BUFFER,
          "indexed IBO 12 bytes");
    fetch_stats(&st);
    CHECK(st.buffer_bytes == 96u + 128u + 12u, "mesh stats indexed sum");

    make_mesh_desc(&d, RR_VF_SPRITE, 3u, 0u, v_sprite, sizeof(v_sprite), NULL, 0);
    CHECK(rr_upload_mesh(&d, &id_spr) == (mt_status)RR_OK,
          "sprite mesh upload ok");
    CHECK(rr__core_mesh_info_get(id_spr, &info) == RR_OK, "mesh info sprite");
    CHECK(info.format == RR_VF_SPRITE && info.vertex_bytes == 60u,
          "sprite stride 20 bytes");

    /* LOD metadata and lod_next validation. */
    make_mesh_desc(&d, RR_VF_SPRITE, 3u, 0u, v_sprite, sizeof(v_sprite), NULL, 0);
    CHECK(rr_upload_mesh(&d, &id_lod) == (mt_status)RR_OK, "lod target mesh ok");
    make_mesh_desc(&d, RR_VF_WORLD, 3u, 0u, v_world, sizeof(v_world), NULL, 0);
    d.lod_next = id_lod;
    d.lod_distance_m = 12.5f;
    CHECK(rr_upload_mesh(&d, &id_lod0) == (mt_status)RR_OK,
          "mesh with lod_next ok");
    CHECK(rr__core_mesh_info_get(id_lod0, &info) == RR_OK, "mesh info lod");
    CHECK(info.lod_next == id_lod && info.lod_distance_m == 12.5f,
          "lod metadata stored");
    {
        rr_mesh_desc badlod;
        int ev0 = mock_event_count;
        make_mesh_desc(&badlod, RR_VF_WORLD, 3u, 0u, v_world,
                       sizeof(v_world), NULL, 0);
        badlod.lod_next = 0x00020001u;
        expect_mesh_error(&badlod, RR_ERR_INVALID, "mesh unknown lod_next");
        make_mesh_desc(&badlod, RR_VF_WORLD, 3u, 0u, v_world,
                       sizeof(v_world), NULL, 0);
        badlod.lod_distance_m = -1.0f;
        expect_mesh_error(&badlod, RR_ERR_INVALID, "mesh negative lod distance");
        CHECK(mock_event_count == ev0,
              "mesh invalid lod descriptors make no GL calls");
    }

    CHECK(rr__core_resource_stats_get(&rs) == RR_OK, "mesh resource stats");
    CHECK(rs.meshes_live == 5u && rs.mesh_uploads == 5u,
          "mesh counters 5 live/uploads");
    CHECK(mock_protocol_errors == 0, "mesh happy protocol errors");

    /* Release indexed mesh -> deletes both buffers; double release is safe. */
    {
        int del = mock_calls[EV_DELETE_BUFFERS];
        rr_release_mesh(id_idx);
        CHECK(mock_live_buf == 4, "release indexed frees two buffers");
        CHECK(mock_calls[EV_DELETE_BUFFERS] == del + 1,
              "release indexed one delete_buffers(n=2) call");
        ev = mock_event_count;
        rr_release_mesh(id_idx);
        CHECK(mock_event_count == ev, "double mesh release no GL calls");
        CHECK(strstr(rr_last_error(), "already released") != NULL ||
                  strstr(rr_last_error(), "unknown") != NULL,
              "double mesh release message");
    }

    /* Generation/id reuse for meshes. */
    {
        mt_id_t a = 0u;
        mt_id_t b = 0u;
        make_mesh_desc(&d, RR_VF_PROP, 4u, 6u, v_prop, sizeof(v_prop),
                       indices, sizeof(indices));
        CHECK(rr_upload_mesh(&d, &a) == (mt_status)RR_OK,
              "mesh generation upload A");
        rr_release_mesh(a);
        CHECK(rr_upload_mesh(&d, &b) == (mt_status)RR_OK,
              "mesh generation upload B");
        CHECK(a != b && (a & 0xFFFFu) == (b & 0xFFFFu) &&
                  (a >> 16) != (b >> 16),
              "mesh id changes generation on slot reuse");
        rr_release_mesh(b);
    }

    rr_shutdown();
    CHECK(mock_live_buf == 0 && mock_live_tex == 0,
          "shutdown frees mesh buffers");
    CHECK(rr__core_unbind_gl() == RR_OK, "mesh happy unbind");
    CHECK(mock_protocol_errors == 0, "mesh happy final protocol errors");
}

static void test_mesh_validation_and_atomicity(void) {
    rr_gl_api gl;
    rr_config cfg;
    rr_mesh_desc base;
    rr_mesh_desc d;
    mt_id_t id = 0u;
    rr__core_resource_stats rs;
    unsigned char v_world[3 * 32];
    unsigned char v_prop[4 * 32];
    unsigned char idx_ok[6 * 2];
    unsigned char idx_bad[6 * 2];
    unsigned char idx_oob[3 * 2];
    int ev;
    int live;

    memset(v_world, 0, sizeof(v_world));
    memset(v_prop, 0, sizeof(v_prop));
    memset(idx_ok, 0, sizeof(idx_ok));
    memset(idx_bad, 0, sizeof(idx_bad));
    memset(idx_oob, 0, sizeof(idx_oob));
    idx_bad[2] = 1;
    idx_oob[0] = 0; idx_oob[1] = 0;
    idx_oob[2] = 1; idx_oob[3] = 0;
    idx_oob[4] = 4; idx_oob[5] = 0;
    ensure_clean();

    make_mesh_desc(&base, RR_VF_WORLD, 3u, 0u, v_world, sizeof(v_world), NULL, 0);
    id = 0x777u;
    CHECK(rr_upload_mesh(&base, &id) == (mt_status)RR_ERR_GL,
          "mesh upload unbound -> GL");
    CHECK(id == 0u && mock_event_count == 0, "mesh unbound clears id, no GL");
    CHECK(rr_upload_mesh(NULL, &id) == (mt_status)RR_ERR_INVALID,
          "mesh NULL desc -> invalid");
    CHECK(rr_upload_mesh(&base, NULL) == (mt_status)RR_ERR_INVALID,
          "mesh NULL out -> invalid");
    gl = make_mock_gl();
    CHECK(rr__core_bind_gl(&gl) == RR_OK, "mesh validation bind");
    id = 0x777u;
    CHECK(rr_upload_mesh(&base, &id) == (mt_status)RR_ERR_STATE,
          "mesh upload before init -> state");
    CHECK(id == 0u && mock_event_count == 0,
          "mesh before init clears id, no GL");
    reset_mock();
    cfg = make_cfg(320, 240, RR_QUALITY_MEDIUM, 100, RR_SHADER_GLSL120);
    CHECK(rr_init(&cfg) == (mt_status)RR_OK, "mesh validation init");

    d = base; d.struct_size = 0u;
    expect_mesh_error(&d, RR_ERR_INVALID, "mesh bad struct_size");
    d = base; d.format = 3u;
    expect_mesh_error(&d, RR_ERR_INVALID, "mesh format 3");
    d = base; d.vertex_count = 0u;
    expect_mesh_error(&d, RR_ERR_INVALID, "mesh vertex_count 0");
    d = base; d.vertex_count = 60001u;
    expect_mesh_error(&d, RR_ERR_BUDGET, "mesh vertex_count over 60000");
    d = base; d.vertices = NULL;
    expect_mesh_error(&d, RR_ERR_INVALID, "mesh NULL vertices");
    d = base; d.vertices_size = 95u;
    expect_mesh_error(&d, RR_ERR_INVALID, "mesh vertices_size too small");
    d = base; d.index_count = 3u;
    expect_mesh_error(&d, RR_ERR_INVALID, "mesh indices NULL");
    d = base; d.index_count = 3u; d.indices = idx_ok; d.indices_size = 4u;
    expect_mesh_error(&d, RR_ERR_INVALID, "mesh indices_size too small");
    d = base; d.index_count = 4u; d.indices = idx_ok; d.indices_size = 8u;
    expect_mesh_error(&d, RR_ERR_INVALID, "mesh index_count not *3");
    d = base; d.format = RR_VF_PROP; d.vertex_count = 4u;
    d.vertices = v_prop; d.vertices_size = sizeof(v_prop);
    d.index_count = 6u; d.indices = idx_ok; d.indices_size = sizeof(idx_ok);
    d.aabb_min[0] = test_nan_f32();
    expect_mesh_error(&d, RR_ERR_INVALID, "mesh NaN aabb");
    d = base; d.aabb_min[0] = 5.0f; d.aabb_max[0] = 1.0f;
    expect_mesh_error(&d, RR_ERR_INVALID, "mesh inverted aabb");
    d = base; d.format = RR_VF_PROP; d.vertex_count = 4u;
    d.vertices = v_prop; d.vertices_size = sizeof(v_prop);
    d.index_count = 3u; d.indices = idx_oob; d.indices_size = sizeof(idx_oob);
    expect_mesh_error(&d, RR_ERR_INVALID, "mesh index out of vertex range");
    d = base; d.index_count = 5u; d.indices = idx_bad;
    d.indices_size = sizeof(idx_bad);
    expect_mesh_error(&d, RR_ERR_INVALID, "mesh non-multiple index_count");
    d = base; d.lod_distance_m = test_nan_f32();
    expect_mesh_error(&d, RR_ERR_INVALID, "mesh NaN lod distance");
    d = base; d.lod_next = 0x00030001u;
    expect_mesh_error(&d, RR_ERR_INVALID, "mesh unknown lod_next");
    CHECK(mock_live_buf == 0, "invalid meshes create no buffers");
    CHECK(rr__core_resource_stats_get(&rs) == RR_OK &&
              rs.meshes_live == 0u && rs.mesh_uploads == 0u,
          "invalid meshes do not touch counters");

    /* GL error atomicity. */
    live = mock_live_buf;
    mock_error_code = 0x0500u;
    make_mesh_desc(&d, RR_VF_PROP, 4u, 6u, v_prop, sizeof(v_prop),
                   idx_ok, sizeof(idx_ok));
    id = 0x99u;
    CHECK(rr_upload_mesh(&d, &id) == (mt_status)RR_ERR_GL,
          "mesh GL error -> GL");
    CHECK(strstr(rr_last_error(), "GL error 0x0500") != NULL,
          "mesh GL error message");
    CHECK(id == 0u && mock_live_buf == live,
          "mesh GL error cleans buffers and clears id");
    mock_error_code = 0u;

    mock_fail_gen_buf = 1;
    id = 0x99u;
    CHECK(rr_upload_mesh(&d, &id) == (mt_status)RR_ERR_GL,
          "mesh gen_buffers zero -> GL");
    CHECK(strstr(rr_last_error(), "gen_buffers") != NULL,
          "mesh gen_buffers message");
    CHECK(id == 0u && mock_live_buf == live, "gen_buffers zero no live buffers");
    mock_fail_gen_buf = 0;

    ev = mock_event_count;
    CHECK(rr_upload_mesh(&d, &id) == (mt_status)RR_OK,
          "mesh succeeds after failures");
    CHECK(mock_live_buf == live + 2, "mesh recovery live buffers");
    rr_release_mesh(id);
    CHECK(mock_live_buf == live, "mesh recovery release");
    ev = mock_event_count;
    rr_release_mesh(0xDEADBEEFu);
    CHECK(mock_event_count == ev, "release unknown mesh no GL calls");

    rr_shutdown();
    ev = mock_event_count;
    CHECK(rr_upload_mesh(&d, &id) == (mt_status)RR_ERR_STATE,
          "mesh upload after shutdown -> state");
    CHECK(mock_event_count == ev, "mesh after shutdown no GL calls");
    CHECK(rr__core_unbind_gl() == RR_OK, "mesh validation unbind");
    CHECK(mock_protocol_errors == 0, "mesh validation protocol errors");
}

static void test_mesh_geometry_budget(void) {
    rr_gl_api gl;
    rr_config cfg;
    rr_mesh_desc d;
    mt_id_t ids[13];
    static unsigned char big_vertices[60000 * 32];
    rr__core_resource_stats rs;
    int i;

    memset(big_vertices, 0, sizeof(big_vertices));
    ensure_clean();
    gl = make_mock_gl();
    CHECK(rr__core_bind_gl(&gl) == RR_OK, "mesh budget bind");
    reset_mock();
    cfg = make_cfg(64, 64, RR_QUALITY_MEDIUM, 100, RR_SHADER_GLSL120);
    CHECK(rr_init(&cfg) == (mt_status)RR_OK, "mesh budget init");

    make_mesh_desc(&d, RR_VF_WORLD, 60000u, 0u, big_vertices,
                   sizeof(big_vertices), NULL, 0);
    for (i = 0; i < 13; i++) {
        mt_id_t id = 0u;
        rr_mesh_desc one = d;
        char msg[64];
        snprintf(msg, sizeof(msg), "mesh budget upload %d", i);
        CHECK(rr_upload_mesh(&one, &id) == (mt_status)RR_OK, msg);
        ids[i] = id;
    }
    {
        mt_id_t id = 0u;
        int ev = mock_event_count;
        CHECK(rr_upload_mesh(&d, &id) == (mt_status)RR_ERR_BUDGET,
              "mesh total geometry budget exceeded");
        CHECK(strstr(rr_last_error(), "budget") != NULL,
              "mesh geometry budget message");
        CHECK(id == 0u && mock_event_count == ev,
              "mesh budget failure no GL calls");
    }
    CHECK(rr__core_resource_stats_get(&rs) == RR_OK && rs.meshes_live == 13u,
          "13 meshes live before budget failure");
    rr_shutdown();
    CHECK(mock_live_buf == 0, "mesh budget shutdown frees all");
    CHECK(rr__core_unbind_gl() == RR_OK, "mesh budget unbind");
    CHECK(mock_protocol_errors == 0, "mesh budget protocol errors");
    (void)ids;
}

static void test_draw_list_api(void) {
    rr_draw_list* dl;
    rr_draw_cmd c;
    uint32_t i;
    uint32_t t_off;
    static char big[RR_MAX_TEXT_BYTES + 16u];
    rr_stats st;

    ensure_clean();
    rr_reset_stats();
    memset(&c, 0, sizeof(c));
    c.struct_size = (uint32_t)sizeof(c);
    c.kind = (uint32_t)RR_CMD_QUAD;
    c.rect[2] = 10.0f;
    c.rect[3] = 5.0f;
    c.color = 0xFF112233u;

    CHECK(rr_draw_list_begin(RR_PASS_WORLD) == NULL,
          "draw list rejects scene pass");
    dl = rr_draw_list_begin(RR_PASS_UI);
    CHECK(dl != NULL, "draw list begin UI");
    CHECK(rr_draw_list_begin(RR_PASS_UI) == NULL,
          "second open draw list rejected");
    rr_draw_list_end(dl);
    dl = rr_draw_list_begin(RR_PASS_UI);
    CHECK(dl != NULL, "draw list reopen after end");

    /* Layer ordering + stable sort for equal layers. */
    c.layer = 5u;
    c.color = 0x00000005u;
    CHECK(rr_draw_list_push(dl, &c) == (mt_status)RR_OK, "push layer 5");
    c.layer = 1u;
    c.color = 0x00000001u;
    CHECK(rr_draw_list_push(dl, &c) == (mt_status)RR_OK, "push layer 1 first");
    c.color = 0x00000002u;
    CHECK(rr_draw_list_push(dl, &c) == (mt_status)RR_OK, "push layer 1 second");
    c.layer = 3u;
    c.color = 0x00000003u;
    CHECK(rr_draw_list_push(dl, &c) == (mt_status)RR_OK, "push layer 3");
    t_off = rr_draw_list_text(dl, "abc", 3u);
    CHECK(t_off == 0u && rr_last_error()[0] == '\0', "text first offset 0");
    CHECK(rr_draw_list_text(dl, "de", 2u) == 3u, "text second offset 3");
    c.kind = (uint32_t)RR_CMD_TEXT;
    c.text_offset = t_off;
    c.text_len = 3u;
    c.layer = 4u;
    c.color = 0x00000004u;
    CHECK(rr_draw_list_push(dl, &c) == (mt_status)RR_OK, "push TEXT");

    /* Validation. */
    CHECK(rr_draw_list_push(NULL, &c) == (mt_status)RR_ERR_INVALID,
          "push NULL list invalid");
    CHECK(rr_draw_list_push(dl, NULL) == (mt_status)RR_ERR_INVALID,
          "push NULL cmd invalid");
    {
        rr_draw_cmd bad = c;
        bad.struct_size = 4u;
        CHECK(rr_draw_list_push(dl, &bad) == (mt_status)RR_ERR_INVALID,
              "push bad struct_size");
        bad = c;
        bad.kind = 99u;
        CHECK(rr_draw_list_push(dl, &bad) == (mt_status)RR_ERR_INVALID,
              "push bad kind");
        bad = c;
        bad.rect[0] = test_nan_f32();
        CHECK(rr_draw_list_push(dl, &bad) == (mt_status)RR_ERR_INVALID,
              "push non-finite rect");
        bad = c;
        bad.transform[3] = test_inf_f32();
        CHECK(rr_draw_list_push(dl, &bad) == (mt_status)RR_ERR_INVALID,
              "push non-finite transform");
        bad = c;
        bad.material = 0x0001u;
        CHECK(rr_draw_list_push(dl, &bad) == (mt_status)RR_ERR_INVALID,
              "push unknown material rejected");
        bad = c;
        bad.text_offset = 100u;
        CHECK(rr_draw_list_push(dl, &bad) == (mt_status)RR_ERR_INVALID,
              "push text range outside arena");
    }
    CHECK(rr_last_error()[0] != '\0', "push error text set");

    /* Text arena overflow. */
    memset(big, 'x', sizeof(big));
    CHECK(rr_draw_list_text(dl, big, (size_t)RR_MAX_TEXT_BYTES + 1u) == 0u,
          "text overflow returns 0");
    CHECK(rr_last_error()[0] != '\0', "text overflow sets error");
    CHECK(rr_draw_list_text(dl, big, (size_t)RR_MAX_TEXT_BYTES - 5u) == 5u,
          "text fills remaining arena");
    CHECK(rr_draw_list_text(dl, "z", 1u) == 0u, "text arena full returns 0");

    rr_draw_list_end(dl);
    CHECK(rr__draw_list_ready(RR_PASS_UI) != 0, "list ready after end");
    CHECK(rr__draw_list_count() == 5u, "list count 5");
    {
        static const uint32_t want_color[5] = {
            0x00000001u, 0x00000002u, 0x00000003u, 0x00000004u, 0x00000005u
        };
        static const uint32_t want_layer[5] = { 1u, 1u, 3u, 4u, 5u };
        for (i = 0u; i < 5u; i++) {
            const rr_draw_cmd* p = rr__draw_list_cmd(i);
            CHECK(p != NULL && p->layer == want_layer[i] &&
                      p->color == want_color[i],
                  "draw list stable layer order");
        }
    }
    CHECK(rr__draw_list_cmd(99u) == NULL, "draw list cmd out of range NULL");

    /* Push after end is rejected; end(NULL) is a no-op. */
    c.kind = (uint32_t)RR_CMD_QUAD;
    c.text_offset = 0u;
    c.text_len = 0u;
    CHECK(rr_draw_list_push(dl, &c) == (mt_status)RR_ERR_STATE,
          "push after end rejected");
    CHECK(rr_draw_list_text(dl, "q", 1u) == 0u, "text after end rejected");
    rr_draw_list_end(NULL);
    CHECK(rr__draw_list_count() == 5u, "end(NULL) does not clear list");

    /* Command overflow increments rr_stats.overflow_cmds. */
    rr_reset_stats();
    dl = rr_draw_list_begin(RR_PASS_UI);
    CHECK(dl != NULL, "begin overflow list");
    c.struct_size = (uint32_t)sizeof(c);
    c.kind = (uint32_t)RR_CMD_QUAD;
    c.text_offset = 0u;
    c.text_len = 0u;
    c.layer = 0u;
    for (i = 0u; i < RR_MAX_DRAW_CMDS; i++) {
        c.color = i;
        if (rr_draw_list_push(dl, &c) != (mt_status)RR_OK) {
            CHECK(0, "push up to max succeeds");
            break;
        }
    }
    c.color = 0xFFFFFFFFu;
    CHECK(rr_draw_list_push(dl, &c) == (mt_status)RR_ERR_BUDGET,
          "command 4097 dropped with BUDGET");
    fetch_stats(&st);
    CHECK(st.overflow_cmds == 1u, "command overflow counted in stats");
    CHECK(rr_last_error()[0] != '\0', "overflow error text set");
    rr_draw_list_end(dl);
    CHECK(rr__draw_list_count() == RR_MAX_DRAW_CMDS, "count capped at arena");

    /* Empty ended list is not ready and render-safe. */
    dl = rr_draw_list_begin(RR_PASS_UI);
    CHECK(dl != NULL, "begin empty list");
    rr_draw_list_end(dl);
    CHECK(rr__draw_list_ready(RR_PASS_UI) == 0, "empty list not ready");
    CHECK(rr__draw_list_count() == 0u, "empty list count 0");
    rr_shutdown();
}

#ifndef __EMSCRIPTEN__
static void test_level_upload_synthetic(void) {
    rr_gl_api gl;
    rr_config cfg;
    unsigned char* data = NULL;
    unsigned char* data2 = NULL;
    size_t size = 0;
    size_t size2 = 0;
    rr_level_gpu* lvl = NULL;
    rr_level_gpu* lvl2 = NULL;
    uint32_t id1;
    uint32_t id2;
    rr_stats st;
    rr__core_resource_stats rs;
    mock_tex* t;
    int ti_before;
    int ct_before;
    int gb_before;
    int bd_before;
    int ev;

    ensure_clean();
    gl = make_mock_gl();
    CHECK(rr__core_bind_gl(&gl) == RR_OK, "level bind");
    reset_mock();
    cfg = make_cfg(320, 240, RR_QUALITY_MEDIUM, 100, RR_SHADER_GLSL120);
    CHECK(rr_init(&cfg) == (mt_status)RR_OK, "level init");

    CHECK(fixture_load("tests/fixtures/rr_ref/synthetic_assets.mtlvl", &data,
                       &size),
          "load synthetic fixture bytes");
    CHECK(data != NULL && size > 0, "synthetic fixture non-empty");
    if (data) {
        CHECK(rr_level_load(data, size, &lvl) == (mt_status)RR_OK,
              "parse synthetic fixture");
        free(data);
    }
    CHECK(lvl != NULL, "synthetic level handle");
    if (!lvl) return;

    CHECK(mock_live_tex == 3 && mock_live_buf == 0, "level initial live");
    ti_before = mock_calls[EV_TEX_IMAGE2D];
    ct_before = mock_calls[EV_COMPRESSED_TEX_IMAGE2D];
    gb_before = mock_calls[EV_GEN_BUFFERS];
    bd_before = mock_calls[EV_BUFFER_DATA];
    CHECK(rr_upload_level(lvl) == (mt_status)RR_OK, "upload synthetic level ok");
    CHECK(rr_last_error()[0] == '\0', "level upload clears error");
    id1 = rr_level_id();
    CHECK(id1 != 0u, "level_id nonzero after upload");
    CHECK(mock_live_tex == 6, "level creates 2 textures + 1 lightmap");
    CHECK(mock_live_buf == 6,
          "level creates 4 mesh buffers + 1 merged static chunk pair");
    CHECK(mock_calls[EV_TEX_IMAGE2D] - ti_before == 2,
          "level uploads RGBA8 + RGB565 lightmap via tex_image2d");
    CHECK(mock_calls[EV_COMPRESSED_TEX_IMAGE2D] - ct_before == 1,
          "level uploads DXT1 via compressed_tex_image2d");
    CHECK(mock_calls[EV_GEN_BUFFERS] - gb_before == 3,
          "level creates two mesh buffer pairs + one merge chunk pair");
    CHECK(mock_calls[EV_BUFFER_DATA] - bd_before == 6,
          "level uploads four mesh buffers + merge vbo/ibo");
    CHECK(mock_protocol_errors == 0, "level upload protocol errors");

    t = find_tex_l0(64, 64, (int)RR_GL_RGBA8);
    CHECK(t != NULL && t->format == (int)RR_GL_RGBA &&
              t->type == (int)RR_GL_UNSIGNED_BYTE && t->compressed == 0,
          "level diffuse texture RGBA8");
    t = find_tex_l0(64, 64, (int)RR_GL_COMPRESSED_RGB_S3TC_DXT1_EXT);
    CHECK(t != NULL && t->compressed == 1 && t->level_size[0] == 2048,
          "level prop texture DXT1 2048 bytes");
    t = find_tex_l0(256, 256, (int)RR_GL_RGB565);
    CHECK(t != NULL && t->format == (int)RR_GL_RGB &&
              t->type == (int)RR_GL_UNSIGNED_SHORT_5_6_5 &&
              t->min_filter == (int)RR_GL_LINEAR &&
              t->wrap_s == (int)RR_GL_CLAMP_TO_EDGE &&
              t->wrap_t == (int)RR_GL_CLAMP_TO_EDGE,
          "level lightmap RGB565 linear clamp");

    fetch_stats(&st);
    CHECK(st.texture_bytes == (uint32_t)(16384 + 2048 + 131072),
          "level stats texture bytes");
    CHECK(st.buffer_bytes == (uint32_t)(2 * (768 + 72) + (768 + 72)),
          "level stats buffer bytes (meshes + merged static chunk)");
    CHECK(rr__core_resource_stats_get(&rs) == RR_OK, "level resource stats");
    CHECK(rs.level_loaded == 1u && rs.level_textures == 2u &&
              rs.level_meshes == 2u && rs.level_lightmaps == 1u &&
              rs.level_uploads == 1u && rs.textures_live == 0u &&
              rs.meshes_live == 0u,
          "level resource stats values");

    /* Idempotent re-upload with the same handle: zero GL calls. */
    ev = mock_event_count;
    CHECK(rr_upload_level(lvl) == (mt_status)RR_OK, "level repeat upload ok");
    CHECK(rr_level_id() == id1, "level_id stable on repeat");
    CHECK(mock_event_count == ev, "repeat upload re-binds without GL calls");
    CHECK(mock_live_tex == 6 && mock_live_buf == 6, "repeat upload live counts");
    CHECK(rr__core_resource_stats_get(&rs) == RR_OK &&
              rs.level_uploads == 1u && rs.level_unloads == 0u,
          "repeat upload does not increment upload counter");

    /* Unload frees level resources and resets id. */
    rr_level_unload();
    CHECK(rr_level_id() == 0u, "level_id 0 after unload");
    CHECK(mock_live_tex == 3 && mock_live_buf == 0,
          "level unload frees level GL objects");
    CHECK(mock_protocol_errors == 0, "level unload protocol errors");
    fetch_stats(&st);
    CHECK(st.texture_bytes == 0u && st.buffer_bytes == 0u,
          "level unload clears stats bytes");
    CHECK(rr__core_resource_stats_get(&rs) == RR_OK &&
              rs.level_loaded == 0u && rs.level_textures == 0u &&
              rs.level_meshes == 0u && rs.level_lightmaps == 0u &&
              rs.level_unloads == 1u,
          "level unload stats reset");
    ev = mock_event_count;
    rr_level_unload();
    CHECK(mock_event_count == ev, "second unload is a no-op");
    CHECK(rr_level_id() == 0u, "second unload keeps level_id 0");

    /* Re-upload same handle after unload: same stable id. */
    CHECK(rr_upload_level(lvl) == (mt_status)RR_OK, "level re-upload ok");
    CHECK(rr_level_id() == id1, "level_id stable for handle after unload");
    CHECK(mock_live_tex == 6 && mock_live_buf == 6, "re-upload recreates objects");

    /* Upload a different level: old level resources are freed. */
    CHECK(fixture_load("tests/fixtures/mtlvl/example_level.mtlvl", &data2,
                       &size2),
          "load example fixture bytes");
    if (data2) {
        CHECK(rr_level_load(data2, size2, &lvl2) == (mt_status)RR_OK,
              "parse example fixture");
        free(data2);
    }
    CHECK(lvl2 != NULL, "example level handle");
    if (lvl2) {
        CHECK(rr_upload_level(lvl2) == (mt_status)RR_OK,
              "upload different level ok");
        id2 = rr_level_id();
        CHECK(id2 != 0u && id2 != id1, "different level has different id");
        CHECK(mock_live_tex == 3 && mock_live_buf == 0,
              "different level unloads old GPU objects");
        CHECK(rr__core_resource_stats_get(&rs) == RR_OK &&
                  rs.level_loaded == 1u && rs.level_textures == 0u &&
                  rs.level_meshes == 16u && rs.level_lightmaps == 0u,
              "example level metadata stored");
        CHECK(rr_upload_level(lvl) == (mt_status)RR_OK,
              "switch back to synthetic ok");
        CHECK(rr_level_id() == id1, "switch back restores stable id");
        CHECK(mock_live_tex == 6 && mock_live_buf == 6,
              "switch back recreates synthetic GPU objects");
        rr_level_free(lvl2);
        lvl2 = NULL;
    }

    /* Shutdown with active level releases everything. */
    rr_shutdown();
    CHECK(mock_live_tex == 0 && mock_live_fbo == 0 && mock_live_buf == 0,
          "shutdown frees RT and active level objects");
    CHECK(rr_level_id() == 0u, "shutdown resets level_id");
    CHECK(rr__core_resource_stats_get(&rs) == RR_OK &&
              rs.level_loaded == 0u && rs.textures_live == 0u &&
              rs.meshes_live == 0u && rs.level_textures == 0u,
          "shutdown resets resource state");
    CHECK(rr__core_unbind_gl() == RR_OK, "level unbind after shutdown");
    CHECK(mock_protocol_errors == 0, "level final protocol errors");
    rr_level_free(lvl);
    (void)id2;
}

static void test_level_errors(void) {
    rr_gl_api gl;
    rr_config cfg;
    unsigned char* data = NULL;
    size_t size = 0;
    rr_level_gpu* lvl = NULL;
    rr__core_resource_stats rs;
    int ev;

    ensure_clean();
    CHECK(fixture_load("tests/fixtures/rr_ref/synthetic_assets.mtlvl", &data,
                       &size),
          "level errors fixture bytes");
    if (!data) return;
    CHECK(rr_level_load(data, size, &lvl) == (mt_status)RR_OK,
          "level errors fixture parse");
    free(data);
    if (!lvl) return;

    /* Uninitialized / unbound renderer. */
    CHECK(rr_upload_level(NULL) == (mt_status)RR_ERR_INVALID,
          "upload_level NULL -> invalid");
    ev = mock_event_count;
    CHECK(rr_upload_level(lvl) == (mt_status)RR_ERR_GL,
          "upload_level unbound -> GL error (T-009 contract)");
    CHECK(rr_level_id() == 0u, "unbound upload leaves level_id 0");
    CHECK(mock_event_count == ev, "unbound upload makes no GL calls");
    CHECK(strstr(rr_last_error(), "not initialized") != NULL ||
              strstr(rr_last_error(), "GL API table") != NULL,
          "unbound upload error message");
    rr_level_unload();
    CHECK(rr_last_error()[0] == '\0', "unload clears previous error");

    gl = make_mock_gl();
    CHECK(rr__core_bind_gl(&gl) == RR_OK, "level errors bind");
    ev = mock_event_count;
    CHECK(rr_upload_level(lvl) == (mt_status)RR_ERR_STATE,
          "upload_level before init -> state");
    CHECK(rr_level_id() == 0u && mock_event_count == ev,
          "before-init upload no GL calls");
    reset_mock();
    cfg = make_cfg(320, 240, RR_QUALITY_MEDIUM, 100, RR_SHADER_GLSL120);
    CHECK(rr_init(&cfg) == (mt_status)RR_OK, "level errors init");

    /* Capability preflight failure: no GL calls and no active level. */
    rr_shutdown();
    reset_mock();
    mock_extensions = "";
    CHECK(rr_init(&cfg) == (mt_status)RR_OK, "level errors init without S3TC");
    ev = mock_event_count;
    CHECK(rr_upload_level(lvl) == (mt_status)RR_ERR_UNSUPPORTED,
          "level with DXT1 without S3TC -> unsupported");
    CHECK(strstr(rr_last_error(), "DXT1") != NULL ||
              strstr(rr_last_error(), "S3TC") != NULL,
          "level unsupported format message");
    CHECK(mock_event_count == ev, "unsupported level preflight makes no GL calls");
    CHECK(rr_level_id() == 0u && mock_live_tex == 3 && mock_live_buf == 0,
          "unsupported level leaves renderer untouched");
    CHECK(rr__core_resource_stats_get(&rs) == RR_OK &&
              rs.level_loaded == 0u && rs.level_uploads == 0u,
          "unsupported level not counted");

    /* GL failure mid-upload cleans partial objects atomically. */
    rr_shutdown();
    reset_mock();
    CHECK(rr_init(&cfg) == (mt_status)RR_OK, "level errors re-init default");
    mock_error_code = 0x0500u;
    CHECK(rr_upload_level(lvl) == (mt_status)RR_ERR_GL,
          "level GL error -> GL");
    CHECK(strstr(rr_last_error(), "GL error 0x0500") != NULL,
          "level GL error message names code");
    CHECK(rr_level_id() == 0u, "failed level upload keeps level_id 0");
    CHECK(mock_live_tex == 3 && mock_live_buf == 0,
          "failed level upload cleans partial GPU objects");
    CHECK(rr__core_resource_stats_get(&rs) == RR_OK &&
              rs.level_loaded == 0u && rs.level_textures == 0u &&
              rs.level_meshes == 0u && rs.level_lightmaps == 0u,
          "failed level upload resets level resource counters");
    mock_error_code = 0u;
    CHECK(rr_upload_level(lvl) == (mt_status)RR_OK,
          "level upload succeeds after GL failure");
    CHECK(rr_level_id() != 0u && mock_live_tex == 6 && mock_live_buf == 6,
          "level recovery creates all objects");
    rr_level_unload();

    /* gen_textures failure mid-upload. */
    mock_fail_gen_tex = 1;
    CHECK(rr_upload_level(lvl) == (mt_status)RR_ERR_GL,
          "level gen_textures zero -> GL");
    CHECK(strstr(rr_last_error(), "gen_textures") != NULL,
          "level gen_textures message");
    CHECK(mock_live_tex == 3 && mock_live_buf == 0,
          "level gen_textures failure no partial objects");
    mock_fail_gen_tex = 0;
    CHECK(rr_upload_level(lvl) == (mt_status)RR_OK,
          "level upload works after gen_textures failure");

    rr_shutdown();
    ev = mock_event_count;
    CHECK(rr_upload_level(lvl) == (mt_status)RR_ERR_STATE,
          "upload_level after shutdown -> state");
    CHECK(mock_event_count == ev, "level after shutdown no GL calls");
    CHECK(rr_level_id() == 0u, "level_id 0 after shutdown");
    CHECK(rr__core_unbind_gl() == RR_OK, "level errors unbind");
    CHECK(mock_protocol_errors == 0, "level errors protocol errors");
    rr_level_free(lvl);
}

/* ------------------------------------------------ T-031 frame/capture tests */

static int test_near_f(float a, float b) {
    float d = a - b;
    if (d < 0.0f) d = -d;
    return d < 1e-5f;
}

static void test_make_proj(float proj[16]) {
    const float f = 0.57735027f;
    const float aspect = 16.0f / 9.0f;
    const float n = 0.05f;
    const float fa = 400.0f;
    memset(proj, 0, sizeof(float) * 16u);
    proj[0] = f / aspect;
    proj[5] = f;
    proj[10] = (fa + n) / (n - fa);
    proj[11] = -1.0f;
    proj[14] = (2.0f * fa * n) / (n - fa);
    proj[15] = 0.0f;
}

static void test_make_frame(rr_frame_desc* fd, uint32_t level_id, float px,
                            float py, float pz, int look_plus_z,
                            uint32_t flags) {
    memset(fd, 0, sizeof(*fd));
    fd->struct_size = (uint32_t)sizeof(*fd);
    fd->states = NULL;
    fd->states_prev = NULL;
    fd->state_count = 0;
    fd->alpha = 0.0f;
    fd->osd = NULL;
    fd->level_id = level_id;
    fd->time_of_day = 12.0f;
    fd->time_s = 1.5f;
    /* T-070: legacy scene-only mock frames stay on the NO_POST path; post/UI
     * tests clear RR_FLAG_NO_POST explicitly after building the frame. */
    fd->flags = flags | RR_FLAG_NO_POST;
    fd->analog = NULL;
    memset(fd->cam.view, 0, sizeof(fd->cam.view));
    if (!look_plus_z) {
        fd->cam.view[0] = 1.0f;
        fd->cam.view[5] = 1.0f;
        fd->cam.view[10] = 1.0f;
        fd->cam.view[15] = 1.0f;
        fd->cam.view[12] = -px;
        fd->cam.view[13] = -py;
        fd->cam.view[14] = -pz;
    } else {
        fd->cam.view[0] = -1.0f;
        fd->cam.view[5] = 1.0f;
        fd->cam.view[10] = -1.0f;
        fd->cam.view[15] = 1.0f;
        fd->cam.view[12] = px;
        fd->cam.view[13] = -py;
        fd->cam.view[14] = pz;
    }
    test_make_proj(fd->cam.proj);
    fd->cam.fov_deg = 120.0f;
    fd->cam.cam_tilt_deg = 0.0f;
    fd->cam.lens_k1 = 0.0f;
    fd->cam.lens_k2 = 0.0f;
    fd->cam.pos.x = px;
    fd->cam.pos.y = py;
    fd->cam.pos.z = pz;
    fd->cam.forward.x = 0.0f;
    fd->cam.forward.y = 0.0f;
    fd->cam.forward.z = look_plus_z ? 1.0f : -1.0f;
    fd->cam.near_m = 0.05f;
    fd->cam.far_m = 400.0f;
    fd->cam.aspect = 16.0f / 9.0f;
    fd->viewport[0] = 0u;
    fd->viewport[1] = 0u;
    fd->viewport[2] = 0u;
    fd->viewport[3] = 0u;
}

static rr_level_gpu* test_load_level(const char* rel) {
    unsigned char* data = NULL;
    size_t size = 0;
    rr_level_gpu* lvl = NULL;
    if (!fixture_load(rel, &data, &size)) return NULL;
    if ((rr_status)rr_level_load(data, size, &lvl) != RR_OK) lvl = NULL;
    free(data);
    return lvl;
}

static void expect_frame_error(rr_frame_desc* fd, rr_status want,
                               const char* label) {
    int ev = mock_event_count;
    rr_status got = (rr_status)rr_render_frame(fd);
    char msg[256];
    snprintf(msg, sizeof(msg), "%s: status %d want %d", label, (int)got,
             (int)want);
    CHECK(got == want, msg);
    snprintf(msg, sizeof(msg), "%s: no GL calls", label);
    CHECK(mock_event_count == ev, msg);
    snprintf(msg, sizeof(msg), "%s: error text set", label);
    CHECK(rr_last_error()[0] != '\0', msg);
}

static void test_frame_validation_errors(void) {
    rr_gl_api gl;
    rr_config cfg;
    rr_frame_desc fd;
    rr_frame_desc bad;
    rr_level_gpu* lvl;
    uint32_t id;
    cp_state dummy_state;

    ensure_clean();
    gl = make_mock_gl();
    test_make_frame(&fd, 1u, 0.0f, 1.5f, 7.0f, 0, 0u);
    reset_mock();
    CHECK(rr_render_frame(NULL) == (mt_status)RR_ERR_INVALID,
          "frame NULL -> invalid (unbound)");
    CHECK(rr_render_frame(&fd) == (mt_status)RR_ERR_GL,
          "frame unbound -> GL error (T-009 contract)");
    CHECK(mock_event_count == 0, "frame unbound makes no GL calls");

    CHECK(rr__core_bind_gl(&gl) == RR_OK, "frame validation bind");
    reset_mock();
    CHECK(rr_render_frame(NULL) == (mt_status)RR_ERR_INVALID,
          "frame NULL -> invalid");
    CHECK(rr_render_frame(&fd) == (mt_status)RR_ERR_STATE,
          "frame before init -> state");
    CHECK(mock_event_count == 0, "frame before init no GL calls");

    cfg = make_cfg(320, 240, RR_QUALITY_MEDIUM, 100, RR_SHADER_GLSL120);
    CHECK(rr_init(&cfg) == (mt_status)RR_OK, "frame validation init");
    reset_event_log();
    test_make_frame(&fd, 0u, 0.0f, 1.5f, 7.0f, 0, 0u);
    CHECK(rr_render_frame(&fd) == (mt_status)RR_ERR_STATE,
          "frame without level -> state");
    CHECK(mock_event_count == 0, "frame without level no GL calls");

    lvl = test_load_level("tests/fixtures/rr_ref/synthetic_assets.mtlvl");
    CHECK(lvl != NULL, "frame validation synthetic loaded");
    if (!lvl) return;
    CHECK(rr_upload_level(lvl) == (mt_status)RR_OK, "frame validation upload");
    id = rr_level_id();
    CHECK(id != 0u, "frame validation level id");
    reset_event_log();
    test_make_frame(&fd, id, 0.0f, 1.5f, 7.0f, 0, 0u);

    bad = fd;
    bad.struct_size = 0u;
    expect_frame_error(&bad, RR_ERR_INVALID, "frame bad struct_size");
    bad = fd;
    bad.level_id = id + 1u;
    expect_frame_error(&bad, RR_ERR_INVALID, "frame wrong level_id");
    bad = fd;
    bad.level_id = 0u;
    expect_frame_error(&bad, RR_ERR_INVALID, "frame level_id 0");
    bad = fd;
    memset(bad.cam.view, 0, sizeof(bad.cam.view));
    expect_frame_error(&bad, RR_ERR_INVALID, "frame zero view");
    bad = fd;
    memset(bad.cam.proj, 0, sizeof(bad.cam.proj));
    expect_frame_error(&bad, RR_ERR_INVALID, "frame zero proj");
    bad = fd;
    bad.cam.view[3] = test_nan_f32();
    expect_frame_error(&bad, RR_ERR_INVALID, "frame NaN view");
    bad = fd;
    bad.cam.proj[6] = test_inf_f32();
    expect_frame_error(&bad, RR_ERR_INVALID, "frame Inf proj");
    bad = fd;
    bad.cam.pos.y = test_nan_f32();
    expect_frame_error(&bad, RR_ERR_INVALID, "frame NaN pos");
    bad = fd;
    bad.cam.forward.z = test_inf_f32();
    expect_frame_error(&bad, RR_ERR_INVALID, "frame Inf forward");
    bad = fd;
    bad.cam.fov_deg = test_nan_f32();
    expect_frame_error(&bad, RR_ERR_INVALID, "frame NaN fov");
    bad = fd;
    bad.cam.near_m = 1.0f;
    bad.cam.far_m = 0.5f;
    expect_frame_error(&bad, RR_ERR_INVALID, "frame near > far");
    bad = fd;
    bad.time_of_day = 25.0f;
    expect_frame_error(&bad, RR_ERR_INVALID, "frame bad time_of_day");
    bad = fd;
    bad.time_s = -1.0f;
    expect_frame_error(&bad, RR_ERR_INVALID, "frame negative time_s");
    bad = fd;
    bad.alpha = 1.5f;
    expect_frame_error(&bad, RR_ERR_INVALID, "frame alpha > 1");
    bad = fd;
    bad.flags = 0x100u;
    expect_frame_error(&bad, RR_ERR_INVALID, "frame unknown flag bit");
    bad = fd;
    bad.state_count = -1;
    expect_frame_error(&bad, RR_ERR_INVALID, "frame negative state_count");
    bad = fd;
    bad.state_count = 1;
    bad.states = NULL;
    expect_frame_error(&bad, RR_ERR_INVALID, "frame NULL states count 1");
    memset(&dummy_state, 0, sizeof(dummy_state));
    bad = fd;
    bad.state_count = 0;
    bad.states = &dummy_state;
    expect_frame_error(&bad, RR_ERR_INVALID, "frame states count 0");
    bad = fd;
    bad.viewport[0] = 0u;
    bad.viewport[1] = 0u;
    bad.viewport[2] = 10u;
    bad.viewport[3] = 0u;
    expect_frame_error(&bad, RR_ERR_INVALID, "frame viewport zero h");
    bad = fd;
    bad.viewport[2] = 321u;
    bad.viewport[3] = 10u;
    expect_frame_error(&bad, RR_ERR_INVALID, "frame viewport too wide");
    bad = fd;
    bad.viewport[0] = 10u;
    bad.viewport[2] = 320u;
    bad.viewport[3] = 10u;
    expect_frame_error(&bad, RR_ERR_INVALID, "frame viewport x+w over RT");
    bad = fd;
    bad.viewport[1] = 10u;
    bad.viewport[2] = 10u;
    bad.viewport[3] = 240u;
    expect_frame_error(&bad, RR_ERR_INVALID, "frame viewport y+h over RT");
    bad = fd;
    bad.motion_x = test_nan_f32();
    expect_frame_error(&bad, RR_ERR_INVALID, "frame NaN motion_x");
    bad = fd;
    bad.motion_y = test_inf_f32();
    expect_frame_error(&bad, RR_ERR_INVALID, "frame Inf motion_y");
    bad = fd;
    bad.roll_shear = test_nan_f32();
    expect_frame_error(&bad, RR_ERR_INVALID, "frame NaN roll_shear");
    bad = fd;
    bad.roll_shift_y = test_inf_f32();
    expect_frame_error(&bad, RR_ERR_INVALID, "frame Inf roll_shift_y");
    CHECK(mock_event_count == 0, "frame validation errors make no GL calls");

    rr_shutdown();
    rr_level_free(lvl);
    CHECK(rr__core_unbind_gl() == RR_OK, "frame validation unbind");
    CHECK(mock_protocol_errors == 0, "frame validation protocol errors");
}

static void fetch_frame_stats(rr_stats* st) {
    memset(st, 0, sizeof(*st));
    st->struct_size = (uint32_t)sizeof(*st);
    rr_get_stats(st);
}

static void test_frame_synthetic_render(void) {
    rr_gl_api gl;
    rr_config cfg;
    rr_frame_desc fd;
    rr_level_gpu* lvl;
    uint32_t id;
    rr_stats st;
    rr_stats st2;
    int i;
    int same;
    int saw_clear = 0;
    static int kinds[2][MOCK_MAX_EVENTS];
    static int ea[2][MOCK_MAX_EVENTS];
    static int eb[2][MOCK_MAX_EVENTS];
    int evn[2];
    uint32_t stat_a[2][9];

    ensure_clean();
    gl = make_mock_gl();
    CHECK(rr__core_bind_gl(&gl) == RR_OK, "render bind");
    reset_mock();
    cfg = make_cfg(320, 240, RR_QUALITY_MEDIUM, 100, RR_SHADER_GLSL120);
    CHECK(rr_init(&cfg) == (mt_status)RR_OK, "render init");
    lvl = test_load_level("tests/fixtures/rr_ref/synthetic_assets.mtlvl");
    CHECK(lvl != NULL, "render synthetic loaded");
    if (!lvl) return;
    CHECK(rr_upload_level(lvl) == (mt_status)RR_OK, "render upload level");
    id = rr_level_id();
    CHECK(id != 0u, "render level id");
    reset_event_log();

    test_make_frame(&fd, id, 0.0f, 1.5f, 7.0f, 0, 0u);
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "render frame ok");
    CHECK(rr_last_error()[0] == '\0', "render frame clears error");

    fetch_frame_stats(&st);
    CHECK(st.draw_calls == 3u, "render stats draw_calls 3");
    CHECK(st.triangles == 26u, "render stats triangles 26");
    CHECK(st.batches == 3u, "render stats batches 3");
    CHECK(st.pvs_leafs == 4u, "render stats pvs_leafs 4");
    CHECK(st.visible_leafs == 4u, "render stats visible_leafs 4");
    CHECK(st.objects_culled == 0u, "render stats objects_culled 0");
    CHECK(st.objects_drawn == 2u, "render stats objects_drawn 2");
    CHECK(st.overflow_cmds == 0u, "render stats overflow_cmds 0");
    CHECK(st.state_changes == 7u, "render stats state_changes 7");
    CHECK(st.texture_bytes == (uint32_t)(16384 + 2048 + 131072),
          "render preserves texture_bytes");
    CHECK(st.buffer_bytes == (uint32_t)(2 * (768 + 72) + (768 + 72)),
          "render preserves buffer_bytes");
    CHECK(st.vram_estimate_kb == 750u, "render preserves vram estimate");

    CHECK(mock_calls[EV_CLEAR] == 1, "render clear once");
    for (i = 0; i < mock_event_count; i++) {
        if (mock_events[i].kind == EV_CLEAR &&
            mock_events[i].a ==
                (int)(RR_GL_COLOR_BUFFER_BIT | RR_GL_DEPTH_BUFFER_BIT)) {
            saw_clear = 1;
        }
    }
    CHECK(saw_clear, "render clear color+depth bits");
    CHECK(test_near_f(mock_cc[0], 0.7f) && test_near_f(mock_cc[1], 0.75f) &&
              test_near_f(mock_cc[2], 0.8f) && mock_cc[3] == 1.0f,
          "render clear color from INFO horizon");
    CHECK(mock_cd == 1.0f, "render clear depth 1");
    CHECK(mock_vp_w == 320 && mock_vp_h == 240 && mock_vp_x == 0 &&
              mock_vp_y == 0,
          "render viewport full RT");
    CHECK(mock_calls[EV_BIND_FRAMEBUFFER] >= 2 && mock_cur_fbo == 0,
          "render binds scene FBO and presents");
    CHECK(mock_calls[EV_DRAW_ELEMENTS] == 2, "render two indexed draws");
    CHECK(mock_calls[EV_DRAW_ARRAYS] == 1, "render one sky array draw");
    CHECK(mock_draw_count == 3, "render draw log has 3 draws");
    if (mock_draw_count == 3) {
        CHECK(mock_draws[0].kind == 0 && mock_draws[0].count == 36 &&
                  mock_draws[0].vbo == 3 && mock_draws[0].ibo == 4 &&
                  mock_draws[0].offset == 0,
              "render world draw uses static box mesh buffers");
        CHECK(mock_draws[1].kind == 0 && mock_draws[1].count == 36 &&
                  mock_draws[1].vbo == 5 && mock_draws[1].ibo == 6 &&
                  mock_draws[1].offset == 0,
              "render prop draw uses merged static chunk buffers");
        CHECK(mock_draws[2].kind == 1 && mock_draws[2].count == 6 &&
                  mock_draws[2].ibo == 0,
              "render sky draw is 6-vertex array quad");
    }
    CHECK(mock_calls[EV_VERTEX_ATTRIB_POINTER] == 10,
          "render sets 10 vertex attrib pointers");
    CHECK(mock_saw_world_ca_attrib,
          "world vertex format binds slot 4 a_ca (size 1, offset 15)");
    CHECK(mock_saw_prop_uv_attrib,
          "prop vertex format binds a_uv0 at canonical offset 20");
    CHECK(mock_attrib_offset[2] == 20 && mock_attrib_size[2] == 2 &&
              mock_attrib_type[2] == (int)RR_GL_FLOAT,
          "last prop uv0 pointer is offset 20");
    CHECK(mock_attrib_offset[4] == 16 && mock_attrib_size[4] == 4 &&
              mock_attrib_type[4] == (int)RR_GL_UNSIGNED_BYTE &&
              mock_attrib_norm[4] == (int)RR_GL_TRUE,
          "prop slot 4 a_color at offset 16 RGBA8 normalized");
    CHECK(mock_calls[EV_ENABLE_ATTRIB] == 5, "render enables 5 attribs");
    CHECK(mock_calls[EV_DISABLE_ATTRIB] == 10, "render disables attribs");
    CHECK(mock_calls[EV_UNIFORM_MATRIX4FV] == 3,
          "render uploads 3 mat4 uniforms");
    CHECK(mock_calls[EV_UNIFORM_MATRIX3FV] == 1,
          "render uploads 1 mat3 normal uniform");
    CHECK(mock_calls[EV_UNIFORM1I] == 4, "render sets 4 sampler uniforms");
    CHECK(mock_calls[EV_UNIFORM4F] == 19,
          "render sets 19 vec4 uniforms (incl. sky u_horizon)");
    CHECK(!mock_saw_detail_shader,
          "synthetic level without detail_tex uses world_lightmap base variant");
    CHECK(test_near_f(mock_last_u4[0], 0.7f) &&
              test_near_f(mock_last_u4[1], 0.75f) &&
              test_near_f(mock_last_u4[2], 0.8f) && mock_last_u4[3] == 0.0f,
          "render sky passes INFO horizon_color as u_horizon");
    CHECK(mock_calls[EV_ACTIVE_TEXTURE] >= 4, "render switches texture units");
    CHECK(mock_calls[EV_BIND_TEXTURE] >= 6, "render binds material/lightmap");
    CHECK(mock_live_programs == 3 && mock_live_shaders == 0,
          "render compiles world/prop/sky lazily");
    CHECK(mock_calls[EV_GET_ERROR] == 1, "render checks GL error once");
    CHECK(mock_protocol_errors == 0, "render protocol errors");

    /* Determinism: after warm-up two frames produce identical GL streams. */
    for (int run = 0; run < 2; run++) {
        int j;
        reset_event_log();
        CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "render repeat ok");
        fetch_frame_stats(&st2);
        stat_a[run][0] = st2.draw_calls;
        stat_a[run][1] = st2.triangles;
        stat_a[run][2] = st2.batches;
        stat_a[run][3] = st2.state_changes;
        stat_a[run][4] = st2.pvs_leafs;
        stat_a[run][5] = st2.visible_leafs;
        stat_a[run][6] = st2.objects_culled;
        stat_a[run][7] = st2.objects_drawn;
        stat_a[run][8] = st2.overflow_cmds;
        evn[run] = mock_event_count;
        for (j = 0; j < mock_event_count && j < MOCK_MAX_EVENTS; j++) {
            kinds[run][j] = mock_events[j].kind;
            ea[run][j] = mock_events[j].a;
            eb[run][j] = mock_events[j].b;
        }
    }
    CHECK(evn[0] == evn[1], "render repeat event count equal");
    same = 1;
    for (i = 0; i < evn[0] && i < evn[1] && i < MOCK_MAX_EVENTS; i++) {
        if (kinds[0][i] != kinds[1][i] || ea[0][i] != ea[1][i] ||
            eb[0][i] != eb[1][i]) {
            same = 0;
        }
    }
    CHECK(same, "render repeat event stream identical");
    same = 1;
    for (i = 0; i < 9; i++) {
        if (stat_a[0][i] != stat_a[1][i]) same = 0;
    }
    CHECK(same, "render repeat stats identical");
    CHECK(mock_protocol_errors == 0, "render repeat protocol errors");

    /* Known Stage-4 flags are accepted and remain stubs in this slice. */
    fd.flags = RR_FLAG_VSYNC | RR_FLAG_OSD | RR_FLAG_UI | RR_FLAG_DEBUG |
               RR_FLAG_NO_POST | RR_FLAG_WIREFRAME;
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK,
          "render accepts known Stage-4 flags");
    fetch_frame_stats(&st2);
    CHECK(st2.draw_calls == 3u && st2.triangles == 26u &&
              st2.objects_drawn == 2u,
          "Stage-4 flag stubs do not change scene draws");
    fd.flags = RR_FLAG_NO_POST;

    /* Stats disable/reset. */
    rr_set_stats_enabled(0u);
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK,
          "render with stats disabled ok");
    fetch_frame_stats(&st2);
    CHECK(st2.draw_calls == 0u && st2.triangles == 0u && st2.batches == 0u &&
              st2.state_changes == 0u && st2.pvs_leafs == 0u &&
              st2.visible_leafs == 0u && st2.objects_culled == 0u &&
              st2.objects_drawn == 0u && st2.overflow_cmds == 0u,
          "stats disabled keeps counters zero");
    rr_set_stats_enabled(1u);
    rr_reset_stats();
    fetch_frame_stats(&st2);
    CHECK(st2.draw_calls == 0u && st2.vram_estimate_kb == 750u,
          "reset_stats zeroes counters, keeps vram");
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK,
          "render after stats re-enable ok");
    fetch_frame_stats(&st2);
    CHECK(st2.draw_calls == 3u && st2.triangles == 26u,
          "stats re-enabled after render");
    CHECK(mock_protocol_errors == 0, "render final protocol errors");

    rr_shutdown();
    rr_level_free(lvl);
    CHECK(rr__core_unbind_gl() == RR_OK, "render unbind");
}

static float test_mock_u4(int loc, int k) { return mock_u4_by_loc[loc][k]; }

static void test_snap_events(int* kinds, int* ea, int* eb, int* out_n) {
    int i;
    *out_n = mock_event_count;
    for (i = 0; i < mock_event_count && i < MOCK_MAX_EVENTS; i++) {
        kinds[i] = mock_events[i].kind;
        ea[i] = mock_events[i].a;
        eb[i] = mock_events[i].b;
    }
}

static int test_events_equal(const int* k1, const int* a1, const int* b1, int n1,
                             const int* k2, const int* a2, const int* b2, int n2) {
    int i;
    if (n1 != n2) return 0;
    for (i = 0; i < n1 && i < MOCK_MAX_EVENTS; i++) {
        if (k1[i] != k2[i] || a1[i] != a2[i] || b1[i] != b2[i]) return 0;
    }
    return 1;
}

static void test_frame_post_analog_ui(void) {
    rr_gl_api gl;
    rr_config cfg;
    rr_frame_desc fd;
    rr_level_gpu* lvl;
    uint32_t id;
    rr_stats st;
    mt_analog_params an;
    unsigned char texpx[16];
    rr_texture_desc td;
    mt_id_t tex_id = 0u;
    unsigned char cap[16 * 8 * 4];
    rr_image img;
    static int sk1[MOCK_MAX_EVENTS], sa1[MOCK_MAX_EVENTS], sb1[MOCK_MAX_EVENTS];
    static int sk2[MOCK_MAX_EVENTS], sa2[MOCK_MAX_EVENTS], sb2[MOCK_MAX_EVENTS];
    int sn1 = 0;
    int sn2 = 0;
    int loc;
    int i;

    ensure_clean();
    rr_reset_stats();
    gl = make_mock_gl();
    CHECK(rr__core_bind_gl(&gl) == RR_OK, "post bind");
    reset_mock();
    cfg = make_cfg(320, 240, RR_QUALITY_MEDIUM, 100, RR_SHADER_GLSL120);
    CHECK(rr_init(&cfg) == (mt_status)RR_OK, "post init");
    lvl = test_load_level("tests/fixtures/rr_ref/synthetic_assets.mtlvl");
    CHECK(lvl != NULL, "post synthetic loaded");
    if (!lvl) return;
    CHECK(rr_upload_level(lvl) == (mt_status)RR_OK, "post upload");
    id = rr_level_id();

    /* NO_POST: post/analog/lens ignored; capture reads scene FBO; bit-exact. */
    reset_event_log();
    test_make_frame(&fd, id, 0.0f, 1.5f, 7.0f, 0, RR_FLAG_CAPTURE);
    memset(&an, 0, sizeof(an));
    an.noise = 0.8f;
    an.snow = 0.5f;
    an.chroma_bleed = 0.4f;
    an.ringing = 0.3f;
    an.ghost = 0.2f;
    an.ghost_offset_px = 4.0f;
    an.sync_jitter = 0.5f;
    an.tear = 0.1f;
    an.roll_lines_s = 20.0f;
    an.saturation = 0.5f;
    an.vignette = 0.4f;
    an.chroma_shift_px = 2.0f;
    an.dirt = 0.3f;
    an.agc_gain = 1.2f;
    an.interlace = 0.3f;
    an.noise_seed = 0.37f;
    an.flags = MT_POSTF_NOISE | MT_POSTF_SNOW | MT_POSTF_CHROMA |
               MT_POSTF_RINGING | MT_POSTF_GHOST | MT_POSTF_SYNC |
               MT_POSTF_VIGNETTE | MT_POSTF_CA | MT_POSTF_DIRT |
               MT_POSTF_INTERLACE | MT_POSTF_AGC;
    fd.analog = &an;
    fd.cam.lens_k1 = 0.3f;
    fd.cam.lens_k2 = 0.1f;
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "NO_POST analog frame");
    fetch_stats(&st);
    CHECK(st.draw_calls == 3u && st.triangles == 26u && st.batches == 3u &&
              st.state_changes == 7u,
          "NO_POST ignores post/analog/lens stats");
    CHECK(mock_live_programs == 3 && mock_live_tex == 6,
          "NO_POST creates no post resources/programs");
    CHECK(mock_calls[EV_GEN_TEXTURES] == 0 &&
              mock_calls[EV_TEX_IMAGE2D] == 0 &&
              mock_calls[EV_DRAW_ARRAYS] == 1,
          "NO_POST emits no post GL work");
    reset_event_log();
    memset(&img, 0, sizeof(img));
    img.struct_size = (uint32_t)sizeof(img);
    img.width = 16;
    img.height = 8;
    img.stride = 64;
    img.format = 0u;
    img.data = cap;
    img.capacity = sizeof(cap);
    CHECK(rr_capture(&img) == (mt_status)RR_OK, "NO_POST capture ok");
    CHECK(mock_read_pixels_fbo != 0, "NO_POST capture reads scene FBO");

    /* First post frame (lazy resources + shaders), clean analog=NULL. */
    test_make_frame(&fd, id, 0.0f, 1.5f, 7.0f, 0, RR_FLAG_CAPTURE);
    fd.flags = RR_FLAG_CAPTURE;
    fd.analog = NULL;
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "post clean frame");
    fetch_stats(&st);
    CHECK(st.draw_calls == 6u && st.triangles == 32u && st.batches == 6u,
          "post adds three fullscreen passes");
    CHECK(st.state_changes == 13u,
          "post state_changes counts three passes texture binds");
    CHECK(mock_live_programs == 6 && mock_live_tex == 10,
          "post lazily creates 3 programs (optics/vtx-clean/grade) + 4 textures");
    CHECK(mock_calls[EV_GEN_TEXTURES] == 2 &&
              mock_calls[EV_TEX_IMAGE2D] == 4,
          "post resources + target B created once");
    CHECK(mock_calls[EV_GEN_FRAMEBUFFERS] == 1 &&
              mock_calls[EV_FRAMEBUFFER_TEXTURE2D] == 1,
          "post target B FBO created once");
    CHECK(mock_draw_count == 6 && mock_draws[3].kind == 1 &&
              mock_draws[3].count == 6 && mock_draws[4].kind == 1 &&
              mock_draws[4].count == 6 && mock_draws[5].kind == 1 &&
              mock_draws[5].count == 6,
          "three fullscreen quads drawn after scene");
    CHECK(mock_draws[3].fbo != 0 && mock_draws[4].fbo != 0 &&
              mock_draws[4].fbo != mock_draws[3].fbo &&
              mock_draws[5].fbo == 0,
          "passes target postA -> postB -> default framebuffer");
    CHECK(mock_vp_x == 0 && mock_vp_y == 0 && mock_vp_w == 320 &&
              mock_vp_h == 240 && mock_cur_fbo == 0,
          "post pass 3 viewport on default framebuffer");
    loc = mock_loc_of("u_anim");
    CHECK(mock_u4_seen[loc] == 1 && test_near_f(test_mock_u4(loc, 0), 320.0f) &&
              test_near_f(test_mock_u4(loc, 1), 240.0f) &&
              test_near_f(test_mock_u4(loc, 2), 1.5f) &&
              test_near_f(test_mock_u4(loc, 3), 0.0f),
          "u_anim carries resolution/time_s/seed");
    loc = mock_loc_of("u_lens");
    CHECK(mock_u4_seen[loc] == 1 && test_near_f(test_mock_u4(loc, 0), 0.0f) &&
              test_near_f(test_mock_u4(loc, 1), 0.20f) &&
              test_near_f(test_mock_u4(loc, 2), 0.8333333f) &&
              test_near_f(test_mock_u4(loc, 3), 0.0f),
          "u_lens carries CA/lens vignette/rmax");
    loc = mock_loc_of("u_feat");
    CHECK(mock_u4_seen[loc] == 1 && test_mock_u4(loc, 0) == 0.0f &&
              test_mock_u4(loc, 1) == 0.0f && test_mock_u4(loc, 2) == 0.0f &&
              test_mock_u4(loc, 3) == 0.0f,
          "analog=NULL disables all analog features");
    loc = mock_loc_of("u_feat2");
    CHECK(mock_u4_seen[loc] == 1 && test_mock_u4(loc, 0) == 0.0f &&
              test_mock_u4(loc, 1) == 0.0f && test_mock_u4(loc, 2) == 0.0f &&
              test_mock_u4(loc, 3) == 0.0f,
          "analog=NULL analog vignette/sync off");

    /* Capture after post reads default framebuffer. */
    reset_event_log();
    memset(cap, 0xAA, sizeof(cap));
    memset(&img, 0, sizeof(img));
    img.struct_size = (uint32_t)sizeof(img);
    img.width = 16;
    img.height = 8;
    img.stride = 64;
    img.format = 0u;
    img.data = cap;
    img.capacity = sizeof(cap);
    CHECK(rr_capture(&img) == (mt_status)RR_OK, "capture after post ok");
    CHECK(mock_read_pixels_fbo == 0, "capture after post reads default FBO");
    CHECK(mock_read_pixels_calls == 8, "capture after post reads 8 rows");

    /* Warm-up repeat: resources not recreated, event stream deterministic. */
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "post repeat 1");
    CHECK(mock_calls[EV_GEN_TEXTURES] == 0 &&
              mock_calls[EV_TEX_IMAGE2D] == 0 &&
              mock_live_programs == 6 && mock_live_tex == 10,
          "post repeat reuses resources");
    test_snap_events(sk1, sa1, sb1, &sn1);
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "post repeat 2");
    test_snap_events(sk2, sa2, sb2, &sn2);
    CHECK(test_events_equal(sk1, sa1, sb1, sn1, sk2, sa2, sb2, sn2),
          "post repeat GL event stream identical");

    /* Lens k1/k2 rebuilds the 256x1 LUT only when changed. */
    fd.cam.lens_k1 = 0.25f;
    fd.cam.lens_k2 = 0.08f;
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "post lens frame");
    CHECK(mock_calls[EV_TEX_IMAGE2D] == 1, "lens change uploads LUT once");
    {
        int saw_lut = 0;
        for (i = 0; i < mock_event_count; i++) {
            if (mock_events[i].kind == EV_TEX_IMAGE2D &&
                mock_events[i].a == 256 && mock_events[i].b == 1) {
                saw_lut = 1;
            }
        }
        CHECK(saw_lut, "LUT upload is 256x1");
    }
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "post lens repeat");
    CHECK(mock_calls[EV_TEX_IMAGE2D] == 0, "unchanged lens reuses LUT");
    fd.cam.lens_k1 = 0.0f;
    fd.cam.lens_k2 = 0.0f;
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "post lens reset frame");
    CHECK(mock_calls[EV_TEX_IMAGE2D] == 1, "lens reset rebuilds LUT");

    /* Analog uniforms mapping and determinism; noise_seed changes uniform. */
    fd.analog = &an;
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "post analog frame");
    loc = mock_loc_of("u_sig");
    CHECK(mock_u4_seen[loc] == 1 &&
              test_near_f(test_mock_u4(loc, 0), 0.8f) &&
              test_near_f(test_mock_u4(loc, 1), 0.5f) &&
              test_near_f(test_mock_u4(loc, 2), 0.4f) &&
              test_near_f(test_mock_u4(loc, 3), 0.3f),
          "u_sig maps noise/snow/chroma/ringing");
    loc = mock_loc_of("u_ghost");
    CHECK(mock_u4_seen[loc] == 1 &&
              test_near_f(test_mock_u4(loc, 0), 0.2f) &&
              test_near_f(test_mock_u4(loc, 1), 4.0f) &&
              test_near_f(test_mock_u4(loc, 2), 0.5f) &&
              test_near_f(test_mock_u4(loc, 3), 0.1f),
          "u_ghost maps ghost/offset/sync/tear");
    loc = mock_loc_of("u_look");
    CHECK(mock_u4_seen[loc] == 1 &&
              test_near_f(test_mock_u4(loc, 0), 0.5f) &&
              test_near_f(test_mock_u4(loc, 1), 0.4f) &&
              test_near_f(test_mock_u4(loc, 2), 2.0f) &&
              test_near_f(test_mock_u4(loc, 3), 0.3f),
          "u_look maps saturation/vignette/ca_px/dirt");
    loc = mock_loc_of("u_disp");
    CHECK(mock_u4_seen[loc] == 1 &&
              test_near_f(test_mock_u4(loc, 0), 20.0f) &&
              test_near_f(test_mock_u4(loc, 1), 1.2f) &&
              test_near_f(test_mock_u4(loc, 2), 0.0f) &&
              test_near_f(test_mock_u4(loc, 3), 0.3f),
          "u_disp maps roll_lines_s/agc/interlace");
    loc = mock_loc_of("u_feat");
    CHECK(test_mock_u4(loc, 0) == 1.0f && test_mock_u4(loc, 1) == 1.0f &&
              test_mock_u4(loc, 2) == 1.0f && test_mock_u4(loc, 3) == 1.0f,
          "u_feat enables CHROMA/RINGING/GHOST/CA");
    loc = mock_loc_of("u_feat2");
    CHECK(test_mock_u4(loc, 0) == 1.0f && test_mock_u4(loc, 1) == 1.0f &&
              test_mock_u4(loc, 2) == 1.0f && test_mock_u4(loc, 3) == 1.0f,
          "u_feat2 enables NOISE/SNOW/SYNC/VIGNETTE");
    loc = mock_loc_of("u_feat3");
    CHECK(test_mock_u4(loc, 0) == 1.0f && test_mock_u4(loc, 1) == 1.0f &&
              test_mock_u4(loc, 2) == 1.0f && test_mock_u4(loc, 3) == 0.0f,
          "u_feat3 enables DIRT/INTERLACE/AGC");
    loc = mock_loc_of("u_anim");
    CHECK(mock_u4_seen[loc] == 1 && test_near_f(test_mock_u4(loc, 3), 0.37f),
          "u_anim carries noise_seed");
    loc = mock_loc_of("u_lens");
    CHECK(test_near_f(test_mock_u4(loc, 0), 2.0f / 320.0f),
          "u_lens CA scale from chroma_shift_px/width");
    CHECK(mock_live_programs == 8,
          "analog frame compiles post_optics/base (active CA) and post_vtx/base lazily");
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "post analog warmup");
    test_snap_events(sk1, sa1, sb1, &sn1);
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "post analog repeat");
    test_snap_events(sk2, sa2, sb2, &sn2);
    CHECK(test_events_equal(sk1, sa1, sb1, sn1, sk2, sa2, sb2, sn2),
          "post analog repeat identical GL stream");
    an.noise_seed = 0.91f;
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "post analog seed 2");
    loc = mock_loc_of("u_anim");
    CHECK(mock_u4_seen[loc] == 1 && test_near_f(test_mock_u4(loc, 3), 0.91f),
          "different noise_seed reaches u_anim");

    /* Clean analog params produce the same GL stream as analog == NULL. */
    memset(&an, 0, sizeof(an));
    an.saturation = 1.0f;
    an.agc_gain = 1.0f;
    an.flags = 0u;
    fd.analog = &an;
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "post clean analog frame");
    loc = mock_loc_of("u_feat");
    CHECK(test_mock_u4(loc, 0) == 0.0f && test_mock_u4(loc, 1) == 0.0f &&
              test_mock_u4(loc, 2) == 0.0f && test_mock_u4(loc, 3) == 0.0f,
          "clean analog has zero feature flags");
    loc = mock_loc_of("u_look");
    CHECK(test_near_f(test_mock_u4(loc, 0), 1.0f),
          "clean analog saturation 1");
    {
        static int ck1[MOCK_MAX_EVENTS], ca1[MOCK_MAX_EVENTS],
            cb1[MOCK_MAX_EVENTS];
        static int ck2[MOCK_MAX_EVENTS], ca2[MOCK_MAX_EVENTS],
            cb2[MOCK_MAX_EVENTS];
        int cn1 = 0, cn2 = 0;
        test_snap_events(ck1, ca1, cb1, &cn1);
        fd.analog = NULL;
        reset_event_log();
        CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "null analog frame");
        test_snap_events(ck2, ca2, cb2, &cn2);
        CHECK(test_events_equal(ck1, ca1, cb1, cn1, ck2, ca2, cb2, cn2),
              "clean analog GL stream equals analog == NULL");
        fd.analog = &an;
    }
    fd.analog = NULL;

    /* UI flag without a list is a safe no-op (same GL stream/stats). */
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "post baseline reframe");
    test_snap_events(sk1, sa1, sb1, &sn1);
    fd.flags = RR_FLAG_CAPTURE | RR_FLAG_UI;
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "post + UI no list");
    fetch_stats(&st);
    CHECK(st.draw_calls == 6u && st.triangles == 32u,
          "UI flag with empty list does not draw");
    test_snap_events(sk2, sa2, sb2, &sn2);
    CHECK(test_events_equal(sk1, sa1, sb1, sn1, sk2, sa2, sb2, sn2),
          "UI flag with empty list GL stream unchanged");

    /* Public texture for a textured UI quad. */
    memset(texpx, 0x80, sizeof(texpx));
    make_tex_desc(&td, 2, 2, (uint32_t)RR_TEX_RGBA8, texpx, sizeof(texpx),
                  RR_TEX_FILTER_NEAREST | RR_TEX_WRAP_CLAMP, 1u);
    CHECK(rr_upload_texture(&td, &tex_id) == (mt_status)RR_OK,
          "upload UI texture");
    CHECK(tex_id != 0u && mock_live_tex == 11, "UI texture live");

    /* Build UI list: solid quad, textured quad, line, text, glyph. */
    {
        rr_draw_list* dl = rr_draw_list_begin(RR_PASS_UI);
        rr_draw_cmd c;
        uint32_t toff;
        CHECK(dl != NULL, "UI begin");
        toff = rr_draw_list_text(dl, "Hi", 2u);
        memset(&c, 0, sizeof(c));
        c.struct_size = (uint32_t)sizeof(c);
        c.kind = (uint32_t)RR_CMD_QUAD;
        c.layer = 2u;
        c.rect[0] = 10.0f;
        c.rect[1] = 10.0f;
        c.rect[2] = 40.0f;
        c.rect[3] = 20.0f;
        c.color = 0xFF0000FFu;
        CHECK(rr_draw_list_push(dl, &c) == (mt_status)RR_OK, "UI push solid");
        c.layer = 1u;
        c.material = tex_id;
        c.uv[2] = 1.0f;
        c.uv[3] = 1.0f;
        c.color = 0x8000FFFFu;
        CHECK(rr_draw_list_push(dl, &c) == (mt_status)RR_OK, "UI push textured");
        c.kind = (uint32_t)RR_CMD_LINE;
        c.material = 0u;
        c.layer = 0u;
        c.rect[0] = 2.0f;
        c.rect[1] = 2.0f;
        c.rect[2] = 30.0f;
        c.rect[3] = 30.0f;
        c.color = 0xFF00FF00u;
        CHECK(rr_draw_list_push(dl, &c) == (mt_status)RR_OK, "UI push line");
        memset(&c, 0, sizeof(c));
        c.struct_size = (uint32_t)sizeof(c);
        c.kind = (uint32_t)RR_CMD_TEXT;
        c.layer = 3u;
        c.rect[0] = 20.0f;
        c.rect[1] = 60.0f;
        c.rect[2] = 80.0f;
        c.rect[3] = 12.0f;
        c.color = 0xFFFFFFFFu;
        c.text_offset = toff;
        c.text_len = 2u;
        CHECK(rr_draw_list_push(dl, &c) == (mt_status)RR_OK, "UI push text");
        c.kind = (uint32_t)RR_CMD_GLYPH;
        c.layer = 4u;
        c.text_offset = 0u;
        c.text_len = 0u;
        CHECK(rr_draw_list_push(dl, &c) == (mt_status)RR_OK, "UI push glyph");
        rr_draw_list_end(dl);
    }

    fd.flags = RR_FLAG_CAPTURE | RR_FLAG_UI;
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "post + UI frame");
    fetch_stats(&st);
    /* T-119: sorted list = line (layer 0), textured quad (1), solid quad (2)
     * + solid fallback text (3) share one solid triangle batch. */
    CHECK(st.draw_calls == 9u && st.triangles == 40u && st.batches == 9u,
          "UI pass batched into 3 draws with same triangles");
    CHECK(st.state_changes == 14u, "UI texture bind counted in state_changes");
    CHECK(mock_saw_lines_draw == 1, "UI LINE draws GL_LINES");
    CHECK(mock_live_programs == 10 && mock_live_tex == 11,
          "UI compiles solid/textured ui_quad");
    CHECK(rr__draw_list_ready(RR_PASS_UI) != 0,
          "UI list remains for repeat after frame");
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "post + UI warmup");
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "post + UI repeat 1");
    test_snap_events(sk1, sa1, sb1, &sn1);
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "post + UI repeat 2");
    test_snap_events(sk2, sa2, sb2, &sn2);
    CHECK(test_events_equal(sk1, sa1, sb1, sn1, sk2, sa2, sb2, sn2),
          "post + UI repeat GL stream identical");

    /* Open (not ended) list is ignored by the frame safely. */
    {
        rr_draw_list* dl = rr_draw_list_begin(RR_PASS_UI);
        rr_draw_cmd c;
        CHECK(dl != NULL, "UI open list");
        memset(&c, 0, sizeof(c));
        c.struct_size = (uint32_t)sizeof(c);
        c.kind = (uint32_t)RR_CMD_QUAD;
        c.rect[2] = 8.0f;
        c.rect[3] = 8.0f;
        c.color = 0xFFFFFFFFu;
        CHECK(rr_draw_list_push(dl, &c) == (mt_status)RR_OK, "UI open push");
        reset_event_log();
        CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "frame with open list");
        fetch_stats(&st);
        CHECK(st.draw_calls == 6u, "open list ignored by frame");
        rr_draw_list_end(dl);
        reset_event_log();
        CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "frame after end");
        fetch_stats(&st);
        CHECK(st.draw_calls == 7u && st.triangles == 34u,
              "ended one-quad list drawn");
    }

    /* UI under NO_POST draws into the scene target and is captured there. */
    fd.flags = RR_FLAG_CAPTURE | RR_FLAG_UI | RR_FLAG_NO_POST;
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "NO_POST + UI frame");
    fetch_stats(&st);
    CHECK(st.draw_calls == 4u && st.triangles == 28u,
          "NO_POST + one UI quad stats");
    CHECK(mock_calls[EV_TEX_IMAGE2D] == 0 && mock_calls[EV_GEN_TEXTURES] == 0,
          "NO_POST + UI runs no post passes");
    reset_event_log();
    memset(&img, 0, sizeof(img));
    img.struct_size = (uint32_t)sizeof(img);
    img.width = 16;
    img.height = 8;
    img.stride = 64;
    img.format = 0u;
    img.data = cap;
    img.capacity = sizeof(cap);
    CHECK(rr_capture(&img) == (mt_status)RR_OK, "NO_POST+UI capture ok");
    CHECK(mock_read_pixels_fbo != 0, "NO_POST+UI capture reads scene FBO");

    /* Cleanup frees post resources, UI texture and programs. */
    rr_release_texture(tex_id);
    CHECK(mock_live_tex == 10, "UI texture released");
    rr_shutdown();
    CHECK(mock_live_tex == 0 && mock_live_programs == 0 &&
              mock_live_fbo == 0,
          "shutdown frees post resources");
    CHECK(rr__draw_list_ready(RR_PASS_UI) == 0, "shutdown resets draw list");
    CHECK(mock_protocol_errors == 0, "post/UI protocol errors");
    rr_level_free(lvl);
    CHECK(rr__core_unbind_gl() == RR_OK, "post unbind");
}
static uint32_t test_rd_u32(const unsigned char* p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

static uint64_t test_rd_u64(const unsigned char* p) {
    return (uint64_t)test_rd_u32(p) |
           ((uint64_t)test_rd_u32(p + 4) << 32);
}

static void test_wr_u64(unsigned char* p, uint64_t v) {
    int i;
    for (i = 0; i < 8; i++) p[i] = (unsigned char)((v >> (i * 8)) & 0xFF);
}

static void test_wr_u32(unsigned char* p, uint32_t v) {
    int i;
    for (i = 0; i < 4; i++) p[i] = (unsigned char)((v >> (i * 8)) & 0xFF);
}

static void test_fix_level_hashes(unsigned char* b, size_t size) {
    uint32_t nsec = test_rd_u32(b + 20);
    size_t ds = (size_t)(128u + 32u * nsec);
    uint64_t content;
    uint64_t header;
    uint64_t file;
    ds = (ds + 15u) & ~(size_t)15u;
    content = rr__xxh64(b + ds, size - 8u - ds, 0ull);
    test_wr_u64(b + 32, content);
    header = rr__xxh64(b, 120u, 0ull);
    test_wr_u64(b + 120, header);
    file = rr__xxh64(b, size - 8u, 0ull);
    test_wr_u64(b + size - 8u, file);
}

static int test_find_sec(const unsigned char* b, const char* tag,
                         size_t* out_off, uint32_t* out_count) {
    uint32_t nsec = test_rd_u32(b + 20);
    uint32_t i;
    for (i = 0u; i < nsec; i++) {
        size_t e = 128u + 32u * (size_t)i;
        if (memcmp(b + e, tag, 4u) == 0) {
            *out_off = (size_t)test_rd_u64(b + e + 8);
            *out_count = test_rd_u32(b + e + 16);
            return 1;
        }
    }
    return 0;
}

static void test_frame_cull_lod_pvs(void) {
    rr_gl_api gl;
    rr_config cfg;
    rr_frame_desc fd;
    rr_level_gpu* lvl;
    uint32_t id;
    rr_stats st;
    unsigned char* data;
    size_t size;
    size_t mesi_off = 0u;
    uint32_t mesi_cnt = 0u;
    float lod40 = 40.0f;

    ensure_clean();
    gl = make_mock_gl();
    CHECK(rr__core_bind_gl(&gl) == RR_OK, "cull bind");
    reset_mock();
    cfg = make_cfg(320, 240, RR_QUALITY_MEDIUM, 100, RR_SHADER_GLSL120);
    CHECK(rr_init(&cfg) == (mt_status)RR_OK, "cull init");
    lvl = test_load_level("tests/fixtures/rr_ref/synthetic_assets.mtlvl");
    CHECK(lvl != NULL, "cull synthetic loaded");
    if (!lvl) return;
    CHECK(rr_upload_level(lvl) == (mt_status)RR_OK, "cull upload");
    id = rr_level_id();

    /* Frustum cull: camera looks +Z, both objects are behind it. */
    reset_event_log();
    test_make_frame(&fd, id, 0.0f, 1.5f, 7.0f, 1, 0u);
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "frustum cull frame ok");
    fetch_frame_stats(&st);
    CHECK(st.objects_culled == 2u && st.objects_drawn == 0u,
          "frustum cull removes both objects");
    CHECK(st.draw_calls == 1u && st.triangles == 2u && st.batches == 1u,
          "frustum cull leaves only sky draw");
    CHECK(mock_calls[EV_DRAW_ELEMENTS] == 0 &&
              mock_draw_count == 1 && mock_draws[0].kind == 1,
          "frustum cull emits only sky array draw");

    /* Distance cull: camera beyond fog.end_m (100 m). */
    reset_event_log();
    test_make_frame(&fd, id, 0.0f, 1.5f, 150.0f, 0, 0u);
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "distance cull frame ok");
    fetch_frame_stats(&st);
    CHECK(st.objects_culled == 2u && st.objects_drawn == 0u &&
              st.draw_calls == 1u,
          "distance cull beyond fog end removes both objects");

    /* Inside fog range: both drawn again. */
    reset_event_log();
    test_make_frame(&fd, id, 0.0f, 1.5f, 90.0f, 0, 0u);
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "far visible frame ok");
    fetch_frame_stats(&st);
    CHECK(st.objects_drawn == 2u && st.objects_culled == 0u &&
              st.draw_calls == 3u,
          "objects inside fog range are drawn");
    CHECK(mock_protocol_errors == 0, "cull/Distance protocol errors");
    rr_level_free(lvl);
    rr_shutdown();
    CHECK(rr__core_unbind_gl() == RR_OK, "cull unbind 1");

    /* PVS/GRID view on example_level (7 SURF, no geometry). */
    reset_mock();
    gl = make_mock_gl();
    CHECK(rr__core_bind_gl(&gl) == RR_OK, "pvs bind");
    CHECK(rr_init(&cfg) == (mt_status)RR_OK, "pvs init");
    lvl = test_load_level("tests/fixtures/mtlvl/example_level.mtlvl");
    CHECK(lvl != NULL, "pvs example level loaded");
    if (!lvl) return;
    CHECK(rr_upload_level(lvl) == (mt_status)RR_OK, "pvs upload example");
    id = rr_level_id();
    CHECK(id != 0u, "pvs example level id");

    reset_event_log();
    test_make_frame(&fd, id, 0.0f, 1.5f, 0.0f, 0, 0u);
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "pvs frame ok");
    fetch_frame_stats(&st);
    CHECK(st.pvs_leafs == 144u, "grid PVS total leafs 144");
    CHECK(st.visible_leafs == 59u, "grid PVS camera cell sees 59 cells");
    CHECK(st.objects_culled == 3u, "grid PVS culls 3 of 7 surfaces");
    CHECK(st.objects_drawn == 0u, "example level has no drawable geometry");
    CHECK(st.draw_calls == 1u && st.triangles == 2u && st.batches == 1u,
          "example level frame draws only sky");
    CHECK(mock_calls[EV_DRAW_ELEMENTS] == 0 &&
              mock_calls[EV_DRAW_ARRAYS] == 1,
          "example level frame GL draws");
    CHECK(mock_protocol_errors == 0, "pvs protocol errors");

    reset_event_log();
    test_make_frame(&fd, id, 0.0f, 1.5f, 7.0f, 0, 0u);
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "pvs frame 2 ok");
    fetch_frame_stats(&st);
    CHECK(st.pvs_leafs == 144u && st.visible_leafs == 1u,
          "grid PVS cell (5,6) sees 1 cell");
    CHECK(st.objects_culled == 7u && st.objects_drawn == 0u,
          "grid PVS cell (5,6) culls all 7 surfaces");
    CHECK(mock_protocol_errors == 0, "pvs protocol errors 2");
    rr_level_free(lvl);
    rr_shutdown();
    CHECK(rr__core_unbind_gl() == RR_OK, "pvs unbind");

    /* LOD selection via patched synthetic fixture (mesh 1 -> lod mesh 0 at 40 m). */
    CHECK(fixture_load("tests/fixtures/rr_ref/synthetic_assets.mtlvl", &data,
                       &size),
          "lod fixture bytes");
    if (!data) return;
    CHECK(test_find_sec(data, "MESI", &mesi_off, &mesi_cnt) &&
              mesi_cnt >= 2u,
          "lod fixture MESI found");
    test_wr_u32(data + mesi_off + 64u * 1u + 56u, 0u);
    memcpy(data + mesi_off + 64u * 1u + 60u, &lod40, sizeof(lod40));
    test_fix_level_hashes(data, size);
    lvl = NULL;
    CHECK((rr_status)rr_level_load(data, size, &lvl) == RR_OK,
          "lod patched fixture parses");
    free(data);
    CHECK(lvl != NULL, "lod patched level handle");
    if (!lvl) return;
    reset_mock();
    gl = make_mock_gl();
    CHECK(rr__core_bind_gl(&gl) == RR_OK, "lod bind");
    CHECK(rr_init(&cfg) == (mt_status)RR_OK, "lod init");
    CHECK(rr_upload_level(lvl) == (mt_status)RR_OK, "lod upload");
    id = rr_level_id();

    reset_event_log();
    test_make_frame(&fd, id, 0.0f, 1.5f, 7.0f, 0, 0u);
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "lod near frame ok");
    CHECK(mock_draw_count == 3 && mock_draws[0].kind == 0 &&
              mock_draws[0].vbo == 3 && mock_draws[0].ibo == 4 &&
              mock_draws[0].count == 36,
          "near camera keeps base WORLD mesh LOD0");

    reset_event_log();
    test_make_frame(&fd, id, 0.0f, 1.5f, 60.0f, 0, 0u);
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "lod far frame ok");
    /* The static prop has no LOD chain in this fixture, so T-059 merges it
     * into a world-space chunk; LOD selection for chained meshes is covered
     * by test_frame_merged_static_props below. */
    CHECK(mock_draw_count == 3 && mock_draws[0].vbo == 1 &&
              mock_draws[0].ibo == 2 && mock_draws[0].count == 36 &&
              mock_draws[1].vbo == 5 && mock_draws[1].ibo == 6 &&
              mock_draws[1].count == 36,
          "far camera keeps LOD world + merged prop chunk draws");
    fetch_frame_stats(&st);
    CHECK(st.objects_drawn == 2u && st.draw_calls == 3u &&
              st.triangles == 26u,
          "LOD switch keeps draw/triangle counts");
    CHECK(mock_protocol_errors == 0, "lod protocol errors");
    rr_level_free(lvl);
    rr_shutdown();
    CHECK(rr__core_unbind_gl() == RR_OK, "lod unbind");
}

static void expect_capture_error(rr_image* img, rr_status want,
                                 const char* label) {
    int ev = mock_event_count;
    rr_status got = (rr_status)rr_capture(img);
    char msg[256];
    snprintf(msg, sizeof(msg), "%s: status %d want %d", label, (int)got,
             (int)want);
    CHECK(got == want, msg);
    snprintf(msg, sizeof(msg), "%s: no GL calls", label);
    CHECK(mock_event_count == ev, msg);
}

/* T-059: deterministic runtime merge of static props into material batches.
 * Builds a synthetic level with 3 static props (two share batch_group 1,
 * one uses batch_group 2) and verifies draw/state-change batching, the
 * per-frame index upload cache and the cull -> partial re-upload path. */
static unsigned char* test_build_three_prop_level(const unsigned char* src,
                                                  size_t src_size,
                                                  size_t* out_size) {
    uint32_t nsec = test_rd_u32(src + 20);
    uint32_t i;
    size_t table_end = 128u + 32u * (size_t)nsec;
    size_t data_start = (table_end + 15u) & ~(size_t)15u;
    size_t total = data_start;
    size_t prop_off = 0u;
    uint32_t prop_cnt = 0u;
    unsigned char* out;
    size_t pos;
    if (src_size < 136u || !test_find_sec(src, "PROP", &prop_off, &prop_cnt)) {
        return NULL;
    }
    for (i = 0u; i < nsec; i++) {
        size_t e = 128u + 32u * (size_t)i;
        if (memcmp(src + e, "PROP", 4) == 0 && test_rd_u32(src + e + 24) != 1u) {
            return NULL;
        }
    }
    for (i = 0u; i < nsec; i++) {
        size_t e = 128u + 32u * (size_t)i;
        uint64_t sz = test_rd_u64(src + e + 16);
        if (memcmp(src + e, "PROP", 4) == 0) sz = 240ull;
        total += ((size_t)sz + 15u) & ~(size_t)15u;
    }
    total += 8u;
    out = (unsigned char*)calloc(1, total);
    if (!out) return NULL;
    memcpy(out, src, 128u);
    test_wr_u64(out + 24, (uint64_t)total);
    pos = data_start;
    for (i = 0u; i < nsec; i++) {
        size_t e_src = 128u + 32u * (size_t)i;
        uint64_t soff = test_rd_u64(src + e_src + 8);
        uint64_t ssz = test_rd_u64(src + e_src + 16);
        size_t aligned;
        memcpy(out + e_src, src + e_src, 32u);
        if (memcmp(src + e_src, "PROP", 4) == 0) {
            uint32_t k;
            for (k = 0u; k < 3u; k++) {
                unsigned char* p = out + pos + 80u * k;
                float fx = ((float)(int)k - 1.0f) * 1.5f;
                float fy = 2.8f;
                float fz = 0.0f;
                memcpy(p, src + (size_t)prop_off, 80u);
                test_wr_u32(p + 0, k);
                memcpy(p + 12, &fx, sizeof(fx));
                memcpy(p + 16, &fy, sizeof(fy));
                memcpy(p + 20, &fz, sizeof(fz));
                test_wr_u32(p + 76, (k < 2u) ? 1u : 2u);
            }
            test_wr_u64(out + e_src + 8, (uint64_t)pos);
            test_wr_u64(out + e_src + 16, 240ull);
            test_wr_u32(out + e_src + 24, 3u);
            aligned = (240u + 15u) & ~(size_t)15u;
        } else {
            memcpy(out + pos, src + (size_t)soff, (size_t)ssz);
            if (memcmp(src + e_src, "OCTR", 4) == 0 && ssz >= 24u) {
                test_wr_u32(out + pos + 16, 0u);
                out[pos + 20] = 3u;
                out[pos + 21] = 0u;
            }
            test_wr_u64(out + e_src + 8, (uint64_t)pos);
            aligned = ((size_t)ssz + 15u) & ~(size_t)15u;
        }
        pos += aligned;
    }
    test_fix_level_hashes(out, total);
    if (out_size) *out_size = total;
    return out;
}

static void test_frame_merged_static_props(void) {
    rr_gl_api gl;
    rr_config cfg;
    rr_frame_desc fd;
    rr_level_gpu* lvl = NULL;
    uint32_t id;
    rr_stats st;
    rr_stats st2;
    unsigned char* src = NULL;
    unsigned char* data = NULL;
    size_t src_size = 0;
    size_t size = 0;
    int bd_before;
    int bd_frame1;
    int bd_frame2;

    ensure_clean();
    gl = make_mock_gl();
    CHECK(rr__core_bind_gl(&gl) == RR_OK, "merge bind");
    reset_mock();
    cfg = make_cfg(320, 240, RR_QUALITY_MEDIUM, 100, RR_SHADER_GLSL120);
    CHECK(rr_init(&cfg) == (mt_status)RR_OK, "merge init");

    CHECK(fixture_load("tests/fixtures/rr_ref/synthetic_assets.mtlvl", &src,
                       &src_size),
          "merge fixture bytes");
    if (!src) return;
    data = test_build_three_prop_level(src, src_size, &size);
    free(src);
    CHECK(data != NULL && size > src_size, "three-prop fixture built");
    if (!data) return;
    CHECK((rr_status)rr_level_load(data, size, &lvl) == RR_OK,
          "three-prop fixture parses");
    free(data);
    CHECK(lvl != NULL, "three-prop level handle");
    if (!lvl) return;
    bd_before = mock_calls[EV_BUFFER_DATA];
    CHECK(rr_upload_level(lvl) == (mt_status)RR_OK, "merge upload");
    id = rr_level_id();
    CHECK(id != 0u, "merge level id");
    /* 2 mesh pairs (4 buffers) + 2 merged chunks (4 buffers). */
    CHECK(mock_live_buf == 8, "merge creates 8 GPU buffers");
    CHECK(mock_calls[EV_GEN_BUFFERS] == 4, "merge gen_buffers calls");
    CHECK(mock_calls[EV_BUFFER_DATA] - bd_before == 8,
          "merge uploads mesh + chunk buffers");
    fetch_stats(&st);
    CHECK(st.buffer_bytes == (uint32_t)(2 * (768 + 72) + (48 * 32 + 72 * 2) +
                                        (24 * 32 + 36 * 2)),
          "merge buffer_bytes includes merged chunks");

    /* All three props visible: 2 merged draws + world SURF + sky. */
    reset_event_log();
    test_make_frame(&fd, id, 0.0f, 1.5f, 7.0f, 0, 0u);
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "merge frame ok");
    fetch_stats(&st);
    CHECK(st.draw_calls == 4u, "merge frame draw_calls 4");
    CHECK(st.batches == 4u, "merge frame batches 4");
    CHECK(st.triangles == 50u, "merge frame triangles 50");
    CHECK(st.objects_drawn == 4u && st.objects_culled == 0u,
          "merge frame objects 4/0");
    CHECK(st.state_changes == 7u,
          "merge frame state_changes stays 7 for 3 props");
    bd_frame1 = mock_calls[EV_BUFFER_DATA];
    CHECK(bd_frame1 == 2, "merge first frame uploads 2 chunk index buffers");
    CHECK(mock_calls[EV_DRAW_ELEMENTS] == 3u,
          "merge frame indexed draws world + 2 chunks");
    CHECK(mock_protocol_errors == 0, "merge frame protocol errors");

    /* Identical frame: order cache skips index rebuild/upload. */
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "merge repeat ok");
    fetch_stats(&st2);
    bd_frame2 = mock_calls[EV_BUFFER_DATA];
    CHECK(bd_frame2 == 0, "merge repeat frame skips index upload");
    CHECK(st2.draw_calls == 4u && st2.batches == 4u &&
              st2.triangles == 50u && st2.state_changes == 7u,
          "merge repeat stats identical");
    CHECK(mock_calls[EV_DRAW_ELEMENTS] == 3u,
          "merge repeat draws unchanged");
    CHECK(mock_protocol_errors == 0, "merge repeat protocol errors");

    /* Camera shift culls the whole chunk 1 (prop 2) at the frustum edge and
     * reverses the distance order inside chunk 0. */
    reset_event_log();
    test_make_frame(&fd, id, -22.5f, 1.5f, 7.0f, 0, 0u);
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "merge shifted ok");
    fetch_stats(&st);
    CHECK(st.draw_calls == 3u && st.batches == 3u,
          "merge shifted draw_calls/batches 3");
    CHECK(st.triangles == 38u, "merge shifted triangles 38");
    CHECK(st.objects_drawn == 3u && st.objects_culled == 1u,
          "merge shifted objects 3/1");
    CHECK(st.state_changes == 7u, "merge shifted state_changes 7");
    CHECK(mock_calls[EV_BUFFER_DATA] == 1,
          "merge shifted re-uploads only the changed chunk indices");
    CHECK(mock_protocol_errors == 0, "merge shifted protocol errors");

    /* Same shifted frame again: cached again. */
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "merge shifted repeat ok");
    CHECK(mock_calls[EV_BUFFER_DATA] == 0,
          "merge shifted repeat skips index upload");
    fetch_stats(&st2);
    CHECK(st2.draw_calls == 3u && st2.triangles == 38u &&
              st2.state_changes == 7u,
          "merge shifted repeat stats identical");
    CHECK(mock_protocol_errors == 0, "merge shifted repeat protocol errors");

    /* Return to the original camera: cached order is reused without upload. */
    reset_event_log();
    test_make_frame(&fd, id, 0.0f, 1.5f, 7.0f, 0, 0u);
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "merge restore ok");
    CHECK(mock_calls[EV_BUFFER_DATA] == 1,
          "merge restore re-uploads changed chunk0 order");
    fetch_stats(&st2);
    CHECK(st2.draw_calls == 4u && st2.triangles == 50u &&
              st2.state_changes == 7u,
          "merge restore stats identical");
    CHECK(mock_protocol_errors == 0, "merge restore protocol errors");

    rr_shutdown();
    CHECK(mock_live_buf == 0, "merge shutdown frees buffers");
    rr_level_free(lvl);
    CHECK(rr__core_unbind_gl() == RR_OK, "merge unbind");
}

static void test_capture(void) {
    rr_gl_api gl;
    rr_config cfg;
    rr_frame_desc fd;
    rr_level_gpu* lvl;
    uint32_t id;
    static unsigned char buf[32768];
    size_t i;
    rr_image img;
    int pad_ok;

    ensure_clean();
    gl = make_mock_gl();
    CHECK(rr__core_bind_gl(&gl) == RR_OK, "capture bind");
    reset_mock();
    memset(buf, 0xAA, sizeof(buf));
    memset(&img, 0, sizeof(img));
    img.struct_size = (uint32_t)sizeof(img);
    img.width = 16;
    img.height = 8;
    img.stride = 16 * 4;
    img.format = 0u;
    img.data = buf;
    img.capacity = sizeof(buf);
    CHECK(rr_capture(NULL) == (mt_status)RR_ERR_INVALID,
          "capture NULL -> invalid");
    CHECK(rr_capture(&img) == (mt_status)RR_ERR_STATE,
          "capture before init -> state");
    CHECK(mock_event_count == 0, "capture before init no GL calls");

    cfg = make_cfg(320, 240, RR_QUALITY_MEDIUM, 100, RR_SHADER_GLSL120);
    CHECK(rr_init(&cfg) == (mt_status)RR_OK, "capture init");
    lvl = test_load_level("tests/fixtures/rr_ref/synthetic_assets.mtlvl");
    CHECK(lvl != NULL, "capture synthetic loaded");
    if (!lvl) return;
    CHECK(rr_upload_level(lvl) == (mt_status)RR_OK, "capture upload");
    id = rr_level_id();
    reset_event_log();
    CHECK(rr_capture(&img) == (mt_status)RR_ERR_STATE,
          "capture without rendered frame -> state");
    CHECK(mock_event_count == 0, "capture before frame no GL calls");

    test_make_frame(&fd, id, 0.0f, 1.5f, 7.0f, 0, 0u);
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK,
          "capture render without capture flag");
    reset_event_log();
    CHECK(rr_capture(&img) == (mt_status)RR_ERR_STATE,
          "capture after frame without RR_FLAG_CAPTURE -> state");
    CHECK(mock_event_count == 0, "capture without flag no GL calls");

    /* Frame with RR_FLAG_CAPTURE, full RT 320x240. */
    test_make_frame(&fd, id, 0.0f, 1.5f, 7.0f, 0, RR_FLAG_CAPTURE);
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK,
          "capture render with flag");
    reset_event_log();
    memset(buf, 0xAA, sizeof(buf));
    memset(&img, 0, sizeof(img));
    img.struct_size = (uint32_t)sizeof(img);
    img.width = 64;
    img.height = 32;
    img.stride = 64 * 4 + 12;
    img.format = 0u;
    img.data = buf;
    img.capacity = (size_t)img.stride * 32u;
    CHECK(rr_capture(&img) == (mt_status)RR_OK, "capture RGBA8 ok");
    CHECK(mock_read_pixels_calls == 32, "capture RGBA8 reads 32 rows");
    CHECK(mock_read_pixels_last_x == 0 && mock_read_pixels_last_y == 0 &&
              mock_read_pixels_last_w == 64 && mock_read_pixels_last_h == 1,
          "capture RGBA8 last read_pixels args");
    CHECK(mock_pixel_store_pname == (int)RR_GL_PACK_ALIGNMENT &&
              mock_pixel_store_param == 1,
          "capture sets PACK_ALIGNMENT 1");
    CHECK(mock_cur_fbo == 0, "capture leaves FBO unbound");
    /* top row first: output row 0 == GL row 31 (bottom-up readback flip) */
    CHECK(buf[0] == (unsigned char)((0 + 11) & 0xFF) &&
              buf[1] == (unsigned char)((31 + 29) & 0xFF) &&
              buf[2] == (unsigned char)((0 * 3 + 31 * 5 + 7) & 0xFF) &&
              buf[3] == 200u,
          "capture RGBA8 row 0 pixel (0,0) flipped");
    CHECK(buf[1 * (size_t)img.stride + 1] ==
              (unsigned char)((30 + 29) & 0xFF),
          "capture RGBA8 row 1 maps to GL row 30");
    CHECK(buf[31 * (size_t)img.stride + 1] ==
              (unsigned char)((0 + 29) & 0xFF),
          "capture RGBA8 last row maps to GL row 0");
    CHECK(buf[2 * (size_t)img.stride + 5 * 4 + 0] ==
              (unsigned char)((5 + 11) & 0xFF) &&
              buf[2 * (size_t)img.stride + 5 * 4 + 1] ==
                  (unsigned char)((29 + 29) & 0xFF) &&
              buf[2 * (size_t)img.stride + 5 * 4 + 2] ==
                  (unsigned char)((5 * 3 + 29 * 5 + 7) & 0xFF),
          "capture RGBA8 pixel (5,2) values");
    pad_ok = 1;
    for (i = 64u * 4u; i < (size_t)img.stride; i++) {
        if (buf[i] != 0xAA) pad_ok = 0;
    }
    CHECK(pad_ok, "capture RGBA8 keeps row padding untouched");
    pad_ok = 1;
    for (i = 31u * (size_t)img.stride + 64u * 4u;
         i < 32u * (size_t)img.stride; i++) {
        if (buf[i] != 0xAA) pad_ok = 0;
    }
    CHECK(pad_ok, "capture RGBA8 keeps last-row padding untouched");
    CHECK(mock_calls[EV_BIND_FRAMEBUFFER] >= 2,
          "capture binds scene FBO and restores");
    CHECK(mock_protocol_errors == 0, "capture RGBA8 protocol errors");

    /* RGB8 packed, minimal capacity, stride padding. */
    reset_event_log();
    memset(buf, 0xEE, sizeof(buf));
    memset(&img, 0, sizeof(img));
    img.struct_size = (uint32_t)sizeof(img);
    img.width = 16;
    img.height = 8;
    img.stride = 16 * 3 + 5;
    img.format = 1u;
    img.data = buf;
    img.capacity = (size_t)img.stride * 7u + 16u * 3u;
    CHECK(rr_capture(&img) == (mt_status)RR_OK, "capture RGB8 minimal cap ok");
    CHECK(mock_read_pixels_calls == 8, "capture RGB8 reads 8 rows");
    CHECK(buf[0] == (unsigned char)((0 + 11) & 0xFF) &&
              buf[1] == (unsigned char)((7 + 29) & 0xFF) &&
              buf[2] == (unsigned char)((0 * 3 + 7 * 5 + 7) & 0xFF),
          "capture RGB8 row 0 pixel (0,0)");
    CHECK(buf[img.stride + 1] ==
              (unsigned char)((6 + 29) & 0xFF),
          "capture RGB8 row 1 maps to GL row 6");
    pad_ok = 1;
    for (i = 16u * 3u; i < (size_t)img.stride; i++) {
        if (buf[i] != 0xEE) pad_ok = 0;
    }
    CHECK(pad_ok, "capture RGB8 keeps stride padding untouched");
    CHECK(mock_protocol_errors == 0, "capture RGB8 protocol errors");

    /* Image validation (no GL calls on error). */
    reset_event_log();
    {
        rr_image bad;
        memset(&bad, 0, sizeof(bad));
        bad.struct_size = 0u;
        bad.width = 16;
        bad.height = 8;
        bad.stride = 64;
        bad.data = buf;
        bad.capacity = sizeof(buf);
        expect_capture_error(&bad, RR_ERR_INVALID, "capture bad struct_size");
        bad.struct_size = (uint32_t)sizeof(bad);
        bad.format = 2u;
        expect_capture_error(&bad, RR_ERR_INVALID, "capture bad format");
        bad.format = 0u;
        bad.width = 0;
        expect_capture_error(&bad, RR_ERR_INVALID, "capture zero width");
        bad.width = 16;
        bad.height = 0;
        expect_capture_error(&bad, RR_ERR_INVALID, "capture zero height");
        bad.height = 8;
        bad.data = NULL;
        expect_capture_error(&bad, RR_ERR_INVALID, "capture NULL data");
        bad.data = buf;
        bad.stride = 16 * 4 - 1;
        expect_capture_error(&bad, RR_ERR_INVALID, "capture stride too small");
        bad.stride = 16 * 4;
        bad.capacity = (size_t)bad.stride * 7u + 16u * 4u - 1u;
        expect_capture_error(&bad, RR_ERR_INVALID, "capture capacity short");
        bad.capacity = sizeof(buf);
        bad.width = 321;
        bad.stride = 321 * 4;
        expect_capture_error(&bad, RR_ERR_INVALID,
                             "capture larger than viewport width");
        bad.width = 16;
        bad.height = 241;
        bad.stride = 16 * 4;
        expect_capture_error(&bad, RR_ERR_INVALID,
                             "capture larger than viewport height");
    }
    CHECK(mock_event_count == 0, "capture validation errors no GL calls");

    /* Sub-viewport frame and capture from its origin. */
    test_make_frame(&fd, id, 0.0f, 1.5f, 7.0f, 0, RR_FLAG_CAPTURE);
    fd.viewport[0] = 10u;
    fd.viewport[1] = 20u;
    fd.viewport[2] = 100u;
    fd.viewport[3] = 50u;
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK,
          "capture sub-viewport frame ok");
    CHECK(mock_vp_x == 10 && mock_vp_y == 20 && mock_vp_w == 100 &&
              mock_vp_h == 50,
          "sub-viewport glViewport args");
    reset_event_log();
    memset(buf, 0xAA, sizeof(buf));
    memset(&img, 0, sizeof(img));
    img.struct_size = (uint32_t)sizeof(img);
    img.width = 100;
    img.height = 50;
    img.stride = 100 * 4;
    img.format = 0u;
    img.data = buf;
    img.capacity = (size_t)img.stride * 50u;
    CHECK(rr_capture(&img) == (mt_status)RR_OK, "capture sub-viewport ok");
    CHECK(mock_read_pixels_calls == 50, "capture sub-viewport reads 50 rows");
    CHECK(buf[0] == (unsigned char)((10 + 11) & 0xFF) &&
              buf[1] == (unsigned char)(((20 + 49) + 29) & 0xFF) &&
              buf[2] == (unsigned char)((10 * 3 + (20 + 49) * 5 + 7) & 0xFF),
          "capture sub-viewport top-left pixel");
    {
        rr_image too_big = img;
        too_big.width = 101;
        too_big.stride = 101 * 4;
        too_big.capacity = (size_t)too_big.stride * 50u;
        expect_capture_error(&too_big, RR_ERR_INVALID,
                             "capture wider than captured viewport");
    }
    CHECK(mock_protocol_errors == 0, "capture sub-viewport protocol errors");

    /* A frame without the capture flag invalidates the capture. */
    test_make_frame(&fd, id, 0.0f, 1.5f, 7.0f, 0, 0u);
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK,
          "frame without flag after capture ok");
    reset_event_log();
    memset(&img, 0, sizeof(img));
    img.struct_size = (uint32_t)sizeof(img);
    img.width = 16;
    img.height = 8;
    img.stride = 64;
    img.format = 0u;
    img.data = buf;
    img.capacity = sizeof(buf);
    CHECK(rr_capture(&img) == (mt_status)RR_ERR_STATE,
          "capture invalidated by later non-capture frame");
    CHECK(mock_event_count == 0, "invalidated capture no GL calls");

    /* Resize invalidates the capture as well. */
    test_make_frame(&fd, id, 0.0f, 1.5f, 7.0f, 0, RR_FLAG_CAPTURE);
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK,
          "capture frame before resize ok");
    CHECK(rr_resize(160, 120) == (mt_status)RR_OK, "capture resize ok");
    CHECK(rr_capture(&img) == (mt_status)RR_ERR_STATE,
          "capture invalidated by resize");

    rr_shutdown();
    CHECK(rr_capture(&img) == (mt_status)RR_ERR_STATE,
          "capture after shutdown -> state");
    rr_level_free(lvl);
    CHECK(rr__core_unbind_gl() == RR_OK, "capture unbind");
    CHECK(mock_protocol_errors == 0, "capture final protocol errors");
}

static void test_frame_alpha_transparent_passes(void) {
    rr_gl_api gl;
    rr_config cfg;
    rr_frame_desc fd;
    rr_stats st;
    int mode;
    for (mode = 0; mode < 2; mode++) {
        unsigned char* data = NULL;
        size_t size = 0;
        size_t matl_off = 0u;
        uint32_t matl_cnt = 0u;
        rr_level_gpu* lvl = NULL;
        uint32_t id;
        uint32_t cls = (mode == 0) ? 2u : 5u;
        int blend_enables = 0;
        int i;
        const char* label = (mode == 0) ? "alpha_test" : "transparent";

        ensure_clean();
        gl = make_mock_gl();
        CHECK(rr__core_bind_gl(&gl) == RR_OK, "pass mode bind");
        reset_mock();
        cfg = make_cfg(320, 240, RR_QUALITY_MEDIUM, 100, RR_SHADER_GLSL120);
        CHECK(rr_init(&cfg) == (mt_status)RR_OK, "pass mode init");
        CHECK(fixture_load("tests/fixtures/rr_ref/synthetic_assets.mtlvl",
                           &data, &size),
              "pass mode fixture bytes");
        if (!data) return;
        CHECK(test_find_sec(data, "MATL", &matl_off, &matl_cnt) &&
                  matl_cnt >= 2u,
              "pass mode MATL found");
        test_wr_u32(data + matl_off + 64u * 1u + 4u, cls);
        test_fix_level_hashes(data, size);
        CHECK((rr_status)rr_level_load(data, size, &lvl) == RR_OK,
              "pass mode patched fixture parses");
        free(data);
        CHECK(lvl != NULL, "pass mode level handle");
        if (!lvl) return;
        CHECK(rr_upload_level(lvl) == (mt_status)RR_OK, "pass mode upload");
        id = rr_level_id();
        reset_event_log();
        test_make_frame(&fd, id, 0.0f, 1.5f, 7.0f, 0, 0u);
        CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, label);
        fetch_frame_stats(&st);
        CHECK(st.draw_calls == 3u && st.triangles == 26u &&
                  st.batches == 3u && st.objects_drawn == 2u,
              "pass mode stats");
        CHECK(mock_draw_count == 3 && mock_draws[0].kind == 0 &&
                  mock_draws[0].count == 36 &&
                  mock_calls[EV_DRAW_ELEMENTS] == 2 &&
                  mock_calls[EV_DRAW_ARRAYS] == 1,
              "pass mode draws world/prop/sky set");
        CHECK(mock_live_programs == 3 && mock_live_shaders == 0,
              "pass mode lazy programs");
        for (i = 0; i < mock_event_count; i++) {
            if (mock_events[i].kind == EV_ENABLE &&
                mock_events[i].a == (int)RR_GL_BLEND) {
                blend_enables++;
            }
        }
        CHECK((mode == 1) ? (blend_enables == 1) : (blend_enables == 0),
              "pass mode blend toggle only for transparent");
        CHECK(mock_blend == 0 && mock_cull == 1 && mock_depth_mask_val == 1,
              "pass mode restores pipeline state");
        CHECK(mock_protocol_errors == 0, "pass mode protocol errors");
        rr_shutdown();
        rr_level_free(lvl);
        CHECK(rr__core_unbind_gl() == RR_OK, "pass mode unbind");
    }
}

static void test_frame_detail_variant(void) {
    rr_gl_api gl;
    rr_config cfg;
    rr_frame_desc fd;
    rr_stats st;
    rr_level_gpu* lvl = NULL;
    unsigned char* data = NULL;
    size_t size = 0;
    size_t matl_off = 0;
    uint32_t matl_cnt = 0;
    uint32_t id;

    ensure_clean();
    gl = make_mock_gl();
    CHECK(rr__core_bind_gl(&gl) == RR_OK, "detail bind");
    reset_mock();
    cfg = make_cfg(320, 240, RR_QUALITY_MEDIUM, 100, RR_SHADER_GLSL120);
    CHECK(rr_init(&cfg) == (mt_status)RR_OK, "detail init");

    CHECK(fixture_load("tests/fixtures/rr_ref/synthetic_assets.mtlvl", &data,
                       &size),
          "detail fixture bytes");
    CHECK(test_find_sec(data, "MATL", &matl_off, &matl_cnt) && matl_cnt >= 1u,
          "detail MATL found");
    if (data && matl_off != 0u && matl_cnt >= 1u) {
        /* MATL 0 = world_lightmap class 0: point detail_tex at TEXI 0 while
         * SURF.flags stays 0 (mirrors the real levels race_ring/bando). */
        test_wr_u32(data + matl_off + 12u, 0u);
        test_fix_level_hashes(data, size);
        CHECK((rr_status)rr_level_load(data, size, &lvl) == RR_OK,
              "detail patched level loads");
    }
    if (lvl) {
        CHECK(rr_upload_level(lvl) == (mt_status)RR_OK, "detail upload level");
        id = rr_level_id();
        reset_event_log();
        mock_saw_detail_shader = 0;
        test_make_frame(&fd, id, 0.0f, 1.5f, 7.0f, 0, 0u);
        CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "detail frame ok");
        fetch_frame_stats(&st);
        CHECK(st.draw_calls == 3u && st.triangles == 26u,
              "detail frame draws world/prop/sky");
        CHECK(mock_saw_detail_shader == 1,
              "material detail_tex selects world_lightmap detail variant");
        CHECK(mock_protocol_errors == 0, "detail protocol errors");
        rr_shutdown();
        rr_level_free(lvl);
    }
    CHECK(rr__core_unbind_gl() == RR_OK, "detail unbind");
    free(data);
}
#endif /* !__EMSCRIPTEN__ */

#ifndef __EMSCRIPTEN__
/* ------------------------------------------------------- T-071 OSD tests */

static void test_font_set_px(unsigned char* font, uint32_t glyph, uint32_t row,
                             uint32_t x, uint32_t code) {
    unsigned char* g = font + (size_t)glyph * 54u + (size_t)row * 3u + x / 4u;
    uint32_t shift = 6u - 2u * (x % 4u);
    *g = (unsigned char)((*g & ~(3u << shift)) | ((code & 3u) << shift));
}

/* Synthetic font: independent of the built-in fc_sitl font encoding (T-077).
 * memset(0xFF) = code 3 (transparent per ADR-033 canon). */
static void test_make_osd_font(unsigned char* font) {
    static const uint8_t row0[12] = { 2u, 2u, 0u, 0u, 1u, 3u,
                                      0u, 0u, 2u, 2u, 2u, 2u };
    uint32_t r;
    uint32_t x;
    memset(font, 0xFF, (size_t)FC_OSD_FONT_BYTES);
    for (r = 0u; r < 18u; r++) {
        for (x = 0u; x < 12u; x++) {
            test_font_set_px(font, 0u, r, x, (r == 0u) ? row0[x] : 1u);
            test_font_set_px(font, 2u, r, x, 2u);
            test_font_set_px(font, 0x41u, r, x, 2u);
        }
    }
    for (r = 0u; r < 18u; r++) {
        for (x = 0u; x < 12u; x++) {
            uint32_t code = (x < 3u) ? 1u
                                     : ((x < 6u) ? 3u
                                                 : ((x < 9u) ? 0u : 2u));
            test_font_set_px(font, 3u, r, x, code);
        }
    }
}

static void test_osd_frame_init(fc_osd_frame* fr, uint32_t seq) {
    memset(fr, 0, sizeof(*fr));
    fr->mode = (uint8_t)FC_OSD_MODE_MAX7456;
    fr->cols = (uint8_t)FC_OSD_COLS;
    fr->rows = (uint8_t)FC_OSD_ROWS;
    fr->seq = seq;
    fr->blink_phase = 0u;
}

static void test_osd_put(fc_osd_frame* fr, uint32_t row, uint32_t col,
                         uint8_t glyph, uint8_t attr) {
    if (row < (uint32_t)FC_OSD_ROWS && col < (uint32_t)FC_OSD_COLS) {
        fr->ch[row][col] = glyph;
        fr->attr[row][col] = attr;
    }
}

static void test_frame_osd_composite(void) {
    rr_gl_api gl;
    rr_config cfg;
    rr_frame_desc fd;
    rr_level_gpu* lvl;
    uint32_t id;
    rr_stats st;
    rr_stats st_base;
    static unsigned char font[FC_OSD_FONT_BYTES];
    static unsigned char font_alt[FC_OSD_FONT_BYTES];
    fc_osd_frame fr;
    static const unsigned char atlas_head[8] = { 0x55u, 0x55u, 0xAAu, 0xAAu,
                                                 0x00u, 0x00u, 0x55u, 0xFFu };
    unsigned char cap[16 * 8 * 4];
    rr_image img;
    static int sk1[MOCK_MAX_EVENTS], sa1[MOCK_MAX_EVENTS], sb1[MOCK_MAX_EVENTS];
    static int sk2[MOCK_MAX_EVENTS], sa2[MOCK_MAX_EVENTS], sb2[MOCK_MAX_EVENTS];
    int sn1 = 0;
    int sn2 = 0;
    int atlas_idx = -1;
    int atlas_id = 0;
    int vbo_idx = -1;
    int vbo_id = 0;
    int osd_prog = 0;
    int loc;
    int i;
    int before_bd;
    uint32_t r;
    uint32_t c;

    ensure_clean();
    rr_reset_stats();
    gl = make_mock_gl();
    CHECK(rr__core_bind_gl(&gl) == RR_OK, "osd bind");
    reset_mock();
    memset(mock_u4_seen, 0, sizeof(mock_u4_seen));
    memset(mock_u4_by_loc, 0, sizeof(mock_u4_by_loc));
    test_make_osd_font(font);

    CHECK((rr_status)rr_osd_set_font(NULL, (size_t)FC_OSD_FONT_BYTES) ==
              RR_ERR_INVALID,
          "osd set_font NULL invalid");
    CHECK((rr_status)rr_osd_set_font(font, (size_t)FC_OSD_FONT_BYTES - 1u) ==
              RR_ERR_INVALID,
          "osd set_font short invalid");
    CHECK((rr_status)rr_osd_set_font(font, (size_t)FC_OSD_FONT_BYTES + 1u) ==
              RR_ERR_INVALID,
          "osd set_font long invalid");
    CHECK((rr_status)rr_osd_set_font(font, (size_t)FC_OSD_FONT_BYTES) ==
              RR_ERR_STATE,
          "osd set_font before init state");
    CHECK((rr_status)rr_osd_set_mode((rr_osd_mode)7) == RR_ERR_INVALID,
          "osd set_mode invalid");
    CHECK((rr_status)rr_osd_set_mode(RR_OSD_SD) == RR_ERR_STATE,
          "osd set_mode before init state");
    test_osd_frame_init(&fr, 1u);
    CHECK(rr_osd_upload(&fr) == 0u, "osd upload before init returns 0");
    CHECK(rr_osd_upload(NULL) == 0u, "osd upload NULL returns 0");

    cfg = make_cfg(320, 240, RR_QUALITY_MEDIUM, 100, RR_SHADER_GLSL120);
    CHECK(rr_init(&cfg) == (mt_status)RR_OK, "osd init");
    lvl = test_load_level("tests/fixtures/rr_ref/synthetic_assets.mtlvl");
    CHECK(lvl != NULL, "osd synthetic loaded");
    if (!lvl) return;
    CHECK(rr_upload_level(lvl) == (mt_status)RR_OK, "osd level upload");
    id = rr_level_id();

    CHECK((rr_status)rr_osd_set_mode((rr_osd_mode)-1) == RR_ERR_INVALID,
          "osd set_mode negative invalid");
    CHECK((rr_status)rr_osd_set_mode(RR_OSD_SD) == RR_OK, "osd set_mode SD");

    before_bd = mock_calls[EV_TEX_IMAGE2D];
    CHECK((rr_status)rr_osd_set_font(font, (size_t)FC_OSD_FONT_BYTES) ==
              RR_OK,
          "osd set_font OK");
    CHECK(mock_calls[EV_TEX_IMAGE2D] == before_bd + 1,
          "osd font uploads one atlas texture");
    for (i = 0; i < MOCK_MAX_TEX; i++) {
        if (mock_textures[i].alive && mock_textures[i].width == 256 &&
            mock_textures[i].height == 512 &&
            mock_textures[i].internalformat == (int)RR_GL_ALPHA) {
            atlas_idx = i;
            atlas_id = i + 1;
        }
    }
    CHECK(atlas_idx >= 0 && atlas_id > 0, "osd atlas 256x512 GL_ALPHA");
    if (atlas_idx >= 0) {
        mock_tex* t = &mock_textures[atlas_idx];
        CHECK(t->format == (int)RR_GL_ALPHA &&
                  t->type == (int)RR_GL_UNSIGNED_BYTE,
              "osd atlas format/type GL_ALPHA/UNSIGNED_BYTE");
        CHECK(t->min_filter == (int)RR_GL_NEAREST &&
                  t->mag_filter == (int)RR_GL_NEAREST,
              "osd atlas NEAREST filtering");
        CHECK(t->wrap_s == (int)RR_GL_CLAMP_TO_EDGE &&
                  t->wrap_t == (int)RR_GL_CLAMP_TO_EDGE,
              "osd atlas CLAMP_TO_EDGE");
        CHECK(t->max_level == 0 && t->levels_seen == 1,
              "osd atlas has no mipmaps");
        CHECK(t->level_sample[0][0] == 0x55u &&
                  t->level_sample[0][7] == 0x55u,
              "osd atlas top padding is transparent code*85");
        CHECK(memcmp(t->row7_sample, atlas_head, 8u) == 0,
              "osd atlas canon code*85, glyph origin (2,7)");
    }
    CHECK(mock_live_tex == 7, "osd atlas texture live");

    /* Upload gating by seq; VBO layout; atlas/Glyph grouping. */
    before_bd = mock_calls[EV_BUFFER_DATA];
    test_osd_frame_init(&fr, 1u);
    test_osd_put(&fr, 2u, 3u, 2u, 0u);
    CHECK(rr_osd_upload(&fr) == 1u, "osd upload seq 1");
    CHECK(mock_calls[EV_BUFFER_DATA] == before_bd + 1,
          "osd upload creates VBO and fills it once");
    for (i = 0; i < MOCK_MAX_BUF; i++) {
        if (mock_buffers[i].alive) {
            vbo_idx = i;
            vbo_id = i + 1;
        }
    }
    CHECK(vbo_idx >= 0 &&
              mock_buffers[vbo_idx].target == (int)RR_GL_ARRAY_BUFFER &&
              mock_buffers[vbo_idx].size == 192 &&
              mock_buffers[vbo_idx].data_nonnull,
          "osd VBO holds one glyph quad (6 verts * 32 B)");
    before_bd = mock_calls[EV_BUFFER_DATA];
    CHECK(rr_osd_upload(&fr) == 1u, "osd upload same seq");
    CHECK(mock_calls[EV_BUFFER_DATA] == before_bd,
          "osd upload same seq skips VBO rebuild");
    test_osd_put(&fr, 13u, 26u, 2u, 0u);
    fr.seq = 2u;
    before_bd = mock_calls[EV_BUFFER_DATA];
    CHECK(rr_osd_upload(&fr) == 2u, "osd upload seq 2");
    CHECK(mock_calls[EV_BUFFER_DATA] == before_bd + 1 &&
              mock_buffers[vbo_idx].size == 384,
          "osd seq change rebuilds VBO (two quads)");
    test_osd_frame_init(&fr, 3u);
    test_osd_put(&fr, 2u, 3u, 2u, 0u);
    before_bd = mock_calls[EV_BUFFER_DATA];
    CHECK(rr_osd_upload(&fr) == 3u, "osd upload seq 3");
    CHECK(mock_calls[EV_BUFFER_DATA] == before_bd + 1 &&
              mock_buffers[vbo_idx].size == 192,
          "osd VBO back to one quad");

    /* T-095 / HR-002-2a: full 30x16 canvas is rendered - edge cells that the
     * old 80% safe-area crop dropped must emit quads (real Betaflight OSD
     * places telemetry/warnings at the frame borders). */
    test_osd_frame_init(&fr, 4u);
    test_osd_put(&fr, 0u, 0u, 2u, 0u);
    test_osd_put(&fr, 1u, 3u, 2u, 0u);
    test_osd_put(&fr, 14u, 3u, 2u, 0u);
    test_osd_put(&fr, 15u, 29u, 2u, 0u);
    before_bd = mock_calls[EV_BUFFER_DATA];
    CHECK(rr_osd_upload(&fr) == 4u, "osd upload edge-cells frame");
    CHECK(mock_calls[EV_BUFFER_DATA] == before_bd + 1 &&
              mock_buffers[vbo_idx].size == 4 * 192,
          "osd edge/corner cells emit quads (full 30x16 canvas)");

    test_make_frame(&fd, id, 0.0f, 1.5f, 7.0f, 0, RR_FLAG_CAPTURE);
    fd.flags = RR_FLAG_CAPTURE | RR_FLAG_NO_POST;
    fd.osd = NULL;
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "osd base nopost");
    fetch_stats(&st_base);
    CHECK(st_base.draw_calls == 3u && st_base.triangles == 26u &&
              st_base.batches == 3u && st_base.state_changes == 7u,
          "osd base NO_POST stats");
    fd.osd = &fr;
    fd.flags = RR_FLAG_CAPTURE | RR_FLAG_NO_POST | RR_FLAG_OSD;
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK,
          "osd edge-cells frame render");
    fetch_stats(&st);
    CHECK(st.draw_calls == st_base.draw_calls + 1u &&
              st.triangles == st_base.triangles + 8u &&
              st.batches == st_base.batches + 1u &&
              st.state_changes == st_base.state_changes + 1u &&
              (uint32_t)mock_draw_count == st_base.draw_calls + 1u,
          "osd full-canvas edge glyphs are drawn");

    /* Visible glyph inside safe area: one VBO draw call, NO_POST scene FBO. */
    test_osd_frame_init(&fr, 5u);
    test_osd_put(&fr, 2u, 3u, 2u, 0u);
    before_bd = mock_calls[EV_BUFFER_DATA];
    CHECK(rr_osd_upload(&fr) == 5u, "osd upload seq 5");
    CHECK(mock_calls[EV_BUFFER_DATA] == before_bd + 1,
          "seq 5 rebuilds VBO");
    memset(mock_u4_seen, 0, sizeof(mock_u4_seen));
    reset_event_log();
    fd.osd = &fr;
    fd.flags = RR_FLAG_CAPTURE | RR_FLAG_NO_POST | RR_FLAG_OSD;
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "osd nopost frame");
    fetch_stats(&st);
    CHECK(st.draw_calls == 4u && st.triangles == 28u && st.batches == 4u &&
              st.state_changes == 8u,
          "osd NO_POST stats: +1 draw, +2 tris, +1 atlas state change");
    CHECK(mock_draw_count == 4 && mock_draws[3].kind == 1 &&
              mock_draws[3].count == 6 && mock_draws[3].vbo == vbo_id &&
              mock_draws[3].first == 0,
          "osd one draw_arrays from glyph VBO");
    CHECK(mock_draws[3].fbo != 0 && mock_draws[3].fbo == mock_draws[0].fbo &&
              mock_draws[3].vp_w == 320 && mock_draws[3].vp_h == 240,
          "NO_POST OSD target is scene FBO at frame viewport");
    CHECK(mock_live_programs == 4 && mock_draws[3].program > 0,
          "osd_glyph program compiled lazily");
    osd_prog = mock_draws[3].program;
    CHECK(mock_cur_tex == atlas_id && mock_bound_tex_units[0] == atlas_id,
          "osd pass binds atlas on texture unit 0");
    loc = mock_loc_of("u_ortho");
    CHECK(mock_u4_seen[loc] == 1 &&
              test_near_f(test_mock_u4(loc, 0), 2.0f / 720.0f) &&
              test_near_f(test_mock_u4(loc, 1), -2.0f / 576.0f) &&
              test_near_f(test_mock_u4(loc, 2), -1.0f) &&
              test_near_f(test_mock_u4(loc, 3), 1.0f),
          "osd u_ortho maps 720x576 ROI to viewport");
    loc = mock_loc_of("u_fg");
    CHECK(mock_u4_seen[loc] == 1 &&
              test_near_f(test_mock_u4(loc, 0),
                          (float)0xF2 * (1.0f / 255.0f)) &&
              test_near_f(test_mock_u4(loc, 1),
                          (float)0xF5 * (1.0f / 255.0f)) &&
              test_near_f(test_mock_u4(loc, 2),
                          (float)0xFA * (1.0f / 255.0f)) &&
              test_near_f(test_mock_u4(loc, 3), 1.0f),
          "osd default palette foreground");
    loc = mock_loc_of("u_bg");
    CHECK(mock_u4_seen[loc] == 1 &&
              test_near_f(test_mock_u4(loc, 0),
                          (float)0x0B * (1.0f / 255.0f)) &&
              test_near_f(test_mock_u4(loc, 1),
                          (float)0x0E * (1.0f / 255.0f)) &&
              test_near_f(test_mock_u4(loc, 2),
                          (float)0x14 * (1.0f / 255.0f)) &&
              test_near_f(test_mock_u4(loc, 3),
                          (float)0xE6 * (1.0f / 255.0f)),
          "osd default palette background");
    loc = mock_loc_of("u_opts");
    CHECK(mock_u4_seen[loc] == 1 && test_mock_u4(loc, 0) == 0.0f &&
              test_mock_u4(loc, 1) == 0.0f,
          "osd default opts: no invert, base font");
    CHECK(mock_last_u1i == 0, "osd sampler u_atlas bound to unit 0");

    /* Capture under NO_POST reads the scene FBO (OSD included there). */
    memset(cap, 0xAA, sizeof(cap));
    memset(&img, 0, sizeof(img));
    img.struct_size = (uint32_t)sizeof(img);
    img.width = 16;
    img.height = 8;
    img.stride = 64;
    img.format = 0u;
    img.data = cap;
    img.capacity = sizeof(cap);
    reset_event_log();
    CHECK(rr_capture(&img) == (mt_status)RR_OK, "osd NO_POST capture ok");
    CHECK(mock_read_pixels_fbo != 0, "osd NO_POST capture reads scene FBO");

    /* Palette/invert are uniforms: they do not rebuild the VBO. */
    reset_event_log();
    rr_osd_set_palette(0xFF102030u, 0x80405060u, 0xFF00FF00u);
    rr_osd_set_invert(1u);
    memset(mock_u4_seen, 0, sizeof(mock_u4_seen));
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK,
          "osd custom palette/invert frame");
    CHECK(mock_calls[EV_BUFFER_DATA] == 0,
          "palette/invert do not rebuild VBO");
    loc = mock_loc_of("u_fg");
    CHECK(mock_u4_seen[loc] == 1 &&
              test_near_f(test_mock_u4(loc, 0),
                          (float)0x30 * (1.0f / 255.0f)) &&
              test_near_f(test_mock_u4(loc, 1),
                          (float)0x20 * (1.0f / 255.0f)) &&
              test_near_f(test_mock_u4(loc, 2),
                          (float)0x10 * (1.0f / 255.0f)) &&
              test_near_f(test_mock_u4(loc, 3), 1.0f),
          "osd custom palette foreground");
    loc = mock_loc_of("u_bg");
    CHECK(mock_u4_seen[loc] == 1 &&
              test_near_f(test_mock_u4(loc, 0),
                          (float)0x60 * (1.0f / 255.0f)) &&
              test_near_f(test_mock_u4(loc, 1),
                          (float)0x50 * (1.0f / 255.0f)) &&
              test_near_f(test_mock_u4(loc, 2),
                          (float)0x40 * (1.0f / 255.0f)) &&
              test_near_f(test_mock_u4(loc, 3),
                          (float)0x80 * (1.0f / 255.0f)),
          "osd custom palette background");
    loc = mock_loc_of("u_opts");
    CHECK(mock_u4_seen[loc] == 1 && test_mock_u4(loc, 0) == 1.0f,
          "osd set_invert(1) flips palette in shader uniforms");
    rr_osd_set_invert(0u);
    rr_osd_set_palette(0xFFFAF5F2u, 0xE6140E0Bu, 0xB3BDA79Au);

    /* FC_OSD_FLAG_INVERT from the frame flags has the same effect. */
    fr.flags = (uint8_t)FC_OSD_FLAG_INVERT;
    fr.seq = 6u;
    CHECK(rr_osd_upload(&fr) == 6u, "osd frame invert upload");
    memset(mock_u4_seen, 0, sizeof(mock_u4_seen));
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK,
          "osd FC_OSD_FLAG_INVERT frame");
    loc = mock_loc_of("u_opts");
    CHECK(mock_u4_seen[loc] == 1 && test_mock_u4(loc, 0) == 1.0f,
          "FC_OSD_FLAG_INVERT flips palette");
    fr.flags = 0u;
    fr.seq = 7u;
    CHECK(rr_osd_upload(&fr) == 7u, "osd clear frame invert");

    /* Blink 2 Hz: attr bit6 hidden when blink_phase != 0. */
    test_osd_frame_init(&fr, 8u);
    test_osd_put(&fr, 3u, 5u, 2u, (uint8_t)FC_OSD_ATTR_BLINK);
    fr.blink_phase = 0u;
    reset_event_log();
    CHECK(rr_osd_upload(&fr) == 8u, "osd blink on upload");
    CHECK(mock_calls[EV_BUFFER_DATA] == 1, "blink on builds VBO");
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "osd blink on frame");
    fetch_stats(&st);
    CHECK(st.draw_calls == 4u && st.triangles == 28u,
          "osd blink phase 0 visible");
    fr.blink_phase = 1u;
    fr.seq = 9u;
    reset_event_log();
    CHECK(rr_osd_upload(&fr) == 9u, "osd blink off upload");
    CHECK(mock_calls[EV_BUFFER_DATA] == 0,
          "blink off upload emits no quads/no VBO upload");
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "osd blink off frame");
    fetch_stats(&st);
    CHECK(st.draw_calls == 3u && st.triangles == 26u,
          "osd blink phase 1 hidden");

    /* Grouping by (font, invert): 4 fonts x 2 invert keys = 8 batches. */
    test_osd_frame_init(&fr, 10u);
    for (r = 0u; r < 4u; r++) {
        for (c = 0u; c < 2u; c++) {
            uint8_t attr = (uint8_t)(r | (c ? 0x80u : 0u));
            test_osd_put(&fr, 2u + r, 3u + c, 2u, attr);
        }
    }
    reset_event_log();
    CHECK(rr_osd_upload(&fr) == 10u, "osd 8-batch upload");
    CHECK(mock_calls[EV_BUFFER_DATA] == 1 &&
              mock_buffers[vbo_idx].size == 8 * 192,
          "8-batch VBO holds 8 quads");
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "osd 8-batch frame");
    fetch_stats(&st);
    CHECK(st.draw_calls == 11u && st.triangles == 42u && st.batches == 11u,
          "8 OSD batches -> 8 draw calls after scene");
    CHECK(st.draw_calls - st_base.draw_calls <= 8u,
          "OSD batches stay within <=8 budget");
    CHECK(mock_draw_count == 11, "8 OSD draw calls recorded");
    if (mock_draw_count == 11) {
        for (i = 0; i < 8; i++) {
            CHECK(mock_draws[3 + i].vbo == vbo_id &&
                      mock_draws[3 + i].count == 6 &&
                      mock_draws[3 + i].first == i * 6,
                  "osd batch draw range");
        }
    }

    /* HD mode: 53x20 grid geometry; T-095 renders the full canvas. */
    CHECK(rr_osd_set_mode(RR_OSD_HD) == (mt_status)RR_OK, "osd mode HD");
    test_osd_frame_init(&fr, 11u);
    test_osd_put(&fr, 2u, 5u, 2u, 0u);
    test_osd_put(&fr, 2u, 4u, 2u, 0u);
    test_osd_put(&fr, 1u, 5u, 2u, 0u);
    reset_event_log();
    CHECK(rr_osd_upload(&fr) == 11u, "osd HD upload");
    CHECK(mock_calls[EV_BUFFER_DATA] == 1 &&
              mock_buffers[vbo_idx].size == 3 * 192,
          "HD full canvas keeps all three glyphs");
    fd.osd = &fr;
    fd.flags = RR_FLAG_CAPTURE | RR_FLAG_NO_POST | RR_FLAG_OSD;
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "osd HD frame");
    fetch_stats(&st);
    CHECK(st.draw_calls == 4u && st.triangles == 32u,
          "HD full canvas renders all glyphs");
    CHECK(rr_osd_set_mode(RR_OSD_SD) == (mt_status)RR_OK, "osd mode back SD");

    /* Post placement: realistic after A (into FBO post), readable after B. */
    test_osd_frame_init(&fr, 12u);
    test_osd_put(&fr, 2u, 3u, 2u, 0u);
    CHECK(rr_osd_upload(&fr) == 12u, "osd upload seq 12");
    test_make_frame(&fd, id, 0.0f, 1.5f, 7.0f, 0, RR_FLAG_CAPTURE);
    fd.flags = RR_FLAG_CAPTURE;
    fd.osd = &fr;
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "post baseline no osd");
    fetch_stats(&st_base);
    CHECK(st_base.draw_calls == 6u && st_base.triangles == 32u,
          "post baseline stats");

    fd.flags = RR_FLAG_CAPTURE | RR_FLAG_OSD;
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK,
          "osd realistic post frame");
    fetch_stats(&st);
    CHECK(st.draw_calls == 7u && st.triangles == 34u && st.batches == 7u,
          "realistic OSD adds one draw between optics and VTX");
    CHECK(mock_draw_count == 7, "realistic draw count");
    if (mock_draw_count == 7) {
        int post_a_fbo = mock_draws[3].fbo;
        int post_b_fbo = mock_draws[5].fbo;
        CHECK(post_a_fbo != 0 && mock_draws[3].vbo == 0 &&
                  mock_draws[3].count == 6,
              "pass 1 optics draws fullscreen into FBO postA");
        CHECK(mock_draws[4].vbo == vbo_id && mock_draws[4].count == 6 &&
                  mock_draws[4].fbo == post_a_fbo &&
                  mock_draws[4].program == osd_prog,
              "realistic OSD drawn into postA after optics");
        CHECK(mock_draws[5].vbo == 0 && mock_draws[5].count == 6 &&
                  post_b_fbo != 0 && post_b_fbo != post_a_fbo,
              "pass 2 VTX reads postA and writes postB after OSD");
        CHECK(mock_draws[6].vbo == 0 && mock_draws[6].count == 6 &&
                  mock_draws[6].fbo == 0,
              "pass 3 grade draws postB to default FBO");
    }

    fd.flags = RR_FLAG_CAPTURE | RR_FLAG_OSD | RR_FLAG_OSD_READABLE;
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK,
          "osd readable post frame");
    fetch_stats(&st);
    CHECK(st.draw_calls == 7u && st.triangles == 34u &&
              st.batches == 7u,
          "readable OSD adds one draw after grade");
    CHECK(mock_draw_count == 7, "readable draw count");
    if (mock_draw_count == 7) {
        CHECK(mock_draws[3].vbo == 0 && mock_draws[3].fbo != 0 &&
                  mock_draws[4].vbo == 0 && mock_draws[4].fbo != 0 &&
                  mock_draws[4].fbo != mock_draws[3].fbo &&
                  mock_draws[5].vbo == 0 && mock_draws[5].fbo == 0,
              "passes optics -> postA, VTX -> postB, grade -> default FBO");
        CHECK(mock_draws[6].vbo == vbo_id && mock_draws[6].count == 6 &&
                  mock_draws[6].fbo == 0 && mock_draws[6].vp_w == 320 &&
                  mock_draws[6].vp_h == 240 &&
                  mock_draws[6].program == osd_prog,
              "readable OSD drawn after pass 3 in default FBO");
    }

    /* RR_FLAG_OSD_READABLE without RR_FLAG_OSD is a no-op. */
    fd.flags = RR_FLAG_CAPTURE;
    fd.osd = &fr;
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "readable base snap");
    test_snap_events(sk1, sa1, sb1, &sn1);
    fd.flags = RR_FLAG_CAPTURE | RR_FLAG_OSD_READABLE;
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK,
          "readable without OSD flag");
    test_snap_events(sk2, sa2, sb2, &sn2);
    CHECK(test_events_equal(sk1, sa1, sb1, sn1, sk2, sa2, sb2, sn2),
          "RR_FLAG_OSD_READABLE without RR_FLAG_OSD is a GL no-op");
    fetch_stats(&st);
    CHECK(st.draw_calls == st_base.draw_calls &&
              st.triangles == st_base.triangles,
          "RR_FLAG_OSD_READABLE without OSD flag keeps stats");

    /* Readable + NO_POST: OSD after scene in scene target before UI. */
    fd.flags = RR_FLAG_CAPTURE | RR_FLAG_NO_POST | RR_FLAG_OSD |
               RR_FLAG_OSD_READABLE;
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK,
          "osd readable NO_POST frame");
    fetch_stats(&st);
    CHECK(st.draw_calls == 4u && st.triangles == 28u,
          "readable NO_POST OSD stats");
    CHECK(mock_draw_count == 4 && mock_draws[3].vbo == vbo_id &&
              mock_draws[3].fbo != 0 &&
              mock_draws[3].fbo == mock_draws[0].fbo,
          "readable NO_POST OSD drawn in scene FBO");

    /* Disabled OSD or desc.osd == NULL: safe no-op. */
    rr_osd_set_enabled(0u);
    fd.flags = RR_FLAG_CAPTURE | RR_FLAG_NO_POST | RR_FLAG_OSD;
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "osd disabled frame");
    fetch_stats(&st);
    CHECK(st.draw_calls == 3u && st.triangles == 26u,
          "rr_osd_set_enabled(0) disables composite");
    rr_osd_set_enabled(1u);
    fd.osd = NULL;
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "osd NULL frame");
    fetch_stats(&st);
    CHECK(st.draw_calls == 3u && st.triangles == 26u,
          "RR_FLAG_OSD with desc.osd NULL is a no-op");
    fd.osd = &fr;

    /* Determinism of the OSD frame GL event stream. */
    fd.flags = RR_FLAG_CAPTURE | RR_FLAG_NO_POST | RR_FLAG_OSD;
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "osd repeat 1");
    test_snap_events(sk1, sa1, sb1, &sn1);
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "osd repeat 2");
    test_snap_events(sk2, sa2, sb2, &sn2);
    CHECK(test_events_equal(sk1, sa1, sb1, sn1, sk2, sa2, sb2, sn2),
          "OSD frame GL event stream deterministic");

    /* Draw-list GLYPH/TEXT via the loaded OSD atlas. */
    {
        rr_draw_list* dl = rr_draw_list_begin(RR_PASS_UI);
        rr_draw_cmd c;
        uint32_t toff;
        CHECK(dl != NULL, "osd ui list begin");
        if (dl) {
            memset(&c, 0, sizeof(c));
            c.struct_size = (uint32_t)sizeof(c);
            c.kind = (uint32_t)RR_CMD_GLYPH;
            c.layer = 1u;
            c.rect[0] = 10.0f;
            c.rect[1] = 10.0f;
            c.rect[2] = 24.0f;
            c.rect[3] = 36.0f;
            c.color = (uint32_t)2u << 8; /* glyph index 2 */
            CHECK(rr_draw_list_push(dl, &c) == (mt_status)RR_OK,
                  "osd ui push glyph");
            toff = rr_draw_list_text(dl, "A", 1u);
            memset(&c, 0, sizeof(c));
            c.struct_size = (uint32_t)sizeof(c);
            c.kind = (uint32_t)RR_CMD_TEXT;
            c.layer = 2u;
            c.rect[0] = 40.0f;
            c.rect[1] = 10.0f;
            c.rect[2] = 80.0f;
            c.rect[3] = 24.0f;
            c.color = 0xFFFFFFFFu;
            c.text_offset = toff;
            c.text_len = 1u;
            CHECK(rr_draw_list_push(dl, &c) == (mt_status)RR_OK,
                  "osd ui push text");
            rr_draw_list_end(dl);
        }
    }
    test_make_frame(&fd, id, 0.0f, 1.5f, 7.0f, 0, RR_FLAG_CAPTURE);
    fd.flags = RR_FLAG_CAPTURE | RR_FLAG_NO_POST | RR_FLAG_UI;
    fd.osd = NULL;
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK,
          "osd ui glyph/text frame");
    fetch_stats(&st);
    CHECK(st.draw_calls == 5u && st.triangles == 30u && st.batches == 5u,
          "UI GLYPH+TEXT via OSD atlas add 2 draw calls");
    CHECK(mock_draw_count == 5 && mock_draws[3].vbo == 0 &&
              mock_draws[3].count == 6 &&
              mock_draws[3].program == osd_prog && mock_draws[4].vbo == 0 &&
              mock_draws[4].count == 6 &&
              mock_draws[4].program == osd_prog,
          "UI GLYPH/TEXT drawn via osd_glyph from client arrays");

    /* Full SD canvas (30x16 = 480 glyphs): one draw call, <=250 total. */
    test_osd_frame_init(&fr, 20u);
    for (r = 0u; r < 16u; r++) {
        for (c = 0u; c < 30u; c++) {
            test_osd_put(&fr, r, c, 2u, 0u);
        }
    }
    CHECK(rr_osd_upload(&fr) == 20u, "osd full-grid upload");
    CHECK(mock_buffers[vbo_idx].size == 480 * 192,
          "osd full-canvas VBO size");
    test_make_frame(&fd, id, 0.0f, 1.5f, 7.0f, 0, RR_FLAG_CAPTURE);
    fd.flags = RR_FLAG_CAPTURE | RR_FLAG_NO_POST | RR_FLAG_OSD;
    fd.osd = &fr;
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "osd full-grid frame");
    fetch_stats(&st);
    CHECK(st.draw_calls == 4u && st.triangles == 26u + 2u * 480u &&
              st.batches == 4u,
          "full OSD grid = 1 draw call, 960 triangles");
    CHECK(st.draw_calls <= 250u, "OSD frame within 250 draw call budget");
    CHECK(mock_draw_count == 4 && mock_draws[3].count == 480 * 6,
          "full grid one draw_arrays of 2880 vertices");
    CHECK(st.gpu_ms_osd == 0.0f && st.cpu_ms_osd == 0.0f,
          "deterministic OSD timing fields stay 0");

    /* T-078: смена шрифта (font_rev -> rr_osd_set_font) при том же seq кадра
     * обновляет атлас и перестраивает VBO (vbo_dirty), кадр рисуется новым
     * глифом без изменения seq. */
    {
        static const unsigned char atlas_alt_head[8] = {
            0x55u, 0x55u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u
        };
        memcpy(font_alt, font, (size_t)FC_OSD_FONT_BYTES);
        for (c = 0u; c < 12u; c++) {
            test_font_set_px(font_alt, 0u, 0u, c, 0u);
        }
        test_osd_frame_init(&fr, 21u);
        test_osd_put(&fr, 2u, 3u, 2u, 0u);
        CHECK(rr_osd_upload(&fr) == 21u, "font change: upload seq 21");
        before_bd = mock_calls[EV_BUFFER_DATA];
        const int before_tex = mock_calls[EV_TEX_IMAGE2D];
        const int live_tex_before = mock_live_tex;
        CHECK((rr_status)rr_osd_set_font(font_alt,
                                         (size_t)FC_OSD_FONT_BYTES) == RR_OK,
              "font change: set_font OK");
        CHECK(mock_calls[EV_TEX_IMAGE2D] == before_tex + 1,
              "font change: atlas texture re-uploaded");
        CHECK(atlas_idx >= 0 && mock_textures[atlas_idx].alive &&
                  mock_live_tex == live_tex_before,
              "font change: same atlas texture reused");
        CHECK(atlas_idx >= 0 &&
                  memcmp(mock_textures[atlas_idx].row7_sample,
                         atlas_alt_head, 8u) == 0,
              "font change: atlas texels updated to new font");
        CHECK(rr_osd_upload(&fr) == 21u,
              "font change: same seq still returns 21");
        CHECK(mock_calls[EV_BUFFER_DATA] == before_bd + 1,
              "font change: VBO rebuilt even at same seq");
        reset_event_log();
        fd.osd = &fr;
        fd.flags = RR_FLAG_CAPTURE | RR_FLAG_NO_POST | RR_FLAG_OSD;
        CHECK(rr_render_frame(&fd) == (mt_status)RR_OK,
              "font change: frame renders with same seq");
        fetch_stats(&st);
        CHECK(st.draw_calls == 4u && st.triangles == 28u &&
                  st.batches == 4u && mock_draw_count == 4 &&
                  mock_draws[3].count == 6 &&
                  mock_draws[3].program == osd_prog &&
                  mock_cur_tex == atlas_id,
              "font change: OSD draw uses updated atlas/VBO");
    }

    rr_shutdown();
    CHECK((rr_status)rr_osd_set_font(font, (size_t)FC_OSD_FONT_BYTES) ==
              RR_ERR_STATE,
          "osd state reset after shutdown");
    CHECK(mock_live_tex == 0 && mock_live_programs == 0 &&
              mock_live_buf == 0 && mock_live_fbo == 0,
          "osd shutdown frees atlas/VBO/programs");
    CHECK(mock_protocol_errors == 0, "osd protocol errors");
    CHECK(rr__core_unbind_gl() == RR_OK, "osd unbind");
    rr_level_free(lvl);
}

/* T-083 / ADR-036: motion blur and rolling shutter (mock-GL). */
static void test_frame_motion_roll(void) {
    rr_gl_api gl;
    rr_config cfg;
    rr_frame_desc fd;
    rr_level_gpu* lvl;
    uint32_t id;
    rr_stats st;
    rr_stats st2;
    mt_analog_params an;
    static int k1[MOCK_MAX_EVENTS], a1[MOCK_MAX_EVENTS], b1[MOCK_MAX_EVENTS];
    static int k2[MOCK_MAX_EVENTS], a2[MOCK_MAX_EVENTS], b2[MOCK_MAX_EVENTS];
    int n1 = 0;
    int n2 = 0;
    int loc;

    ensure_clean();
    rr_reset_stats();
    gl = make_mock_gl();
    CHECK(rr__core_bind_gl(&gl) == RR_OK, "motion bind");
    reset_mock();
    cfg = make_cfg(320, 240, RR_QUALITY_MEDIUM, 100, RR_SHADER_GLSL120);
    CHECK(rr_init(&cfg) == (mt_status)RR_OK, "motion init");
    lvl = test_load_level("tests/fixtures/rr_ref/synthetic_assets.mtlvl");
    CHECK(lvl != NULL, "motion synthetic loaded");
    if (!lvl) return;
    CHECK(rr_upload_level(lvl) == (mt_status)RR_OK, "motion upload");
    id = rr_level_id();

    test_make_frame(&fd, id, 0.0f, 1.5f, 7.0f, 0, RR_FLAG_CAPTURE);
    fd.flags = RR_FLAG_CAPTURE;
    fd.analog = NULL;
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "motion baseline frame");
    CHECK(mock_saw_roll_shader == 1,
          "scene shader sources carry u_roll uniform (T-083)");
    CHECK(mock_saw_motion_shader == 0,
          "base post_optics has no motion taps");
    CHECK(mock_live_programs == 6 && mock_live_tex == 10,
          "baseline post programs/resources unchanged");
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "motion baseline snap");
    test_snap_events(k1, a1, b1, &n1);
    fetch_stats(&st);
    CHECK(st.draw_calls == 6u && st.triangles == 32u && st.batches == 6u &&
              st.state_changes == 13u,
          "motion baseline stats");
    CHECK(mock_u4_seen[mock_loc_of("u_motion")] == 0 &&
              mock_u4_seen[mock_loc_of("u_roll")] == 0,
          "zero fields upload no motion/roll uniforms");

    /* Nonzero fields with analog == NULL are ignored (same GL stream). */
    fd.motion_x = 0.4f;
    fd.motion_y = -0.2f;
    fd.roll_shear = 0.3f;
    fd.roll_shift_y = -0.1f;
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "motion analog NULL frame");
    test_snap_events(k2, a2, b2, &n2);
    CHECK(test_events_equal(k1, a1, b1, n1, k2, a2, b2, n2),
          "analog == NULL ignores motion/roll (identical GL stream)");
    fetch_stats(&st2);
    CHECK(st2.draw_calls == st.draw_calls && st2.triangles == st.triangles &&
              st2.batches == st.batches &&
              st2.state_changes == st.state_changes,
          "analog == NULL motion/roll stats unchanged");
    CHECK(mock_u4_seen[mock_loc_of("u_motion")] == 0 &&
              mock_u4_seen[mock_loc_of("u_roll")] == 0,
          "analog == NULL uploads no motion/roll uniforms");

    /* analog clean, flag 0, nonzero fields: still ignored. */
    memset(&an, 0, sizeof(an));
    an.saturation = 1.0f;
    an.agc_gain = 1.0f;
    an.flags = 0u;
    fd.analog = &an;
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "motion flag0 frame");
    test_snap_events(k2, a2, b2, &n2);
    CHECK(test_events_equal(k1, a1, b1, n1, k2, a2, b2, n2),
          "flag 0 ignores motion/roll (identical GL stream)");
    CHECK(mock_saw_motion_shader == 0 &&
              mock_u4_seen[mock_loc_of("u_motion")] == 0 &&
              mock_u4_seen[mock_loc_of("u_roll")] == 0,
          "flag 0 keeps base optics and no motion/roll uniforms");

    /* Motion flag set, zero vector: identical to T-081 base path. */
    fd.motion_x = 0.0f;
    fd.motion_y = 0.0f;
    fd.roll_shear = 0.0f;
    fd.roll_shift_y = 0.0f;
    an.flags = MT_POSTF_MOTION_BLUR | MT_POSTF_ROLLING_SHUT;
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "motion zero vector frame");
    test_snap_events(k2, a2, b2, &n2);
    CHECK(test_events_equal(k1, a1, b1, n1, k2, a2, b2, n2),
          "flags with zero vector/shear keep T-081 GL stream");
    CHECK(mock_saw_motion_shader == 0 &&
              mock_u4_seen[mock_loc_of("u_motion")] == 0 &&
              mock_u4_seen[mock_loc_of("u_roll")] == 0,
          "zero vector ignores motion blur taps and roll uniform");

    /* Active motion blur: motion variant, 4 taps, u_motion values. */
    an.flags = MT_POSTF_MOTION_BLUR;
    fd.motion_x = 0.25f;
    fd.motion_y = -0.1f;
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "motion active frame");
    fetch_stats(&st2);
    CHECK(st2.draw_calls == 6u && st2.triangles == 32u && st2.batches == 6u,
          "motion blur adds no extra passes/draw calls");
    CHECK(mock_saw_motion_shader == 1,
          "motion frame compiles post_optics motion variant with taps");
    CHECK(mock_live_programs == 7 && mock_live_tex == 10,
          "motion variant compiles lazily (7 programs, same textures)");
    loc = mock_loc_of("u_motion");
    CHECK(mock_u4_seen[loc] == 1 &&
              test_near_f(test_mock_u4(loc, 0), 0.25f) &&
              test_near_f(test_mock_u4(loc, 1), -0.1f) &&
              test_mock_u4(loc, 2) == 0.0f &&
              test_mock_u4(loc, 3) == 0.0f,
          "u_motion carries NDC motion vector");
    CHECK(mock_u4_seen[mock_loc_of("u_roll")] == 0,
          "motion-only frame does not upload u_roll");
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "motion repeat 1");
    test_snap_events(k1, a1, b1, &n1);
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "motion repeat 2");
    test_snap_events(k2, a2, b2, &n2);
    CHECK(test_events_equal(k1, a1, b1, n1, k2, a2, b2, n2),
          "motion repeat GL stream identical");

    /* Soft clamp at uniform formation. */
    fd.motion_x = 5.0f;
    fd.motion_y = -5.0f;
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "motion clamp frame");
    loc = mock_loc_of("u_motion");
    CHECK(mock_u4_seen[loc] == 1 &&
              test_near_f(test_mock_u4(loc, 0), 1.0f) &&
              test_near_f(test_mock_u4(loc, 1), -1.0f),
          "motion vector soft-clamped to [-1,1]");
    fd.motion_x = 0.0f;
    fd.motion_y = 0.0f;

    /* Active rolling shutter: u_roll on scene shader programs. */
    an.flags = MT_POSTF_ROLLING_SHUT;
    fd.roll_shear = 0.4f;
    fd.roll_shift_y = -0.25f;
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "roll active frame");
    fetch_stats(&st2);
    CHECK(st2.draw_calls == 6u && st2.triangles == 32u && st2.batches == 6u &&
              st2.state_changes == 13u,
          "rolling shutter does not change pass stats");
    loc = mock_loc_of("u_roll");
    CHECK(mock_u4_seen[loc] == 1 &&
              test_near_f(test_mock_u4(loc, 0), 0.4f) &&
              test_near_f(test_mock_u4(loc, 1), -0.25f) &&
              test_mock_u4(loc, 2) == 0.0f &&
              test_mock_u4(loc, 3) == 0.0f,
          "u_roll carries shear/shift to scene shaders");
    CHECK(mock_u4_seen[mock_loc_of("u_motion")] == 0 &&
              mock_saw_motion_shader == 0,
          "roll-only frame does not touch motion blur");
    CHECK(mock_live_programs == 7,
          "rolling shutter reuses cached scene programs");

    /* Same roll next frame: cached uniform not re-uploaded. */
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "roll repeat frame");
    CHECK(mock_u4_seen[mock_loc_of("u_roll")] == 0,
          "unchanged u_roll is not re-uploaded");

    /* Deactivate: u_roll is cleared to zero once, then stream matches base. */
    an.flags = 0u;
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "roll clear frame");
    loc = mock_loc_of("u_roll");
    CHECK(mock_u4_seen[loc] == 1 &&
              test_mock_u4(loc, 0) == 0.0f &&
              test_mock_u4(loc, 1) == 0.0f,
          "inactive roll clears previous u_roll to zero");
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "roll cleared steady 1");
    test_snap_events(k1, a1, b1, &n1);
    CHECK(mock_u4_seen[mock_loc_of("u_roll")] == 0,
          "cleared u_roll not re-uploaded");
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "roll cleared steady 2");
    test_snap_events(k2, a2, b2, &n2);
    CHECK(test_events_equal(k1, a1, b1, n1, k2, a2, b2, n2),
          "steady inactive stream after u_roll clear identical");

    /* Roll soft clamp. */
    an.flags = MT_POSTF_ROLLING_SHUT;
    fd.roll_shear = 2.5f;
    fd.roll_shift_y = -2.5f;
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "roll clamp frame");
    loc = mock_loc_of("u_roll");
    CHECK(mock_u4_seen[loc] == 1 &&
              test_near_f(test_mock_u4(loc, 0), 1.0f) &&
              test_near_f(test_mock_u4(loc, 1), -1.0f),
          "roll shear/shift soft-clamped to [-1,1]");
    fd.roll_shear = 0.0f;
    fd.roll_shift_y = 0.0f;
    an.flags = MT_POSTF_MOTION_BLUR | MT_POSTF_ROLLING_SHUT;

    /* Both active together. */
    fd.motion_x = 0.3f;
    fd.motion_y = 0.2f;
    fd.roll_shear = 0.1f;
    fd.roll_shift_y = -0.2f;
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "motion+roll frame");
    CHECK(mock_u4_seen[mock_loc_of("u_motion")] == 1 &&
              mock_u4_seen[mock_loc_of("u_roll")] == 1,
          "motion blur and rolling shutter combine");
    CHECK(test_near_f(test_mock_u4(mock_loc_of("u_motion"), 0), 0.3f) &&
              test_near_f(test_mock_u4(mock_loc_of("u_motion"), 1), 0.2f),
          "combined frame motion uniform");
    CHECK(test_near_f(test_mock_u4(mock_loc_of("u_roll"), 0), 0.1f) &&
              test_near_f(test_mock_u4(mock_loc_of("u_roll"), 1), -0.2f),
          "combined frame roll uniform");

    /* NO_POST ignores both effects (bit-exact stream/stats). */
    fd.flags = RR_FLAG_CAPTURE | RR_FLAG_NO_POST;
    fd.analog = NULL;
    fd.motion_x = 0.0f;
    fd.motion_y = 0.0f;
    fd.roll_shear = 0.0f;
    fd.roll_shift_y = 0.0f;
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "NO_POST clear warmup");
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "NO_POST base frame");
    test_snap_events(k1, a1, b1, &n1);
    fd.analog = &an;
    fd.motion_x = 0.5f;
    fd.motion_y = -0.5f;
    fd.roll_shear = 0.5f;
    fd.roll_shift_y = 0.5f;
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "NO_POST effects frame");
    test_snap_events(k2, a2, b2, &n2);
    CHECK(test_events_equal(k1, a1, b1, n1, k2, a2, b2, n2),
          "NO_POST ignores motion/roll (identical GL stream)");
    fetch_stats(&st2);
    CHECK(st2.draw_calls == 3u && st2.triangles == 26u && st2.batches == 3u &&
              st2.state_changes == 7u,
          "NO_POST motion/roll stats unchanged");
    CHECK(mock_u4_seen[mock_loc_of("u_motion")] == 0 &&
              mock_u4_seen[mock_loc_of("u_roll")] == 0,
          "NO_POST uploads no motion/roll uniforms");

    rr_shutdown();
    CHECK(mock_live_tex == 0 && mock_live_programs == 0 &&
              mock_live_fbo == 0,
          "motion/roll shutdown frees resources");
    CHECK(mock_protocol_errors == 0, "motion/roll protocol errors");
    rr_level_free(lvl);
    CHECK(rr__core_unbind_gl() == RR_OK, "motion unbind");
}


/* T-115: internal post-processing controls and compile-time variant choice. */
static int pc_set(uint8_t enabled, uint32_t passes, uint32_t effects) {
    rr__post_controls c;
    memset(&c, 0, sizeof(c));
    c.struct_size = (uint32_t)sizeof(c);
    c.enabled = enabled;
    c.passes = passes;
    c.effects = effects;
    return rr__core_post_controls_set(&c) == RR_OK ? 1 : 0;
}

static void test_post_controls_and_variants(void) {
    rr_gl_api gl;
    rr_config cfg;
    rr_frame_desc fd;
    rr_level_gpu* lvl;
    uint32_t id;
    rr_stats st;
    mt_analog_params an;
    rr__post_controls pc;
    rr__post_controls got;
    static int k1[MOCK_MAX_EVENTS], a1[MOCK_MAX_EVENTS], b1[MOCK_MAX_EVENTS];
    static int k2[MOCK_MAX_EVENTS], a2[MOCK_MAX_EVENTS], b2[MOCK_MAX_EVENTS];
    int n1 = 0;
    int n2 = 0;
    int loc;
    int before_progs;
    unsigned char font[FC_OSD_FONT_BYTES];
    fc_osd_frame fr;
    const uint32_t all_passes = (uint32_t)RR__POST_PASS_ALL;
    const uint32_t all_fx = (uint32_t)RR__POST_FX_ALL;
    const uint32_t fx_no_agc =
        (uint32_t)(RR__POST_FX_ALL & ~RR__POST_FX_AGC);
    const uint32_t fx_no_agc_vig =
        (uint32_t)(RR__POST_FX_ALL &
                   ~(RR__POST_FX_AGC | RR__POST_FX_VIGNETTE));
    const uint32_t fx_no_sat =
        (uint32_t)(RR__POST_FX_ALL & ~RR__POST_FX_SATURATION);
    const uint32_t fx_no_ca = (uint32_t)(RR__POST_FX_ALL & ~RR__POST_FX_CA);
    const uint32_t fx_no_crt = (uint32_t)(RR__POST_FX_ALL & ~RR__POST_FX_CRT);
    const uint32_t fx_no_dither =
        (uint32_t)(RR__POST_FX_ALL & ~RR__POST_FX_DITHER);
    const uint32_t fx_no_crt_dither =
        (uint32_t)(RR__POST_FX_ALL &
                   ~(RR__POST_FX_CRT | RR__POST_FX_DITHER));
    const uint32_t trails_opt = MOCK_TRAIT_OPTICS;
    const uint32_t trails_vtx = MOCK_TRAIT_VTX;
    const uint32_t trails_grade = MOCK_TRAIT_GRADE;

    ensure_clean();

    /* ---- 1. controls API: defaults, validation, atomic failure ------- */
    rr__core_post_controls_reset();
    memset(&got, 0, sizeof(got));
    got.struct_size = (uint32_t)sizeof(got);
    CHECK(rr__core_post_controls_get(&got) == RR_OK, "pc get defaults ok");
    CHECK(got.enabled == 1u && got.passes == all_passes &&
              got.effects == all_fx,
          "pc defaults preserve enabled/all passes/all effects");
    CHECK(rr__core_post_controls_get(NULL) == RR_ERR_INVALID,
          "pc get NULL invalid");
    got.struct_size = 1u;
    CHECK(rr__core_post_controls_get(&got) == RR_ERR_INVALID,
          "pc get bad struct_size invalid");
    CHECK(rr__core_post_controls_set(NULL) == RR_ERR_INVALID,
          "pc set NULL invalid");
    memset(&pc, 0, sizeof(pc));
    pc.struct_size = (uint32_t)sizeof(pc);
    pc.enabled = 1u;
    pc.passes = all_passes;
    pc.effects = all_fx;
    pc.struct_size = 1u;
    CHECK(rr__core_post_controls_set(&pc) == RR_ERR_INVALID,
          "pc set bad struct_size invalid");
    pc.struct_size = (uint32_t)sizeof(pc);
    pc.enabled = 2u;
    CHECK(rr__core_post_controls_set(&pc) == RR_ERR_INVALID,
          "pc set enabled>1 invalid");
    pc.enabled = 1u;
    pc.reserved[1] = 1u;
    CHECK(rr__core_post_controls_set(&pc) == RR_ERR_INVALID,
          "pc set non-zero reserved invalid");
    pc.reserved[1] = 0u;
    pc.passes = all_passes | 0x80000000u;
    CHECK(rr__core_post_controls_set(&pc) == RR_ERR_INVALID,
          "pc set unknown pass bit invalid");
    pc.passes = all_passes;
    pc.effects = all_fx | 0x80000000u;
    CHECK(rr__core_post_controls_set(&pc) == RR_ERR_INVALID,
          "pc set unknown effect bit invalid");
    pc.effects = all_fx;
    pc.enabled = 0u;
    pc.passes = (uint32_t)RR__POST_PASS_VTX;
    pc.effects = (uint32_t)RR__POST_FX_DITHER;
    CHECK(rr__core_post_controls_set(&pc) == RR_OK, "pc set partial ok");
    memset(&got, 0, sizeof(got));
    got.struct_size = (uint32_t)sizeof(got);
    CHECK(rr__core_post_controls_get(&got) == RR_OK && got.enabled == 0u &&
              got.passes == (uint32_t)RR__POST_PASS_VTX &&
              got.effects == (uint32_t)RR__POST_FX_DITHER,
          "pc partial state round-trips");
    pc.enabled = 5u;
    CHECK(rr__core_post_controls_set(&pc) == RR_ERR_INVALID,
          "pc invalid set rejected");
    memset(&got, 0, sizeof(got));
    got.struct_size = (uint32_t)sizeof(got);
    CHECK(rr__core_post_controls_get(&got) == RR_OK && got.enabled == 0u &&
              got.passes == (uint32_t)RR__POST_PASS_VTX &&
              got.effects == (uint32_t)RR__POST_FX_DITHER,
          "pc failed set leaves state unchanged");
    rr__core_post_controls_reset();
    memset(&got, 0, sizeof(got));
    got.struct_size = (uint32_t)sizeof(got);
    CHECK(rr__core_post_controls_get(&got) == RR_OK && got.enabled == 1u &&
              got.passes == all_passes && got.effects == all_fx,
          "pc reset restores defaults");

    /* ---- 2. pure CPU selectors (variant matrix) ----------------------- */
    CHECK(strcmp(rr__core_post_select_optics_variant(0, 0, 0.0f, 0, all_fx),
                 "no_ca") == 0,
          "optics MEDIUM CA off -> no_ca");
    CHECK(strcmp(rr__core_post_select_optics_variant(0, 1, 2.0f, 0, all_fx),
                 "base") == 0,
          "optics MEDIUM CA on -> base");
    CHECK(strcmp(rr__core_post_select_optics_variant(0, 1, 0.0f, 0, all_fx),
                 "no_ca") == 0,
          "optics CA flag but zero shift -> no_ca");
    CHECK(strcmp(rr__core_post_select_optics_variant(0, 1, 2.0f, 0, fx_no_ca),
                 "no_ca") == 0,
          "optics FX_CA off -> no_ca");
    CHECK(strcmp(rr__core_post_select_optics_variant(1, 1, 2.0f, 0, all_fx),
                 "no_ca") == 0,
          "optics LOW -> no_ca");
    CHECK(strcmp(rr__core_post_select_optics_variant(0, 0, 0.0f, 1, all_fx),
                 "no_ca_motion") == 0,
          "optics motion + no CA -> no_ca_motion");
    CHECK(strcmp(rr__core_post_select_optics_variant(0, 1, 2.0f, 1, all_fx),
                 "motion") == 0,
          "optics motion + CA -> motion");
    CHECK(strcmp(rr__core_post_select_optics_variant(1, 1, 2.0f, 1, all_fx),
                 "no_ca_motion") == 0,
          "optics motion + LOW -> no_ca_motion");

    {
        uint32_t f0 = (uint32_t)(MT_POSTF_VIGNETTE | MT_POSTF_AGC |
                                 MT_POSTF_NOISE);
        uint32_t f1 = (uint32_t)MT_POSTF_VIGNETTE;
        uint32_t f2 = (uint32_t)MT_POSTF_AGC;
        uint32_t f3 = (uint32_t)MT_POSTF_NOISE;
        CHECK(rr__core_post_effective_vtx_flags(f0, all_fx) == f0,
              "vtx effective flags unchanged at defaults");
        CHECK(rr__core_post_effective_vtx_flags(f0, fx_no_agc) ==
                  (uint32_t)(f0 & ~(uint32_t)MT_POSTF_AGC),
              "FX_AGC off masks AGC flag");
        CHECK(rr__core_post_effective_vtx_flags(f0, fx_no_agc_vig) ==
                  (uint32_t)(f0 & ~(uint32_t)(MT_POSTF_AGC |
                                              MT_POSTF_VIGNETTE)),
              "FX_VIGNETTE off masks vignette flag");
        CHECK(rr__core_post_effective_vtx_flags(f1, fx_no_agc_vig) == 0u &&
                  rr__core_post_effective_vtx_flags(f2, fx_no_agc) == 0u &&
                  rr__core_post_effective_vtx_flags(f3, all_fx) == f3,
              "vtx flag mask edge cases");
    }

    {
        const uint32_t V = (uint32_t)MT_POSTF_VIGNETTE;
        const uint32_t I = (uint32_t)MT_POSTF_INTERLACE;
        const uint32_t A = (uint32_t)MT_POSTF_AGC;
        const uint32_t N = (uint32_t)MT_POSTF_NOISE;
        CHECK(strcmp(rr__core_post_select_vtx_variant(0, 1.0f, 1.0f,
                                                      all_fx),
                     "clean") == 0,
              "vtx clean selection");
        CHECK(strcmp(rr__core_post_select_vtx_variant(V | I | A, 1.0f, 1.0f,
                                                      all_fx),
                     "vignette_interlace") == 0,
              "vtx medium@40dB (unity AGC) -> vignette_interlace");
        CHECK(strcmp(rr__core_post_select_vtx_variant(V | I | A, 1.0f, 1.2f,
                                                      all_fx),
                     "vignette_interlace_agc") == 0,
              "vtx medium AGC gain!=1 -> vignette_interlace_agc");
        CHECK(strcmp(rr__core_post_select_vtx_variant(V | I | A, 1.0f,
                                                      1.00005f, all_fx),
                     "vignette_interlace") == 0,
              "vtx unity AGC tolerance");
        CHECK(strcmp(rr__core_post_select_vtx_variant(V, 1.0f, 1.0f, all_fx),
                     "vignette") == 0,
              "vtx vignette-only selection");
        CHECK(strcmp(rr__core_post_select_vtx_variant(V | A, 1.0f, 1.2f,
                                                      all_fx),
                     "base") == 0,
              "vtx unsupported combo falls back to base");
        CHECK(strcmp(rr__core_post_select_vtx_variant(I, 1.0f, 1.0f, all_fx),
                     "base") == 0,
              "vtx interlace-only falls back to base");
        CHECK(strcmp(rr__core_post_select_vtx_variant(V | I | A, 1.0f, 1.2f,
                                                      fx_no_agc),
                     "vignette_interlace") == 0,
              "vtx FX_AGC off drops AGC variant");
        CHECK(strcmp(rr__core_post_select_vtx_variant(V | I, 1.0f, 1.0f,
                                                      fx_no_agc_vig),
                     "base") == 0,
              "vtx FX_VIGNETTE off falls back");
        CHECK(strcmp(rr__core_post_select_vtx_variant(0, 0.5f, 1.0f, all_fx),
                     "base") == 0,
              "vtx saturation!=1 falls back to base");
        CHECK(strcmp(rr__core_post_select_vtx_variant(0, 0.5f, 1.0f,
                                                      fx_no_sat),
                     "clean") == 0,
              "vtx FX_SATURATION off forces neutral saturation");
        CHECK(strcmp(rr__core_post_select_vtx_variant(N | V | I, 1.0f, 1.0f,
                                                      all_fx),
                     "base") == 0,
              "vtx other feature falls back to base");
    }

    CHECK(strcmp(rr__core_post_select_grade_variant(1, 1, 1), "identity") ==
              0 &&
              strcmp(rr__core_post_select_grade_variant(1, 0, 1),
                     "identity_no_scan") == 0 &&
              strcmp(rr__core_post_select_grade_variant(1, 1, 0),
                     "identity_no_dither") == 0 &&
              strcmp(rr__core_post_select_grade_variant(1, 0, 0),
                     "identity_no_scan_no_dither") == 0,
          "grade identity variants matrix");
    CHECK(strcmp(rr__core_post_select_grade_variant(0, 1, 1), "base") == 0 &&
              strcmp(rr__core_post_select_grade_variant(0, 0, 1),
                     "no_scan") == 0 &&
              strcmp(rr__core_post_select_grade_variant(0, 1, 0),
                     "no_dither") == 0 &&
              strcmp(rr__core_post_select_grade_variant(0, 0, 0),
                     "no_scan_no_dither") == 0,
          "grade non-identity fallback variants matrix");

    /* ---- 3. mock-GL: fast path, default variants, effects, passes ----- */
    rr_reset_stats();
    gl = make_mock_gl();
    CHECK(rr__core_bind_gl(&gl) == RR_OK, "pc bind");
    reset_mock();
    cfg = make_cfg(320, 240, RR_QUALITY_MEDIUM, 100, RR_SHADER_GLSL120);
    CHECK(rr_init(&cfg) == (mt_status)RR_OK, "pc init");
    lvl = test_load_level("tests/fixtures/rr_ref/synthetic_assets.mtlvl");
    CHECK(lvl != NULL, "pc synthetic loaded");
    if (!lvl) return;
    CHECK(rr_upload_level(lvl) == (mt_status)RR_OK, "pc upload");
    id = rr_level_id();
    test_make_frame(&fd, id, 0.0f, 1.5f, 7.0f, 0, RR_FLAG_CAPTURE);
    memset(&an, 0, sizeof(an));
    an.saturation = 1.0f;
    an.agc_gain = 1.0f;
    an.vignette = 0.35f;
    an.interlace = 0.25f;
    an.flags = (uint32_t)(MT_POSTF_VIGNETTE | MT_POSTF_INTERLACE |
                          MT_POSTF_AGC);
    fd.analog = &an;
    fd.cam.lens_k1 = 0.3f;
    fd.cam.lens_k2 = 0.1f;

    /* NO_POST baseline stream (warm up scene shaders first). */
    fd.flags = RR_FLAG_CAPTURE | RR_FLAG_NO_POST;
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "pc NO_POST warmup");
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "pc NO_POST baseline");
    fetch_stats(&st);
    CHECK(st.draw_calls == 3u && st.triangles == 26u && st.batches == 3u &&
              st.state_changes == 7u,
          "pc NO_POST baseline stats");
    CHECK(mock_live_programs == 3 && mock_live_tex == 6 &&
              mock_calls[EV_GEN_TEXTURES] == 0,
          "pc NO_POST creates no post resources/programs");
    test_snap_events(k1, a1, b1, &n1);

    /* Master switch off == NO_POST fast path (bit-exact GL stream). */
    CHECK(pc_set(0u, all_passes, all_fx), "pc set master off");
    fd.flags = RR_FLAG_CAPTURE;
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "pc master off frame");
    test_snap_events(k2, a2, b2, &n2);
    CHECK(test_events_equal(k1, a1, b1, n1, k2, a2, b2, n2),
          "pc master off GL stream equals NO_POST");
    fetch_stats(&st);
    CHECK(st.draw_calls == 3u && st.triangles == 26u && st.batches == 3u &&
              st.state_changes == 7u,
          "pc master off stats equal NO_POST");
    CHECK(mock_live_programs == 3 && mock_live_tex == 6,
          "pc master off creates no post resources");

    /* enabled=1 + passes=0 is the same fast path. */
    CHECK(pc_set(1u, 0u, all_fx), "pc set empty passes");
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "pc empty passes frame");
    test_snap_events(k2, a2, b2, &n2);
    CHECK(test_events_equal(k1, a1, b1, n1, k2, a2, b2, n2),
          "pc empty pass mask equals NO_POST");
    CHECK(mock_live_programs == 3 && mock_live_tex == 6,
          "pc empty pass mask creates no post resources");

    /* Defaults: MEDIUM analog NULL -> optics no_ca, vtx clean,
     * grade identity_no_scan (dither kept). */
    rr__core_post_controls_reset();
    fd.flags = RR_FLAG_CAPTURE;
    fd.analog = NULL;
    fd.cam.lens_k1 = 0.0f;
    fd.cam.lens_k2 = 0.0f;
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "pc default post frame");
    fetch_stats(&st);
    CHECK(st.draw_calls == 6u && st.triangles == 32u && st.batches == 6u &&
              st.state_changes == 13u,
          "pc default post stats unchanged");
    CHECK(mock_live_programs == 6 && mock_live_tex == 10,
          "pc default post compiles 3 post variants + 4 textures");
    CHECK(mock_last_optics_traits ==
              (trails_opt | MOCK_TRAIT_OPTICS_NOCA),
          "pc default MEDIUM CA off selects optics/no_ca");
    CHECK(mock_last_vtx_traits ==
              (trails_vtx | MOCK_TRAIT_VTX_CLEAN),
          "pc default analog NULL selects vtx/clean");
    CHECK(mock_last_grade_traits ==
              (trails_grade | MOCK_TRAIT_GRADE_ID |
               MOCK_TRAIT_GRADE_DITHER),
          "pc default MEDIUM selects identity grade (dither, no scanlines)");
    loc = mock_loc_of("u_lens");
    CHECK(mock_u4_seen[loc] == 1 && test_near_f(test_mock_u4(loc, 0), 0.0f) &&
              test_near_f(test_mock_u4(loc, 1), 0.20f),
          "pc default lens CA=0, vignette=0.20");
    loc = mock_loc_of("u_dither_params");
    CHECK(mock_u4_seen[loc] == 1 &&
              test_near_f(test_mock_u4(loc, 0), 1.0f / 255.0f),
          "pc default dither strength kept");
    loc = mock_loc_of("u_scan");
    CHECK(mock_u4_seen[loc] == 1 && test_mock_u4(loc, 0) == 0.0f,
          "pc default MEDIUM scanline intensity 0");

    /* Medium@40dB-like analog: vignette+interlace+AGC(gain=1). */
    fd.analog = &an;
    before_progs = mock_live_programs;
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK,
          "pc medium analog frame");
    CHECK(mock_last_vtx_traits ==
              (trails_vtx | MOCK_TRAIT_VTX_SPEC | MOCK_TRAIT_VTX_SPEC_VIG |
               MOCK_TRAIT_VTX_SPEC_INTER),
          "pc medium@40dB selects vignette_interlace (no AGC)");
    CHECK(mock_live_programs == before_progs + 1,
          "pc vignette_interlace compiled lazily");
    loc = mock_loc_of("u_feat2");
    CHECK(mock_u4_seen[loc] == 1 && test_mock_u4(loc, 3) == 1.0f,
          "pc medium analog vignette flag");
    loc = mock_loc_of("u_feat3");
    CHECK(mock_u4_seen[loc] == 1 && test_mock_u4(loc, 1) == 1.0f,
          "pc medium analog interlace flag");

    /* AGC gain != 1 -> separate AGC variant. */
    an.agc_gain = 1.25f;
    before_progs = mock_live_programs;
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK,
          "pc medium AGC frame");
    CHECK(mock_last_vtx_traits ==
              (trails_vtx | MOCK_TRAIT_VTX_SPEC | MOCK_TRAIT_VTX_SPEC_VIG |
               MOCK_TRAIT_VTX_SPEC_INTER | MOCK_TRAIT_VTX_SPEC_AGC),
          "pc gain!=1 selects vignette_interlace_agc");
    CHECK(mock_live_programs == before_progs + 1,
          "pc vignette_interlace_agc compiled lazily");
    loc = mock_loc_of("u_disp");
    CHECK(mock_u4_seen[loc] == 1 &&
              test_near_f(test_mock_u4(loc, 1), 1.25f),
          "pc AGC gain uniform passed");

    /* FX_AGC off -> drops AGC from selection and uniform flag. */
    CHECK(pc_set(1u, all_passes, fx_no_agc), "pc set AGC off");
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "pc AGC off frame");
    CHECK(mock_last_vtx_traits ==
              (trails_vtx | MOCK_TRAIT_VTX_SPEC | MOCK_TRAIT_VTX_SPEC_VIG |
               MOCK_TRAIT_VTX_SPEC_INTER),
          "pc FX_AGC off selects vignette_interlace");
    loc = mock_loc_of("u_feat3");
    CHECK(mock_u4_seen[loc] == 1 && test_mock_u4(loc, 2) == 0.0f,
          "pc FX_AGC off clears vtx AGC feature flag");

    /* FX_VIGNETTE off -> lens vignette 0 and base fallback (interlace only). */
    CHECK(pc_set(1u, all_passes, fx_no_agc_vig),
          "pc set AGC+vignette off");
    before_progs = mock_live_programs;
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK,
          "pc vignette off frame");
    CHECK(mock_last_vtx_traits ==
              (trails_vtx | MOCK_TRAIT_VTX_BASE),
          "pc FX_VIGNETTE off falls back to base");
    CHECK(mock_live_programs == before_progs + 1,
          "pc base compiled lazily for fallback");
    loc = mock_loc_of("u_feat2");
    CHECK(mock_u4_seen[loc] == 1 && test_mock_u4(loc, 3) == 0.0f,
          "pc FX_VIGNETTE off clears vtx vignette flag");
    loc = mock_loc_of("u_lens");
    CHECK(mock_u4_seen[loc] == 1 && test_mock_u4(loc, 1) == 0.0f,
          "pc FX_VIGNETTE off zeroes lens vignette");

    /* Saturation toggle. */
    rr__core_post_controls_reset();
    memset(&an, 0, sizeof(an));
    an.saturation = 0.5f;
    an.agc_gain = 1.0f;
    an.flags = 0u;
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK,
          "pc low saturation frame");
    CHECK(mock_last_vtx_traits ==
              (trails_vtx | MOCK_TRAIT_VTX_BASE),
          "pc saturation!=1 falls back to base");
    CHECK(pc_set(1u, all_passes, fx_no_sat), "pc set saturation off");
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK,
          "pc saturation off frame");
    CHECK(mock_last_vtx_traits ==
              (trails_vtx | MOCK_TRAIT_VTX_CLEAN),
          "pc FX_SATURATION off selects clean");
    loc = mock_loc_of("u_look");
    CHECK(mock_u4_seen[loc] == 1 && test_mock_u4(loc, 0) == 1.0f,
          "pc FX_SATURATION off forces neutral saturation uniform");

    /* CA toggle on MEDIUM (CA flag + nonzero shift). */
    rr__core_post_controls_reset();
    memset(&an, 0, sizeof(an));
    an.saturation = 1.0f;
    an.agc_gain = 1.0f;
    an.chroma_shift_px = 2.0f;
    an.flags = (uint32_t)MT_POSTF_CA;
    before_progs = mock_live_programs;
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "pc CA active frame");
    CHECK(mock_last_optics_traits ==
              (trails_opt | MOCK_TRAIT_OPTICS_CA),
          "pc MEDIUM active CA selects optics/base");
    CHECK(mock_last_vtx_traits ==
              (trails_vtx | MOCK_TRAIT_VTX_CLEAN),
          "pc CA flag alone keeps vtx/clean");
    CHECK(mock_live_programs == before_progs + 1,
          "pc optics/base compiled lazily for CA");
    loc = mock_loc_of("u_lens");
    CHECK(mock_u4_seen[loc] == 1 &&
              test_near_f(test_mock_u4(loc, 0), 2.0f / 320.0f),
          "pc CA scale uniform applied");
    CHECK(pc_set(1u, all_passes, fx_no_ca), "pc set CA off");
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "pc CA off frame");
    CHECK(mock_last_optics_traits ==
              (trails_opt | MOCK_TRAIT_OPTICS_NOCA),
          "pc FX_CA off selects optics/no_ca");
    loc = mock_loc_of("u_lens");
    CHECK(mock_u4_seen[loc] == 1 && test_mock_u4(loc, 0) == 0.0f,
          "pc FX_CA off zeroes CA scale");

    /* HIGH quality scanlines + dither toggles. */
    rr__core_post_controls_reset();
    fd.analog = NULL;
    rr_set_quality(RR_QUALITY_HIGH);
    CHECK(rr_get_quality() == RR_QUALITY_HIGH, "pc quality HIGH");
    before_progs = mock_live_programs;
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "pc HIGH default frame");
    CHECK(mock_last_grade_traits ==
              (trails_grade | MOCK_TRAIT_GRADE_ID |
               MOCK_TRAIT_GRADE_SCAN | MOCK_TRAIT_GRADE_DITHER),
          "pc HIGH identity grade with scanlines+dither");
    CHECK(mock_live_programs == before_progs + 1,
          "pc identity (scan+dither) compiled lazily");
    loc = mock_loc_of("u_scan");
    CHECK(mock_u4_seen[loc] == 1 &&
              test_near_f(test_mock_u4(loc, 0), 0.15f),
          "pc HIGH scanline intensity 0.15");

    CHECK(pc_set(1u, all_passes, fx_no_crt), "pc set CRT off");
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "pc CRT off frame");
    CHECK(mock_last_grade_traits ==
              (trails_grade | MOCK_TRAIT_GRADE_ID |
               MOCK_TRAIT_GRADE_DITHER),
          "pc FX_CRT off removes scanlines from grade");
    loc = mock_loc_of("u_scan");
    CHECK(mock_u4_seen[loc] == 1 && test_mock_u4(loc, 0) == 0.0f,
          "pc FX_CRT off zeroes scanline intensity");

    CHECK(pc_set(1u, all_passes, fx_no_dither), "pc set dither off");
    before_progs = mock_live_programs;
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "pc dither off frame");
    CHECK(mock_last_grade_traits ==
              (trails_grade | MOCK_TRAIT_GRADE_ID |
               MOCK_TRAIT_GRADE_SCAN),
          "pc FX_DITHER off removes dither from grade");
    CHECK(mock_live_programs == before_progs + 1,
          "pc identity_no_dither compiled lazily");
    loc = mock_loc_of("u_dither_params");
    CHECK(mock_u4_seen[loc] == 1 && test_mock_u4(loc, 0) == 0.0f,
          "pc FX_DITHER off zeroes dither strength");

    CHECK(pc_set(1u, all_passes, fx_no_crt_dither),
          "pc set CRT+dither off");
    before_progs = mock_live_programs;
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK,
          "pc CRT+dither off frame");
    CHECK(mock_last_grade_traits ==
              (trails_grade | MOCK_TRAIT_GRADE_ID),
          "pc CRT+dither off keeps identity grade only");
    CHECK(mock_live_programs == before_progs + 1,
          "pc identity_no_scan_no_dither compiled lazily");

    /* ---- 4. per-pass toggles (no OSD): reconnected chain ------------- */
    rr__core_post_controls_reset();
    rr_set_quality(RR_QUALITY_MEDIUM);
    CHECK(rr_get_quality() == RR_QUALITY_MEDIUM, "pc quality back MEDIUM");
    fd.analog = NULL;
    fd.cam.lens_k1 = 0.0f;
    fd.cam.lens_k2 = 0.0f;
    fd.osd = NULL;
    fd.flags = RR_FLAG_CAPTURE;

    /* optics+grade: no vtx pass, no postB. */
    CHECK(pc_set(1u, (uint32_t)(RR__POST_PASS_OPTICS |
                                RR__POST_PASS_GRADE),
                 all_fx),
          "pc set optics+grade");
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK,
          "pc optics+grade frame");
    fetch_stats(&st);
    CHECK(st.draw_calls == 5u && st.triangles == 30u && st.batches == 5u,
          "pc optics+grade uses two fullscreen passes");
    CHECK(mock_draw_count == 5 && mock_draws[3].fbo != 0 &&
              mock_draws[4].fbo == 0 &&
              mock_draws[4].fbo != mock_draws[3].fbo,
          "pc optics->postA then grade->default");
    CHECK(mock_last_optics_traits ==
              (trails_opt | MOCK_TRAIT_OPTICS_NOCA) &&
              mock_last_vtx_traits == 0u &&
              mock_last_grade_traits ==
                  (trails_grade | MOCK_TRAIT_GRADE_ID |
                   MOCK_TRAIT_GRADE_DITHER),
          "pc optics+grade uses optics+grade variants only");
    CHECK(mock_calls[EV_GEN_FRAMEBUFFERS] == 0,
          "pc optics+grade creates no postB target");

    /* optics+vtx: grade off -> vtx is final to default framebuffer. */
    CHECK(pc_set(1u, (uint32_t)(RR__POST_PASS_OPTICS |
                                RR__POST_PASS_VTX),
                 all_fx),
          "pc set optics+vtx");
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "pc optics+vtx frame");
    fetch_stats(&st);
    CHECK(st.draw_calls == 5u && st.triangles == 30u && st.batches == 5u,
          "pc optics+vtx uses two fullscreen passes");
    CHECK(mock_draw_count == 5 && mock_draws[3].fbo != 0 &&
              mock_draws[4].fbo == 0 && mock_draws[4].vp_w == 320 &&
              mock_draws[4].vp_h == 240,
          "pc optics->postA then vtx->default presented viewport");
    CHECK(mock_last_optics_traits ==
              (trails_opt | MOCK_TRAIT_OPTICS_NOCA) &&
              mock_last_vtx_traits ==
                  (trails_vtx | MOCK_TRAIT_VTX_CLEAN) &&
              mock_last_grade_traits == 0u,
          "pc optics+vtx uses optics+vtx variants only");
    loc = mock_loc_of("u_gain");
    CHECK(mock_u4_seen[loc] == 0, "pc grade off uploads no u_gain");
    CHECK(mock_calls[EV_GEN_FRAMEBUFFERS] == 0,
          "pc optics+vtx creates no postB target");

    /* optics only: one pass directly to default. */
    CHECK(pc_set(1u, (uint32_t)RR__POST_PASS_OPTICS, all_fx),
          "pc set optics only");
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "pc optics only frame");
    fetch_stats(&st);
    CHECK(st.draw_calls == 4u && st.triangles == 28u && st.batches == 4u,
          "pc optics only draws one post pass");
    CHECK(mock_draw_count == 4 && mock_draws[3].fbo == 0 &&
              mock_draws[3].vp_w == 320 && mock_draws[3].vp_h == 240,
          "pc optics only draws to default framebuffer");
    CHECK(mock_last_optics_traits ==
              (trails_opt | MOCK_TRAIT_OPTICS_NOCA) &&
              mock_last_vtx_traits == 0u && mock_last_grade_traits == 0u,
          "pc optics only uses optics variant only");
    CHECK(mock_u4_seen[mock_loc_of("u_anim")] == 0 &&
              mock_u4_seen[mock_loc_of("u_gain")] == 0,
          "pc optics only uploads no vtx/grade uniforms");

    /* vtx+grade: optics off, vtx reads scene. */
    CHECK(pc_set(1u, (uint32_t)(RR__POST_PASS_VTX |
                                RR__POST_PASS_GRADE),
                 all_fx),
          "pc set vtx+grade");
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "pc vtx+grade frame");
    fetch_stats(&st);
    CHECK(st.draw_calls == 5u && st.triangles == 30u && st.batches == 5u,
          "pc vtx+grade uses two fullscreen passes");
    CHECK(mock_draw_count == 5 && mock_draws[3].fbo != 0 &&
              mock_draws[4].fbo == 0 &&
              mock_draws[4].fbo != mock_draws[3].fbo,
          "pc vtx->postB then grade->default");
    CHECK(mock_last_optics_traits == 0u &&
              mock_last_vtx_traits ==
                  (trails_vtx | MOCK_TRAIT_VTX_CLEAN) &&
              mock_last_grade_traits ==
                  (trails_grade | MOCK_TRAIT_GRADE_ID |
                   MOCK_TRAIT_GRADE_DITHER),
          "pc vtx+grade uses vtx+grade variants only");
    CHECK(mock_u4_seen[mock_loc_of("u_lens")] == 0,
          "pc vtx+grade uploads no u_lens");

    /* vtx only: one pass directly to default. */
    CHECK(pc_set(1u, (uint32_t)RR__POST_PASS_VTX, all_fx),
          "pc set vtx only");
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "pc vtx only frame");
    fetch_stats(&st);
    CHECK(st.draw_calls == 4u && st.triangles == 28u && st.batches == 4u,
          "pc vtx only draws one post pass");
    CHECK(mock_draw_count == 4 && mock_draws[3].fbo == 0 &&
              mock_draws[3].vp_w == 320 && mock_draws[3].vp_h == 240,
          "pc vtx only draws to default framebuffer");
    CHECK(mock_last_vtx_traits ==
              (trails_vtx | MOCK_TRAIT_VTX_CLEAN) &&
              mock_last_optics_traits == 0u && mock_last_grade_traits == 0u,
          "pc vtx only uses vtx variant only");

    /* grade only: one pass directly to default. */
    CHECK(pc_set(1u, (uint32_t)RR__POST_PASS_GRADE, all_fx),
          "pc set grade only");
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "pc grade only frame");
    fetch_stats(&st);
    CHECK(st.draw_calls == 4u && st.triangles == 28u && st.batches == 4u,
          "pc grade only draws one post pass");
    CHECK(mock_draw_count == 4 && mock_draws[3].fbo == 0 &&
              mock_draws[3].vp_w == 320 && mock_draws[3].vp_h == 240,
          "pc grade only draws to default framebuffer");
    CHECK(mock_last_grade_traits ==
              (trails_grade | MOCK_TRAIT_GRADE_ID |
               MOCK_TRAIT_GRADE_DITHER) &&
              mock_last_optics_traits == 0u && mock_last_vtx_traits == 0u,
          "pc grade only uses grade variant only");

    /* RR_FLAG_NO_POST overrides enabled controls. */
    CHECK(pc_set(1u, all_passes, all_fx), "pc restore all passes");
    fd.flags = RR_FLAG_CAPTURE | RR_FLAG_NO_POST;
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK,
          "pc NO_POST override frame");
    fetch_stats(&st);
    CHECK(st.draw_calls == 3u && st.triangles == 26u &&
              mock_last_optics_traits == 0u &&
              mock_last_vtx_traits == 0u &&
              mock_last_grade_traits == 0u,
          "pc RR_FLAG_NO_POST overrides enabled controls");

    /* ---- 5. OSD burn-in / readable placement with partial passes ----- */
    test_make_osd_font(font);
    CHECK((rr_status)rr_osd_set_font(font,
                                     (size_t)FC_OSD_FONT_BYTES) == RR_OK,
          "pc osd font");
    CHECK((rr_status)rr_osd_set_mode(RR_OSD_SD) == RR_OK, "pc osd mode");
    test_osd_frame_init(&fr, 1u);
    test_osd_put(&fr, 2u, 3u, 2u, 0u);
    CHECK(rr_osd_upload(&fr) == 1u, "pc osd upload");
    fd.osd = &fr;
    fd.flags = RR_FLAG_CAPTURE | RR_FLAG_OSD;
    rr__core_post_controls_reset();

    /* All passes: burn-in between optics and vtx (postA). */
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "pc osd all passes");
    CHECK(mock_draw_count == 7 && mock_draws[3].vbo == 0 &&
              mock_draws[3].fbo != 0 && mock_draws[4].vbo != 0 &&
              mock_draws[4].fbo == mock_draws[3].fbo &&
              mock_draws[5].vbo == 0 && mock_draws[5].fbo != 0 &&
              mock_draws[5].fbo != mock_draws[3].fbo &&
              mock_draws[6].vbo == 0 && mock_draws[6].fbo == 0,
          "pc osd all passes: optics->postA, burn-in postA, vtx->postB, grade->default");

    /* optics+grade (no vtx): burn-in still into postA before grade. */
    CHECK(pc_set(1u, (uint32_t)(RR__POST_PASS_OPTICS |
                                RR__POST_PASS_GRADE),
                 all_fx),
          "pc osd set optics+grade");
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "pc osd optics+grade");
    CHECK(mock_draw_count == 6 && mock_draws[3].vbo == 0 &&
              mock_draws[3].fbo != 0 && mock_draws[4].vbo != 0 &&
              mock_draws[4].fbo == mock_draws[3].fbo &&
              mock_draws[5].vbo == 0 && mock_draws[5].fbo == 0,
          "pc osd optics+grade burns into postA before grade");

    /* optics+vtx (no grade): burn-in postA, vtx final to default. */
    CHECK(pc_set(1u, (uint32_t)(RR__POST_PASS_OPTICS |
                                RR__POST_PASS_VTX),
                 all_fx),
          "pc osd set optics+vtx");
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "pc osd optics+vtx");
    CHECK(mock_draw_count == 6 && mock_draws[3].vbo == 0 &&
              mock_draws[3].fbo != 0 && mock_draws[4].vbo != 0 &&
              mock_draws[4].fbo == mock_draws[3].fbo &&
              mock_draws[5].vbo == 0 && mock_draws[5].fbo == 0,
          "pc osd optics+vtx burns into postA before vtx");

    /* vtx+grade (no optics): burn-in into scene before vtx. */
    CHECK(pc_set(1u, (uint32_t)(RR__POST_PASS_VTX |
                                RR__POST_PASS_GRADE),
                 all_fx),
          "pc osd set vtx+grade");
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "pc osd vtx+grade");
    CHECK(mock_draw_count == 6 && mock_draws[3].vbo != 0 &&
              mock_draws[3].fbo == mock_draws[0].fbo &&
              mock_draws[4].vbo == 0 && mock_draws[4].fbo != 0 &&
              mock_draws[4].fbo != mock_draws[0].fbo &&
              mock_draws[5].vbo == 0 && mock_draws[5].fbo == 0,
          "pc osd vtx+grade burns into scene before vtx");

    /* grade only: burn-in into scene before grade. */
    CHECK(pc_set(1u, (uint32_t)RR__POST_PASS_GRADE, all_fx),
          "pc osd set grade only");
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "pc osd grade only");
    CHECK(mock_draw_count == 5 && mock_draws[3].vbo != 0 &&
              mock_draws[3].fbo == mock_draws[0].fbo &&
              mock_draws[4].vbo == 0 && mock_draws[4].fbo == 0,
          "pc osd grade only burns into scene before grade");

    /* vtx only: burn-in into scene before vtx. */
    CHECK(pc_set(1u, (uint32_t)RR__POST_PASS_VTX, all_fx),
          "pc osd set vtx only");
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "pc osd vtx only");
    CHECK(mock_draw_count == 5 && mock_draws[3].vbo != 0 &&
              mock_draws[3].fbo == mock_draws[0].fbo &&
              mock_draws[4].vbo == 0 && mock_draws[4].fbo == 0,
          "pc osd vtx only burns into scene before vtx");

    /* optics only: burn-in goes to default after optics. */
    CHECK(pc_set(1u, (uint32_t)RR__POST_PASS_OPTICS, all_fx),
          "pc osd set optics only");
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "pc osd optics only");
    CHECK(mock_draw_count == 5 && mock_draws[3].vbo == 0 &&
              mock_draws[3].fbo == 0 && mock_draws[4].vbo != 0 &&
              mock_draws[4].fbo == 0 && mock_draws[4].vp_w == 320 &&
              mock_draws[4].vp_h == 240,
          "pc osd optics only draws burn-in into default framebuffer");

    /* Readable OSD after partial chart: always default framebuffer. */
    fd.flags = RR_FLAG_CAPTURE | RR_FLAG_OSD | RR_FLAG_OSD_READABLE;
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK,
          "pc osd readable optics only");
    CHECK(mock_draw_count == 5 && mock_draws[3].vbo == 0 &&
              mock_draws[3].fbo == 0 && mock_draws[4].vbo != 0 &&
              mock_draws[4].fbo == 0,
          "pc readable OSD after optics-only in default framebuffer");
    fd.flags = RR_FLAG_CAPTURE | RR_FLAG_OSD;

    /* ---- 6. UI and capture with partial passes (grade off) ----------- */
    {
        rr_draw_list* dl;
        rr_draw_cmd c;
        unsigned char cap[16 * 8 * 4];
        rr_image img;
        CHECK(pc_set(1u, (uint32_t)(RR__POST_PASS_OPTICS |
                                    RR__POST_PASS_VTX),
                     all_fx),
              "pc ui set optics+vtx");
        dl = rr_draw_list_begin(RR_PASS_UI);
        CHECK(dl != NULL, "pc ui begin");
        memset(&c, 0, sizeof(c));
        c.struct_size = (uint32_t)sizeof(c);
        c.kind = (uint32_t)RR_CMD_QUAD;
        c.rect[2] = 8.0f;
        c.rect[3] = 8.0f;
        c.color = 0xFFFFFFFFu;
        CHECK(rr_draw_list_push(dl, &c) == (mt_status)RR_OK, "pc ui push");
        rr_draw_list_end(dl);
        fd.osd = NULL;
        fd.flags = RR_FLAG_CAPTURE | RR_FLAG_UI;
        reset_event_log();
        CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "pc ui partial frame");
        fetch_stats(&st);
        CHECK(st.draw_calls == 6u, "pc ui partial stats");
        CHECK(mock_draw_count == 6 && mock_draws[4].fbo == 0 &&
                  mock_draws[5].fbo == 0,
              "pc UI drawn to default framebuffer after last pass");
        memset(&img, 0, sizeof(img));
        img.struct_size = (uint32_t)sizeof(img);
        img.width = 16;
        img.height = 8;
        img.stride = 64;
        img.format = 0u;
        img.data = cap;
        img.capacity = sizeof(cap);
        reset_event_log();
        CHECK(rr_capture(&img) == (mt_status)RR_OK, "pc partial capture ok");
        CHECK(mock_read_pixels_fbo == 0,
              "pc partial post capture reads default framebuffer");
    }

    /* ---- 7. shutdown resets controls to defaults --------------------- */
    CHECK(pc_set(0u, (uint32_t)RR__POST_PASS_OPTICS,
                 (uint32_t)RR__POST_FX_DITHER),
          "pc set before shutdown");
    rr_shutdown();
    memset(&got, 0, sizeof(got));
    got.struct_size = (uint32_t)sizeof(got);
    CHECK(rr__core_post_controls_get(&got) == RR_OK && got.enabled == 1u &&
              got.passes == all_passes && got.effects == all_fx,
          "pc shutdown resets controls to defaults");
    CHECK(mock_live_tex == 0 && mock_live_programs == 0 &&
              mock_live_fbo == 0,
          "pc shutdown frees post resources");
    CHECK(mock_protocol_errors == 0, "pc protocol errors");
    CHECK(rr__core_unbind_gl() == RR_OK, "pc unbind");
    rr_level_free(lvl);
}

/* T-116: visibility prep controls (contrast + 5-tap presharp) and selector. */
static int vis_set(uint8_t enabled, float contrast, float presharp) {
    rr__visibility_controls vc;
    memset(&vc, 0, sizeof(vc));
    vc.struct_size = (uint32_t)sizeof(vc);
    vc.enabled = enabled;
    vc.contrast_strength = contrast;
    vc.presharp_strength = presharp;
    return rr__core_visibility_controls_set(&vc) == RR_OK ? 1 : 0;
}

static void test_visibility_controls_and_prep(void) {
    rr_gl_api gl;
    rr_config cfg;
    rr_frame_desc fd;
    rr_level_gpu* lvl;
    uint32_t id;
    rr_stats st;
    rr__visibility_controls got;
    rr__visibility_controls vc;
    const uint32_t all_fx = (uint32_t)RR__POST_FX_ALL;
    const uint32_t VN = 0u;
    const uint32_t VC = (uint32_t)RR__VIS_FX_CONTRAST;
    const uint32_t VP = (uint32_t)RR__VIS_FX_PRESHARP;
    const uint32_t VCP = (uint32_t)RR__VIS_FX_ALL;
    const uint32_t trails_opt = MOCK_TRAIT_OPTICS;
    int loc;
    int before_progs;

    ensure_clean();
    rr__core_visibility_controls_reset();

    /* ---- 1. API defaults, validation, clamp, reset ------------------- */
    memset(&got, 0, sizeof(got));
    got.struct_size = (uint32_t)sizeof(got);
    CHECK(rr__core_visibility_controls_get(&got) == RR_OK,
          "vis get defaults ok");
    CHECK(got.enabled == 0u &&
              got.contrast_strength == (float)RR__VIS_DEFAULT_CONTRAST &&
              got.presharp_strength == (float)RR__VIS_DEFAULT_PRESHARP &&
              got.reserved[0] == 0u && got.reserved[1] == 0u &&
              got.reserved[2] == 0u,
          "vis defaults off, contrast 1.5, presharp 1.0");
    CHECK(rr__core_visibility_controls_get(NULL) == RR_ERR_INVALID,
          "vis get NULL invalid");
    got.struct_size = 1u;
    CHECK(rr__core_visibility_controls_get(&got) == RR_ERR_INVALID,
          "vis get bad struct_size invalid");
    CHECK(rr__core_visibility_controls_set(NULL) == RR_ERR_INVALID,
          "vis set NULL invalid");
    memset(&vc, 0, sizeof(vc));
    vc.struct_size = (uint32_t)sizeof(vc);
    vc.enabled = 1u;
    vc.struct_size = 1u;
    CHECK(rr__core_visibility_controls_set(&vc) == RR_ERR_INVALID,
          "vis set bad struct_size invalid");
    vc.struct_size = (uint32_t)sizeof(vc);
    vc.enabled = 2u;
    CHECK(rr__core_visibility_controls_set(&vc) == RR_ERR_INVALID,
          "vis set enabled>1 invalid");
    vc.enabled = 1u;
    vc.reserved[2] = 1u;
    CHECK(rr__core_visibility_controls_set(&vc) == RR_ERR_INVALID,
          "vis set non-zero reserved invalid");
    vc.reserved[2] = 0u;
    vc.contrast_strength = 0.0f / 0.0f;
    vc.presharp_strength = 1.0f;
    CHECK(rr__core_visibility_controls_set(&vc) == RR_ERR_INVALID,
          "vis set NaN contrast invalid");
    vc.contrast_strength = 1.0f;
    vc.presharp_strength = 1.0f / 0.0f;
    CHECK(rr__core_visibility_controls_set(&vc) == RR_ERR_INVALID,
          "vis set Inf presharp invalid");
    memset(&got, 0, sizeof(got));
    got.struct_size = (uint32_t)sizeof(got);
    CHECK(rr__core_visibility_controls_get(&got) == RR_OK &&
              got.enabled == 0u &&
              got.contrast_strength == (float)RR__VIS_DEFAULT_CONTRAST,
          "vis failed set leaves state unchanged");
    CHECK(vis_set(1u, -5.0f, 9.0f), "vis set finite out-of-range clamps");
    memset(&got, 0, sizeof(got));
    got.struct_size = (uint32_t)sizeof(got);
    CHECK(rr__core_visibility_controls_get(&got) == RR_OK &&
              got.enabled == 1u && got.contrast_strength == 0.0f &&
              got.presharp_strength == RR__VIS_STRENGTH_MAX,
          "vis strengths clamped to [0, 2]");
    rr__core_visibility_controls_reset();
    memset(&got, 0, sizeof(got));
    got.struct_size = (uint32_t)sizeof(got);
    CHECK(rr__core_visibility_controls_get(&got) == RR_OK &&
              got.enabled == 0u &&
              got.contrast_strength == (float)RR__VIS_DEFAULT_CONTRAST &&
              got.presharp_strength == (float)RR__VIS_DEFAULT_PRESHARP,
          "vis reset restores defaults");

    /* ---- 2. pure selector matrix (CA/motion x visibility) ------------ */
    CHECK(strcmp(rr__core_post_select_optics_variant_vis(
                     0, 0, 0.0f, 0, all_fx, VN), "no_ca") == 0 &&
              strcmp(rr__core_post_select_optics_variant_vis(
                         0, 0, 0.0f, 0, all_fx, VC),
                     "no_ca_contrast") == 0 &&
              strcmp(rr__core_post_select_optics_variant_vis(
                         0, 0, 0.0f, 0, all_fx, VP),
                     "no_ca_presharp") == 0 &&
              strcmp(rr__core_post_select_optics_variant_vis(
                         0, 0, 0.0f, 0, all_fx, VCP),
                     "no_ca_contrast_presharp") == 0,
          "vis selector no_ca variants");
    CHECK(strcmp(rr__core_post_select_optics_variant_vis(
                     0, 1, 2.0f, 0, all_fx, VN), "base") == 0 &&
              strcmp(rr__core_post_select_optics_variant_vis(
                         0, 1, 2.0f, 0, all_fx, VC),
                     "contrast") == 0 &&
              strcmp(rr__core_post_select_optics_variant_vis(
                         0, 1, 2.0f, 0, all_fx, VP),
                     "presharp") == 0 &&
              strcmp(rr__core_post_select_optics_variant_vis(
                         0, 1, 2.0f, 0, all_fx, VCP),
                     "contrast_presharp") == 0,
          "vis selector CA variants");
    CHECK(strcmp(rr__core_post_select_optics_variant_vis(
                     0, 0, 0.0f, 1, all_fx, VN), "no_ca_motion") == 0 &&
              strcmp(rr__core_post_select_optics_variant_vis(
                         0, 0, 0.0f, 1, all_fx, VC),
                     "no_ca_motion_contrast") == 0 &&
              strcmp(rr__core_post_select_optics_variant_vis(
                         0, 0, 0.0f, 1, all_fx, VP),
                     "no_ca_motion_presharp") == 0 &&
              strcmp(rr__core_post_select_optics_variant_vis(
                         0, 0, 0.0f, 1, all_fx, VCP),
                     "no_ca_motion_contrast_presharp") == 0,
          "vis selector no_ca_motion variants");
    CHECK(strcmp(rr__core_post_select_optics_variant_vis(
                     0, 1, 2.0f, 1, all_fx, VN), "motion") == 0 &&
              strcmp(rr__core_post_select_optics_variant_vis(
                         0, 1, 2.0f, 1, all_fx, VC),
                     "motion_contrast") == 0 &&
              strcmp(rr__core_post_select_optics_variant_vis(
                         0, 1, 2.0f, 1, all_fx, VP),
                     "motion_presharp") == 0 &&
              strcmp(rr__core_post_select_optics_variant_vis(
                         0, 1, 2.0f, 1, all_fx, VCP),
                     "motion_contrast_presharp") == 0,
          "vis selector motion variants");
    CHECK(strcmp(rr__core_post_select_optics_variant(0, 0, 0.0f, 0, all_fx),
                 "no_ca") == 0,
          "vis legacy selector stays off");

    /* ---- 3. mock-GL: no extra pass, compile-time variants, u_vis ----- */
    gl = make_mock_gl();
    CHECK(rr__core_bind_gl(&gl) == RR_OK, "vis bind");
    reset_mock();
    cfg = make_cfg(320, 240, RR_QUALITY_MEDIUM, 25, RR_SHADER_GLSL120);
    CHECK(rr_init(&cfg) == (mt_status)RR_OK, "vis init 25%");
    lvl = test_load_level("tests/fixtures/rr_ref/synthetic_assets.mtlvl");
    CHECK(lvl != NULL, "vis synthetic loaded");
    if (!lvl) return;
    CHECK(rr_upload_level(lvl) == (mt_status)RR_OK, "vis upload");
    id = rr_level_id();
    test_make_frame(&fd, id, 0.0f, 1.5f, 7.0f, 0, RR_FLAG_CAPTURE);
    fd.flags = RR_FLAG_CAPTURE;
    fd.analog = NULL;
    fd.osd = NULL;
    fd.cam.lens_k1 = 0.0f;
    fd.cam.lens_k2 = 0.0f;

    rr__core_post_controls_reset();
    rr__core_visibility_controls_reset();
    CHECK(rr__core_visibility_effective_fx() == 0u,
          "vis effective off by default");
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "vis off frame");
    fetch_stats(&st);
    CHECK(st.draw_calls == 6u && st.batches == 6u,
          "vis off keeps 6 draws (no extra pass)");
    CHECK(mock_last_optics_traits ==
              (trails_opt | MOCK_TRAIT_OPTICS_NOCA),
          "vis off selects optics/no_ca");
    CHECK(mock_u4_seen[mock_loc_of("u_vis")] == 0,
          "vis off uploads no u_vis");

    /* Contrast only: new compile-time variant, u_vis with 1.5/0 + texel. */
    CHECK(vis_set(1u, 1.5f, 0.0f), "vis set contrast");
    CHECK(rr__core_visibility_effective_fx() == (uint32_t)VC,
          "vis effective contrast only");
    before_progs = mock_live_programs;
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "vis contrast frame");
    fetch_stats(&st);
    CHECK(st.draw_calls == 6u && st.batches == 6u,
          "vis contrast adds no fullscreen pass");
    CHECK(mock_last_optics_traits ==
              (trails_opt | MOCK_TRAIT_OPTICS_NOCA |
               MOCK_TRAIT_OPTICS_VIS_CONTRAST),
          "vis contrast selects no_ca_contrast");
    CHECK(mock_live_programs == before_progs + 1,
          "vis contrast variant compiled lazily");
    loc = mock_loc_of("u_vis");
    CHECK(mock_u4_seen[loc] == 1 &&
              test_near_f(test_mock_u4(loc, 0), 1.5f) &&
              test_near_f(test_mock_u4(loc, 1), 0.0f) &&
              test_near_f(test_mock_u4(loc, 2), 1.0f / 80.0f) &&
              test_near_f(test_mock_u4(loc, 3), 1.0f / 60.0f),
          "vis contrast uniform strengths and RT texel");

    /* Presharp only. */
    CHECK(vis_set(1u, 0.0f, 1.0f), "vis set presharp");
    CHECK(rr__core_visibility_effective_fx() == (uint32_t)VP,
          "vis effective presharp only");
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "vis presharp frame");
    CHECK(mock_last_optics_traits ==
              (trails_opt | MOCK_TRAIT_OPTICS_NOCA |
               MOCK_TRAIT_OPTICS_VIS_PRESHARP),
          "vis presharp selects no_ca_presharp");
    loc = mock_loc_of("u_vis");
    CHECK(mock_u4_seen[loc] == 1 &&
              test_near_f(test_mock_u4(loc, 0), 0.0f) &&
              test_near_f(test_mock_u4(loc, 1), 1.0f),
          "vis presharp uniform strength");

    /* PO combination contrast+presharp. */
    CHECK(vis_set(1u, 1.5f, 1.0f), "vis set combo");
    CHECK(rr__core_visibility_effective_fx() == (uint32_t)VCP,
          "vis effective combo");
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "vis combo frame");
    CHECK(mock_last_optics_traits ==
              (trails_opt | MOCK_TRAIT_OPTICS_NOCA |
               MOCK_TRAIT_OPTICS_VIS_CONTRAST |
               MOCK_TRAIT_OPTICS_VIS_PRESHARP),
          "vis combo selects no_ca_contrast_presharp");
    loc = mock_loc_of("u_vis");
    CHECK(mock_u4_seen[loc] == 1 &&
              test_near_f(test_mock_u4(loc, 0), 1.5f) &&
              test_near_f(test_mock_u4(loc, 1), 1.0f),
          "vis combo uniform strengths");

    /* Disabled with strengths set -> off. */
    CHECK(vis_set(0u, 1.5f, 1.0f), "vis set disabled");
    CHECK(rr__core_visibility_effective_fx() == 0u,
          "vis disabled effective off");
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "vis disabled frame");
    CHECK(mock_last_optics_traits ==
              (trails_opt | MOCK_TRAIT_OPTICS_NOCA) &&
              mock_u4_seen[mock_loc_of("u_vis")] == 0,
          "vis disabled selects no_ca without u_vis");

    /* Both strengths zero with enabled -> off. */
    CHECK(vis_set(1u, 0.0f, 0.0f), "vis set zero strengths");
    CHECK(rr__core_visibility_effective_fx() == 0u,
          "vis zero strengths effective off");
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "vis zero frame");
    CHECK(mock_last_optics_traits ==
              (trails_opt | MOCK_TRAIT_OPTICS_NOCA) &&
              mock_u4_seen[mock_loc_of("u_vis")] == 0,
          "vis zero strengths selects no_ca without u_vis");

    /* optics pass disabled -> no prep channel (no u_vis, no optic pass). */
    CHECK(vis_set(1u, 1.5f, 1.0f), "vis combo before optics-off");
    CHECK(pc_set(1u, (uint32_t)(RR__POST_PASS_VTX | RR__POST_PASS_GRADE),
                 all_fx),
          "vis set optics-off passes");
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "vis optics-off frame");
    CHECK(mock_last_optics_traits == 0u &&
              mock_u4_seen[mock_loc_of("u_vis")] == 0,
          "vis inactive when post_optics disabled");
    rr__core_post_controls_reset();

    /* Native 100%: enabled visibility is a no-op (no variant/u_vis). */
    rr_shutdown();
    memset(&got, 0, sizeof(got));
    got.struct_size = (uint32_t)sizeof(got);
    CHECK(rr__core_visibility_controls_get(&got) == RR_OK &&
              got.enabled == 0u &&
              got.contrast_strength == (float)RR__VIS_DEFAULT_CONTRAST &&
              got.presharp_strength == (float)RR__VIS_DEFAULT_PRESHARP,
          "vis shutdown restores defaults");
    reset_mock();
    cfg = make_cfg(320, 240, RR_QUALITY_MEDIUM, 100, RR_SHADER_GLSL120);
    CHECK(rr_init(&cfg) == (mt_status)RR_OK, "vis init 100%");
    CHECK(rr_upload_level(lvl) == (mt_status)RR_OK, "vis upload 100%");
    CHECK(vis_set(1u, 1.5f, 1.0f), "vis set combo at 100%");
    CHECK(rr__core_visibility_effective_fx() == 0u,
          "vis at 100% effective off");
    fd.level_id = rr_level_id();
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "vis 100% frame");
    CHECK(mock_last_optics_traits ==
              (trails_opt | MOCK_TRAIT_OPTICS_NOCA) &&
              mock_u4_seen[mock_loc_of("u_vis")] == 0,
          "vis at native 100% leaves variants/u_vis untouched");

    rr__core_visibility_controls_reset();
    CHECK(mock_protocol_errors == 0, "vis protocol errors");
    rr_shutdown();
    CHECK(rr__core_unbind_gl() == RR_OK, "vis unbind");
    rr_level_free(lvl);
}

/* T-118: final composite selection (fused post_final, RR_GRADE_NO_OSD,
 * software-selectable glBlitFramebuffer fast path) with mock-GL. */
static void test_final_composite_t118(void) {
    rr_gl_api gl;
    rr_config cfg;
    rr_frame_desc fd;
    rr_level_gpu* lvl;
    uint32_t id;
    rr_stats st;
    mt_analog_params med;
    const uint32_t all_passes = (uint32_t)RR__POST_PASS_ALL;
    const uint32_t all_fx = (uint32_t)RR__POST_FX_ALL;
    const uint32_t fx_no_dither =
        (uint32_t)(RR__POST_FX_ALL & ~RR__POST_FX_DITHER);
    int loc;
    int progs_before;

    ensure_clean();
    rr__core_post_controls_reset();
    rr__core_visibility_controls_reset();
    rr__core_post_legacy_final_set(0);

    /* ---- 1. pure selectors: grade no-OSD matrix + final matrix ------ */
    CHECK(strcmp(rr__core_post_select_grade_variant_ex(1, 1, 1, 0),
                 "identity_no_osd") == 0 &&
              strcmp(rr__core_post_select_grade_variant_ex(1, 0, 1, 0),
                     "identity_no_scan_no_osd") == 0 &&
              strcmp(rr__core_post_select_grade_variant_ex(1, 1, 0, 0),
                     "identity_no_dither_no_osd") == 0 &&
              strcmp(rr__core_post_select_grade_variant_ex(1, 0, 0, 0),
                     "identity_no_scan_no_dither_no_osd") == 0,
          "t118 grade selector no-OSD identity matrix");
    CHECK(strcmp(rr__core_post_select_grade_variant_ex(0, 1, 1, 0),
                 "no_osd") == 0 &&
              strcmp(rr__core_post_select_grade_variant_ex(0, 0, 1, 0),
                     "no_scan_no_osd") == 0 &&
              strcmp(rr__core_post_select_grade_variant_ex(0, 1, 0, 0),
                     "no_dither_no_osd") == 0 &&
              strcmp(rr__core_post_select_grade_variant_ex(0, 0, 0, 0),
                     "no_scan_no_dither_no_osd") == 0,
          "t118 grade selector no-OSD non-identity matrix");
    CHECK(strcmp(rr__core_post_select_grade_variant_ex(1, 1, 1, 1),
                 "identity") == 0 &&
              strcmp(rr__core_post_select_grade_variant(1, 0, 1),
                     "identity_no_scan") == 0,
          "t118 old grade selector keeps OSD-branch variants");
    CHECK(strcmp(rr__core_post_select_final_variant("clean", 0, 0),
                 "clean_no_scan_no_dither") == 0 &&
              strcmp(rr__core_post_select_final_variant("clean", 0, 1),
                     "clean_no_scan_dither") == 0 &&
              strcmp(rr__core_post_select_final_variant("clean", 1, 0),
                     "clean_scan_no_dither") == 0 &&
              strcmp(rr__core_post_select_final_variant("clean", 1, 1),
                     "clean_scan_dither") == 0,
          "t118 final selector clean matrix");
    CHECK(rr__core_post_select_final_variant("vignette", 0, 1) == NULL &&
              rr__core_post_select_final_variant("vignette_interlace", 0,
                                                 1) == NULL &&
              rr__core_post_select_final_variant(
                  "vignette_interlace_agc", 0, 1) == NULL &&
              rr__core_post_select_final_variant("base", 0, 1) == NULL &&
              rr__core_post_select_final_variant(NULL, 0, 1) == NULL,
          "t118 final selector rejects effect/base VTX variants");
    CHECK(rr__core_post_legacy_final_get() == 0,
          "t118 legacy final hook default off");
    rr__core_post_legacy_final_set(1);
    CHECK(rr__core_post_legacy_final_get() == 1,
          "t118 legacy final hook set");
    rr__core_post_legacy_final_set(0);

    /* ---- 2. mock-GL with optional blit pointer ---------------------- */
    gl = make_mock_gl();
    gl.blit_framebuffer = mock_blit_framebuffer;
    CHECK(rr__core_bind_gl(&gl) == RR_OK, "t118 bind");
    reset_mock();
    cfg = make_cfg(320, 240, RR_QUALITY_MEDIUM, 25, RR_SHADER_GLSL120);
    CHECK(rr_init(&cfg) == (mt_status)RR_OK, "t118 init");
    lvl = test_load_level("tests/fixtures/rr_ref/synthetic_assets.mtlvl");
    CHECK(lvl != NULL, "t118 synthetic loaded");
    if (!lvl) return;
    CHECK(rr_upload_level(lvl) == (mt_status)RR_OK, "t118 upload");
    id = rr_level_id();
    test_make_frame(&fd, id, 0.0f, 1.5f, 7.0f, 0, RR_FLAG_CAPTURE);
    fd.flags = RR_FLAG_CAPTURE;
    fd.analog = NULL;
    fd.osd = NULL;
    fd.cam.lens_k1 = 0.0f;
    fd.cam.lens_k2 = 0.0f;

    /* (a) clean + dither: fused post_final instead of vtx+grade/postB. */
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "t118 fused frame");
    fetch_stats(&st);
    CHECK(st.draw_calls == 5u && st.triangles == 30u && st.batches == 5u,
          "t118 fused stats (3 scene + optics + final)");
    CHECK(mock_last_final_traits ==
              (MOCK_TRAIT_FINAL | MOCK_TRAIT_GRADE_ID |
               MOCK_TRAIT_GRADE_DITHER),
          "t118 fused clean+dither selects post_final");
    CHECK(mock_last_vtx_traits == 0u && mock_last_grade_traits == 0u,
          "t118 fused does not compile vtx/grade programs");
    CHECK(mock_live_programs == 5,
          "t118 fused compiles 3 scene + optics + final");
    CHECK(mock_live_tex == 9,
          "t118 fused skips postB texture (3 post res + base)");
    CHECK(mock_calls[EV_GEN_FRAMEBUFFERS] == 0,
          "t118 fused creates no postB target");
    CHECK(mock_blit_calls == 0, "t118 dither path does not blit");
    loc = mock_loc_of("u_dither_params");
    CHECK(mock_u4_seen[loc] == 1 &&
              test_near_f(test_mock_u4(loc, 0), 1.0f / 255.0f) &&
              test_near_f(test_mock_u4(loc, 1), 40.0f) &&
              test_near_f(test_mock_u4(loc, 2), 30.0f),
          "t118 fused dither params strength + viewport/8 (25% 320x240)");
    loc = mock_loc_of("u_osd_params");
    CHECK(mock_u4_seen[loc] == 1 && test_mock_u4(loc, 1) == 0.0f &&
              test_mock_u4(loc, 2) == 0.0f,
          "t118 fused dither origin offset zero for full viewport");
    CHECK(mock_u4_seen[mock_loc_of("u_anim")] == 0 &&
              mock_u4_seen[mock_loc_of("u_look")] == 0,
          "t118 fused uploads no VTX effect uniforms");
    progs_before = mock_live_programs;
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "t118 fused repeat");
    CHECK(mock_live_programs == progs_before,
          "t118 fused repeat reuses cached programs");
    CHECK(mock_blit_calls == 0, "t118 fused repeat still no blit");

    /* (b) clean + dither off: hardware blit replaces the final draw. */
    CHECK(pc_set(1u, all_passes, fx_no_dither), "t118 set no dither");
    reset_event_log();
    progs_before = mock_live_programs;
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "t118 blit frame");
    fetch_stats(&st);
    CHECK(st.draw_calls == 4u && st.batches == 4u && st.triangles == 28u,
          "t118 blit draws only 3 scene + optics");
    CHECK(mock_blit_calls == 1, "t118 blit called once");
    CHECK(mock_blit_read_fbo != 0 && mock_blit_draw_fbo == 0,
          "t118 blit postA FBO -> default framebuffer");
    CHECK(mock_blit_src[0] == 0 && mock_blit_src[1] == 0 &&
              mock_blit_src[2] == 80 && mock_blit_src[3] == 60,
          "t118 blit source rect is internal RT (80x60)");
    CHECK(mock_blit_dst[0] == 0 && mock_blit_dst[1] == 0 &&
              mock_blit_dst[2] == 320 && mock_blit_dst[3] == 240,
          "t118 blit dest rect is presented viewport");
    CHECK(mock_blit_mask == (int)RR_GL_COLOR_BUFFER_BIT &&
              mock_blit_filter == (int)RR_GL_LINEAR,
          "t118 blit uses COLOR buffer + GL_LINEAR");
    CHECK(mock_live_programs == progs_before,
          "t118 blit compiles no extra shader program");
    CHECK(mock_last_final_traits == 0u && mock_last_grade_traits == 0u &&
              mock_last_vtx_traits == 0u,
          "t118 blit uses no post programs");

    /* (c) partial pass chains with blit/fused selection. */
    CHECK(pc_set(1u, (uint32_t)(RR__POST_PASS_OPTICS | RR__POST_PASS_VTX),
                 all_fx),
          "t118 set optics+vtx (dither ignored)");
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "t118 optics+vtx blit");
    fetch_stats(&st);
    CHECK(st.draw_calls == 4u && mock_blit_calls == 1 &&
              mock_last_vtx_traits == 0u,
          "t118 optics+vtx clean uses blit instead of vtx shader");

    CHECK(pc_set(1u, (uint32_t)(RR__POST_PASS_VTX | RR__POST_PASS_GRADE),
                 fx_no_dither),
          "t118 set vtx+grade no dither");
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK,
          "t118 vtx+grade no-dither blit");
    fetch_stats(&st);
    CHECK(st.draw_calls == 3u && mock_blit_calls == 1 &&
              mock_blit_read_fbo != 0 && mock_blit_draw_fbo == 0 &&
              mock_last_final_traits == 0u && mock_last_vtx_traits == 0u,
          "t118 vtx+grade clean no-dither blits scene -> default");

    CHECK(pc_set(1u, (uint32_t)(RR__POST_PASS_VTX | RR__POST_PASS_GRADE),
                 all_fx),
          "t118 set vtx+grade dither");
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK,
          "t118 vtx+grade fused");
    fetch_stats(&st);
    CHECK(st.draw_calls == 4u && mock_blit_calls == 0 &&
              mock_last_final_traits ==
                  (MOCK_TRAIT_FINAL | MOCK_TRAIT_GRADE_ID |
                   MOCK_TRAIT_GRADE_DITHER),
          "t118 vtx+grade clean+dither fuses from scene");

    CHECK(pc_set(1u, (uint32_t)(RR__POST_PASS_OPTICS |
                                RR__POST_PASS_GRADE),
                 all_fx),
          "t118 set optics+grade");
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK,
          "t118 optics+grade frame");
    fetch_stats(&st);
    CHECK(st.draw_calls == 5u && mock_blit_calls == 0 &&
              mock_last_grade_traits ==
                  (MOCK_TRAIT_GRADE | MOCK_TRAIT_GRADE_ID |
                   MOCK_TRAIT_GRADE_DITHER) &&
              mock_u4_seen[mock_loc_of("u_dither_params")] == 1,
          "t118 optics+grade uses RR_GRADE_NO_OSD draw");

    /* (d) legacy hook forces vtx+grade two-pass even with blit present. */
    CHECK(pc_set(1u, all_passes, all_fx), "t118 restore all");
    rr__core_post_legacy_final_set(1);
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "t118 legacy frame");
    fetch_stats(&st);
    CHECK(st.draw_calls == 6u && st.batches == 6u && mock_blit_calls == 0 &&
              mock_last_vtx_traits ==
                  (MOCK_TRAIT_VTX | MOCK_TRAIT_VTX_CLEAN) &&
              mock_last_grade_traits ==
                  (MOCK_TRAIT_GRADE | MOCK_TRAIT_GRADE_ID |
                   MOCK_TRAIT_GRADE_DITHER),
          "t118 legacy hook uses vtx+postB+grade no-OSD");
    CHECK(mock_live_programs == 7,
          "t118 legacy compiles optics+clean+grade lazily");
    rr__core_post_legacy_final_set(0);

    /* (e) specialized VTX effects stay in the internal-RT post_vtx pass. */
    memset(&med, 0, sizeof(med));
    med.saturation = 1.0f;
    med.agc_gain = 1.0f;
    med.vignette = 0.35f;
    med.interlace = 0.25f;
    med.flags = (uint32_t)(MT_POSTF_VIGNETTE | MT_POSTF_INTERLACE |
                           MT_POSTF_AGC);
    fd.analog = &med;
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "t118 med frame");
    fetch_stats(&st);
    CHECK(st.draw_calls == 6u && mock_blit_calls == 0 &&
              mock_last_final_traits == 0u &&
              mock_last_vtx_traits ==
                  (MOCK_TRAIT_VTX | MOCK_TRAIT_VTX_SPEC |
                   MOCK_TRAIT_VTX_SPEC_VIG | MOCK_TRAIT_VTX_SPEC_INTER) &&
              mock_last_grade_traits ==
                  (MOCK_TRAIT_GRADE | MOCK_TRAIT_GRADE_ID |
                   MOCK_TRAIT_GRADE_DITHER),
          "t118 medium analog keeps vtx at internal RT + grade no-OSD");
    fd.analog = NULL;

    /* (f) HIGH quality scanlines + dither fused clean variant. */
    rr__core_post_controls_reset();
    rr_shutdown();
    reset_mock();
    cfg = make_cfg(320, 240, RR_QUALITY_HIGH, 25, RR_SHADER_GLSL120);
    CHECK(rr_init(&cfg) == (mt_status)RR_OK, "t118 init HIGH");
    CHECK(rr_upload_level(lvl) == (mt_status)RR_OK, "t118 upload HIGH");
    id = rr_level_id();
    test_make_frame(&fd, id, 0.0f, 1.5f, 7.0f, 0, RR_FLAG_CAPTURE);
    fd.flags = RR_FLAG_CAPTURE;
    fd.analog = NULL;
    fd.osd = NULL;
    fd.cam.lens_k1 = 0.0f;
    fd.cam.lens_k2 = 0.0f;
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "t118 HIGH fused frame");
    fetch_stats(&st);
    CHECK(st.draw_calls == 5u &&
              mock_last_final_traits ==
                  (MOCK_TRAIT_FINAL | MOCK_TRAIT_GRADE_ID |
                   MOCK_TRAIT_GRADE_SCAN | MOCK_TRAIT_GRADE_DITHER),
          "t118 HIGH selects post_final scan+dither");
    loc = mock_loc_of("u_scan");
    CHECK(mock_u4_seen[loc] == 1 &&
              test_near_f(test_mock_u4(loc, 0), 0.15f) &&
              test_near_f(test_mock_u4(loc, 1), 2.0f),
          "t118 HIGH fused scanline uniforms");
    loc = mock_loc_of("u_dither_params");
    CHECK(mock_u4_seen[loc] == 1 &&
              test_near_f(test_mock_u4(loc, 0), 1.0f / 255.0f),
          "t118 HIGH fused dither strength");

    /* ---- 3. legacy hook resets on shutdown ------------------------- */
    rr__core_post_legacy_final_set(1);
    rr_shutdown();
    CHECK(rr__core_post_legacy_final_get() == 0,
          "t118 legacy hook reset on shutdown");
    CHECK(mock_protocol_errors == 0, "t118 protocol errors");
    CHECK(rr__core_unbind_gl() == RR_OK, "t118 unbind");
    rr_level_free(lvl);
}

/* T-119: UI draw-list batching (mock GL). Verifies that consecutive commands
 * with the same state collapse into one indexed draw, that state/primitive
 * switches split batches without reordering, that the vertex/index layouts
 * match the legacy per-quad corner order, that batches split at the fixed
 * capacity boundary and that font-strike text glyphs batch by texture. */
static void ui_batch_push_quad(rr_draw_list* dl, uint32_t layer, mt_id_t mat,
                               float x, float y, float w, float h,
                               float u0, float v0, float u1, float v1,
                               uint32_t color) {
    rr_draw_cmd c;
    memset(&c, 0, sizeof(c));
    c.struct_size = (uint32_t)sizeof(c);
    c.kind = (uint32_t)RR_CMD_QUAD;
    c.layer = layer;
    c.material = mat;
    c.rect[0] = x;
    c.rect[1] = y;
    c.rect[2] = w;
    c.rect[3] = h;
    c.uv[0] = u0;
    c.uv[1] = v0;
    c.uv[2] = u1;
    c.uv[3] = v1;
    c.color = color;
    CHECK(rr_draw_list_push(dl, &c) == (mt_status)RR_OK, "ui batch push quad");
}

static float ui_cap_f32(size_t index) {
    float v = 0.0f;
    memcpy(&v, &mock_cap_array[index * sizeof(float)], sizeof(float));
    return v;
}

static uint16_t ui_cap_idx(size_t index) {
    uint16_t v = 0u;
    memcpy(&v, &mock_cap_index[index * sizeof(uint16_t)], sizeof(uint16_t));
    return v;
}

static void test_ui_batching(void) {
    rr_gl_api gl;
    rr_config cfg;
    rr_frame_desc fd;
    rr_level_gpu* lvl;
    uint32_t id;
    rr_stats st;
    unsigned char texpx[16];
    rr_texture_desc td;
    mt_id_t tex_a = 0u;
    mt_id_t tex_b = 0u;
    rr_draw_list* dl;
    rr_draw_cmd c;
    uint32_t i;

    static const uint32_t charset_a[1] = { 0x41u };
    static const uint8_t advance_a[1] = { 8u };
    static const uint8_t col_a[1] = { 0u };
    static const uint8_t row_a[1] = { 0u };
    rr_ui_font_strike strikes[2];

    ensure_clean();
    gl = make_mock_gl();
    CHECK(rr__core_bind_gl(&gl) == RR_OK, "ui batch bind");
    reset_mock();
    cfg = make_cfg(320, 240, RR_QUALITY_MEDIUM, 100, RR_SHADER_GLSL120);
    CHECK(rr_init(&cfg) == (mt_status)RR_OK, "ui batch init");
    lvl = test_load_level("tests/fixtures/rr_ref/synthetic_assets.mtlvl");
    CHECK(lvl != NULL, "ui batch synthetic loaded");
    if (!lvl) return;
    CHECK(rr_upload_level(lvl) == (mt_status)RR_OK, "ui batch upload");
    id = rr_level_id();

    memset(texpx, 0x80, sizeof(texpx));
    make_tex_desc(&td, 2, 2, (uint32_t)RR_TEX_RGBA8, texpx, sizeof(texpx),
                  RR_TEX_FILTER_NEAREST | RR_TEX_WRAP_CLAMP, 1u);
    CHECK(rr_upload_texture(&td, &tex_a) == (mt_status)RR_OK,
          "ui batch upload tex_a");
    CHECK(rr_upload_texture(&td, &tex_b) == (mt_status)RR_OK,
          "ui batch upload tex_b");
    CHECK(tex_a != 0u && tex_b != 0u && tex_a != tex_b,
          "ui batch texture ids");

    /* 1. State runs: 3 solid, 2 tex_a, 1 tex_b, 1 solid, 2 lines, 1 solid. */
    dl = rr_draw_list_begin(RR_PASS_UI);
    CHECK(dl != NULL, "ui batch list 1 begin");
    for (i = 0u; i < 3u; i++)
        ui_batch_push_quad(dl, 10u, 0u, 10.0f + 10.0f * (float)i, 10.0f,
                           4.0f, 4.0f, 0.0f, 0.0f, 1.0f, 1.0f, 0xFFFFFFFFu);
    for (i = 0u; i < 2u; i++)
        ui_batch_push_quad(dl, 10u, tex_a, 40.0f + 10.0f * (float)i, 10.0f,
                           4.0f, 4.0f, 0.0f, 0.0f, 1.0f, 1.0f, 0xFFFFFFFFu);
    ui_batch_push_quad(dl, 10u, tex_b, 60.0f, 10.0f, 4.0f, 4.0f, 0.0f, 0.0f,
                       1.0f, 1.0f, 0xFFFFFFFFu);
    ui_batch_push_quad(dl, 10u, 0u, 70.0f, 10.0f, 4.0f, 4.0f, 0.0f, 0.0f,
                       1.0f, 1.0f, 0xFFFFFFFFu);
    memset(&c, 0, sizeof(c));
    c.struct_size = (uint32_t)sizeof(c);
    c.kind = (uint32_t)RR_CMD_LINE;
    c.layer = 10u;
    c.rect[0] = 2.0f;
    c.rect[1] = 2.0f;
    c.rect[2] = 30.0f;
    c.rect[3] = 30.0f;
    c.color = 0xFF00FF00u;
    CHECK(rr_draw_list_push(dl, &c) == (mt_status)RR_OK, "ui batch push line 1");
    c.rect[2] = 32.0f;
    c.rect[3] = 30.0f;
    CHECK(rr_draw_list_push(dl, &c) == (mt_status)RR_OK, "ui batch push line 2");
    ui_batch_push_quad(dl, 10u, 0u, 80.0f, 10.0f, 4.0f, 4.0f, 0.0f, 0.0f,
                       1.0f, 1.0f, 0xFFFFFFFFu);
    rr_draw_list_end(dl);

    test_make_frame(&fd, id, 0.0f, 1.5f, 7.0f, 0,
                    RR_FLAG_CAPTURE | RR_FLAG_NO_POST | RR_FLAG_UI);
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "ui batch frame 1");
    fetch_stats(&st);
    CHECK(st.draw_calls == 9u && st.triangles == 42u && st.batches == 9u,
          "ui batch state runs collapse into 6 UI draws");
    CHECK(mock_draw_count == 9, "ui batch draw records");
    if (mock_draw_count == 9) {
        CHECK(mock_draws[3].kind == 0 && mock_draws[3].count == 18,
              "ui batch 3 solid quads one indexed draw");
        CHECK(mock_draws[4].kind == 0 && mock_draws[4].count == 12 &&
                  mock_draws[4].program != mock_draws[3].program,
              "ui batch tex_a split switches to textured program");
        CHECK(mock_draws[5].kind == 0 && mock_draws[5].count == 6 &&
                  mock_draws[5].program == mock_draws[4].program &&
                  mock_draws[5].vbo == mock_draws[4].vbo,
              "ui batch tex_b separate batch same program/VBO");
        CHECK(mock_draws[6].kind == 0 && mock_draws[6].count == 6 &&
                  mock_draws[6].program == mock_draws[3].program,
              "ui batch solid after textures");
        CHECK(mock_draws[7].kind == 2 && mock_draws[7].count == 4 &&
                  mock_draws[7].program == mock_draws[3].program,
              "ui batch two lines one GL_LINES draw");
        CHECK(mock_draws[8].kind == 0 && mock_draws[8].count == 6 &&
                  mock_draws[8].program == mock_draws[3].program,
              "ui batch trailing solid");
        CHECK(mock_draws[3].vbo != 0 && mock_draws[3].ibo != 0 &&
                  mock_draws[4].vbo == mock_draws[3].vbo &&
                  mock_draws[5].ibo == mock_draws[3].ibo &&
                  mock_draws[7].vbo == mock_draws[3].vbo,
              "ui batch reuses one VBO/IBO across batches");
    }
    CHECK(mock_cap_index_size == 2048 * 6 * 2, "ui batch IBO static pattern size");
    if (mock_cap_index_size == 2048 * 6 * 2) {
        CHECK(ui_cap_idx(0u) == 0u && ui_cap_idx(1u) == 1u &&
                  ui_cap_idx(2u) == 2u && ui_cap_idx(3u) == 0u &&
                  ui_cap_idx(4u) == 2u && ui_cap_idx(5u) == 3u,
              "ui batch quad 0 indices 0,1,2,0,2,3");
        CHECK(ui_cap_idx(6u) == 4u && ui_cap_idx(7u) == 5u &&
                  ui_cap_idx(8u) == 6u && ui_cap_idx(9u) == 4u &&
                  ui_cap_idx(10u) == 6u && ui_cap_idx(11u) == 7u,
              "ui batch quad 1 indices 4,5,6,4,6,7");
        CHECK(ui_cap_idx(2047u * 6u + 0u) == 8188u &&
                  ui_cap_idx(2047u * 6u + 2u) == 8190u &&
                  ui_cap_idx(2047u * 6u + 5u) == 8191u,
              "ui batch last index pattern");
    }
    CHECK(mock_protocol_errors == 0, "ui batch protocol errors 1");

    /* 2. Vertex layout: 3 solid quads -> one 12-vertex upload, legacy corner
     * order and exact values. */
    dl = rr_draw_list_begin(RR_PASS_UI);
    CHECK(dl != NULL, "ui batch list 2 begin");
    ui_batch_push_quad(dl, 10u, 0u, 10.0f, 20.0f, 30.0f, 40.0f, 0.25f, 0.5f,
                       0.75f, 1.0f, 0x80402010u);
    ui_batch_push_quad(dl, 10u, 0u, 100.0f, 110.0f, 20.0f, 30.0f, 0.0f, 0.0f,
                       1.0f, 1.0f, 0xFFFFFFFFu);
    ui_batch_push_quad(dl, 10u, 0u, 200.0f, 210.0f, 5.0f, 6.0f, 0.0f, 0.0f,
                       1.0f, 1.0f, 0xFFFFFFFFu);
    rr_draw_list_end(dl);
    test_make_frame(&fd, id, 0.0f, 1.5f, 7.0f, 0,
                    RR_FLAG_CAPTURE | RR_FLAG_NO_POST | RR_FLAG_UI);
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "ui batch frame 2");
    fetch_stats(&st);
    CHECK(st.draw_calls == 4u && st.triangles == 32u && st.batches == 4u,
          "ui batch 3 quads one draw");
    CHECK(mock_cap_array_size == 12 * 9 * (int)sizeof(float),
          "ui batch VBO upload 12 vertices x 9 floats");
    if (mock_cap_array_size == 12 * 9 * (int)sizeof(float)) {
        CHECK(test_near_f(ui_cap_f32(0u), 10.0f) &&
                  test_near_f(ui_cap_f32(1u), 20.0f) &&
                  test_near_f(ui_cap_f32(2u), 0.0f) &&
                  test_near_f(ui_cap_f32(3u), 0.25f) &&
                  test_near_f(ui_cap_f32(4u), 0.5f),
              "ui batch vertex 0 pos/uv");
        CHECK(test_near_f(ui_cap_f32(5u), 16.0f / 255.0f) &&
                  test_near_f(ui_cap_f32(6u), 32.0f / 255.0f) &&
                  test_near_f(ui_cap_f32(7u), 64.0f / 255.0f) &&
                  test_near_f(ui_cap_f32(8u), 128.0f / 255.0f),
              "ui batch vertex 0 rgba");
        CHECK(test_near_f(ui_cap_f32(1u * 9u + 0u), 40.0f) &&
                  test_near_f(ui_cap_f32(1u * 9u + 1u), 20.0f) &&
                  test_near_f(ui_cap_f32(1u * 9u + 3u), 0.75f) &&
                  test_near_f(ui_cap_f32(1u * 9u + 4u), 0.5f),
              "ui batch vertex 1 top-right uv");
        CHECK(test_near_f(ui_cap_f32(2u * 9u + 0u), 40.0f) &&
                  test_near_f(ui_cap_f32(2u * 9u + 1u), 60.0f) &&
                  test_near_f(ui_cap_f32(2u * 9u + 3u), 0.75f) &&
                  test_near_f(ui_cap_f32(2u * 9u + 4u), 1.0f),
              "ui batch vertex 2 bottom-right uv");
        CHECK(test_near_f(ui_cap_f32(3u * 9u + 0u), 10.0f) &&
                  test_near_f(ui_cap_f32(3u * 9u + 1u), 60.0f) &&
                  test_near_f(ui_cap_f32(3u * 9u + 3u), 0.25f) &&
                  test_near_f(ui_cap_f32(3u * 9u + 4u), 1.0f),
              "ui batch vertex 3 bottom-left uv");
        CHECK(test_near_f(ui_cap_f32(4u * 9u + 0u), 100.0f) &&
                  test_near_f(ui_cap_f32(4u * 9u + 1u), 110.0f) &&
                  test_near_f(ui_cap_f32(4u * 9u + 5u), 1.0f),
              "ui batch second quad starts at vertex 4");
    }
    CHECK(mock_protocol_errors == 0, "ui batch protocol errors 2");

    /* 3. Capacity split: 2049 solid quads -> 2048-quad batch + 1-quad batch. */
    dl = rr_draw_list_begin(RR_PASS_UI);
    CHECK(dl != NULL, "ui batch list 3 begin");
    for (i = 0u; i < 2049u; i++)
        ui_batch_push_quad(dl, 10u, 0u, 1.0f, 1.0f, 2.0f, 2.0f, 0.0f, 0.0f,
                           1.0f, 1.0f, 0xFFFFFFFFu);
    rr_draw_list_end(dl);
    test_make_frame(&fd, id, 0.0f, 1.5f, 7.0f, 0,
                    RR_FLAG_CAPTURE | RR_FLAG_NO_POST | RR_FLAG_UI);
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "ui batch frame 3");
    fetch_stats(&st);
    CHECK(st.draw_calls == 5u && st.triangles == 26u + 4098u,
          "ui batch capacity split two draws, all triangles");
    CHECK(mock_draw_count == 5 && mock_draws[3].kind == 0 &&
              mock_draws[3].count == 2048 * 6 &&
              mock_draws[4].kind == 0 && mock_draws[4].count == 6,
          "ui batch split sizes 2048/1 quads");
    CHECK(mock_protocol_errors == 0, "ui batch protocol errors 3");

    /* 4. Font-strike text glyphs batch by strike texture. */
    memset(strikes, 0, sizeof(strikes));
    for (i = 0u; i < 2u; i++) {
        strikes[i].texture = (i == 0u) ? tex_a : tex_b;
        strikes[i].atlas_w = 16;
        strikes[i].atlas_h = 8;
        strikes[i].cell_w = 8;
        strikes[i].cell_h = 8;
        strikes[i].origin_x = 0;
        strikes[i].origin_y = 0;
        strikes[i].line_height = 8;
        strikes[i].letter_spacing_px = 0;
        strikes[i].charset = charset_a;
        strikes[i].charset_count = 1u;
        strikes[i].advance = advance_a;
        strikes[i].col = col_a;
        strikes[i].row = row_a;
    }
    CHECK(rr__ui_font_register(strikes, 2) == 0, "ui batch font register");

    dl = rr_draw_list_begin(RR_PASS_UI);
    CHECK(dl != NULL, "ui batch list 4 begin");
    ui_batch_push_quad(dl, 10u, 0u, 4.0f, 4.0f, 2.0f, 2.0f, 0.0f, 0.0f, 1.0f,
                       1.0f, 0xFFFFFFFFu);
    memset(&c, 0, sizeof(c));
    c.struct_size = (uint32_t)sizeof(c);
    c.kind = (uint32_t)RR_CMD_TEXT;
    c.layer = 11u;
    c.material = tex_a;
    c.rect[0] = 10.0f;
    c.rect[1] = 10.0f;
    c.rect[2] = 100.0f;
    c.rect[3] = 8.0f;
    c.color = 0xFFFFFFFFu;
    c.text_offset = rr_draw_list_text(dl, "AA", 2u);
    c.text_len = 2u;
    CHECK(rr_draw_list_push(dl, &c) == (mt_status)RR_OK, "ui batch push text 1");
    c.text_offset = rr_draw_list_text(dl, "A", 1u);
    c.text_len = 1u;
    CHECK(rr_draw_list_push(dl, &c) == (mt_status)RR_OK, "ui batch push text 2");
    c.material = tex_b;
    c.text_offset = rr_draw_list_text(dl, "A", 1u);
    c.text_len = 1u;
    CHECK(rr_draw_list_push(dl, &c) == (mt_status)RR_OK, "ui batch push text 3");
    rr_draw_list_end(dl);

    test_make_frame(&fd, id, 0.0f, 1.5f, 7.0f, 0,
                    RR_FLAG_CAPTURE | RR_FLAG_NO_POST | RR_FLAG_UI);
    reset_event_log();
    CHECK(rr_render_frame(&fd) == (mt_status)RR_OK, "ui batch frame 4");
    fetch_stats(&st);
    CHECK(st.draw_calls == 6u && st.triangles == 36u,
          "ui batch solid + 3 tex_a glyphs + 1 tex_b glyph = 3 UI draws");
    CHECK(mock_draw_count == 6 && mock_draws[3].kind == 0 &&
              mock_draws[3].count == 6 && mock_draws[4].kind == 0 &&
              mock_draws[4].count == 18 && mock_draws[5].kind == 0 &&
              mock_draws[5].count == 6,
          "ui batch glyph draw counts 1/3/1 quads");
    CHECK(mock_draw_count == 6 &&
              mock_draws[4].program != mock_draws[3].program &&
              mock_draws[5].program == mock_draws[4].program,
          "ui batch glyph draws share textured program");
    CHECK(mock_cap_array_size == 20 * 9 * (int)sizeof(float),
          "ui batch stream upload includes solid quad and 4 glyph quads");
    if (mock_cap_array_size == 20 * 9 * (int)sizeof(float)) {
        CHECK(test_near_f(ui_cap_f32(0u), 4.0f) &&
                  test_near_f(ui_cap_f32(1u), 4.0f),
              "ui batch stream starts with solid quad");
        CHECK(test_near_f(ui_cap_f32(16u * 9u + 0u), 10.0f) &&
                  test_near_f(ui_cap_f32(16u * 9u + 1u), 10.0f) &&
                  test_near_f(ui_cap_f32(16u * 9u + 3u), 0.0f) &&
                  test_near_f(ui_cap_f32(16u * 9u + 4u), 0.0f),
              "ui batch last glyph vertex layout");
    }
    CHECK(mock_protocol_errors == 0, "ui batch protocol errors 4");

    rr_shutdown();
    CHECK(mock_live_buf == 0, "ui batch shutdown frees UI VBO/IBO");
    CHECK(rr__core_unbind_gl() == RR_OK, "ui batch unbind");
    rr_level_free(lvl);
}

/* T-148: UI-only menu frame clears the default framebuffer and draws only
 * RR_PASS_UI: no level is needed/uploaded, no world/sky/post/OSD passes run,
 * no draw calls are issued for scene geometry, and stats expose zero scene
 * objects while UI quads still batch normally. */
static void test_render_ui_only_t148(void) {
    rr_gl_api gl;
    rr_config cfg;
    rr_frame_desc fd;
    rr_stats st;
    rr_draw_list* dl;
    rr_draw_cmd c;

    ensure_clean();
    gl = make_mock_gl();
    CHECK(rr__core_bind_gl(&gl) == RR_OK, "t148 bind");
    reset_mock();
    cfg = make_cfg(320, 240, RR_QUALITY_MEDIUM, 100, RR_SHADER_GLSL120);
    CHECK(rr_init(&cfg) == (mt_status)RR_OK, "t148 init");

    memset(&fd, 0, sizeof(fd));
    fd.struct_size = (uint32_t)sizeof(fd);
    fd.flags = RR_FLAG_UI | RR_FLAG_CAPTURE;

    /* Invalid descriptors/flags are rejected. */
    CHECK(rr_render_ui_only(NULL) == (mt_status)RR_ERR_INVALID,
          "t148 NULL descriptor rejected");
    fd.struct_size = 0u;
    CHECK(rr_render_ui_only(&fd) == (mt_status)RR_ERR_INVALID,
          "t148 bad struct_size rejected");
    fd.struct_size = (uint32_t)sizeof(fd);
    fd.flags = RR_FLAG_UI | RR_FLAG_OSD;
    CHECK(rr_render_ui_only(&fd) == (mt_status)RR_ERR_INVALID,
          "t148 scene/OSD flags rejected");
    fd.flags = RR_FLAG_UI | RR_FLAG_CAPTURE;

    /* No level uploaded, no UI list: clear only, zero draw calls. */
    reset_event_log();
    CHECK(rr_render_ui_only(&fd) == (mt_status)RR_OK,
          "t148 clear-only frame without level ok");
    fetch_stats(&st);
    CHECK(mock_calls[EV_CLEAR] == 1 && mock_calls[EV_DRAW_ELEMENTS] == 0 &&
              mock_calls[EV_DRAW_ARRAYS] == 0,
          "t148 clear-only uses no world draws");
    CHECK(st.draw_calls == 0u && st.triangles == 0u &&
              st.objects_drawn == 0u && st.pvs_leafs == 0u &&
              st.visible_leafs == 0u && st.objects_culled == 0u,
          "t148 clear-only stats empty");

    /* UI quad only: exactly one UI draw into the default framebuffer. */
    dl = rr_draw_list_begin(RR_PASS_UI);
    CHECK(dl != NULL, "t148 ui list begin");
    memset(&c, 0, sizeof(c));
    c.struct_size = (uint32_t)sizeof(c);
    c.kind = (uint32_t)RR_CMD_QUAD;
    c.layer = 10u;
    c.rect[0] = 8.0f;
    c.rect[1] = 8.0f;
    c.rect[2] = 32.0f;
    c.rect[3] = 16.0f;
    c.uv[2] = 1.0f;
    c.uv[3] = 1.0f;
    c.color = 0xFFFFFFFFu;
    CHECK(rr_draw_list_push(dl, &c) == (mt_status)RR_OK, "t148 ui push");
    rr_draw_list_end(dl);

    reset_event_log();
    CHECK(rr_render_ui_only(&fd) == (mt_status)RR_OK,
          "t148 ui-only frame ok without level");
    fetch_stats(&st);
    CHECK(st.draw_calls == 1u && st.triangles == 2u,
          "t148 one UI draw / two triangles");
    CHECK(st.objects_drawn == 0u && st.pvs_leafs == 0u &&
              st.visible_leafs == 0u && st.objects_culled == 0u,
          "t148 stats report no scene objects");
    CHECK(mock_calls[EV_CLEAR] == 1 && mock_draw_count == 1 &&
              mock_draws[0].kind == 0 && mock_draws[0].count == 6 &&
              mock_draws[0].fbo == 0 && mock_draws[0].vp_w == 320 &&
              mock_draws[0].vp_h == 240,
          "t148 UI drawn to default framebuffer 320x240");
    CHECK(mock_calls[EV_DRAW_ARRAYS] == 0,
          "t148 no scene draw_arrays pass");

    rr_shutdown();
    CHECK(rr_render_ui_only(&fd) == (mt_status)RR_ERR_STATE,
          "t148 rejected after shutdown");
    CHECK(rr__core_unbind_gl() == RR_OK, "t148 unbind");
}

#endif /* !__EMSCRIPTEN__ */

int main(void) {
    test_draw_list_api();
    test_bind_and_init_success();
    test_shutdown_and_restart();
    test_config_defaults_and_quality();
    test_caps_extensions_and_webgl();
    test_resize();
    test_init_errors_and_cleanup();
    test_shader_integration();
    test_deterministic_sequence();
    test_texture_upload_happy();
    test_texture_validation_and_atomicity();
    test_texture_caps_and_bind_validation();
    test_mesh_upload_happy();
    test_mesh_validation_and_atomicity();
    test_mesh_geometry_budget();
#ifndef __EMSCRIPTEN__
    /* test_rr_core has no NODERAWFS link flag (CMake is frozen in T-028);
     * the fixture-backed level tests run on native cleanroom/stub targets. */
    test_level_upload_synthetic();
    test_level_errors();
    test_frame_validation_errors();
    test_frame_synthetic_render();
    test_frame_cull_lod_pvs();
    test_frame_merged_static_props();
    test_capture();
    test_frame_alpha_transparent_passes();
    test_frame_detail_variant();
    test_frame_post_analog_ui();
    test_frame_osd_composite();
    test_frame_motion_roll();
    test_post_controls_and_variants();
    test_visibility_controls_and_prep();
    test_final_composite_t118();
    test_ui_batching();
    test_render_ui_only_t148();
#else
    printf("level fixture tests skipped under Emscripten (no raw FS)\n");
#endif
    /* The detail-variant assertion runs only on native targets (fixture-backed
     * frame test), but the mock flag is set on every build; keep it read here
     * so Emscripten -Wunused-but-set-global stays clean. */
    (void)mock_saw_detail_shader;
    /* Native-only post/UI/capture assertions read these mock flags; on
     * Emscripten they are still set by mocks but not read by a test. */
    (void)mock_read_pixels_fbo;
    (void)mock_saw_lines_draw;
    (void)mock_saw_motion_shader;
    (void)mock_saw_roll_shader;
    /* T-115 post-variant mock flags are read only by native-only tests; keep
     * them used under Emscripten -Wunused-but-set-global. */
    (void)mock_saw_optics_ca;
    (void)mock_saw_optics_no_ca;
    (void)mock_saw_optics_motion_ca;
    (void)mock_saw_optics_motion_no_ca;
    (void)mock_saw_vtx_base;
    (void)mock_saw_vtx_clean;
    (void)mock_saw_vtx_spec;
    (void)mock_saw_vtx_spec_vignette;
    (void)mock_saw_vtx_spec_interlace;
    (void)mock_saw_vtx_spec_agc;
    (void)mock_saw_grade_identity;
    (void)mock_saw_grade_nonidentity;
    (void)mock_saw_grade_scan;
    (void)mock_saw_grade_dither;
    (void)mock_last_optics_traits;
    (void)mock_last_vtx_traits;
    (void)mock_last_grade_traits;
    /* T-118 fused/blit mock state is read only by native-only tests; keep
     * it used under Emscripten -Wunused-but-set-global. */
    (void)mock_last_final_traits;
    (void)mock_read_fbo;
    (void)mock_draw_fbo;
    /* T-119 UI batch capture sizes are read only by the native-only batching
     * test; keep them used under Emscripten -Wunused-but-set-global. */
    (void)mock_cap_array_size;
    (void)mock_cap_index_size;
    printf("checks=%d fails=%d\n", checks, fails);
    return fails == 0 ? 0 : 1;
}
