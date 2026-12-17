/* rr_level_internal.h — private structures for the CPU .mtlvl loader (not public API). */
#ifndef RR_LEVEL_INTERNAL_H
#define RR_LEVEL_INTERNAL_H

#include "mt_api/render_retro.h"
#include "rr_internal.h"
#include "rr_hash.h"

#include <stddef.h>
#include <stdint.h>

typedef struct {
    char tag[4];
    uint32_t index;
    uint64_t offset;
    uint64_t size;
    uint32_t count;
    uint32_t elem_size;
} rr_sec;

/* Private read-only views over validated asset sections (pointers into the
 * image copy owned by rr_level_gpu). No allocation; valid until rr_level_free. */
typedef struct {
    uint32_t mesh_id;
    uint32_t vertex_format;
    uint32_t vertex_count;
    uint32_t index_count;
    uint64_t vertex_offset;   /* relative to MESD start */
    uint64_t index_offset;    /* relative to MESD start */
    const uint8_t* vertices;  /* NULL if no geometry / no MESD */
    const uint8_t* indices;   /* u16 LE, NULL if index_count == 0 */
    float aabb_min[3];
    float aabb_max[3];
    uint32_t lod_next;
    float lod_distance_m;
} rr__mesh_view;

typedef struct {
    uint32_t tex_id;
    uint32_t format;
    uint32_t width;
    uint32_t height;
    uint32_t mip_count;
    uint32_t flags;
    uint64_t data_offset;     /* relative to TEXD start */
    uint32_t data_size;
    uint32_t reserved;
    const uint8_t* data;      /* NULL if no TEXD / data_size == 0 */
} rr__texture_view;

typedef struct {
    uint32_t page_id;
    uint32_t width;
    uint32_t height;
    uint32_t format;
    uint64_t data_offset;     /* relative to LMPD start */
    uint32_t data_size;
    uint32_t overbright_scale_q8;
    const uint8_t* data;      /* NULL if no LMPD / data_size == 0 */
} rr__lightmap_view;

typedef struct {
    float plane[4];           /* nx, ny, nz, d; unit normal */
    int32_t front;            /* child BSPL index or -1 */
    int32_t back;             /* child BSPL index or -1 */
    uint32_t leaf_index;      /* 0xFFFFFFFF for an internal node */
    uint32_t reserved;
} rr__bsp_view;

typedef struct {
    uint32_t first_surface;
    uint32_t surface_count;
    float mins[3];
    float maxs[3];
    uint32_t pvs_offset;      /* relative to PVSD start */
    uint32_t pvs_size;        /* RLE bytes; 0 = sees all */
    uint32_t cluster_id;
    uint32_t flags;
} rr__leaf_view;

typedef struct {
    float center[3];
    float half_extent;
    uint32_t first_prop;
    uint16_t prop_count;
    uint8_t child_mask;       /* bits 0..7 = octants (+X, +Y, +Z bits) */
    uint8_t depth;
} rr__octr_view;

typedef struct {
    uint32_t prop_id;
    uint32_t mesh_id;
    uint16_t material_id;
    uint8_t flags;
    uint8_t anim_kind;
    float position[3];
    float rotation[4];
    float scale[3];
    float anim_amplitude;
    float anim_frequency_hz;
    uint32_t collider_id;
    float collider_half[3];
    uint32_t batch_group;
} rr__prop_view;

typedef struct {
    uint32_t surface_id;
    uint32_t mesh_id;
    uint16_t material_id;
    uint16_t lightmap_page;
    float lightmap_rect[4];
    uint32_t first_index;
    uint32_t index_count;
    uint32_t flags;
    uint32_t leaf_index;
    uint32_t batch_group;
} rr__surf_view;

typedef struct {
    float origin_x;
    float origin_z;
    uint32_t dim_x;
    uint32_t dim_z;
    float cell_size_m;
    uint32_t cell_count;
    uint64_t reserved;
} rr__grid_view;

typedef struct {
    int16_t cx;
    int16_t cz;
    uint32_t first_surf;
    uint32_t surf_count;
    uint32_t vis_offset;      /* relative to PVSD start; 0 = sees all */
} rr__grid_cell_view;

static inline uint16_t rr__mesh_index_at(const rr__mesh_view* m, uint32_t i) {
    const uint8_t* p = m->indices + (size_t)i * 2u;
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

struct rr_level_gpu {
    uint8_t* image;
    size_t size;
    uint32_t nsec;
    rr_sec secs[32];
    uint64_t data_start;
    rr_level_info info;
    uint64_t total_prims;
    /* asset-section ranges (pointers into image) */
    const uint8_t* mesi_data;
    uint32_t mesh_count;
    const uint8_t* mesd_data;
    size_t mesd_size;
    const uint8_t* texi_data;
    uint32_t texture_count;
    const uint8_t* texd_data;
    size_t texd_size;
    const uint8_t* lmpi_data;
    uint32_t lightmap_count;
    const uint8_t* lmpd_data;
    size_t lmpd_size;
    /* BSP/PVS section ranges (pointers into image) */
    const uint8_t* bspl_data;
    uint32_t bsp_count;
    const uint8_t* leaf_data;
    uint32_t leaf_count;
    const uint8_t* pvsd_data;
    size_t pvsd_size;
    /* GRID / PROP / OCTR / SURF ranges (pointers into image) */
    const uint8_t* grid_data;
    size_t grid_size;
    uint32_t grid_cell_count;
    const uint8_t* prop_data;
    uint32_t prop_count;
    const uint8_t* octr_data;
    uint32_t octr_count;
    const uint8_t* surf_data;
    uint32_t surf_count;
    /* T-058: cached exact convex-hull layout. The frozen COLL section stores
     * convex vertices/planes in the tail without per-collider counts (canon
     * gap), so only a level with exactly one convex collider is unambiguously
     * parseable; stored here once at load for allocation-free raycasts. */
    int      convex_exact_valid;
    uint32_t convex_exact_index;
    uint32_t convex_vertex_count;
    uint32_t convex_plane_count;
    uint64_t convex_plane_offset;   /* absolute image offset of first f32[4] plane */
};

const rr_sec* rr__find_section(const rr_level_gpu* lv, const char* tag);
rr_status rr__level_parse_validate(const uint8_t* buf, size_t size, rr_level_gpu* lv);
int rr__sem_validate(const uint8_t* buf, rr_level_gpu* lv);

uint32_t rr__level_mesh_count(const rr_level_gpu* lv);
uint32_t rr__level_texture_count(const rr_level_gpu* lv);
uint32_t rr__level_lightmap_count(const rr_level_gpu* lv);
int rr__level_mesh_get(const rr_level_gpu* lv, uint32_t index, rr__mesh_view* out);
int rr__level_texture_get(const rr_level_gpu* lv, uint32_t index, rr__texture_view* out);
int rr__level_lightmap_get(const rr_level_gpu* lv, uint32_t index, rr__lightmap_view* out);

uint32_t rr__level_bsp_count(const rr_level_gpu* lv);
uint32_t rr__level_leaf_count(const rr_level_gpu* lv);
size_t rr__level_pvs_size(const rr_level_gpu* lv);
int rr__level_geometry_is_bsp(const rr_level_gpu* lv);
int rr__level_bsp_get(const rr_level_gpu* lv, uint32_t index, rr__bsp_view* out);
int rr__level_leaf_get(const rr_level_gpu* lv, uint32_t index, rr__leaf_view* out);
int rr__level_leaf_pvs_expand(const rr_level_gpu* lv, uint32_t leaf_index,
                              uint8_t* out_bits, size_t out_size);

uint32_t rr__level_octr_count(const rr_level_gpu* lv);
int rr__level_octr_get(const rr_level_gpu* lv, uint32_t index, rr__octr_view* out);
int rr__level_octr_children(const rr_level_gpu* lv, uint32_t index,
                            uint32_t* out_indices, unsigned max_out);
uint32_t rr__level_prop_count(const rr_level_gpu* lv);
int rr__level_prop_get(const rr_level_gpu* lv, uint32_t index, rr__prop_view* out);
uint32_t rr__level_surf_count(const rr_level_gpu* lv);
int rr__level_surf_get(const rr_level_gpu* lv, uint32_t index, rr__surf_view* out);
int rr__level_geometry_is_grid(const rr_level_gpu* lv);
int rr__level_grid_get(const rr_level_gpu* lv, rr__grid_view* out);
uint32_t rr__level_grid_cell_count(const rr_level_gpu* lv);
int rr__level_grid_cell_get(const rr_level_gpu* lv, uint32_t index,
                            rr__grid_cell_view* out);
int rr__level_grid_vis_expand(const rr_level_gpu* lv, uint32_t cell_index,
                              uint8_t* out_bits, size_t out_size);

#endif /* RR_LEVEL_INTERNAL_H */
