/* test_rr_shader.c - mock-GL unit test for the render_retro shader runtime (T-023).
 *
 * No OpenGL library/headers are used: a mock rr_gl_api table records the call
 * sequence, validates handles and exposes injectable compile/link failures.
 * Covers all 62 variants x 2 dialects (blob split, fragment prefix, non-empty
 * stages), material class/flag selection, cache reuse, error cleanup, uniform
 * location caching, shutdown cleanup and determinism.
 */
#include "rr_shader.h"

#include <stdio.h>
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

#define MOCK_MAX_SHADERS 64
#define MOCK_MAX_PROGRAMS 64
#define MOCK_MAX_EVENTS 8192
#define MOCK_SOURCE_CAP 16384
#define MOCK_LOG_CAP 128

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
    EV_GET_UNIFORM_LOCATION
};

typedef struct {
    int kind;
    int a;
    int b;
    char name[24];
} mock_event;

typedef struct {
    int alive;
    int type;
    int compiled;
    char log[MOCK_LOG_CAP];
} mock_shader;

typedef struct {
    int alive;
    int linked;
    int attached;
    char log[MOCK_LOG_CAP];
} mock_program;

static mock_shader mock_shaders[MOCK_MAX_SHADERS];
static mock_program mock_programs[MOCK_MAX_PROGRAMS];
static mock_event mock_events[MOCK_MAX_EVENTS];
static int mock_event_count;
static char mock_last_source[2][MOCK_SOURCE_CAP];
static int mock_last_source_len[2];
static int mock_live_shaders;
static int mock_live_programs;
static int mock_current_program;
static int mock_protocol_errors;
static int mock_compile_calls;
static int mock_link_calls;
static int mock_create_shader_calls;
static int mock_delete_shader_calls;
static int mock_create_program_calls;
static int mock_delete_program_calls;
static int mock_uniform_calls;
static int mock_use_calls;
static int mock_fail_compile_countdown;
static int mock_fail_link_count;

static void push_event(int kind, int a, int b, const char* name) {
    mock_event* ev;
    if (mock_event_count >= MOCK_MAX_EVENTS) {
        mock_protocol_errors++;
        return;
    }
    ev = &mock_events[mock_event_count++];
    ev->kind = kind;
    ev->a = a;
    ev->b = b;
    ev->name[0] = '\0';
    if (name) {
        size_t n = strlen(name);
        if (n >= sizeof(ev->name)) n = sizeof(ev->name) - 1u;
        memcpy(ev->name, name, n);
        ev->name[n] = '\0';
    }
}

static void reset_mock(void) {
    memset(mock_shaders, 0, sizeof(mock_shaders));
    memset(mock_programs, 0, sizeof(mock_programs));
    memset(mock_events, 0, sizeof(mock_events));
    memset(mock_last_source, 0, sizeof(mock_last_source));
    memset(mock_last_source_len, 0, sizeof(mock_last_source_len));
    mock_event_count = 0;
    mock_live_shaders = 0;
    mock_live_programs = 0;
    mock_current_program = 0;
    mock_protocol_errors = 0;
    mock_compile_calls = 0;
    mock_link_calls = 0;
    mock_create_shader_calls = 0;
    mock_delete_shader_calls = 0;
    mock_create_program_calls = 0;
    mock_delete_program_calls = 0;
    mock_uniform_calls = 0;
    mock_use_calls = 0;
    mock_fail_compile_countdown = 0;
    mock_fail_link_count = 0;
}

static mock_shader* shader_by_id(rr_gl_uint id, int* slot_out) {
    if (id == 0u || id > MOCK_MAX_SHADERS) return NULL;
    if (!mock_shaders[id - 1u].alive) return NULL;
    if (slot_out) *slot_out = (int)(id - 1u);
    return &mock_shaders[id - 1u];
}

static mock_program* program_by_id(rr_gl_uint id) {
    if (id == 0u || id > MOCK_MAX_PROGRAMS) return NULL;
    if (!mock_programs[id - 1u].alive) return NULL;
    return &mock_programs[id - 1u];
}

static rr_gl_uint mock_create_shader(rr_gl_enum type) {
    int i;
    rr_gl_uint id = 0u;
    mock_create_shader_calls++;
    for (i = 0; i < MOCK_MAX_SHADERS; i++) {
        if (!mock_shaders[i].alive) {
            memset(&mock_shaders[i], 0, sizeof(mock_shaders[i]));
            mock_shaders[i].alive = 1;
            mock_shaders[i].type = (int)type;
            id = (rr_gl_uint)(i + 1);
            mock_live_shaders++;
            break;
        }
    }
    push_event(EV_CREATE_SHADER, (int)type, (int)id, NULL);
    return id;
}

static void mock_shader_source(rr_gl_uint shader, rr_gl_sizei count,
                               const rr_gl_char* const* string,
                               const rr_gl_int* length) {
    mock_shader* sh = shader_by_id(shader, NULL);
    int type_idx;
    int pos = 0;
    rr_gl_sizei i;
    push_event(EV_SHADER_SOURCE, (int)shader, (int)count, NULL);
    if (!sh || !string) {
        mock_protocol_errors++;
        return;
    }
    type_idx = (sh->type == (int)RR_GL_VERTEX_SHADER) ? 0 : 1;
    for (i = 0; i < count; i++) {
        rr_gl_int len;
        const char* part = string[i];
        if (!part) {
            mock_protocol_errors++;
            continue;
        }
        len = length ? length[i] : (rr_gl_int)strlen(part);
        if (len < 0) {
            mock_protocol_errors++;
            continue;
        }
        if (pos + len >= MOCK_SOURCE_CAP) {
            mock_protocol_errors++;
            break;
        }
        memcpy(mock_last_source[type_idx] + pos, part, (size_t)len);
        pos += len;
    }
    mock_last_source[type_idx][pos] = '\0';
    mock_last_source_len[type_idx] = pos;
}

static void mock_compile_shader(rr_gl_uint shader) {
    mock_shader* sh = shader_by_id(shader, NULL);
    int fail = 0;
    mock_compile_calls++;
    push_event(EV_COMPILE_SHADER, (int)shader, 0, NULL);
    if (!sh) {
        mock_protocol_errors++;
        return;
    }
    if (mock_fail_compile_countdown > 0) {
        mock_fail_compile_countdown--;
        if (mock_fail_compile_countdown == 0) fail = 1;
    }
    if (fail) {
        sh->compiled = 0;
        strcpy(sh->log, "mock compile error: bad shader");
    } else {
        sh->compiled = 1;
        sh->log[0] = '\0';
    }
}

static void mock_get_shader_iv(rr_gl_uint shader, rr_gl_enum pname,
                               rr_gl_int* params) {
    mock_shader* sh = shader_by_id(shader, NULL);
    push_event(EV_GET_SHADER_IV, (int)shader, (int)pname, NULL);
    if (!params) {
        mock_protocol_errors++;
        return;
    }
    if (!sh) {
        mock_protocol_errors++;
        *params = 0;
        return;
    }
    if (pname == RR_GL_COMPILE_STATUS) {
        *params = sh->compiled ? (rr_gl_int)RR_GL_TRUE : (rr_gl_int)RR_GL_FALSE;
    } else if (pname == RR_GL_INFO_LOG_LENGTH) {
        *params = (rr_gl_int)(strlen(sh->log) + 1u);
    } else {
        *params = 0;
    }
}

static void mock_get_shader_info_log(rr_gl_uint shader, rr_gl_sizei buf_size,
                                     rr_gl_sizei* length, rr_gl_char* info_log) {
    mock_shader* sh = shader_by_id(shader, NULL);
    size_t n;
    rr_gl_sizei copied = 0;
    push_event(EV_GET_SHADER_INFO_LOG, (int)shader, (int)buf_size, NULL);
    if (!sh) {
        mock_protocol_errors++;
        return;
    }
    n = strlen(sh->log);
    if (info_log && buf_size > 0) {
        copied = (n < (size_t)(buf_size - 1)) ? (rr_gl_sizei)n
                                              : (rr_gl_sizei)(buf_size - 1);
        memcpy(info_log, sh->log, (size_t)copied);
        info_log[copied] = '\0';
    }
    if (length) *length = copied;
}

static void mock_delete_shader(rr_gl_uint shader) {
    mock_shader* sh = shader_by_id(shader, NULL);
    mock_delete_shader_calls++;
    push_event(EV_DELETE_SHADER, (int)shader, 0, NULL);
    if (!sh) {
        mock_protocol_errors++;
        return;
    }
    sh->alive = 0;
    mock_live_shaders--;
}

static rr_gl_uint mock_create_program(void) {
    int i;
    rr_gl_uint id = 0u;
    mock_create_program_calls++;
    for (i = 0; i < MOCK_MAX_PROGRAMS; i++) {
        if (!mock_programs[i].alive) {
            memset(&mock_programs[i], 0, sizeof(mock_programs[i]));
            mock_programs[i].alive = 1;
            id = (rr_gl_uint)(i + 1);
            mock_live_programs++;
            break;
        }
    }
    push_event(EV_CREATE_PROGRAM, 0, (int)id, NULL);
    return id;
}

static void mock_attach_shader(rr_gl_uint program, rr_gl_uint shader) {
    mock_program* pr = program_by_id(program);
    push_event(EV_ATTACH_SHADER, (int)program, (int)shader, NULL);
    if (!pr || !shader_by_id(shader, NULL)) {
        mock_protocol_errors++;
        return;
    }
    pr->attached++;
}

static void mock_bind_attrib_location(rr_gl_uint program, rr_gl_uint index,
                                      const rr_gl_char* name) {
    push_event(EV_BIND_ATTRIB, (int)program, (int)index, name);
    if (!program_by_id(program)) {
        mock_protocol_errors++;
        return;
    }
    if (index >= 8u) mock_protocol_errors++;
}

static void mock_link_program(rr_gl_uint program) {
    mock_program* pr = program_by_id(program);
    mock_link_calls++;
    push_event(EV_LINK_PROGRAM, (int)program, 0, NULL);
    if (!pr) {
        mock_protocol_errors++;
        return;
    }
    if (pr->attached != 2) {
        mock_protocol_errors++;
        pr->linked = 0;
        strcpy(pr->log, "mock link error: wrong shader count");
        return;
    }
    if (mock_fail_link_count > 0) {
        mock_fail_link_count--;
        pr->linked = 0;
        strcpy(pr->log, "mock link error: incompatible interfaces");
        return;
    }
    pr->linked = 1;
    pr->log[0] = '\0';
}

static void mock_get_program_iv(rr_gl_uint program, rr_gl_enum pname,
                                rr_gl_int* params) {
    mock_program* pr = program_by_id(program);
    push_event(EV_GET_PROGRAM_IV, (int)program, (int)pname, NULL);
    if (!params) {
        mock_protocol_errors++;
        return;
    }
    if (!pr) {
        mock_protocol_errors++;
        *params = 0;
        return;
    }
    if (pname == RR_GL_LINK_STATUS) {
        *params = pr->linked ? (rr_gl_int)RR_GL_TRUE : (rr_gl_int)RR_GL_FALSE;
    } else if (pname == RR_GL_INFO_LOG_LENGTH) {
        *params = (rr_gl_int)(strlen(pr->log) + 1u);
    } else {
        *params = 0;
    }
}

static void mock_get_program_info_log(rr_gl_uint program, rr_gl_sizei buf_size,
                                      rr_gl_sizei* length, rr_gl_char* info_log) {
    mock_program* pr = program_by_id(program);
    size_t n;
    rr_gl_sizei copied = 0;
    push_event(EV_GET_PROGRAM_INFO_LOG, (int)program, (int)buf_size, NULL);
    if (!pr) {
        mock_protocol_errors++;
        return;
    }
    n = strlen(pr->log);
    if (info_log && buf_size > 0) {
        copied = (n < (size_t)(buf_size - 1)) ? (rr_gl_sizei)n
                                              : (rr_gl_sizei)(buf_size - 1);
        memcpy(info_log, pr->log, (size_t)copied);
        info_log[copied] = '\0';
    }
    if (length) *length = copied;
}

static void mock_use_program(rr_gl_uint program) {
    mock_use_calls++;
    push_event(EV_USE_PROGRAM, (int)program, 0, NULL);
    if (program != 0u && !program_by_id(program)) {
        mock_protocol_errors++;
        return;
    }
    mock_current_program = (int)program;
}

static void mock_delete_program(rr_gl_uint program) {
    mock_program* pr = program_by_id(program);
    mock_delete_program_calls++;
    push_event(EV_DELETE_PROGRAM, (int)program, 0, NULL);
    if (!pr) {
        mock_protocol_errors++;
        return;
    }
    if (mock_current_program == (int)program) mock_current_program = 0;
    pr->alive = 0;
    mock_live_programs--;
}

static rr_gl_int mock_get_uniform_location(rr_gl_uint program,
                                           const rr_gl_char* name) {
    mock_uniform_calls++;
    push_event(EV_GET_UNIFORM_LOCATION, (int)program, 0, name);
    if (!program_by_id(program) || !name) {
        mock_protocol_errors++;
        return -1;
    }
    if (strcmp(name, "u_detail") == 0) return -1;
    return 100 + mock_uniform_calls;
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
    return gl;
}

static int test_has_code(const char* data, uint32_t length) {
    uint32_t i;
    for (i = 0; i < length; i++) {
        char c = data[i];
        if (c != ' ' && c != '\t' && c != '\r' && c != '\n') return 1;
    }
    return 0;
}

static int code_contains(const char* data, uint32_t length, const char* needle) {
    size_t nlen = strlen(needle);
    uint32_t i;
    if (nlen == 0u || nlen > length) return 0;
    for (i = 0; i + nlen <= length; i++) {
        if (memcmp(data + i, needle, nlen) == 0) return 1;
    }
    return 0;
}

static int count_marker(const char* data, uint32_t length) {
    static const char marker[] = "//#stage fragment";
    size_t mlen = sizeof(marker) - 1u;
    uint32_t i;
    int count = 0;
    for (i = 0; i + mlen <= length; i++) {
        if (memcmp(data + i, marker, mlen) == 0) {
            count++;
            i += (uint32_t)(mlen - 1u);
        }
    }
    return count;
}

static uint32_t test_fnv1a(const char* data, uint32_t length) {
    uint32_t h = 2166136261u;
    uint32_t i;
    for (i = 0; i < length; i++) {
        h ^= (uint32_t)(unsigned char)data[i];
        h *= 16777619u;
    }
    return h;
}

static int variant_of(const char* program, const char* variant) {
    int p = rr_shader_find_program(program);
    if (p < 0) return -1;
    return rr_shader_find_variant(p, variant);
}

static void expect_material(uint32_t cls, uint32_t flags, const char* expected) {
    int vi = rr_shader_material_variant(cls, flags);
    char msg[160];
    int ok = vi >= 0 &&
             vi < (int)RR_SHADER_CATALOG_VARIANT_COUNT &&
             strcmp(rr_shader_catalog_variants[vi].name, expected) == 0;
    if (!ok) {
        snprintf(msg, sizeof(msg), "material class %u flags 0x%x -> %s",
                 (unsigned)cls, (unsigned)flags, expected);
        CHECK(0, msg);
    } else {
        CHECK(1, "material binding");
    }
}

static void test_catalog_and_split(void) {
    static const char* expected_programs[14] = {
        "world_lightmap", "prop_vertexlit", "alpha_test", "sky",
        "sprite_gate", "particle", "decal", "osd_glyph", "ui_quad",
        "post_optics", "post_vtx", "post_grade", "post_final",
        "debug_line"
    };
    int blob_count = 0;
    uint32_t i, d;
    uint32_t total_len = 0;

    CHECK(RR_SHADER_CATALOG_FORMAT_VERSION == 1u, "catalog format_version 1");
    CHECK(RR_SHADER_CATALOG_PROGRAM_COUNT == 14u, "catalog 14 programs");
    CHECK(RR_SHADER_CATALOG_VARIANT_COUNT == 62u, "catalog 62 variants");
    CHECK(RR_SHADER_CATALOG_DIALECT_COUNT == 2u, "catalog 2 dialects");
    CHECK(RR_SHADER_CATALOG_BLOB_COUNT == 124u, "catalog 124 blobs");
    CHECK(RR_SHADER_CATALOG_BINDING_COUNT == 18u, "catalog 18 material bindings");
    CHECK(sizeof(rr_shader_catalog_programs) / sizeof(rr_shader_catalog_programs[0]) == 14u,
          "program table has 14 entries");
    CHECK(sizeof(rr_shader_catalog_variants) / sizeof(rr_shader_catalog_variants[0]) == 62u,
          "variant table has 62 entries");
    CHECK(sizeof(rr_shader_catalog_dialects) / sizeof(rr_shader_catalog_dialects[0]) == 2u,
          "dialect table has 2 entries");
    CHECK(sizeof(rr_shader_catalog_bindings) / sizeof(rr_shader_catalog_bindings[0]) == 18u,
          "binding table has 18 entries");

    for (i = 0; i < 14u; i++) {
        CHECK(strcmp(rr_shader_catalog_programs[i].name, expected_programs[i]) == 0,
              "catalog program order/name");
        CHECK(rr_shader_catalog_programs[i].variant_count > 0u,
              "program has variants");
        CHECK(rr_shader_find_program(expected_programs[i]) == (int)i,
              "rr_shader_find_program matches catalog order");
    }
    CHECK(rr_shader_find_program("nope") == -1, "unknown program -> -1");
    CHECK(rr_shader_find_program(NULL) == -1, "NULL program -> -1");

    for (d = 0; d < 2u; d++) {
        const rr_shader_catalog_dialect* dia = &rr_shader_catalog_dialects[d];
        CHECK(dia->prefix != NULL && dia->prefix_length > 0u, "dialect prefix present");
        CHECK(dia->prefix_length == (uint32_t)strlen(dia->prefix),
              "dialect prefix_length matches NUL-terminated prefix");
        CHECK(dia->index == d, "dialect index matches table order");
        CHECK(strcmp(dia->id, d == 0u ? "glsl120" : "es100") == 0,
              "dialect id order");
        if (d == 0u) {
            CHECK(strncmp(dia->prefix, "#version 120\n#define MT_DESKTOP 1\n",
                          (size_t)dia->prefix_length) == 0,
                  "desktop prefix");
        } else {
            CHECK(strncmp(dia->prefix, "#version 100\n#define MT_WEBGL 1\n",
                          strlen("#version 100\n#define MT_WEBGL 1\n")) == 0,
                  "web prefix starts with #version 100");
            CHECK(code_contains(dia->prefix, dia->prefix_length,
                                "precision mediump int;"),
                  "web prefix has precision block");
        }
    }

    for (i = 0; i < RR_SHADER_CATALOG_VARIANT_COUNT; i++) {
        const rr_shader_catalog_variant* v = &rr_shader_catalog_variants[i];
        const rr_shader_catalog_program* p;
        CHECK(v->name && v->program && v->variant && v->defines,
              "variant metadata non-NULL");
        CHECK(v->program_index < RR_SHADER_CATALOG_PROGRAM_COUNT,
              "variant program_index in range");
        p = &rr_shader_catalog_programs[v->program_index];
        CHECK(v->variant_index < p->variant_count,
              "variant_index in program range");
        CHECK(strcmp(p->name, v->program) == 0, "variant program name matches");
        CHECK(rr_shader_find_variant((int)v->program_index, v->variant) == (int)i,
              "find_variant resolves catalog entry");
        CHECK(rr_shader_find_variant_by_name(v->name) == (int)i,
              "find_variant_by_name resolves catalog entry");
        CHECK((v->defines[0] == '\0') == (v->define_mask == 0u),
              "define_mask empty iff defines string empty");
        for (d = 0; d < 2u; d++) {
            const rr_shader_catalog_blob* blob = &v->blobs[d];
            const rr_shader_catalog_dialect* dia = &rr_shader_catalog_dialects[d];
            rr_shader_split split;
            rr_status st;
            uint32_t marker_count;
            blob_count++;
            CHECK(blob->source != NULL && blob->length > dia->prefix_length,
                  "blob exists and longer than prefix");
            if (!blob->source) continue;
            CHECK(strlen(blob->source) == (size_t)blob->length,
                  "blob is NUL-terminated at length");
            CHECK(blob->hash != NULL && strlen(blob->hash) == 16u,
                  "blob hash is 16 hex digits");
            total_len += blob->length;
            marker_count = (uint32_t)count_marker(blob->source, blob->length);
            CHECK(marker_count == 1u, "blob has exactly one stage marker");
            memset(&split, 0, sizeof(split));
            st = rr_shader_split_blob(blob, dia, &split);
            CHECK(st == RR_OK, "split_blob succeeds");
            if (st != RR_OK) continue;
            CHECK(split.vs.data == blob->source, "VS starts at blob start");
            CHECK(memcmp(split.vs.data, dia->prefix, dia->prefix_length) == 0,
                  "VS keeps dialect prefix");
            CHECK(split.vs.length > dia->prefix_length &&
                      split.vs.length < blob->length,
                  "VS bounded and non-empty body");
            CHECK(test_has_code(split.vs.data + dia->prefix_length,
                                split.vs.length - dia->prefix_length),
                  "VS body has code");
            CHECK(count_marker(split.vs.data, split.vs.length) == 0u,
                  "VS excludes stage marker");
            CHECK(split.fs_prefix.data == dia->prefix &&
                      split.fs_prefix.length == dia->prefix_length,
                  "FS reuses dialect prefix");
            CHECK(split.fs_body.length > 0u, "FS body non-empty");
            CHECK(test_has_code(split.fs_body.data, split.fs_body.length),
                  "FS body has code");
            CHECK(count_marker(split.fs_body.data, split.fs_body.length) == 0u,
                  "FS body excludes stage marker");
            CHECK(split.fs_body.data + split.fs_body.length ==
                      blob->source + blob->length,
                  "FS body runs to blob end");
            CHECK(code_contains(split.fs_body.data, split.fs_body.length,
                                "void main"),
                  "FS body contains main");
        }
    }
    CHECK(blob_count == 124, "all 124 blobs inspected");
    CHECK(total_len > 50000u, "catalog carries full generated shader text");
}

static void test_split_errors(void) {
    const rr_shader_catalog_dialect* dia = &rr_shader_catalog_dialects[0];
    rr_shader_catalog_blob blob;
    rr_shader_split split;
    char buf[1024];
    size_t plen = dia->prefix_length;
    size_t n;

    CHECK(rr_shader_split_blob(NULL, dia, &split) == RR_ERR_INVALID,
          "split NULL blob -> invalid");
    CHECK(rr_shader_split_blob(&rr_shader_catalog_variants[0].blobs[0], NULL,
                               &split) == RR_ERR_INVALID,
          "split NULL dialect -> invalid");
    CHECK(rr_shader_split_blob(&rr_shader_catalog_variants[0].blobs[0], dia,
                               NULL) == RR_ERR_INVALID,
          "split NULL out -> invalid");

    /* missing marker */
    memcpy(buf, dia->prefix, plen);
    strcpy(buf + plen, "void main() { gl_Position = vec4(0.0); }\n");
    n = plen + strlen(buf + plen);
    blob.source = buf;
    blob.length = (uint32_t)n;
    CHECK(rr_shader_split_blob(&blob, dia, &split) == RR_ERR_FORMAT,
          "missing marker -> format error");
    CHECK(strstr(rr_last_error(), "marker") != NULL,
          "missing marker error message");

    /* empty vertex stage */
    memcpy(buf, dia->prefix, plen);
    strcpy(buf + plen, "//#stage fragment\nvoid main() {}\n");
    n = plen + strlen(buf + plen);
    blob.length = (uint32_t)n;
    CHECK(rr_shader_split_blob(&blob, dia, &split) == RR_ERR_FORMAT,
          "empty vertex -> format error");
    CHECK(strstr(rr_last_error(), "vertex") != NULL,
          "empty vertex error message");

    /* empty fragment stage */
    memcpy(buf, dia->prefix, plen);
    strcpy(buf + plen, "void main() {}\n//#stage fragment\n");
    n = plen + strlen(buf + plen);
    blob.length = (uint32_t)n;
    CHECK(rr_shader_split_blob(&blob, dia, &split) == RR_ERR_FORMAT,
          "empty fragment -> format error");
    CHECK(strstr(rr_last_error(), "fragment") != NULL,
          "empty fragment error message");

    /* double marker */
    memcpy(buf, dia->prefix, plen);
    strcpy(buf + plen,
           "void a() {}\n//#stage fragment\nvoid b() {}\n//#stage fragment\nvoid c() {}\n");
    n = plen + strlen(buf + plen);
    blob.length = (uint32_t)n;
    CHECK(rr_shader_split_blob(&blob, dia, &split) == RR_ERR_FORMAT,
          "multiple markers -> format error");
    CHECK(strstr(rr_last_error(), "multiple") != NULL,
          "multiple marker error message");

    /* prefix mismatch */
    memcpy(buf, "//wrong prefix\n", 16u);
    strcpy(buf + 16u, "void a() {}\n//#stage fragment\nvoid b() {}\n");
    blob.source = buf;
    blob.length = (uint32_t)(16u + strlen(buf + 16u));
    CHECK(rr_shader_split_blob(&blob, dia, &split) == RR_ERR_FORMAT,
          "prefix mismatch -> format error");
    CHECK(strstr(rr_last_error(), "prefix") != NULL,
          "prefix mismatch error message");
}

static void test_material_bindings(void) {
    expect_material(0, 0, "world_lightmap_base");
    expect_material(0, RR_SHADER_MATF_DETAIL, "world_lightmap_detail");
    expect_material(0, RR_SHADER_MATF_FOG_EXP2, "world_lightmap_fog_exp2");
    expect_material(0, RR_SHADER_MATF_TWO_SIDED, "world_lightmap_base");

    expect_material(1, 0, "prop_vertexlit_base");
    expect_material(1, RR_SHADER_MATF_EMISSIVE, "prop_vertexlit_emissive");
    expect_material(1, RR_SHADER_MATF_FOG_EXP2, "prop_vertexlit_fog_exp2");

    expect_material(2, 0, "alpha_test_base");
    expect_material(2, RR_SHADER_MATF_TWO_SIDED, "alpha_test_base");
    expect_material(2, RR_SHADER_MATF_WIND, "alpha_test_wind");
    expect_material(2, RR_SHADER_MATF_WIND | RR_SHADER_MATF_FOG_EXP2,
                    "alpha_test_wind_fog");
    expect_material(2, RR_SHADER_MATF_FOG_EXP2, "alpha_test_base");

    expect_material(3, 0, "prop_vertexlit_emissive");
    expect_material(3, RR_SHADER_MATF_EMISSIVE, "prop_vertexlit_emissive");

    expect_material(4, 0, "sky_base");
    expect_material(4, RR_SHADER_MATF_NO_CLOUDS, "sky_no_clouds");

    expect_material(5, 0, "sprite_gate_base");
    expect_material(5, RR_SHADER_MATF_ADDITIVE, "sprite_gate_additive");

    expect_material(6, 0, "particle_alpha");
    expect_material(6, RR_SHADER_MATF_ADDITIVE, "particle_additive");

    expect_material(7, 0, "decal_blob");
    expect_material(7, RR_SHADER_MATF_CUTOUT, "decal_cutout");

    CHECK(rr_shader_material_variant(8u, 0u) == -1, "unknown class 8 -> -1");
    CHECK(rr_shader_material_variant(0xFFFFFFFFu, 0xFFFFFFFFu) == -1,
          "unknown class 0xFFFFFFFF -> -1");

    CHECK(variant_of("osd_glyph", "base") >= 0, "named variant osd_glyph/base");
    CHECK(variant_of("post_optics", "no_ca") >= 0, "named variant post_optics/no_ca");
    CHECK(variant_of("post_optics", "motion") >= 0, "named variant post_optics/motion");
    CHECK(variant_of("post_optics", "no_ca_motion") >= 0,
          "named variant post_optics/no_ca_motion");
    CHECK(variant_of("post_optics", "contrast") >= 0 &&
          variant_of("post_optics", "presharp") >= 0 &&
          variant_of("post_optics", "contrast_presharp") >= 0,
          "named variants post_optics visibility CA");
    CHECK(variant_of("post_optics", "no_ca_contrast") >= 0 &&
          variant_of("post_optics", "no_ca_presharp") >= 0 &&
          variant_of("post_optics", "no_ca_contrast_presharp") >= 0,
          "named variants post_optics visibility no_ca");
    CHECK(variant_of("post_optics", "motion_contrast") >= 0 &&
          variant_of("post_optics", "motion_presharp") >= 0 &&
          variant_of("post_optics", "motion_contrast_presharp") >= 0,
          "named variants post_optics visibility motion");
    CHECK(variant_of("post_optics", "no_ca_motion_contrast") >= 0 &&
          variant_of("post_optics", "no_ca_motion_presharp") >= 0 &&
          variant_of("post_optics", "no_ca_motion_contrast_presharp") >= 0,
          "named variants post_optics visibility no_ca_motion");
    CHECK(variant_of("post_vtx", "clean") >= 0, "named variant post_vtx/clean");
    CHECK(variant_of("post_vtx", "vignette") >= 0,
          "named variant post_vtx/vignette");
    CHECK(variant_of("post_vtx", "vignette_interlace") >= 0,
          "named variant post_vtx/vignette_interlace");
    CHECK(variant_of("post_vtx", "vignette_interlace_agc") >= 0,
          "named variant post_vtx/vignette_interlace_agc");
    CHECK(variant_of("post_grade", "identity") >= 0,
          "named variant post_grade/identity");
    CHECK(variant_of("post_grade", "identity_no_scan") >= 0,
          "named variant post_grade/identity_no_scan");
    CHECK(variant_of("post_grade", "identity_no_dither") >= 0,
          "named variant post_grade/identity_no_dither");
    CHECK(variant_of("post_grade", "identity_no_scan_no_dither") >= 0,
          "named variant post_grade/identity_no_scan_no_dither");
    CHECK(variant_of("post_grade", "no_dither") >= 0,
          "named variant post_grade/no_dither");
    CHECK(variant_of("post_grade", "no_scan_no_dither") >= 0,
          "named variant post_grade/no_scan_no_dither");
    CHECK(variant_of("post_grade", "identity_no_osd") >= 0 &&
          variant_of("post_grade", "identity_no_scan_no_osd") >= 0 &&
          variant_of("post_grade", "identity_no_dither_no_osd") >= 0 &&
          variant_of("post_grade", "identity_no_scan_no_dither_no_osd") >= 0,
          "named variants post_grade no_osd identity");
    CHECK(variant_of("post_grade", "no_osd") >= 0 &&
          variant_of("post_grade", "no_scan_no_osd") >= 0 &&
          variant_of("post_grade", "no_dither_no_osd") >= 0 &&
          variant_of("post_grade", "no_scan_no_dither_no_osd") >= 0,
          "named variants post_grade no_osd base");
    CHECK(variant_of("post_final", "clean_no_scan_no_dither") >= 0 &&
          variant_of("post_final", "clean_no_scan_dither") >= 0 &&
          variant_of("post_final", "clean_scan_no_dither") >= 0 &&
          variant_of("post_final", "clean_scan_dither") >= 0,
          "named variants post_final clean");
    CHECK(variant_of("debug_line", "base") >= 0, "named variant debug_line/base");
    CHECK(variant_of("ui_quad", "solid") >= 0, "named variant ui_quad/solid");
    CHECK(variant_of("ui_quad", "textured") >= 0, "named variant ui_quad/textured");
    CHECK(variant_of("world_lightmap", "nope") == -1, "unknown variant -> -1");
    CHECK(rr_shader_find_variant_by_name("nope") == -1, "unknown variant name -> -1");
}

static void test_init_errors(void) {
    rr_gl_api gl = make_mock_gl();
    rr_shader_program* prog = NULL;
    int i, j;
    int unique = 1;

    reset_mock();
    CHECK(rr_shader_init(NULL, RR_SHADER_GLSL120) == RR_ERR_INVALID,
          "init NULL gl -> invalid");
    CHECK(strstr(rr_last_error(), "NULL") != NULL, "init NULL error message");

    gl.struct_size = 0u;
    CHECK(rr_shader_init(&gl, RR_SHADER_GLSL120) == RR_ERR_INVALID,
          "init bad struct_size -> invalid");
    CHECK(strstr(rr_last_error(), "struct_size") != NULL,
          "init struct_size error message");

    gl = make_mock_gl();
    CHECK(rr_shader_init(&gl, (rr_shader_dialect)99) == RR_ERR_INVALID,
          "init bad dialect -> invalid");
    CHECK(strstr(rr_last_error(), "dialect") != NULL,
          "init dialect error message");

    gl.link_program = NULL;
    CHECK(rr_shader_init(&gl, RR_SHADER_GLSL120) == RR_ERR_INVALID,
          "init incomplete table -> invalid");
    CHECK(strstr(rr_last_error(), "link_program") != NULL,
          "init incomplete table names missing function");
    CHECK(!rr_shader_is_initialized(), "failed init keeps runtime uninitialized");

    gl = make_mock_gl();
    CHECK(rr_shader_use(0, &prog) == RR_ERR_STATE,
          "use before init -> state error");
    CHECK(rr_shader_use_material(0u, 0u, &prog) == RR_ERR_STATE,
          "use_material before init -> state error");
    CHECK(rr_shader_get(0, &prog) == RR_ERR_STATE,
          "get before init -> state error");
    CHECK(rr_shader_uniform_loc(NULL, RR_UNIFORM_MVP, NULL) == RR_ERR_STATE,
          "uniform before init -> state error");
    rr_shader_shutdown();
    CHECK(rr_shader_is_initialized() == 0, "shutdown before init is safe");

    CHECK(rr_shader_uniform_name(RR_UNIFORM_MVP) != NULL &&
              strcmp(rr_shader_uniform_name(RR_UNIFORM_MVP), "u_mvp") == 0,
          "uniform name MVP");
    CHECK(strcmp(rr_shader_uniform_name(RR_UNIFORM_DIFFUSE), "u_diffuse") == 0,
          "uniform name DIFFUSE");
    CHECK(strcmp(rr_shader_uniform_name(RR_UNIFORM_VIEW_PROJ), "u_view_proj") == 0,
          "uniform name VIEW_PROJ");
    CHECK(strcmp(rr_shader_uniform_name(RR_UNIFORM_ROLL), "u_roll") == 0,
          "uniform name ROLL");
    CHECK(strcmp(rr_shader_uniform_name(RR_UNIFORM_MOTION), "u_motion") == 0,
          "uniform name MOTION");
    CHECK(strcmp(rr_shader_uniform_name(RR_UNIFORM_VIS), "u_vis") == 0,
          "uniform name VIS");
    CHECK(rr_shader_uniform_name(RR_UNIFORM_COUNT) == NULL,
          "uniform name out of range -> NULL");
    for (i = 0; i < (int)RR_UNIFORM_COUNT; i++) {
        for (j = i + 1; j < (int)RR_UNIFORM_COUNT; j++) {
            if (strcmp(rr_shader_uniform_name((rr_shader_uniform)i),
                       rr_shader_uniform_name((rr_shader_uniform)j)) == 0) {
                unique = 0;
            }
        }
    }
    CHECK(unique, "uniform name table has no duplicates");

    CHECK(rr_shader_init(&gl, RR_SHADER_GLSL120) == RR_OK, "init ok");
    CHECK(rr_shader_is_initialized() == 1, "initialized flag");
    CHECK(mock_event_count == 0 && mock_live_shaders == 0 && mock_live_programs == 0,
          "init performs no GL calls");
    CHECK(rr_shader_init(&gl, RR_SHADER_GLSL120) == RR_ERR_STATE,
          "double init rejected");
    rr_shader_shutdown();
    CHECK(!rr_shader_is_initialized(), "shutdown resets initialized flag");
    rr_shader_shutdown();
    CHECK(!rr_shader_is_initialized(), "double shutdown is safe");
}

static void test_all_programs_both_dialects(void) {
    int d;
    for (d = 0; d < 2; d++) {
        rr_gl_api gl = make_mock_gl();
        const rr_shader_catalog_dialect* dia = &rr_shader_catalog_dialects[d];
        uint32_t vi;
        rr_shader_program* base_prog = NULL;
        int base_vi = variant_of("world_lightmap", "base");
        reset_mock();
        CHECK(rr_shader_init(&gl, (rr_shader_dialect)d) == RR_OK,
              "init dialect loop");
        for (vi = 0; vi < RR_SHADER_CATALOG_VARIANT_COUNT; vi++) {
            const rr_shader_catalog_variant* v =
                &rr_shader_catalog_variants[vi];
            const rr_shader_catalog_blob* blob = &v->blobs[d];
            rr_shader_split split;
            rr_shader_program* prog = NULL;
            rr_status st = rr_shader_get((int)vi, &prog);
            CHECK(st == RR_OK && prog != NULL, "compile variant ok");
            if (st != RR_OK || !prog) continue;
            CHECK(rr_shader_program_gl(prog) != 0u, "program has GL handle");
            CHECK(strcmp(rr_shader_program_name(prog), v->name) == 0,
                  "program reports variant name");
            CHECK(rr_shader_split_blob(blob, dia, &split) == RR_OK,
                  "expected split ok");
            CHECK(mock_live_shaders == 0, "shaders deleted after link");
            CHECK(mock_last_source_len[0] == (int)split.vs.length &&
                      memcmp(mock_last_source[0], split.vs.data,
                             split.vs.length) == 0,
                  "VS source sent to GL matches split");
            CHECK(mock_last_source_len[1] ==
                      (int)(split.fs_prefix.length + split.fs_body.length) &&
                      memcmp(mock_last_source[1], split.fs_prefix.data,
                             split.fs_prefix.length) == 0 &&
                      memcmp(mock_last_source[1] + split.fs_prefix.length,
                             split.fs_body.data, split.fs_body.length) == 0,
                  "FS source sent to GL has prefix + fragment body");
        }
        CHECK(mock_create_shader_calls == 124,
              "62 variants x 2 stages create_shader calls");
        CHECK(mock_compile_calls == 124, "62 variants x 2 compile calls");
        CHECK(mock_link_calls == 62, "62 link calls");
        CHECK(mock_create_program_calls == 62, "62 programs created");
        CHECK(mock_delete_shader_calls == 124, "all 124 shaders deleted");
        CHECK(mock_live_shaders == 0, "no live shaders after compile loop");
        CHECK(mock_live_programs == 62, "62 cached programs alive");
        CHECK(mock_protocol_errors == 0, "no mock protocol errors");
        CHECK(mock_current_program == 0 && mock_use_calls == 0,
              "get does not call glUseProgram");

        /* cache reuse: same variant and material mapping do not recompile */
        CHECK(base_vi >= 0, "world_lightmap_base exists");
        if (base_vi >= 0) {
            int compiles_before = mock_compile_calls;
            int programs_before = mock_create_program_calls;
            int uses_before = mock_use_calls;
            rr_status st = rr_shader_get(base_vi, &base_prog);
            CHECK(st == RR_OK && base_prog != NULL, "cached get ok");
            CHECK(mock_compile_calls == compiles_before &&
                      mock_create_program_calls == programs_before,
                  "cache hit does not recompile");
            st = rr_shader_use_material(RR_MAT_WORLD_LIGHTMAP, 0u, &base_prog);
            CHECK(st == RR_OK && base_prog != NULL, "material use base ok");
            CHECK(mock_compile_calls == compiles_before,
                  "material cache hit does not recompile");
            CHECK(mock_use_calls == uses_before + 1,
                  "use calls glUseProgram once");
            CHECK(mock_current_program == (int)rr_shader_program_gl(base_prog),
                  "glUseProgram got cached handle");
        }

        rr_shader_shutdown();
        CHECK(mock_live_programs == 0, "shutdown deletes all programs");
        CHECK(mock_live_shaders == 0, "shutdown leaves no shaders");
        CHECK(mock_delete_program_calls == 62, "shutdown delete_program count");
        CHECK(mock_current_program == 0, "shutdown unbinds current program");
        CHECK(mock_protocol_errors == 0, "no protocol errors after shutdown");
    }
}

static void test_call_sequence_and_uniforms(void) {
    static const int expected_kinds[23] = {
        EV_CREATE_SHADER, EV_SHADER_SOURCE, EV_COMPILE_SHADER, EV_GET_SHADER_IV,
        EV_CREATE_SHADER, EV_SHADER_SOURCE, EV_COMPILE_SHADER, EV_GET_SHADER_IV,
        EV_CREATE_PROGRAM, EV_ATTACH_SHADER, EV_ATTACH_SHADER,
        EV_BIND_ATTRIB, EV_BIND_ATTRIB, EV_BIND_ATTRIB, EV_BIND_ATTRIB,
        EV_BIND_ATTRIB, EV_BIND_ATTRIB, EV_BIND_ATTRIB, EV_BIND_ATTRIB,
        EV_LINK_PROGRAM, EV_GET_PROGRAM_IV,
        EV_DELETE_SHADER, EV_DELETE_SHADER
    };
    static const char* expected_attribs[5] = {
        "a_pos", "a_nrm", "a_uv0", "a_uv1", "a_color"
    };
    static const struct {
        const char* name;
        int index;
    } expected_aliases[3] = {
        { "a_uv", 2 }, { "a_col", 4 }, { "a_ca", 4 }
    };
    rr_gl_api gl = make_mock_gl();
    int vi = variant_of("world_lightmap", "base");
    rr_shader_program* prog = NULL;
    int loc = 0;
    int calls_before;
    int i;

    reset_mock();
    CHECK(vi >= 0, "world_lightmap_base variant found");
    CHECK(rr_shader_init(&gl, RR_SHADER_GLSL120) == RR_OK, "sequence init");
    CHECK(rr_shader_get(vi, &prog) == RR_OK && prog != NULL,
          "sequence first compile");
    CHECK(mock_event_count == 23, "exact 23 GL calls on first compile");
    for (i = 0; i < 23 && i < mock_event_count; i++) {
        CHECK(mock_events[i].kind == expected_kinds[i],
              "GL call sequence kind order");
    }
    CHECK(mock_events[0].a == (int)RR_GL_VERTEX_SHADER,
          "vertex shader created first");
    CHECK(mock_events[4].a == (int)RR_GL_FRAGMENT_SHADER,
          "fragment shader created second");
    CHECK(mock_events[1].b == 1, "VS passed as one source string");
    CHECK(mock_events[5].b == 2, "FS passed as prefix + body (two strings)");
    for (i = 0; i < 5; i++) {
        CHECK(mock_events[11 + i].b == i, "bind attrib index 0..4");
        CHECK(strcmp(mock_events[11 + i].name, expected_attribs[i]) == 0,
              "bind attrib name order");
    }
    /* D-22 aliases for the reference shader sources: a_uv->a_uv0(2),
     * a_col->a_color(4), a_ca->slot 4 (world corner occlusion). */
    for (i = 0; i < 3; i++) {
        CHECK(mock_events[16 + i].b == expected_aliases[i].index,
              "bind alias attrib slot");
        CHECK(strcmp(mock_events[16 + i].name, expected_aliases[i].name) == 0,
              "bind alias attrib name");
        CHECK(mock_events[16 + i].b < 8, "alias slot within MAX_VERTEX_ATTRIBS");
    }
    CHECK(mock_live_shaders == 0 && mock_live_programs == 1,
          "link success deletes shaders, keeps program");

    /* use: cached program, one glUseProgram */
    CHECK(rr_shader_use(vi, &prog) == RR_OK, "use cached program");
    CHECK(mock_event_count == 24 &&
              mock_events[23].kind == EV_USE_PROGRAM,
          "use appends glUseProgram");
    CHECK(mock_create_program_calls == 1 && mock_compile_calls == 2,
          "use reuses cached compilation");

    /* material mapping to the same base variant hits cache */
    {
        rr_shader_program* prog2 = NULL;
        CHECK(rr_shader_use_material(RR_MAT_WORLD_LIGHTMAP, 0u, &prog2) == RR_OK,
              "use_material base");
        CHECK(prog2 == prog, "material cache returns same program object");
        CHECK(mock_event_count == 25 &&
                  mock_events[24].kind == EV_USE_PROGRAM,
              "use_material only adds glUseProgram");
        CHECK(mock_create_program_calls == 1 && mock_compile_calls == 2,
              "use_material did not recompile");
    }

    /* uniform locations are lazy and cached */
    mock_uniform_calls = 0;
    calls_before = mock_uniform_calls;
    CHECK(rr_shader_uniform_loc(prog, RR_UNIFORM_MVP, &loc) == RR_OK,
          "uniform MVP query");
    CHECK(loc > 0, "mock uniform location positive");
    CHECK(mock_uniform_calls == calls_before + 1,
          "first uniform query calls glGetUniformLocation");
    {
        int loc2 = -999;
        CHECK(rr_shader_uniform_loc(prog, RR_UNIFORM_MVP, &loc2) == RR_OK,
              "uniform MVP cached query");
        CHECK(loc2 == loc, "cached uniform location identical");
        CHECK(mock_uniform_calls == calls_before + 1,
              "cached uniform query does not call GL");
    }
    CHECK(rr_shader_uniform_loc(prog, RR_UNIFORM_DIFFUSE, &loc) == RR_OK,
          "uniform DIFFUSE query");
    CHECK(mock_uniform_calls == calls_before + 2,
          "DIFFUSE triggers one GL query");
    CHECK(rr_shader_uniform_loc(prog, RR_UNIFORM_DETAIL, &loc) == RR_OK &&
              loc == -1,
          "inactive uniform may return -1 with RR_OK");
    CHECK(rr_shader_uniform_loc(prog, RR_UNIFORM_DETAIL, &loc) == RR_OK &&
              mock_uniform_calls == calls_before + 3,
          "inactive uniform location is cached too");
    CHECK(rr_shader_uniform_loc(prog, (rr_shader_uniform)RR_UNIFORM_COUNT, &loc) ==
              RR_ERR_INVALID,
          "invalid uniform id -> invalid");
    CHECK(rr_shader_uniform_loc(NULL, RR_UNIFORM_MVP, &loc) == RR_ERR_INVALID,
          "NULL program -> invalid");
    CHECK(rr_shader_uniform_loc((rr_shader_program*)(void*)&loc, RR_UNIFORM_MVP,
                                &loc) == RR_ERR_INVALID,
          "foreign program pointer -> invalid");
    CHECK(rr_shader_uniform_loc(prog, RR_UNIFORM_MVP, NULL) == RR_OK,
          "NULL out_loc permitted");

    rr_shader_shutdown();
    CHECK(mock_live_programs == 0 && mock_live_shaders == 0,
          "sequence shutdown cleanup");
    CHECK(mock_current_program == 0, "sequence shutdown unbinds program");
    CHECK(rr_shader_uniform_loc(prog, RR_UNIFORM_MVP, &loc) == RR_ERR_STATE,
          "stale program handle after shutdown -> state error");
    return;
}

static void test_error_paths(void) {
    int vi = variant_of("world_lightmap", "base");
    rr_shader_program* prog = NULL;

    /* vertex compile failure */
    {
        rr_gl_api gl = make_mock_gl();
        reset_mock();
        CHECK(rr_shader_init(&gl, RR_SHADER_GLSL120) == RR_OK, "vertex fail init");
        mock_fail_compile_countdown = 1;
        CHECK(rr_shader_use(vi, &prog) == RR_ERR_GL && prog == NULL,
              "vertex compile failure -> RR_ERR_GL");
        CHECK(strstr(rr_last_error(), "vertex compile failed") != NULL,
              "vertex compile error message");
        CHECK(strstr(rr_last_error(), "mock compile error") != NULL,
              "vertex compile log propagated");
        CHECK(mock_live_shaders == 0 && mock_live_programs == 0,
              "vertex failure leaves no GL objects");
        CHECK(mock_create_shader_calls == 1 && mock_delete_shader_calls == 1,
              "vertex failure deletes the shader");
        CHECK(mock_create_program_calls == 0, "vertex failure creates no program");
        CHECK(mock_protocol_errors == 0, "vertex failure protocol errors");
        CHECK(rr_shader_get(vi, &prog) == RR_OK && prog != NULL,
              "retry after vertex failure compiles successfully");
        CHECK(mock_create_program_calls == 1,
              "failed compile was not cached");
        CHECK(mock_live_programs == 1 && mock_live_shaders == 0,
              "retry leaves one cached program");
        rr_shader_shutdown();
        CHECK(mock_live_programs == 0 && mock_live_shaders == 0,
              "vertex failure shutdown cleanup");
    }

    /* fragment compile failure */
    {
        rr_gl_api gl = make_mock_gl();
        reset_mock();
        CHECK(rr_shader_init(&gl, RR_SHADER_ES100) == RR_OK, "fragment fail init");
        mock_fail_compile_countdown = 2;
        CHECK(rr_shader_get(vi, &prog) == RR_ERR_GL && prog == NULL,
              "fragment compile failure -> RR_ERR_GL");
        CHECK(strstr(rr_last_error(), "fragment compile failed") != NULL,
              "fragment compile error message");
        CHECK(strstr(rr_last_error(), "mock compile error") != NULL,
              "fragment compile log propagated");
        CHECK(mock_live_shaders == 0 && mock_live_programs == 0,
              "fragment failure leaves no GL objects");
        CHECK(mock_create_shader_calls == 2 && mock_delete_shader_calls == 2,
              "fragment failure deletes both shaders");
        CHECK(mock_create_program_calls == 0, "fragment failure creates no program");
        CHECK(mock_protocol_errors == 0, "fragment failure protocol errors");
        CHECK(rr_shader_get(vi, &prog) == RR_OK && prog != NULL,
              "retry after fragment failure compiles");
        CHECK(mock_create_program_calls == 1 &&
                  mock_live_programs == 1 && mock_live_shaders == 0,
              "fragment retry cached one program");
        rr_shader_shutdown();
    }

    /* link failure */
    {
        rr_gl_api gl = make_mock_gl();
        reset_mock();
        CHECK(rr_shader_init(&gl, RR_SHADER_GLSL120) == RR_OK, "link fail init");
        mock_fail_link_count = 1;
        CHECK(rr_shader_use(vi, &prog) == RR_ERR_GL && prog == NULL,
              "link failure -> RR_ERR_GL");
        CHECK(strstr(rr_last_error(), "link failed") != NULL,
              "link error message");
        CHECK(strstr(rr_last_error(), "mock link error") != NULL,
              "link log propagated");
        CHECK(mock_live_shaders == 0 && mock_live_programs == 0,
              "link failure leaves no GL objects");
        CHECK(mock_create_program_calls == 1 && mock_delete_program_calls == 1,
              "link failure deletes the program");
        CHECK(mock_delete_shader_calls == 2, "link failure deletes both shaders");
        CHECK(mock_protocol_errors == 0, "link failure protocol errors");
        CHECK(rr_shader_get(vi, &prog) == RR_OK && prog != NULL,
              "retry after link failure compiles");
        CHECK(mock_create_program_calls == 2 && mock_delete_program_calls == 1 &&
                  mock_live_programs == 1,
              "link retry caches one program");
        rr_shader_shutdown();
        CHECK(mock_live_programs == 0 && mock_live_shaders == 0,
              "link failure shutdown cleanup");
    }
}

static void test_named_and_material_errors(void) {
    rr_gl_api gl = make_mock_gl();
    rr_shader_program* prog = NULL;
    reset_mock();
    CHECK(rr_shader_init(&gl, RR_SHADER_ES100) == RR_OK, "named init");
    CHECK(rr_shader_use_material(8u, 0u, &prog) == RR_ERR_INVALID,
          "material class 8 -> invalid");
    CHECK(strstr(rr_last_error(), "unknown material class") != NULL,
          "material class error message");
    CHECK(rr_shader_use_material(0xFFFFFFFFu, 0u, &prog) == RR_ERR_INVALID,
          "material class 0xFFFFFFFF -> invalid");
    CHECK(mock_create_shader_calls == 0 && mock_create_program_calls == 0,
          "invalid material makes no GL calls");

    CHECK(rr_shader_use_named("nope", "base", &prog) == RR_ERR_INVALID,
          "unknown program -> invalid");
    CHECK(strstr(rr_last_error(), "unknown program") != NULL,
          "unknown program error message");
    CHECK(rr_shader_use_named(NULL, "base", &prog) == RR_ERR_INVALID,
          "NULL program -> invalid");
    CHECK(rr_shader_use_named("osd_glyph", "nope", &prog) == RR_ERR_INVALID,
          "unknown variant -> invalid");
    CHECK(rr_shader_use_named("osd_glyph", "base", &prog) == RR_OK &&
              prog != NULL,
          "named osd_glyph/base");
    CHECK(strcmp(rr_shader_program_name(prog), "osd_glyph_base") == 0,
          "osd_glyph/base program name");
    CHECK(rr_shader_use_named("post_grade", "no_scan", &prog) == RR_OK,
          "named post_grade/no_scan");
    CHECK(strcmp(rr_shader_program_name(prog), "post_grade_no_scan") == 0,
          "post_grade/no_scan program name");
    CHECK(rr_shader_use_named("debug_line", NULL, &prog) == RR_OK,
          "named debug_line default first variant");
    CHECK(strcmp(rr_shader_program_name(prog), "debug_line_base") == 0,
          "debug_line default variant name");
    CHECK(rr_shader_use_named("ui_quad", "textured", &prog) == RR_OK,
          "named ui_quad/textured");
    CHECK(rr_shader_use_named("ui_quad", "solid", &prog) == RR_OK,
          "named ui_quad/solid");
    CHECK(rr_shader_get(-1, &prog) == RR_ERR_INVALID, "negative variant -> invalid");
    CHECK(rr_shader_get((int)RR_SHADER_CATALOG_VARIANT_COUNT, &prog) ==
              RR_ERR_INVALID,
          "variant index out of range -> invalid");
    CHECK(rr_shader_program_gl(NULL) == 0u, "program_gl NULL -> 0");
    CHECK(rr_shader_program_name(NULL) == NULL, "program_name NULL -> NULL");
    CHECK(mock_protocol_errors == 0, "named/material protocol errors");
    rr_shader_shutdown();
    CHECK(mock_live_programs == 0 && mock_live_shaders == 0,
          "named shutdown cleanup");
}

static void test_determinism(void) {
    rr_gl_api gl = make_mock_gl();
    int vi = variant_of("world_lightmap", "detail");
    uint32_t h_vs[2], h_fs[2];
    int len_vs[2], len_fs[2];
    int run;

    for (run = 0; run < 2; run++) {
        rr_shader_program* prog = NULL;
        reset_mock();
        CHECK(rr_shader_init(&gl, RR_SHADER_GLSL120) == RR_OK,
              "determinism init");
        CHECK(rr_shader_use(vi, &prog) == RR_OK && prog != NULL,
              "determinism compile");
        h_vs[run] = test_fnv1a(mock_last_source[0],
                               (uint32_t)mock_last_source_len[0]);
        h_fs[run] = test_fnv1a(mock_last_source[1],
                               (uint32_t)mock_last_source_len[1]);
        len_vs[run] = mock_last_source_len[0];
        len_fs[run] = mock_last_source_len[1];
        rr_shader_shutdown();
    }
    CHECK(len_vs[0] > 0 && len_vs[0] == len_vs[1] && h_vs[0] == h_vs[1],
          "VS compilation input deterministic across runs");
    CHECK(len_fs[0] > 0 && len_fs[0] == len_fs[1] && h_fs[0] == h_fs[1],
          "FS compilation input deterministic across runs");
}

int main(void) {
    test_catalog_and_split();
    test_split_errors();
    test_material_bindings();
    test_init_errors();
    test_call_sequence_and_uniforms();
    test_all_programs_both_dialects();
    test_error_paths();
    test_named_and_material_errors();
    test_determinism();
    printf("checks=%d fails=%d\n", checks, fails);
    return fails == 0 ? 0 : 1;
}
