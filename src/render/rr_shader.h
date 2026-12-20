/* rr_shader.h — private runtime shader catalog/compiler/cache for render_retro
 * (T-023). Not part of the frozen include/mt_api/ surface.
 *
 * The generated catalog (shader_catalog.h/.c, tools/shader_gen.py) carries all
 * 27 variants x 2 dialects (54 NUL-terminated blobs) plus material bindings.
 * Blobs contain the dialect prefix once, then the vertex body, then the
 * "//#stage fragment" marker line, then the fragment body. Compilation splits
 * the blob and applies the same prefix to the fragment stage.
 */
#ifndef RR_SHADER_H
#define RR_SHADER_H

#include "mt_api/render_retro.h"
#include "rr_gl.h"
#include "shader_catalog.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Material classes from shaders/README.md §5 (MATL.mat_class 0..7). */
typedef enum {
    RR_MAT_WORLD_LIGHTMAP = 0,
    RR_MAT_PROP_VERTEXLIT = 1,
    RR_MAT_ALPHA_TEST = 2,
    RR_MAT_EMISSIVE = 3,
    RR_MAT_SKY = 4,
    RR_MAT_SPRITE = 5,
    RR_MAT_PARTICLE = 6,
    RR_MAT_DECAL = 7
} rr_material_class;

/* Union of uniform names used by the shipped programs. Locations are queried
 * lazily through glGetUniformLocation and cached per cached program. */
typedef enum {
    RR_UNIFORM_MVP = 0,
    RR_UNIFORM_NORMAL,
    RR_UNIFORM_FOG,
    RR_UNIFORM_AMBIENT,
    RR_UNIFORM_DIFFUSE,
    RR_UNIFORM_LIGHTMAP,
    RR_UNIFORM_DETAIL,
    RR_UNIFORM_LM,
    RR_UNIFORM_FOG_COLOR,
    RR_UNIFORM_ALBEDO,
    RR_UNIFORM_SUN,
    RR_UNIFORM_SUN_COLOR,
    RR_UNIFORM_EMISSIVE,
    RR_UNIFORM_WIND,
    RR_UNIFORM_TIME,
    RR_UNIFORM_ALPHA,
    RR_UNIFORM_INV_VP,
    RR_UNIFORM_CAM_POS,
    RR_UNIFORM_ZENITH,
    RR_UNIFORM_NOISE,
    RR_UNIFORM_ATLAS,
    RR_UNIFORM_FG,
    RR_UNIFORM_BG,
    RR_UNIFORM_OPTS,
    RR_UNIFORM_ORTHO,
    RR_UNIFORM_TEX,
    RR_UNIFORM_TINT,
    RR_UNIFORM_PARAMS,
    RR_UNIFORM_COLOR,
    RR_UNIFORM_FADE,
    RR_UNIFORM_PARTICLE,
    RR_UNIFORM_DECAL,
    RR_UNIFORM_MASK,
    RR_UNIFORM_SCENE,
    RR_UNIFORM_LENS_LUT,
    RR_UNIFORM_LENS,
    RR_UNIFORM_ASPECT,
    RR_UNIFORM_OSD,
    RR_UNIFORM_DITHER,
    RR_UNIFORM_LIFT,
    RR_UNIFORM_GAMMA,
    RR_UNIFORM_GAIN,
    RR_UNIFORM_SCAN,
    RR_UNIFORM_OSD_PARAMS,
    RR_UNIFORM_DITHER_PARAMS,
    RR_UNIFORM_VIEW_PROJ,
    RR_UNIFORM_UV,
    RR_UNIFORM_LM_RECT,
    RR_UNIFORM_STATIC,
    RR_UNIFORM_HORIZON,
    /* --- T-070/T-081 post_vtx analog uniforms (append-only) --- */
    RR_UNIFORM_SIG,
    RR_UNIFORM_GHOST,
    RR_UNIFORM_LOOK,
    RR_UNIFORM_DISP,
    RR_UNIFORM_FEAT,
    RR_UNIFORM_FEAT2,
    RR_UNIFORM_FEAT3,
    RR_UNIFORM_ANIM,
    /* --- T-083 motion blur / rolling shutter uniforms (append-only) --- */
    RR_UNIFORM_ROLL,
    RR_UNIFORM_MOTION,
    /* --- T-116 visibility prep uniform (append-only) --- */
    RR_UNIFORM_VIS,
    RR_UNIFORM_COUNT
} rr_shader_uniform;

typedef struct rr_shader_program rr_shader_program;

typedef struct {
    const char* data;
    uint32_t length;
} rr_shader_slice;

typedef struct {
    rr_shader_slice vs;        /* full vertex source, includes the prefix */
    rr_shader_slice fs_prefix; /* dialect prefix shared with the vertex stage */
    rr_shader_slice fs_body;   /* fragment body after the marker line */
} rr_shader_split;

/* Lifecycle (main thread, GL context current). rr_shader_init does not compile
 * programs; they are compiled lazily and cached by (variant, dialect). */
rr_status rr_shader_init(const rr_gl_api* gl, rr_shader_dialect dialect);
void      rr_shader_shutdown(void);
int       rr_shader_is_initialized(void);

/* Catalog lookup helpers; return -1 when not found. */
int rr_shader_find_program(const char* name);
int rr_shader_find_variant(int program_index, const char* variant_id);
int rr_shader_find_variant_by_name(const char* variant_name);
int rr_shader_material_variant(uint32_t material_class, uint32_t flags);

/* Split a generated blob by "//#stage fragment". Exposed for tests. */
rr_status rr_shader_split_blob(const rr_shader_catalog_blob* blob,
                               const rr_shader_catalog_dialect* dialect,
                               rr_shader_split* out);

/* Compile (or reuse from cache). rr_shader_use additionally calls glUseProgram. */
rr_status rr_shader_get(int variant_index, rr_shader_program** out);
rr_status rr_shader_use(int variant_index, rr_shader_program** out);
rr_status rr_shader_use_material(uint32_t material_class, uint32_t flags,
                                 rr_shader_program** out);
rr_status rr_shader_use_named(const char* program, const char* variant,
                              rr_shader_program** out);

/* Uniform locations: first call queries GL and caches; -1 is valid for an
 * inactive/optimised-out uniform and is returned with RR_OK. */
const char* rr_shader_uniform_name(rr_shader_uniform which);
rr_status   rr_shader_uniform_loc(rr_shader_program* prog,
                                  rr_shader_uniform which, int* out_loc);

uint32_t    rr_shader_program_gl(const rr_shader_program* prog);
const char* rr_shader_program_name(const rr_shader_program* prog);

#ifdef __cplusplus
}
#endif
#endif /* RR_SHADER_H */
