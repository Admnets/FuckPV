/* app_level_colliders.c — перенос COLL .mtlvl в cp_world (T-094, HR-002-2e). */
#include "app_level_colliders.h"

#include "cp_world_geom.h"
#include "rr_level_internal.h"

#include <math.h>
#include <string.h>

#define APP_LEVEL_MAX_MATS 32u

static int f32_fin(float v) {
    uint32_t u;
    memcpy(&u, &v, sizeof(u));
    return (u & 0x7F800000u) != 0x7F800000u;
}

static void quat_rotate(const float q[4], const float v[3], float out[3]) {
    float qx = q[0], qy = q[1], qz = q[2], qw = q[3];
    float n = qx * qx + qy * qy + qz * qz + qw * qw;
    if (!f32_fin(n) || !(n > 1.0e-12f)) {
        qx = 0.0f;
        qy = 0.0f;
        qz = 0.0f;
        qw = 1.0f;
    } else {
        float qn = sqrtf(n);
        qx /= qn;
        qy /= qn;
        qz /= qn;
        qw /= qn;
    }
    float tx = 2.0f * (qy * v[2] - qz * v[1]);
    float ty = 2.0f * (qz * v[0] - qx * v[2]);
    float tz = 2.0f * (qx * v[1] - qy * v[0]);
    out[0] = v[0] + qw * tx + (qy * tz - qz * ty);
    out[1] = v[1] + qw * ty + (qz * tx - qx * tz);
    out[2] = v[2] + qw * tz + (qx * ty - qy * tx);
}

static float clampf(float v, float lo, float hi) {
    if (!(v >= lo))
        return lo;
    if (v > hi)
        return hi;
    return v;
}

/* Материал 0 — штатный дефолт cb_world (0.6 / 0.15 / crash_scale 1.0).
 * Пары (friction, restitution) из COLL дедуплицируются; при переполнении
 * таблицы все коллайдеры остаются на материале 0. */
static int add_material(cb_material *mats, uint32_t *count, float mu, float e) {
    uint32_t i;
    if (!f32_fin(mu))
        mu = 0.6f;
    if (!f32_fin(e))
        e = 0.15f;
    mu = clampf(mu, 0.0f, 1.5f);
    e = clampf(e, 0.0f, 0.6f);
    for (i = 0u; i < *count; i++) {
        float dm = mats[i].friction - mu;
        float de = mats[i].restitution - e;
        if (dm < 0.0f)
            dm = -dm;
        if (de < 0.0f)
            de = -de;
        if (dm <= 1.0e-4f && de <= 1.0e-4f)
            return (int)i;
    }
    if (*count >= APP_LEVEL_MAX_MATS)
        return -1;
    memset(&mats[*count], 0, sizeof(mats[*count]));
    mats[*count].friction = mu;
    mats[*count].restitution = e;
    mats[*count].crash_scale = 1.0f;
    (*count)++;
    return (int)(*count - 1u);
}

/* Локальный AABB вершин convex-коллайдера (хвост COLL) -> центр/полуразмеры
 * в локальной системе коллайдера. Возвращает 1 при успехе. */
static int convex_local_box(const rr_level_gpu *level, const rr_sec *coll, uint32_t coll_index,
                            const float pos[3], const float rot[4], float out_center[3],
                            float out_half[3]) {
    uint64_t hdr_bytes = 64ull * (uint64_t)coll->count;
    const uint8_t *tail;
    uint32_t V, k;
    float mn[3], mx[3], lc[3], rc[3];
    if (!level->convex_exact_valid || level->convex_exact_index != coll_index)
        return 0;
    V = level->convex_vertex_count;
    if (V < 4u || coll->size < hdr_bytes + 12ull * (uint64_t)V)
        return 0;
    tail = level->image + (size_t)(coll->offset + hdr_bytes);
    for (k = 0u; k < 3u; k++) {
        mn[k] = 1.0e30f;
        mx[k] = -1.0e30f;
    }
    for (k = 0u; k < V; k++) {
        const uint8_t *vp = tail + 12u * (size_t)k;
        int a;
        for (a = 0; a < 3; a++) {
            float v = rr__rd_f32(vp + 4 * a);
            if (!f32_fin(v))
                return 0;
            if (v < mn[a])
                mn[a] = v;
            if (v > mx[a])
                mx[a] = v;
        }
    }
    for (k = 0u; k < 3u; k++) {
        if (!(mx[k] > mn[k]))
            return 0;
        lc[k] = 0.5f * (mn[k] + mx[k]);
        out_half[k] = 0.5f * (mx[k] - mn[k]);
    }
    quat_rotate(rot, lc, rc);
    for (k = 0u; k < 3u; k++)
        out_center[k] = pos[k] + rc[k];
    return 1;
}

int app_level_colliders_apply(cp_world *w, const rr_level_gpu *level, uint32_t *out_count) {
    const rr_sec *coll;
    cb_material mats[APP_LEVEL_MAX_MATS];
    uint32_t mat_count = 0u;
    int mats_failed = 0;
    uint32_t added = 0u;
    uint32_t i;

    if (out_count)
        *out_count = 0u;
    if (!w || !level)
        return -1;
    coll = rr__find_section(level, "COLL");
    if (!coll || coll->count == 0u) {
        if (cp_world_finalize_geometry(w) != MT_OK)
            return -1;
        return 0;
    }
    if (coll->size < 64ull * (uint64_t)coll->count)
        return -1;

    for (i = 0u; i < coll->count; i++) {
        const uint8_t *p = level->image + (size_t)(coll->offset + 64ull * (uint64_t)i);
        uint8_t type = p[4];
        uint16_t flags = (uint16_t)((uint16_t)p[6] | ((uint16_t)p[7] << 8));
        float pos[3], rot[4], half[3], center[3];
        cb_obb_desc od;
        int mid;
        int k;

        /* Только твёрдые (solid=1) и доступные дрону (no_drone=16 — пропуск). */
        if ((flags & 1u) == 0u || (flags & 16u) != 0u)
            continue;
        /* box=0, convex=1; trimesh=2 (геометрия в мешах, не в COLL-заголовке)
         * в текущих уровнях отсутствует и пропускается. */
        if (type > 1u)
            continue;
        for (k = 0; k < 3; k++)
            pos[k] = rr__rd_f32(p + 8 + 4 * k);
        for (k = 0; k < 4; k++)
            rot[k] = rr__rd_f32(p + 20 + 4 * k);
        for (k = 0; k < 3; k++)
            half[k] = rr__rd_f32(p + 36 + 4 * k);
        {
            int bad = 0;
            for (k = 0; k < 3; k++) {
                if (!f32_fin(pos[k]) || !f32_fin(half[k]) || !(half[k] > 0.0f))
                    bad = 1;
            }
            for (k = 0; k < 4; k++) {
                if (!f32_fin(rot[k]))
                    bad = 1;
            }
            if (bad)
                continue;
        }
        for (k = 0; k < 3; k++)
            center[k] = pos[k];
        if (type == 1u) {
            float cc[3], ch[3];
            if (convex_local_box(level, coll, i, pos, rot, cc, ch)) {
                for (k = 0; k < 3; k++) {
                    center[k] = cc[k];
                    half[k] = ch[k];
                }
            }
        }
        memset(&od, 0, sizeof(od));
        od.center.x = center[0];
        od.center.y = center[1];
        od.center.z = center[2];
        od.rot.x = rot[0];
        od.rot.y = rot[1];
        od.rot.z = rot[2];
        od.rot.w = rot[3];
        od.half_extents.x = half[0];
        od.half_extents.y = half[1];
        od.half_extents.z = half[2];
        od.flags = CB_OBB_STATIC;
        od.mass_kg = 0.0f;
        mid = -1;
        if (!mats_failed)
            mid = add_material(mats, &mat_count, rr__rd_f32(p + 48), rr__rd_f32(p + 52));
        if (mid < 0) {
            mats_failed = 1;
            od.material_id = 0u;
        } else {
            od.material_id = (uint16_t)mid;
        }
        if (cp_world_add_obb(w, &od, NULL) != MT_OK)
            return -1;
        added++;
    }

    if (!mats_failed && mat_count > 0u) {
        if (cp_world_set_materials(w, mats, mat_count) != MT_OK)
            return -1;
    }
    if (cp_world_finalize_geometry(w) != MT_OK)
        return -1;
    if (out_count)
        *out_count = added;
    return (int)added;
}
