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
#include "rr_shader.h"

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
    EV_COUNT
};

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

typedef struct {
    int alive;
    int type;
} mock_shader;

typedef struct {
    int alive;
    int attached;
    int linked;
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
static int mock_cur_tex;
static int mock_cur_fbo;
static int mock_cur_buf;
static int mock_cur_program;
static int mock_protocol_errors;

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
    mock_cur_tex = 0;
    mock_cur_fbo = 0;
    mock_cur_buf = 0;
    mock_cur_program = 0;
    mock_protocol_errors = 0;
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
            mock_live_shaders++;
            id = (rr_gl_uint)(i + 1);
            break;
        }
    }
    if (id == 0u) mock_protocol_errors++;
    return id;
}

static void mock_shader_source(rr_gl_uint shader, rr_gl_sizei count,
                               const rr_gl_char* const* string,
                               const rr_gl_int* length) {
    log_call(EV_SHADER_SOURCE, (int)shader, (int)count);
    if (shader == 0u || shader > MOCK_MAX_SHADERS ||
        !mock_shaders[shader - 1u].alive || !string || !length) {
        mock_protocol_errors++;
    }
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

static rr_gl_int mock_get_uniform_location(rr_gl_uint program,
                                           const rr_gl_char* name) {
    log_call(EV_GET_UNIFORM_LOCATION, (int)program, 0);
    if (program == 0u || program > MOCK_MAX_PROGRAMS ||
        !mock_programs[program - 1u].alive || !name) {
        mock_protocol_errors++;
        return -1;
    }
    return 7;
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
    log_call(EV_READ_PIXELS, (int)w, (int)h);
    if (w <= 0 || h <= 0 || !pixels) mock_protocol_errors++;
    (void)x;
    (void)y;
    (void)format;
    (void)type;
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
    if (target != RR_GL_FRAMEBUFFER) {
        mock_protocol_errors++;
        return;
    }
    if (framebuffer != 0u && (framebuffer > MOCK_MAX_FBO ||
                              !mock_fbos[framebuffer - 1u].alive)) {
        mock_protocol_errors++;
        return;
    }
    mock_cur_fbo = (int)framebuffer;
}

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
}

static void mock_buffer_data(rr_gl_enum target, rr_gl_sizeiptr size,
                             const void* data, rr_gl_enum usage) {
    log_call(EV_BUFFER_DATA, (int)size, (int)usage);
    if ((target != RR_GL_ARRAY_BUFFER &&
         target != RR_GL_ELEMENT_ARRAY_BUFFER) ||
        mock_cur_buf <= 0 || mock_cur_buf > MOCK_MAX_BUF ||
        !mock_buffers[mock_cur_buf - 1].alive || size < 0 ||
        (usage != RR_GL_STATIC_DRAW && usage != RR_GL_DYNAMIC_DRAW)) {
        mock_protocol_errors++;
        return;
    }
    mock_buffers[mock_cur_buf - 1].target = (int)target;
    mock_buffers[mock_cur_buf - 1].size = (int)size;
    mock_buffers[mock_cur_buf - 1].data_nonnull = (data != NULL);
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
    t = find_tex_l0(8, 8, (int)RR_GL_ALPHA);
    CHECK(t != NULL, "R8 mock texture found");
    if (t) {
        CHECK(t->format == (int)RR_GL_ALPHA && t->type == (int)RR_GL_UNSIGNED_BYTE,
              "R8 format/type (GL_ALPHA)");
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
    CHECK(mock_live_buf == 4, "level creates 4 mesh buffers");
    CHECK(mock_calls[EV_TEX_IMAGE2D] - ti_before == 2,
          "level uploads RGBA8 + RGB565 lightmap via tex_image2d");
    CHECK(mock_calls[EV_COMPRESSED_TEX_IMAGE2D] - ct_before == 1,
          "level uploads DXT1 via compressed_tex_image2d");
    CHECK(mock_calls[EV_GEN_BUFFERS] - gb_before == 2,
          "level creates two mesh buffer pairs");
    CHECK(mock_calls[EV_BUFFER_DATA] - bd_before == 4,
          "level uploads four buffers");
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
    CHECK(st.buffer_bytes == (uint32_t)(2 * (768 + 72)),
          "level stats buffer bytes");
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
    CHECK(mock_live_tex == 6 && mock_live_buf == 4, "repeat upload live counts");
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
    CHECK(mock_live_tex == 6 && mock_live_buf == 4, "re-upload recreates objects");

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
        CHECK(mock_live_tex == 6 && mock_live_buf == 4,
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
    CHECK(rr_level_id() != 0u && mock_live_tex == 6 && mock_live_buf == 4,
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
#endif /* !__EMSCRIPTEN__ */

int main(void) {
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
#else
    printf("level fixture tests skipped under Emscripten (no raw FS)\n");
#endif
    printf("checks=%d fails=%d\n", checks, fails);
    return fails == 0 ? 0 : 1;
}
