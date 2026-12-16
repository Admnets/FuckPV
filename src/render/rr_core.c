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
#include "rr_level_internal.h"
#include "rr_shader.h"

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

static int get_fmt_spec(rr_fmt_kind kind, rr_fmt_spec* s) {
    memset(s, 0, sizeof(*s));
    switch (kind) {
        case RR_FMT_R8:
            s->name = "R8";
            s->internal_format = RR_GL_ALPHA;
            s->format = RR_GL_ALPHA;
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

    g_level_owned = copy;
    g_level_src = lvl;
    g_level_loaded = 1;
    g_level_id_value = compute_level_id(copy->info.content_hash);
    g_level_tex_bytes = new_tex;
    g_level_buf_bytes = pre.geom_bytes;
    g_tex_bytes_total += g_level_tex_bytes;
    g_buf_bytes_total += g_level_buf_bytes;
    g_level_uploads++;
    sync_resource_stats();
    rr__clear_error();
    return (mt_status)RR_OK;

fail:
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
    sync_resource_stats();
}

void rr_set_stats_enabled(uint8_t enabled) {
    g_stats_enabled = enabled ? 1u : 0u;
    if (!g_stats_enabled) {
        rr_reset_stats();
    }
}
