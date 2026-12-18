/* rr_core.h — private GL-core hooks for render_retro (T-024/T-028).
 * Not part of the frozen include/mt_api/ surface.
 *
 * T-028 note on RR_TEX_OWN_DATA: when set, rr_upload_texture copies the
 * declared pixel payload into renderer-owned CPU memory on upload and frees
 * that copy on rr_release_texture / rr_shutdown; the caller's pointer is
 * never freed. Without the flag the pixels are only read during upload.
 */
#ifndef RR_CORE_H
#define RR_CORE_H

#include "mt_api/render_retro.h"
#include "rr_gl.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Bind the GL function-pointer table used by rr_init/rr_resize/rr_shutdown.
 * The future real GL loader (glad/WebGL glue) and mock-GL tests call this
 * before rr_init; the public API has no resolver hook yet. Validates
 * struct_size and every pointer; rejects rebinding while a table is bound or
 * the renderer is initialized. */
rr_status rr__core_bind_gl(const rr_gl_api* gl);

/* Release the bound table. Returns RR_ERR_STATE while the renderer is
 * initialized; idempotent once unbound. */
rr_status rr__core_unbind_gl(void);

/* Currently bound table (NULL when unbound). Internal use/tests only. */
const rr_gl_api* rr__core_gl(void);

/* Intropection helpers for tests/future core layers. */
rr_status rr__core_rt_size(int* out_w, int* out_h);
rr_shader_dialect rr__core_dialect(void);
uint32_t rr__core_flags(void);
uint32_t rr__core_debug_flags(void);

/* T-028 resource-layer introspection (private; tests/future frame slices). */
typedef struct {
    uint32_t textures_live;
    uint32_t meshes_live;
    uint32_t texture_uploads;
    uint32_t texture_releases;
    uint32_t mesh_uploads;
    uint32_t mesh_releases;
    uint32_t level_loaded;
    uint32_t level_textures;
    uint32_t level_meshes;
    uint32_t level_lightmaps;
    uint32_t level_uploads;
    uint32_t level_unloads;
} rr__core_resource_stats;

typedef struct {
    rr_gl_uint vbo;
    rr_gl_uint ibo;
    uint32_t format;
    uint32_t vertex_count;
    uint32_t index_count;
    uint32_t vertex_bytes;
    uint32_t index_bytes;
    float aabb_min[3];
    float aabb_max[3];
    mt_id_t lod_next;
    float lod_distance_m;
} rr__core_mesh_info;

/* T-070: draw-list hooks (rr_draw.c) and public-resource lookup (rr_core.c). */
int rr__core_texture_id_valid(mt_id_t id);
void rr__core_notify_overflow(uint32_t n);

rr_status rr__core_resource_stats_get(rr__core_resource_stats* out);
rr_status rr__core_mesh_info_get(mt_id_t id, rr__core_mesh_info* out);

#ifdef __cplusplus
}
#endif
#endif /* RR_CORE_H */
