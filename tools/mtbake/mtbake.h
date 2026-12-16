/* mtbake.h — private declarations for the deterministic C11 lightmap baker.
 *
 * T-029 (slice 1): .mtbs v1 input, deterministic BVH, chart rasterisation,
 * direct sun + sky/ambient + AO, 2-texel dilate, skyline packing, RGB565 LE,
 * lm_index.json (LMPI-compatible) and bake_report.json.
 * T-033 (slice 15): 1/2-bounce radiosity (patches, patch-patch, 3-NN transfer,
 * top-N hero luxels) per research/09_ai_tooling/lightmap_baker.md §7.
 *
 * Execution stays single-threaded: --jobs is validated (1..64) and recorded in
 * the report, but page bytes and lm_index.json never depend on it. Patch order
 * is (surface_id, patch_row, patch_col); patch-pair summation is ascending j
 * for each target i; hero top-N sums are emitted in ascending patch_id order.
 *
 * .mtbs v1 on-disk layout (little-endian, zero padding), matching
 * research/09_ai_tooling/lightmap_baker.md §3 with explicit record sizes:
 *   header 64 B:
 *     0  magic[8] = "MTBS\0\0\0\0"
 *     8  u32 version = 1
 *     12 u32 header_size = 64
 *     16 u32 surface_count
 *     20 u32 tri_count
 *     24 u32 settings_json_bytes
 *     28 u32 reserved = 0
 *     32 u64 source_hash
 *     40 u64 input_hash
 *     48 u64 settings_offset = 64
 *     56 u64 tri_offset (16-aligned, after JSON + surface table)
 *   64: settings JSON (settings_json_bytes), zero-padded to a multiple of 16
 *   surfaces[surface_count] at align16(64 + settings_json_bytes), 48 B each:
 *     0 surface_id u32, 4 flags u32, 8 albedo f32[3], 20 emissive f32,
 *     24 luxels_per_meter f32, 28 tri_first u32, 32 tri_count u32,
 *     36 chart_count u32, 40..48 zero pad
 *   triangles[tri_count] at tri_offset, 64 B each:
 *     0 p0 f32[3], 12 p1 f32[3], 24 p2 f32[3], 36 n f32[3],
 *     48 surface_id u32, 52 mat_slot u16, 54 flags u16, 56..64 zero pad
 *   charts[sum chart_count] right after triangles, 84 B each (the research
 *     summary says 80 B, but the listed fields require 84 B; v1 uses the
 *     listed field sequence without truncation):
 *     0 chart_id u32, 4 surface_id u32, 8 axis u32,
 *     12 origin f32[3], 24 axis_u f32[3], 36 axis_v f32[3],
 *     48 min_p f32[2], 56 extent_m f32[2], 64 density f32,
 *     68 width_luxels u32, 72 height_luxels u32,
 *     76 tri_first u32, 80 tri_count u32
 *   file_hash u64 at file_size - 8: xxHash64(seed 0) of [0, file_size - 8).
 */
#ifndef MTBAKE_H
#define MTBAKE_H

#include <stddef.h>
#include <stdint.h>

#define MTB_VERSION "1.0.0"
#define MTB_DILATE_TEXELS 2
#define MTB_MAX_PAGES 8
#define MTB_MAX_JOBS 64

#define MTB_SURF_RECEIVE_SHADOW 1u
#define MTB_SURF_CAST_SHADOW 2u
#define MTB_SURF_UNLIT 4u
#define MTB_SURF_VERTEX_MODE 8u
#define MTB_SURF_FLAT_MODE 16u
#define MTB_SURF_FLAGS_KNOWN (MTB_SURF_RECEIVE_SHADOW | MTB_SURF_CAST_SHADOW | \
                              MTB_SURF_UNLIT | MTB_SURF_VERTEX_MODE | MTB_SURF_FLAT_MODE)

#define MTB_FMT_OK 0
#define MTB_FMT_BAKE 1
#define MTB_FMT_VERTEX 2
#define MTB_FMT_FLAT 3

#define MTB_QUALITY_FAST 0
#define MTB_QUALITY_NORMAL 1
#define MTB_QUALITY_HIGH 2

#define MTB_PI_D 3.14159265358979323846
#define MTB_PI_F 3.14159265358979323846f
#define MTB_INV_PI_F 0.31830988618379067154f

typedef struct MtbErr {
    int exit_code;
    char code[32];
    char message[512];
} MtbErr;

void mtb_err_set(MtbErr* err, int exit_code, const char* code, const char* fmt, ...);
void mtb_err_clear(MtbErr* err);

/* ------------------------------------------------------------------ vectors */

float mtb_dot3(const float a[3], const float b[3]);
void mtb_cross3(const float a[3], const float b[3], float out[3]);
int mtb_f32_finite(float v);
int mtb_vec3_finite(const float v[3]);
float mtb_vec3_len(const float v[3]);
int mtb_vec3_normalize(float v[3]);

double mtb_sin_d(double x);
double mtb_cos_d(double x);
void mtb_sin_cos_d(double x, double* s, double* c);
double mtb_pow_d(double base, double exponent);
uint64_t mtb_splitmix64(uint64_t x);
float mtb_radical_inverse_2(uint32_t k);

/* ---------------------------------------------------------------- JSON DOM */

typedef enum MtbJType {
    MTB_J_NULL = 0,
    MTB_J_BOOL,
    MTB_J_NUM,
    MTB_J_STR,
    MTB_J_ARR,
    MTB_J_OBJ
} MtbJType;

typedef struct MtbJVal MtbJVal;
struct MtbJVal {
    MtbJType type;
    double num;
    int bval;
    char* str;
    MtbJVal* items;
    size_t count;
    size_t cap;
    char** keys;
    MtbJVal* vals;
};

MtbJVal* mtb_json_parse(const char* data, size_t len, MtbErr* err);
void mtb_json_free(MtbJVal* v);
const MtbJVal* mtb_json_obj_get(const MtbJVal* obj, const char* key);
const char* mtb_jtype_name(MtbJType t);

/* ------------------------------------------------------------ JSON buffer */

typedef struct MtbJbuf {
    char* data;
    size_t len;
    size_t cap;
    int oom;
} MtbJbuf;

void mtb_jb_init(MtbJbuf* b);
void mtb_jb_free(MtbJbuf* b);
int mtb_jb_putn(MtbJbuf* b, const char* s, size_t n);
int mtb_jb_puts(MtbJbuf* b, const char* s);
int mtb_jb_putc(MtbJbuf* b, char c);
int mtb_jb_put_u64(MtbJbuf* b, uint64_t v);
int mtb_jb_put_int(MtbJbuf* b, long long v);
int mtb_jb_put_hash(MtbJbuf* b, uint64_t h);
int mtb_jb_put_str(MtbJbuf* b, const char* s);
int mtb_jb_put_float_r6(MtbJbuf* b, float v, int force_decimal);

/* ------------------------------------------------------------------ scene */

typedef struct MtbSettings {
    char* level_id;
    uint64_t source_hash;
    uint64_t input_hash;
    float sun_dir[3];
    float sun_color[3];
    float sun_intensity;
    float sun_angular_radius_deg;
    float sky_zenith[3];
    float sky_horizon[3];
    float sky_ground[3];
    float ambient_color[3];
    float ambient_intensity;
    int page_size;
    char format[16];
    int max_pages;
    float default_luxels_per_meter;
    float overbright_scale;
    int bounce;
    int quality;
    float ao_radius_m;
    float patch_size_m;
    float bounce_radius_m;
    float hero_share;
    int hero_luxel_limit;
    int samples_sun;
    int samples_ao;
    int samples_hero;
    int no_hero;
    int jobs;
    int bench;
    char** mesh_uris;
    size_t mesh_uri_count;
} MtbSettings;

typedef struct MtbSurface {
    uint32_t surface_id;
    uint32_t flags;
    float albedo[3];
    float emissive;
    float luxels_per_meter;
    uint32_t tri_first;
    uint32_t tri_count;
    uint32_t chart_count;
    int mode;
    uint32_t baked_chart; /* chart index or UINT32_MAX */
    const char* mesh_uri; /* borrowed from settings.mesh_uris or "" */
    uint32_t luxel_count;
    float rect_uv[4];
    int32_t page_id;
    int32_t rect_luxels[4];
} MtbSurface;

typedef struct MtbTri {
    float p[3][3];
    float n[3];
    uint32_t surface_id;
    uint16_t mat_slot;
    uint16_t flags;
    uint32_t surface_index;
    int degenerate;
} MtbTri;

typedef struct MtbChart {
    uint32_t chart_id;
    uint32_t surface_id;
    uint32_t axis;
    float origin[3];
    float axis_u[3];
    float axis_v[3];
    float min_p[2];
    float extent_m[2];
    float density;
    uint32_t width_luxels;
    uint32_t height_luxels;
    uint32_t tri_first;
    uint32_t tri_count;
    uint32_t surface_index;
    /* packing result */
    int page_id;
    uint32_t alloc_x;
    uint32_t alloc_y;
    uint32_t rect_x;
    uint32_t rect_y;
    uint32_t valid_luxels;
} MtbChart;

typedef struct MtbScene {
    uint64_t source_hash;
    uint64_t input_hash;
    MtbSettings settings;
    MtbSurface* surfaces;
    uint32_t surface_count;
    MtbTri* tris;
    uint32_t tri_count;
    MtbChart* charts;
    uint32_t chart_count;
    uint32_t* surface_order; /* indices sorted by surface_id */
} MtbScene;

void mtb_quality_profile(int quality, int* sun, int* ao, int* hero);
int mtb_scene_load(const char* path, MtbScene* scene, MtbErr* err);
void mtb_scene_free(MtbScene* scene);
int mtb_scene_finalize(MtbScene* scene, MtbErr* err);

/* --------------------------------------------------------------- baking */

typedef struct MtbBvhNode {
    float bmin[3];
    float bmax[3];
    uint32_t a;
    uint32_t b; /* internal: right child; leaf: 0x80000000 | count */
} MtbBvhNode;

typedef struct MtbBvhPrim {
    float bmin[3];
    float bmax[3];
    float cen[3];
    uint32_t tri;
} MtbBvhPrim;

typedef struct MtbBvh {
    MtbBvhNode* nodes;
    uint32_t node_count;
    uint32_t node_cap;
    MtbBvhPrim* prims;
    MtbBvhPrim* tmp;
    uint32_t prim_count;
    const MtbTri* tris;
} MtbBvh;

typedef struct MtbPage {
    int page_id;
    uint32_t width;
    uint32_t height;
    uint8_t* data; /* width*height*2, RGB565 LE */
    uint32_t rects;
    uint64_t used_cells;
    uint64_t hash;
} MtbPage;

typedef struct MtbBakeResult {
    MtbPage* pages;
    int page_count;
    int pages_limit;
    uint64_t pages_hash;
    uint64_t rays_sun;
    uint64_t rays_ao;
    uint64_t bounce_patch_pairs; /* patch-patch visibility rays actually cast */
    uint64_t bounce_hero_rays;   /* hero top-N visibility rays actually cast */
    uint64_t total_rays;
    uint32_t patch_count;
    uint32_t luxels_total;
    uint32_t luxels_hero;
    uint32_t triangles_raycast;
    uint32_t bvh_nodes;
} MtbBakeResult;

int mtb_pack_charts(MtbScene* scene, MtbBakeResult* res, MtbErr* err);
int mtb_bake_pages(MtbScene* scene, MtbBakeResult* res, MtbErr* err);
void mtb_bake_result_free(MtbBakeResult* res);

/* --------------------------------------------------------------- reports */

int mtb_build_lm_index(MtbScene* scene, const MtbBakeResult* res,
                       MtbJbuf* out, MtbErr* err);
int mtb_build_bake_report(MtbScene* scene, const MtbBakeResult* res,
                          const char* const* output_paths,
                          const uint64_t* output_sizes,
                          const uint64_t* output_hashes,
                          size_t output_count,
                          MtbJbuf* out, MtbErr* err);
int mtb_write_file_atomic(const char* path, const void* data, size_t len, MtbErr* err);
int mtb_mkdir_p(const char* path);

/* --------------------------------------------------------------- helpers */

uint64_t mtb_lightmap_key(uint64_t input_hash);
void mtb_path_dirname(const char* path, char* out, size_t out_cap);

#endif /* MTBAKE_H */
