/* rr_shader.c — runtime shader catalog/compiler/cache for render_retro (T-023).
 *
 * Pure C17, no GL headers/libraries, no heap allocation, no floating point:
 * all 50 blobs live in the generated shader_catalog.c, the program cache is a
 * fixed static array. GL calls go exclusively through the rr_gl_api table
 * supplied to rr_shader_init.
 */
#include "rr_shader.h"
#include "rr_internal.h"

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define RR_SHADER_MARKER "//#stage fragment"
#define RR_SHADER_MARKER_LEN 17u
#define RR_SHADER_ATTRIB_COUNT 5u
#define RR_SHADER_ATTRIB_ALIAS_COUNT 3u
#define RR_SHADER_LOG_CAP 512u
#define RR_SHADER_CACHE_CAPACITY 64u
#define RR_SHADER_UNSET UINT32_MAX

static const char* const k_attrib_names[RR_SHADER_ATTRIB_COUNT] = {
    "a_pos", "a_nrm", "a_uv0", "a_uv1", "a_color"
};

/* D-22: the four reference shader sources shipped byte-for-byte from research
 * use legacy attribute names for canonical slots:
 *   osd_glyph:      a_uv  (vec2) -> canonical a_uv0 (2)
 *                   a_col (vec4) -> canonical a_color (4)
 *   world_lightmap: a_ca  (float, normalized u8 corner occlusion, 1 byte at
 *                   RR_VF_WORLD offset 15) -> per-vertex extra slot 4, the
 *                   same slot RR_VF_PROP uses for a_color (the two layouts never
 *                   mix).  Binding the alias explicitly keeps the location
 *                   deterministic on every driver and inside MAX_VERTEX_ATTRIBS=8. */
typedef struct {
    const char* name;
    rr_gl_uint index;
} rr_shader_attrib_alias;

static const rr_shader_attrib_alias
    k_attrib_aliases[RR_SHADER_ATTRIB_ALIAS_COUNT] = {
        { "a_uv", 2u },
        { "a_col", 4u },
        { "a_ca", 4u }
    };

static const char* const k_uniform_names[RR_UNIFORM_COUNT] = {
    "u_mvp", "u_normal", "u_fog", "u_ambient", "u_diffuse", "u_lightmap",
    "u_detail", "u_lm", "u_fog_color", "u_albedo", "u_sun", "u_sun_color",
    "u_emissive", "u_wind", "u_time", "u_alpha", "u_inv_vp", "u_cam_pos",
    "u_zenith", "u_noise", "u_atlas", "u_fg", "u_bg", "u_opts", "u_ortho",
    "u_tex", "u_tint", "u_params", "u_color", "u_fade", "u_particle",
    "u_decal", "u_mask", "u_scene", "u_lens_lut", "u_lens", "u_aspect",
    "u_osd", "u_dither", "u_lift", "u_gamma", "u_gain", "u_scan",
    "u_osd_params", "u_dither_params", "u_view_proj",
    "u_uv", "u_lm_rect", "u_static", "u_horizon",
    "u_sig", "u_ghost", "u_look", "u_disp", "u_feat", "u_feat2",
    "u_feat3", "u_anim", "u_roll", "u_motion", "u_vis"
};

_Static_assert(sizeof(k_uniform_names) / sizeof(k_uniform_names[0]) ==
                   (size_t)RR_UNIFORM_COUNT,
               "uniform name table must match rr_shader_uniform");
_Static_assert(sizeof(k_attrib_names) / sizeof(k_attrib_names[0]) ==
                   (size_t)RR_SHADER_ATTRIB_COUNT,
               "attribute table must match RR_SHADER_ATTRIB_COUNT");

struct rr_shader_program {
    uint8_t used;
    uint8_t dialect;
    int32_t variant_index;
    rr_gl_uint gl_program;
    int32_t uniform_loc[RR_UNIFORM_COUNT];
    uint64_t uniform_queried;
};

static rr_gl_api g_gl;
static struct rr_shader_program g_programs[RR_SHADER_CACHE_CAPACITY];
static uint32_t g_dialect;
static rr_gl_uint g_current_program;
static int g_initialized;

static int str_eq(const char* a, const char* b) {
    if (!a || !b) return 0;
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return *a == *b;
}

static int has_non_space(const char* data, uint32_t length) {
    uint32_t i;
    for (i = 0; i < length; i++) {
        char c = data[i];
        if (c != ' ' && c != '\t' && c != '\r' && c != '\n' && c != '\0') {
            return 1;
        }
    }
    return 0;
}

const char* rr_shader_uniform_name(rr_shader_uniform which) {
    if ((uint32_t)which >= (uint32_t)RR_UNIFORM_COUNT) return NULL;
    return k_uniform_names[(uint32_t)which];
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
#undef RR_REQ
    return NULL;
}

rr_status rr_shader_init(const rr_gl_api* gl, rr_shader_dialect dialect) {
    const char* missing;
    if (!gl) {
        rr__set_error("rr_shader_init: NULL GL table");
        return RR_ERR_INVALID;
    }
    if (gl->struct_size != (uint32_t)sizeof(rr_gl_api)) {
        rr__set_error("rr_shader_init: bad rr_gl_api.struct_size %u (want %u)",
                      (unsigned)gl->struct_size, (unsigned)sizeof(rr_gl_api));
        return RR_ERR_INVALID;
    }
    if ((uint32_t)dialect != (uint32_t)RR_SHADER_GLSL120 &&
        (uint32_t)dialect != (uint32_t)RR_SHADER_ES100) {
        rr__set_error("rr_shader_init: unsupported dialect %d", (int)dialect);
        return RR_ERR_INVALID;
    }
    if (g_initialized) {
        rr__set_error("rr_shader_init: shader runtime already initialized");
        return RR_ERR_STATE;
    }
    missing = missing_gl_fn(gl);
    if (missing) {
        rr__set_error("rr_shader_init: rr_gl_api.%s is NULL", missing);
        return RR_ERR_INVALID;
    }
    g_gl = *gl;
    memset(g_programs, 0, sizeof(g_programs));
    g_dialect = (uint32_t)dialect;
    g_current_program = RR_GL_NO_PROGRAM;
    g_initialized = 1;
    rr__clear_error();
    return RR_OK;
}

void rr_shader_shutdown(void) {
    uint32_t i;
    if (!g_initialized) return;
    if (g_current_program != RR_GL_NO_PROGRAM) {
        g_gl.use_program(RR_GL_NO_PROGRAM);
        g_current_program = RR_GL_NO_PROGRAM;
    }
    for (i = 0; i < RR_SHADER_CACHE_CAPACITY; i++) {
        if (g_programs[i].used && g_programs[i].gl_program != RR_GL_NO_PROGRAM) {
            g_gl.delete_program(g_programs[i].gl_program);
        }
    }
    memset(g_programs, 0, sizeof(g_programs));
    g_initialized = 0;
    rr__clear_error();
}

int rr_shader_is_initialized(void) {
    return g_initialized;
}

int rr_shader_find_program(const char* name) {
    uint32_t i;
    if (!name) return -1;
    for (i = 0; i < RR_SHADER_CATALOG_PROGRAM_COUNT; i++) {
        if (str_eq(name, rr_shader_catalog_programs[i].name)) {
            return (int)i;
        }
    }
    return -1;
}

int rr_shader_find_variant(int program_index, const char* variant_id) {
    const rr_shader_catalog_program* prog;
    uint32_t i;
    if (!variant_id) return -1;
    if (program_index < 0 ||
        (uint32_t)program_index >= RR_SHADER_CATALOG_PROGRAM_COUNT) {
        return -1;
    }
    prog = &rr_shader_catalog_programs[(uint32_t)program_index];
    for (i = 0; i < prog->variant_count; i++) {
        uint32_t vi = prog->variant_first + i;
        if (vi >= RR_SHADER_CATALOG_VARIANT_COUNT) break;
        if (str_eq(variant_id, rr_shader_catalog_variants[vi].variant)) {
            return (int)vi;
        }
    }
    return -1;
}

int rr_shader_find_variant_by_name(const char* variant_name) {
    uint32_t i;
    if (!variant_name) return -1;
    for (i = 0; i < RR_SHADER_CATALOG_VARIANT_COUNT; i++) {
        if (str_eq(variant_name, rr_shader_catalog_variants[i].name)) {
            return (int)i;
        }
    }
    return -1;
}

int rr_shader_material_variant(uint32_t material_class, uint32_t flags) {
    uint32_t i;
    if (material_class > (uint32_t)RR_MAT_DECAL) return -1;
    for (i = 0; i < RR_SHADER_CATALOG_BINDING_COUNT; i++) {
        const rr_shader_catalog_binding* b = &rr_shader_catalog_bindings[i];
        if (b->material_class != material_class) continue;
        if ((flags & b->flags_mask) == b->flags_value) {
            if (b->variant_index < RR_SHADER_CATALOG_VARIANT_COUNT) {
                return (int)b->variant_index;
            }
            return -1;
        }
    }
    return -1;
}

rr_status rr_shader_split_blob(const rr_shader_catalog_blob* blob,
                               const rr_shader_catalog_dialect* dialect,
                               rr_shader_split* out) {
    const char* src;
    const char* prefix;
    uint32_t n;
    uint32_t plen;
    uint32_t marker_pos = RR_SHADER_UNSET;
    uint32_t i;
    uint32_t fs_start;

    if (!blob || !dialect || !out) {
        rr__set_error("rr_shader_split_blob: NULL argument");
        return RR_ERR_INVALID;
    }
    src = blob->source;
    prefix = dialect->prefix;
    n = blob->length;
    plen = dialect->prefix_length;
    if (!src || !prefix || plen == 0u || n <= plen) {
        rr__set_error("rr_shader_split_blob: invalid catalog blob/prefix");
        return RR_ERR_FORMAT;
    }
    if (memcmp(src, prefix, (size_t)plen) != 0) {
        rr__set_error("rr_shader_split_blob: blob does not start with %s prefix",
                      dialect->id ? dialect->id : "dialect");
        return RR_ERR_FORMAT;
    }
    for (i = plen; i + RR_SHADER_MARKER_LEN <= n; i++) {
        if (memcmp(src + i, RR_SHADER_MARKER, (size_t)RR_SHADER_MARKER_LEN) == 0) {
            if (marker_pos != RR_SHADER_UNSET) {
                rr__set_error("rr_shader_split_blob: multiple stage markers");
                return RR_ERR_FORMAT;
            }
            marker_pos = i;
            i += RR_SHADER_MARKER_LEN - 1u;
        }
    }
    if (marker_pos == RR_SHADER_UNSET) {
        rr__set_error("rr_shader_split_blob: missing '%s' marker", RR_SHADER_MARKER);
        return RR_ERR_FORMAT;
    }
    if (!has_non_space(src + plen, marker_pos - plen)) {
        rr__set_error("rr_shader_split_blob: empty vertex stage");
        return RR_ERR_FORMAT;
    }
    fs_start = marker_pos + RR_SHADER_MARKER_LEN;
    while (fs_start < n && src[fs_start] != '\n') fs_start++;
    if (fs_start < n && src[fs_start] == '\n') fs_start++;
    if (!has_non_space(src + fs_start, n - fs_start)) {
        rr__set_error("rr_shader_split_blob: empty fragment stage");
        return RR_ERR_FORMAT;
    }
    out->vs.data = src;
    out->vs.length = marker_pos;
    out->fs_prefix.data = prefix;
    out->fs_prefix.length = plen;
    out->fs_body.data = src + fs_start;
    out->fs_body.length = n - fs_start;
    return RR_OK;
}

static void read_shader_log(rr_gl_uint shader, char* buf, uint32_t cap) {
    rr_gl_int len = 0;
    rr_gl_sizei got = 0;
    rr_gl_sizei want;
    if (cap == 0u) return;
    buf[0] = '\0';
    g_gl.get_shader_iv(shader, RR_GL_INFO_LOG_LENGTH, &len);
    if (len <= 0) return;
    want = (rr_gl_sizei)cap;
    if ((rr_gl_int)want > len) want = (rr_gl_sizei)len;
    g_gl.get_shader_info_log(shader, want, &got, buf);
    buf[cap - 1u] = '\0';
}

static void read_program_log(rr_gl_uint program, char* buf, uint32_t cap) {
    rr_gl_int len = 0;
    rr_gl_sizei got = 0;
    rr_gl_sizei want;
    if (cap == 0u) return;
    buf[0] = '\0';
    g_gl.get_program_iv(program, RR_GL_INFO_LOG_LENGTH, &len);
    if (len <= 0) return;
    want = (rr_gl_sizei)cap;
    if ((rr_gl_int)want > len) want = (rr_gl_sizei)len;
    g_gl.get_program_info_log(program, want, &got, buf);
    buf[cap - 1u] = '\0';
}

static rr_status compile_stage(rr_gl_enum type, const char* stage_name,
                               const char* variant_name,
                               const rr_gl_char* const* parts,
                               const rr_gl_int* lengths, rr_gl_int count,
                               rr_gl_uint* out_shader) {
    rr_gl_uint shader;
    rr_gl_int compiled = RR_GL_FALSE;
    char log_buf[RR_SHADER_LOG_CAP];
    const char* dialect_id =
        rr_shader_catalog_dialects[g_dialect].id
            ? rr_shader_catalog_dialects[g_dialect].id
            : "?";

    shader = g_gl.create_shader(type);
    if (shader == 0u) {
        rr__set_error("rr_shader: create_shader failed (%s stage, %s/%s)",
                      stage_name, variant_name, dialect_id);
        return RR_ERR_GL;
    }
    g_gl.shader_source(shader, count, parts, lengths);
    g_gl.compile_shader(shader);
    g_gl.get_shader_iv(shader, RR_GL_COMPILE_STATUS, &compiled);
    if (compiled != (rr_gl_int)RR_GL_TRUE) {
        read_shader_log(shader, log_buf, sizeof(log_buf));
        g_gl.delete_shader(shader);
        rr__set_error("rr_shader: %s compile failed (%s/%s): %s",
                      stage_name, variant_name, dialect_id, log_buf);
        return RR_ERR_GL;
    }
    *out_shader = shader;
    return RR_OK;
}

static rr_status compile_variant(uint32_t variant_index,
                                 struct rr_shader_program* slot) {
    const rr_shader_catalog_variant* variant =
        &rr_shader_catalog_variants[variant_index];
    const rr_shader_catalog_dialect* dialect =
        &rr_shader_catalog_dialects[g_dialect];
    const char* variant_name = variant->name ? variant->name : "?";
    rr_shader_split split;
    rr_status st;
    rr_gl_uint vs = 0u;
    rr_gl_uint fs = 0u;
    rr_gl_uint program = 0u;
    rr_gl_int linked = RR_GL_FALSE;
    rr_gl_int vs_len;
    const rr_gl_char* fs_parts[2];
    rr_gl_int fs_lengths[2];
    char log_buf[RR_SHADER_LOG_CAP];
    const char* dialect_id = dialect->id ? dialect->id : "?";
    uint32_t i;

    memset(&split, 0, sizeof(split));
    st = rr_shader_split_blob(&variant->blobs[g_dialect], dialect, &split);
    if (st != RR_OK) return st;

    vs_len = (rr_gl_int)split.vs.length;
    st = compile_stage(RR_GL_VERTEX_SHADER, "vertex", variant_name,
                       &split.vs.data, &vs_len, 1, &vs);
    if (st != RR_OK) return st;

    fs_parts[0] = split.fs_prefix.data;
    fs_parts[1] = split.fs_body.data;
    fs_lengths[0] = (rr_gl_int)split.fs_prefix.length;
    fs_lengths[1] = (rr_gl_int)split.fs_body.length;
    st = compile_stage(RR_GL_FRAGMENT_SHADER, "fragment", variant_name,
                       fs_parts, fs_lengths, 2, &fs);
    if (st != RR_OK) {
        g_gl.delete_shader(vs);
        return st;
    }

    program = g_gl.create_program();
    if (program == 0u) {
        g_gl.delete_shader(vs);
        g_gl.delete_shader(fs);
        rr__set_error("rr_shader: create_program failed (%s/%s)",
                      variant_name, dialect_id);
        return RR_ERR_GL;
    }
    g_gl.attach_shader(program, vs);
    g_gl.attach_shader(program, fs);
    for (i = 0; i < RR_SHADER_ATTRIB_COUNT; i++) {
        g_gl.bind_attrib_location(program, i, k_attrib_names[i]);
    }
    for (i = 0; i < RR_SHADER_ATTRIB_ALIAS_COUNT; i++) {
        g_gl.bind_attrib_location(program, k_attrib_aliases[i].index,
                                  k_attrib_aliases[i].name);
    }
    g_gl.link_program(program);
    g_gl.get_program_iv(program, RR_GL_LINK_STATUS, &linked);
    if (linked != (rr_gl_int)RR_GL_TRUE) {
        read_program_log(program, log_buf, sizeof(log_buf));
        g_gl.delete_shader(vs);
        g_gl.delete_shader(fs);
        g_gl.delete_program(program);
        rr__set_error("rr_shader: link failed (%s/%s): %s",
                      variant_name, dialect_id, log_buf);
        return RR_ERR_GL;
    }
    /* Shaders are attached and linked; deleting them immediately marks them
     * for deletion with the program and leaves no dangling shader objects. */
    g_gl.delete_shader(vs);
    g_gl.delete_shader(fs);

    memset(slot, 0, sizeof(*slot));
    slot->used = 1u;
    slot->dialect = (uint8_t)g_dialect;
    slot->variant_index = (int32_t)variant_index;
    slot->gl_program = program;
    slot->uniform_queried = 0u;
    for (i = 0; i < (uint32_t)RR_UNIFORM_COUNT; i++) {
        slot->uniform_loc[i] = -1;
    }
    return RR_OK;
}

static rr_status get_or_compile(int variant_index,
                                struct rr_shader_program** out) {
    struct rr_shader_program* free_slot = NULL;
    uint32_t i;
    rr_status st;

    if (!g_initialized) {
        rr__set_error("rr_shader: runtime is not initialized");
        return RR_ERR_STATE;
    }
    if (variant_index < 0 ||
        (uint32_t)variant_index >= RR_SHADER_CATALOG_VARIANT_COUNT) {
        rr__set_error("rr_shader: unknown variant index %d", variant_index);
        return RR_ERR_INVALID;
    }
    for (i = 0; i < RR_SHADER_CACHE_CAPACITY; i++) {
        if (g_programs[i].used &&
            g_programs[i].variant_index == variant_index &&
            (uint32_t)g_programs[i].dialect == g_dialect) {
            if (out) *out = &g_programs[i];
            return RR_OK;
        }
        if (!g_programs[i].used && !free_slot) {
            free_slot = &g_programs[i];
        }
    }
    if (!free_slot) {
        rr__set_error("rr_shader: program cache full (%u entries)",
                      (unsigned)RR_SHADER_CACHE_CAPACITY);
        return RR_ERR_BUDGET;
    }
    st = compile_variant((uint32_t)variant_index, free_slot);
    if (st != RR_OK) return st;
    if (out) *out = free_slot;
    return RR_OK;
}

rr_status rr_shader_get(int variant_index, rr_shader_program** out) {
    if (out) *out = NULL;
    return get_or_compile(variant_index, out);
}

rr_status rr_shader_use(int variant_index, rr_shader_program** out) {
    struct rr_shader_program* prog = NULL;
    rr_status st;
    if (out) *out = NULL;
    st = get_or_compile(variant_index, &prog);
    if (st != RR_OK) return st;
    g_gl.use_program(prog->gl_program);
    g_current_program = prog->gl_program;
    if (out) *out = prog;
    return RR_OK;
}

rr_status rr_shader_use_material(uint32_t material_class, uint32_t flags,
                                 rr_shader_program** out) {
    int variant_index;
    if (out) *out = NULL;
    if (!g_initialized) {
        rr__set_error("rr_shader: runtime is not initialized");
        return RR_ERR_STATE;
    }
    if (material_class > (uint32_t)RR_MAT_DECAL) {
        rr__set_error("rr_shader: unknown material class %u (flags 0x%08x)",
                      (unsigned)material_class, (unsigned)flags);
        return RR_ERR_INVALID;
    }
    variant_index = rr_shader_material_variant(material_class, flags);
    if (variant_index < 0) {
        rr__set_error("rr_shader: no variant for material class %u flags 0x%08x",
                      (unsigned)material_class, (unsigned)flags);
        return RR_ERR_INVALID;
    }
    return rr_shader_use(variant_index, out);
}

rr_status rr_shader_use_named(const char* program, const char* variant,
                              rr_shader_program** out) {
    int program_index;
    int variant_index;
    if (out) *out = NULL;
    if (!g_initialized) {
        rr__set_error("rr_shader: runtime is not initialized");
        return RR_ERR_STATE;
    }
    if (!program) {
        rr__set_error("rr_shader_use_named: NULL program name");
        return RR_ERR_INVALID;
    }
    program_index = rr_shader_find_program(program);
    if (program_index < 0) {
        rr__set_error("rr_shader_use_named: unknown program '%s'", program);
        return RR_ERR_INVALID;
    }
    if (!variant) {
        const rr_shader_catalog_program* p =
            &rr_shader_catalog_programs[(uint32_t)program_index];
        variant_index = (int)p->variant_first;
    } else {
        variant_index = rr_shader_find_variant(program_index, variant);
    }
    if (variant_index < 0) {
        rr__set_error("rr_shader_use_named: unknown variant '%s' of '%s'",
                      variant ? variant : "(first)", program);
        return RR_ERR_INVALID;
    }
    return rr_shader_use(variant_index, out);
}

static int program_slot_valid(const rr_shader_program* prog) {
    uintptr_t base = (uintptr_t)&g_programs[0];
    uintptr_t addr = (uintptr_t)prog;
    uintptr_t end = base + sizeof(g_programs);
    if (addr < base || addr >= end) return 0;
    if ((addr - base) % sizeof(struct rr_shader_program) != 0u) return 0;
    return prog->used != 0u;
}

rr_status rr_shader_uniform_loc(rr_shader_program* prog,
                                rr_shader_uniform which, int* out_loc) {
    uint32_t idx;
    int loc;
    uint64_t bit;
    if (!g_initialized) {
        rr__set_error("rr_shader: runtime is not initialized");
        return RR_ERR_STATE;
    }
    if (!prog || !program_slot_valid(prog)) {
        rr__set_error("rr_shader_uniform_loc: invalid program handle");
        return RR_ERR_INVALID;
    }
    if ((uint32_t)which >= (uint32_t)RR_UNIFORM_COUNT) {
        rr__set_error("rr_shader_uniform_loc: invalid uniform id %d",
                      (int)which);
        return RR_ERR_INVALID;
    }
    idx = (uint32_t)which;
    bit = (uint64_t)1u << idx;
    if ((prog->uniform_queried & bit) == 0u) {
        loc = (int)g_gl.get_uniform_location(prog->gl_program,
                                             k_uniform_names[idx]);
        prog->uniform_loc[idx] = (int32_t)loc;
        prog->uniform_queried |= bit;
    }
    if (out_loc) *out_loc = (int)prog->uniform_loc[idx];
    return RR_OK;
}

uint32_t rr_shader_program_gl(const rr_shader_program* prog) {
    if (!prog || !program_slot_valid(prog)) return 0u;
    return (uint32_t)prog->gl_program;
}

const char* rr_shader_program_name(const rr_shader_program* prog) {
    if (!prog || !program_slot_valid(prog)) return NULL;
    if (prog->variant_index < 0 ||
        (uint32_t)prog->variant_index >= RR_SHADER_CATALOG_VARIANT_COUNT) {
        return NULL;
    }
    return rr_shader_catalog_variants[(uint32_t)prog->variant_index].name;
}
