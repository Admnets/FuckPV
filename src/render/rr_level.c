/* rr_level.c — CPU .mtlvl loader/inspector/probes (no GL, T-009 slice 1).
 *
 * Public API implemented here:
 *   rr_level_load, rr_level_free, rr_level_info_get,
 *   rr_upload_level (stub RR_ERR_GL), rr_level_unload, rr_level_id,
 *   rr_level_raycast, rr_level_overlap_sphere.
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

mt_status rr_upload_level(const rr_level_gpu* lvl) {
    rr__clear_error();
    if (!lvl) {
        rr__set_error("rr_upload_level: NULL level");
        return (mt_status)RR_ERR_INVALID;
    }
    rr__set_error("rr_upload_level: GL renderer not implemented (T-009 slice 1)");
    return (mt_status)RR_ERR_GL;
}

void rr_level_unload(void) {
    rr__clear_error();
}

uint32_t rr_level_id(void) {
    return 0u;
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
    return out->type == 0u || out->type == 1u;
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
    float best_t = max_t;
    float best_n[3] = { 0.0f, 0.0f, 0.0f };
    rr_probe_box best;
    memset(&best, 0, sizeof(best));
    for (uint32_t i = 0; i < coll->count; i++) {
        rr_probe_box b;
        if (!read_probe_box(lvl, coll, i, &b)) continue;
        float t, n[3];
        if (ray_obb(&b, origin, dir, max_t, &t, n)) {
            if (!found || t < best_t) {
                found = 1;
                best_t = t;
                best = b;
                best_n[0] = n[0]; best_n[1] = n[1]; best_n[2] = n[2];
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
