/* rr_level.c — CPU .mtlvl loader/inspector/probes (no GL, T-009 slice 1).
 *
 * Public API implemented here:
 *   rr_level_load, rr_level_free, rr_level_info_get,
 *   rr_level_raycast, rr_level_overlap_sphere.
 * GPU upload/active-level state (rr_upload_level, rr_level_unload,
 * rr_level_id) lives in rr_core.c (T-028).
 * Image is copied on load; rr_level_free releases it.
 */
#include "mt_api/render_retro.h"
#include "rr_level_internal.h"

#include <stdlib.h>
#include <string.h>

static int rf_finite(float v) {
    uint32_t u;
    memcpy(&u, &v, sizeof(u));
    return rr__f32_finite_bits(u);
}

static int vec_finite(const float* v, int n) {
    for (int i = 0; i < n; i++) {
        if (!rf_finite(v[i])) return 0;
    }
    return 1;
}

static void quat_rot(float qx, float qy, float qz, float qw,
                     float vx, float vy, float vz,
                     float* ox, float* oy, float* oz) {
    float tx = 2.0f * (qy * vz - qz * vy);
    float ty = 2.0f * (qz * vx - qx * vz);
    float tz = 2.0f * (qx * vy - qy * vx);
    *ox = vx + qw * tx + (qy * tz - qz * ty);
    *oy = vy + qw * ty + (qz * tx - qx * tz);
    *oz = vz + qw * tz + (qx * ty - qy * tx);
}

/* ------------------------------------------------ convex tail layout (T-058)
 *
 * Canon (binary_format_mtlvl.md §4.19) stores convex hull vertices followed by
 * planes in the COLL tail, per collider, but the 64-byte COLL header has no
 * per-collider vertex_count/plane_count (a documented canon gap). The tail is
 * therefore only unambiguously attributable when a level has a single convex
 * collider: then the whole tail is its hull. This parser recovers (V,P) from
 * the tail deterministically: planes are the trailing f32[4] groups with unit
 * normals (and every vertex satisfies n.v + d <= eps), vertices are the
 * leading f32[3] groups. Multi-convex levels keep the conservative OBB.
 */
static int parse_single_convex_tail(const uint8_t* tail, uint32_t tail_bytes,
                                    uint32_t* out_v, uint32_t* out_p) {
    if (tail_bytes == 0u || (tail_bytes % 4u) != 0u) return 0;
    uint32_t F = tail_bytes / 4u;
    if (F < 16u) return 0;
    /* longest suffix of unit-normal f32[4] groups */
    uint32_t p0 = 0u;
    while (4u * (p0 + 1u) <= F) {
        const uint8_t* pp = tail + 4u * (F - 4u * (p0 + 1u));
        float nx = rr__rd_f32(pp + 0);
        float ny = rr__rd_f32(pp + 4);
        float nz = rr__rd_f32(pp + 8);
        float pd = rr__rd_f32(pp + 12);
        if (!rf_finite(nx) || !rf_finite(ny) || !rf_finite(nz) || !rf_finite(pd)) break;
        float l2 = nx * nx + ny * ny + nz * nz;
        if (!(l2 >= 0.99f && l2 <= 1.01f)) break;
        p0++;
    }
    if (p0 < 4u) return 0;
    /* The tail is vertices followed by planes; the plane count is the longest
     * suffix of unit-normal groups whose leading remainder is a whole number of
     * f32[3] vertices. Require V >= 4 (a closed hull needs at least 4 points) so
     * a smaller accidental suffix cannot shadow the real layout. */
    for (uint32_t P = p0; P >= 4u; P--) {
        uint32_t rem = F - 4u * P;
        if ((rem % 3u) != 0u) continue;
        uint32_t V = rem / 3u;
        if (V < 4u) continue;
        const uint8_t* pbase = tail + 4u * rem;
        int ok = 1;
        float scale = 1.0f;
        for (uint32_t k = 0; k < V && ok; k++) {
            const uint8_t* vp = tail + 12u * k;
            float x = rr__rd_f32(vp + 0);
            float y = rr__rd_f32(vp + 4);
            float z = rr__rd_f32(vp + 8);
            if (!rf_finite(x) || !rf_finite(y) || !rf_finite(z)) { ok = 0; break; }
            float ax = x < 0.0f ? -x : x;
            float ay = y < 0.0f ? -y : y;
            float az = z < 0.0f ? -z : z;
            if (ax > scale) scale = ax;
            if (ay > scale) scale = ay;
            if (az > scale) scale = az;
        }
        if (!ok) continue;
        for (uint32_t j = 0; j < P && ok; j++) {
            const uint8_t* pp = pbase + 16u * j;
            float nx = rr__rd_f32(pp + 0);
            float ny = rr__rd_f32(pp + 4);
            float nz = rr__rd_f32(pp + 8);
            float pd = rr__rd_f32(pp + 12);
            if (!rf_finite(nx) || !rf_finite(ny) || !rf_finite(nz) || !rf_finite(pd)) {
                ok = 0; break;
            }
            float l2 = nx * nx + ny * ny + nz * nz;
            if (!(l2 >= 0.99f && l2 <= 1.01f)) { ok = 0; break; }
            float apd = pd < 0.0f ? -pd : pd;
            if (apd > scale) scale = apd;
        }
        if (!ok) continue;
        float eps = 1e-3f * (1.0f + scale);
        for (uint32_t k = 0; k < V && ok; k++) {
            const uint8_t* vp = tail + 12u * k;
            float x = rr__rd_f32(vp + 0);
            float y = rr__rd_f32(vp + 4);
            float z = rr__rd_f32(vp + 8);
            for (uint32_t j = 0; j < P; j++) {
                const uint8_t* pp = pbase + 16u * j;
                float nx = rr__rd_f32(pp + 0);
                float ny = rr__rd_f32(pp + 4);
                float nz = rr__rd_f32(pp + 8);
                float pd = rr__rd_f32(pp + 12);
                float s = nx * x + ny * y + nz * z + pd;
                if (s > eps) { ok = 0; break; }
            }
        }
        if (!ok) continue;
        *out_v = V;
        *out_p = P;
        return 1;
    }
    return 0;
}

static void prepare_convex_cache(rr_level_gpu* lv) {
    lv->convex_exact_valid = 0;
    lv->convex_exact_index = 0u;
    lv->convex_vertex_count = 0u;
    lv->convex_plane_count = 0u;
    lv->convex_plane_offset = 0ull;
    const rr_sec* coll = rr__find_section(lv, "COLL");
    if (!coll) return;
    uint32_t convex_count = 0u, convex_idx = 0u;
    for (uint32_t i = 0; i < coll->count; i++) {
        const uint8_t* p = lv->image + (size_t)(coll->offset + 64ull * (uint64_t)i);
        if (p[4] == 1u) {
            convex_count++;
            convex_idx = i;
        }
    }
    if (convex_count != 1u) return;
    uint64_t hdr_bytes = 64ull * (uint64_t)coll->count;
    if (coll->size < hdr_bytes) return;
    uint64_t tail_bytes = coll->size - hdr_bytes;
    if (tail_bytes == 0ull || tail_bytes > 0x7FFFFFFFull) return;
    const uint8_t* tail = lv->image + (size_t)(coll->offset + hdr_bytes);
    uint32_t V = 0u, P = 0u;
    if (!parse_single_convex_tail(tail, (uint32_t)tail_bytes, &V, &P)) return;
    lv->convex_exact_valid = 1;
    lv->convex_exact_index = convex_idx;
    lv->convex_vertex_count = V;
    lv->convex_plane_count = P;
    lv->convex_plane_offset = coll->offset + hdr_bytes + 12ull * (uint64_t)V;
}

mt_status rr_level_load(const void* mtlvl, size_t size, rr_level_gpu** out) {
    rr__clear_error();
    if (!out) {
        rr__set_error("rr_level_load: out is NULL");
        return (mt_status)RR_ERR_INVALID;
    }
    *out = NULL;
    if (!mtlvl) {
        rr__set_error("rr_level_load: mtlvl is NULL");
        return (mt_status)RR_ERR_INVALID;
    }
    rr_level_gpu* lv = (rr_level_gpu*)malloc(sizeof(rr_level_gpu));
    if (!lv) {
        rr__set_error("rr_level_load: out of memory (struct)");
        return (mt_status)RR_ERR_NOMEM;
    }
    uint8_t* copy = (uint8_t*)malloc(size ? size : 1u);
    if (!copy) {
        free(lv);
        rr__set_error("rr_level_load: out of memory (%llu bytes)", (unsigned long long)size);
        return (mt_status)RR_ERR_NOMEM;
    }
    if (size > 0u) memcpy(copy, mtlvl, size);
    rr_status st = rr__level_parse_validate(copy, size, lv);
    if (st != RR_OK) {
        free(copy);
        free(lv);
        return (mt_status)st;
    }
    lv->image = copy;
    lv->size = size;
    prepare_convex_cache(lv);
    rr__clear_error();
    *out = lv;
    return (mt_status)RR_OK;
}

void rr_level_free(rr_level_gpu* lvl) {
    if (!lvl) return;
    free(lvl->image);
    lvl->image = NULL;
    lvl->size = 0;
    lvl->mesi_data = NULL;
    lvl->mesd_data = NULL;
    lvl->texi_data = NULL;
    lvl->texd_data = NULL;
    lvl->lmpi_data = NULL;
    lvl->lmpd_data = NULL;
    lvl->bspl_data = NULL;
    lvl->bsp_count = 0;
    lvl->leaf_data = NULL;
    lvl->leaf_count = 0;
    lvl->pvsd_data = NULL;
    lvl->pvsd_size = 0;
    lvl->grid_data = NULL;
    lvl->grid_size = 0;
    lvl->grid_cell_count = 0;
    lvl->prop_data = NULL;
    lvl->prop_count = 0;
    lvl->octr_data = NULL;
    lvl->octr_count = 0;
    lvl->surf_data = NULL;
    lvl->surf_count = 0;
    lvl->mesh_count = 0;
    lvl->texture_count = 0;
    lvl->lightmap_count = 0;
    free(lvl);
}

mt_status rr_level_info_get(const rr_level_gpu* lvl, rr_level_info* out) {
    rr__clear_error();
    if (!lvl || !out) {
        rr__set_error("rr_level_info_get: NULL level/out");
        return (mt_status)RR_ERR_INVALID;
    }
    if (out->struct_size != (uint32_t)sizeof(rr_level_info)) {
        rr__set_error("rr_level_info_get: struct_size mismatch (%u != %u)",
                      (unsigned)out->struct_size, (unsigned)sizeof(rr_level_info));
        return (mt_status)RR_ERR_INVALID;
    }
    *out = lvl->info;
    out->struct_size = (uint32_t)sizeof(rr_level_info);
    return (mt_status)RR_OK;
}

/* ------------------------------------------------------------- CPU probes */

typedef struct {
    uint32_t collider_id;
    uint32_t surface;
    uint8_t type;
    float pos[3];
    float rot[4];
    float half[3];
} rr_probe_box;

static int read_probe_box(const rr_level_gpu* lvl, const rr_sec* coll, uint32_t i,
                          rr_probe_box* out) {
    uint64_t off = coll->offset + 64ull * (uint64_t)i;
    const uint8_t* p = lvl->image + (size_t)off;
    out->collider_id = rr__rd_u32(p + 0);
    out->type = p[4];
    out->surface = (uint32_t)p[5];
    for (int k = 0; k < 3; k++) out->pos[k] = rr__rd_f32(p + 8 + 4 * k);
    for (int k = 0; k < 4; k++) out->rot[k] = rr__rd_f32(p + 20 + 4 * k);
    for (int k = 0; k < 3; k++) out->half[k] = rr__rd_f32(p + 36 + 4 * k);
    return out->type <= 2u;
}

static int ray_obb(const rr_probe_box* b, const float o[3], const float d[3],
                   float max_t, float* out_t, float nw[3]) {
    float qx = b->rot[0], qy = b->rot[1], qz = b->rot[2], qw = b->rot[3];
    float rx = o[0] - b->pos[0];
    float ry = o[1] - b->pos[1];
    float rz = o[2] - b->pos[2];
    float lo[3], ld[3];
    /* inverse rotation = conjugate quaternion (-x,-y,-z,w) */
    quat_rot(-qx, -qy, -qz, qw, rx, ry, rz, &lo[0], &lo[1], &lo[2]);
    quat_rot(-qx, -qy, -qz, qw, d[0], d[1], d[2], &ld[0], &ld[1], &ld[2]);
    float tmin = 0.0f;
    float tmax = max_t;
    int hit_axis = -1;
    float hit_sign = 0.0f;
    for (int ax = 0; ax < 3; ax++) {
        float oa = lo[ax], da = ld[ax], he = b->half[ax];
        if (da > -1e-8f && da < 1e-8f) {
            if (oa < -he || oa > he) return 0;
            continue;
        }
        float t1 = (-he - oa) / da;
        float t2 = (he - oa) / da;
        float sign;
        if (t1 > t2) {
            float tmp = t1;
            t1 = t2;
            t2 = tmp;
            sign = 1.0f;
        } else {
            sign = -1.0f;
        }
        if (t1 > tmin) {
            tmin = t1;
            hit_axis = ax;
            hit_sign = sign;
        }
        if (t2 < tmax) tmax = t2;
        if (tmin > tmax) return 0;
    }
    if (tmin < 0.0f || tmin > max_t) return 0;
    float ln[3] = { 0.0f, 0.0f, 0.0f };
    if (hit_axis >= 0) ln[hit_axis] = hit_sign;
    else ln[2] = 1.0f;
    quat_rot(qx, qy, qz, qw, ln[0], ln[1], ln[2], &nw[0], &nw[1], &nw[2]);
    *out_t = tmin;
    return 1;
}

/* Exact convex-hull raycast against local half-spaces (planes, outward unit
 * normal, inside = n.p + d <= 0). Ray is transformed into the collider's local
 * frame like ray_obb. Determines the conservative exit/entry interval; the
 * entering plane's normal is the hit normal (rotated back to world). Origin
 * inside the hull yields t = 0 with the local +Z normal (matching OBB). */
static int ray_convex_hull(const rr_probe_box* b, const uint8_t* planes,
                           uint32_t plane_count, const float o[3], const float d[3],
                           float max_t, float* out_t, float nw[3]) {
    if (plane_count == 0u) return 0;
    float qx = b->rot[0], qy = b->rot[1], qz = b->rot[2], qw = b->rot[3];
    float rx = o[0] - b->pos[0];
    float ry = o[1] - b->pos[1];
    float rz = o[2] - b->pos[2];
    float lo[3], ld[3];
    quat_rot(-qx, -qy, -qz, qw, rx, ry, rz, &lo[0], &lo[1], &lo[2]);
    quat_rot(-qx, -qy, -qz, qw, d[0], d[1], d[2], &ld[0], &ld[1], &ld[2]);
    float tin = 0.0f;
    float tout = max_t;
    int enter_plane = -1;
    for (uint32_t j = 0; j < plane_count; j++) {
        const uint8_t* pl = planes + 16u * (size_t)j;
        float nx = rr__rd_f32(pl + 0);
        float ny = rr__rd_f32(pl + 4);
        float nz = rr__rd_f32(pl + 8);
        float pd = rr__rd_f32(pl + 12);
        float num = nx * lo[0] + ny * lo[1] + nz * lo[2] + pd;
        float den = nx * ld[0] + ny * ld[1] + nz * ld[2];
        if (den > -1e-8f && den < 1e-8f) {
            if (num > 0.0f) return 0;
            continue;
        }
        float t = -num / den;
        if (den < 0.0f) {
            if (t > tin) {
                tin = t;
                enter_plane = (int)j;
            }
        } else {
            if (t < tout) tout = t;
        }
        if (tin > tout) return 0;
    }
    if (tin < 0.0f || tin > max_t || tin > tout) return 0;
    float ln[3] = { 0.0f, 0.0f, 1.0f };
    if (enter_plane >= 0) {
        const uint8_t* pl = planes + 16u * (size_t)enter_plane;
        ln[0] = rr__rd_f32(pl + 0);
        ln[1] = rr__rd_f32(pl + 4);
        ln[2] = rr__rd_f32(pl + 8);
    }
    quat_rot(qx, qy, qz, qw, ln[0], ln[1], ln[2], &nw[0], &nw[1], &nw[2]);
    *out_t = tin;
    return 1;
}

mt_status rr_level_raycast(const rr_level_gpu* lvl, const float origin[3],
                           const float dir[3], float max_t, rr_ray_hit* out) {
    rr__clear_error();
    if (!lvl || !origin || !dir || !out) {
        rr__set_error("rr_level_raycast: NULL argument");
        return (mt_status)RR_ERR_INVALID;
    }
    if (!vec_finite(origin, 3) || !vec_finite(dir, 3) || !rf_finite(max_t) || max_t < 0.0f) {
        rr__set_error("rr_level_raycast: non-finite or negative argument");
        return (mt_status)RR_ERR_INVALID;
    }
    if (dir[0] == 0.0f && dir[1] == 0.0f && dir[2] == 0.0f) {
        rr__set_error("rr_level_raycast: zero direction");
        return (mt_status)RR_ERR_INVALID;
    }
    const rr_sec* coll = rr__find_section(lvl, "COLL");
    if (!coll) {
        rr__set_error("rr_level_raycast: level has no COLL section");
        return (mt_status)RR_ERR_INVALID;
    }
    int found = 0;
    float best_t = 0.0f;
    float best_n[3] = { 0.0f, 0.0f, 0.0f };
    rr_probe_box best;
    memset(&best, 0, sizeof(best));
    for (uint32_t i = 0; i < coll->count; i++) {
        rr_probe_box b;
        if (!read_probe_box(lvl, coll, i, &b)) continue;
        float t, n[3];
        int hit;
        if (b.type == 1u && lvl->convex_exact_valid && i == lvl->convex_exact_index) {
            /* T-058: exact convex-hull half-space test (single-convex tail). */
            const uint8_t* planes = lvl->image + (size_t)lvl->convex_plane_offset;
            hit = ray_convex_hull(&b, planes, lvl->convex_plane_count, origin, dir,
                                  max_t, &t, n);
        } else {
            /* box: exact OBB. convex (multi-collider or unparseable tail: canon
             * gap, no per-collider counts) and trimesh (.mtlvl v1 COLL carries
             * no triangle/mesh linkage) use the conservative half_extents OBB. */
            hit = ray_obb(&b, origin, dir, max_t, &t, n);
        }
        if (hit) {
            if (!found || t < best_t) {
                found = 1;
                best_t = t;
                best = b;
                best_n[0] = n[0];
                best_n[1] = n[1];
                best_n[2] = n[2];
            }
        }
    }
    if (!found) {
        rr__set_error("rr_level_raycast: no collider hit within max_t");
        return (mt_status)RR_ERR_INVALID;
    }
    out->struct_size = (uint32_t)sizeof(rr_ray_hit);
    out->t = best_t;
    out->point[0] = origin[0] + dir[0] * best_t;
    out->point[1] = origin[1] + dir[1] * best_t;
    out->point[2] = origin[2] + dir[2] * best_t;
    out->normal[0] = best_n[0];
    out->normal[1] = best_n[1];
    out->normal[2] = best_n[2];
    out->collider_id = best.collider_id;
    out->surface = best.surface;
    return (mt_status)RR_OK;
}

mt_status rr_level_overlap_sphere(const rr_level_gpu* lvl, const float centre[3],
                                  float radius, uint32_t* collider_id) {
    rr__clear_error();
    if (!lvl || !centre || !collider_id) {
        rr__set_error("rr_level_overlap_sphere: NULL argument");
        return (mt_status)RR_ERR_INVALID;
    }
    if (!vec_finite(centre, 3) || !rf_finite(radius) || radius < 0.0f) {
        rr__set_error("rr_level_overlap_sphere: invalid centre/radius");
        return (mt_status)RR_ERR_INVALID;
    }
    const rr_sec* coll = rr__find_section(lvl, "COLL");
    if (!coll) {
        rr__set_error("rr_level_overlap_sphere: level has no COLL section");
        return (mt_status)RR_ERR_INVALID;
    }
    float r2 = radius * radius;
    for (uint32_t i = 0; i < coll->count; i++) {
        rr_probe_box b;
        if (!read_probe_box(lvl, coll, i, &b)) continue;
        float rx = centre[0] - b.pos[0];
        float ry = centre[1] - b.pos[1];
        float rz = centre[2] - b.pos[2];
        float lx, ly, lz;
        quat_rot(-b.rot[0], -b.rot[1], -b.rot[2], b.rot[3],
                 rx, ry, rz, &lx, &ly, &lz);
        float cl[3];
        float l[3] = { lx, ly, lz };
        for (int ax = 0; ax < 3; ax++) {
            float v = l[ax];
            if (v < -b.half[ax]) v = -b.half[ax];
            if (v > b.half[ax]) v = b.half[ax];
            cl[ax] = v;
        }
        float dx = lx - cl[0], dy = ly - cl[1], dz = lz - cl[2];
        if (dx * dx + dy * dy + dz * dz <= r2) {
            *collider_id = b.collider_id;
            return (mt_status)RR_OK;
        }
    }
    rr__set_error("rr_level_overlap_sphere: no collider overlap");
    return (mt_status)RR_ERR_INVALID;
}
