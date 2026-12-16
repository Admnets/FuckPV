/* rr_core.c — GL core slice 1 for render_retro (T-024).
 *
 * Lifecycle (rr_init / rr_shutdown / rr_resize), capabilities, render
 * targets/FBOs, quality profiles, shader-runtime integration and stats state.
 * All GL calls go through the private rr_gl_api table bound with
 * rr__core_bind_gl (real loader in a later slice; mock in tests). No GL
 * headers/libraries, no allocation, no floating point arithmetic, no libm.
 */
#include "rr_core.h"
#include "rr_internal.h"
#include "rr_shader.h"

#include <stddef.h>
#include <stdint.h>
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
    uint64_t bytes = (uint64_t)w * (uint64_t)h * 10u; /* 2xRGBA8 + D16 */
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
    g_rt = new_rt;
    g_bb_w = bb_w;
    g_bb_h = bb_h;
    g_internal_scale_pct = scale;
    g_stats.vram_estimate_kb = rt_vram_kb(rt_w, rt_h);
    if (update_viewport) {
        g_gl.viewport(0, 0, (rr_gl_int)bb_w, (rr_gl_int)bb_h);
    }
    return RR_OK;
}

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
    g_initialized = 1;
    rr__clear_error();
    return (mt_status)RR_OK;
}

void rr_shutdown(void) {
    if (!g_initialized) {
        rr__clear_error();
        return;
    }
    destroy_rt(&g_rt);
    memset(&g_rt, 0, sizeof(g_rt));
    rr_shader_shutdown();
    g_initialized = 0;
    memset(&g_caps, 0, sizeof(g_caps));
    g_flags = 0u;
    g_debug_flags = 0u;
    g_bb_w = 0u;
    g_bb_h = 0u;
    g_internal_scale_pct = 100u;
    g_quality = RR_QUALITY_MEDIUM;
    g_dialect = RR_SHADER_GLSL120;
    memset(&g_stats, 0, sizeof(g_stats));
    g_stats.struct_size = (uint32_t)sizeof(rr_stats);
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
    g_stats.struct_size = (uint32_t)sizeof(rr_stats);
    if (g_initialized) {
        g_stats.vram_estimate_kb = rt_vram_kb(g_rt.width, g_rt.height);
    }
}

void rr_set_stats_enabled(uint8_t enabled) {
    g_stats_enabled = enabled ? 1u : 0u;
    if (!g_stats_enabled) {
        rr_reset_stats();
    }
}
