/* cb_collide.c — BVH, узкая фаза, CCD, импульсы, триггеры, raycast/overlap. */
#include "cb_internal.h"

#define CB_BIG_F 1.0e30f

static mt_vec3 tri_vertex(const cb_world* w, uint32_t tri, int k) {
    uint32_t i = w->indices[3u * tri + (uint32_t)k];
    return cb_v3(w->verts[3u * i + 0u], w->verts[3u * i + 1u], w->verts[3u * i + 2u]);
}

static float tri_area2(const mt_vec3 a, const mt_vec3 b, const mt_vec3 c) {
    mt_vec3 ab = cb_v3_sub(b, a);
    mt_vec3 ac = cb_v3_sub(c, a);
    mt_vec3 cr = cb_v3_cross(ab, ac);
    return cb_v3_dot(cr, cr);
}

static uint32_t float_to_mono(float f) {
    uint32_t b = mt_f32_bits(f);
    if (b & 0x80000000u) return ~b;
    return b | 0x80000000u;
}

static void closest_point_tri(mt_vec3 p, mt_vec3 a, mt_vec3 b, mt_vec3 c,
                              mt_vec3* out) {
    mt_vec3 ab = cb_v3_sub(b, a);
    mt_vec3 ac = cb_v3_sub(c, a);
    mt_vec3 ap = cb_v3_sub(p, a);
    float d1 = cb_v3_dot(ab, ap);
    float d2 = cb_v3_dot(ac, ap);
    if (d1 <= 0.0f && d2 <= 0.0f) { *out = a; return; }

    mt_vec3 bp = cb_v3_sub(p, b);
    float d3 = cb_v3_dot(ab, bp);
    float d4 = cb_v3_dot(ac, bp);
    if (d3 >= 0.0f && d4 <= d3) { *out = b; return; }

    float vc = d1 * d4 - d3 * d2;
    if (vc <= 0.0f && d1 >= 0.0f && d3 <= 0.0f) {
        float den = d1 - d3;
        float v = (den != 0.0f) ? (d1 / den) : 0.0f;
        *out = cb_v3_add(a, cb_v3_scale(ab, v));
        return;
    }

    mt_vec3 cp = cb_v3_sub(p, c);
    float d5 = cb_v3_dot(ab, cp);
    float d6 = cb_v3_dot(ac, cp);
    if (d6 >= 0.0f && d5 <= d6) { *out = c; return; }

    float vb = d5 * d2 - d1 * d6;
    if (vb <= 0.0f && d2 >= 0.0f && d6 <= 0.0f) {
        float den = d2 - d6;
        float w = (den != 0.0f) ? (d2 / den) : 0.0f;
        *out = cb_v3_add(a, cb_v3_scale(ac, w));
        return;
    }

    float va = d3 * d6 - d5 * d4;
    if (va <= 0.0f && (d4 - d3) >= 0.0f && (d5 - d6) >= 0.0f) {
        float den = (d4 - d3) + (d5 - d6);
        float w = (den != 0.0f) ? ((d4 - d3) / den) : 0.0f;
        mt_vec3 bc = cb_v3_sub(c, b);
        *out = cb_v3_add(b, cb_v3_scale(bc, w));
        return;
    }

    float denom = va + vb + vc;
    if (denom == 0.0f) { *out = a; return; }
    float inv = 1.0f / denom;
    float v = vb * inv;
    float w = vc * inv;
    mt_vec3 t1 = cb_v3_scale(ab, v);
    mt_vec3 t2 = cb_v3_scale(ac, w);
    *out = cb_v3_add(a, cb_v3_add(t1, t2));
}

static mt_vec3 tri_normal(mt_vec3 a, mt_vec3 b, mt_vec3 c) {
    mt_vec3 ab = cb_v3_sub(b, a);
    mt_vec3 ac = cb_v3_sub(c, a);
    mt_vec3 n = cb_v3_cross(ab, ac);
    mt_vec3_normalize(&n);
    return n;
}

static int sphere_triangle(mt_vec3 center, float radius, mt_vec3 a, mt_vec3 b, mt_vec3 c,
                           mt_vec3* out_n, mt_vec3* out_point, float* out_pen) {
    mt_vec3 q;
    closest_point_tri(center, a, b, c, &q);
    mt_vec3 d = cb_v3_sub(center, q);
    float d2 = cb_v3_dot(d, d);
    float r2 = radius * radius;
    if (!(d2 < r2)) return 0;
    mt_vec3 n;
    float pen;
    if (d2 > 1.0e-18f) {
        float dist = mt_sqrt(d2);
        if (!(dist > 0.0f)) return 0;
        float inv = 1.0f / dist;
        n = cb_v3_scale(d, inv);
        pen = radius - dist;
    } else {
        n = tri_normal(a, b, c);
        if (!cb_vec_finite(n) || (n.x == 0.0f && n.y == 0.0f && n.z == 0.0f)) return 0;
        pen = radius;
    }
    if (!mt_is_finite(pen) || pen < 0.0f) return 0;
    *out_n = n;
    *out_point = q;
    *out_pen = pen;
    return 1;
}

static float point_aabb_dist2(const cb_obb* o, mt_vec3 p) {
    float dx = 0.0f, dy = 0.0f, dz = 0.0f;
    if (p.x < o->aabb_mn[0]) dx = o->aabb_mn[0] - p.x;
    else if (p.x > o->aabb_mx[0]) dx = p.x - o->aabb_mx[0];
    if (p.y < o->aabb_mn[1]) dy = o->aabb_mn[1] - p.y;
    else if (p.y > o->aabb_mx[1]) dy = p.y - o->aabb_mx[1];
    if (p.z < o->aabb_mn[2]) dz = o->aabb_mn[2] - p.z;
    else if (p.z > o->aabb_mx[2]) dz = p.z - o->aabb_mx[2];
    return dx * dx + dy * dy + dz * dz;
}

static int sphere_obb(mt_vec3 center, float radius, const cb_obb* o,
                      mt_vec3* out_n, mt_vec3* out_point, float* out_pen) {
    mt_vec3 rel = cb_v3_sub(center, o->center);
    mt_vec3 pl;
    mt_quat_unrotate_vec3(&pl, o->rot, rel);
    float hx = o->half.x, hy = o->half.y, hz = o->half.z;
    float qx = mt_clampf(pl.x, -hx, hx);
    float qy = mt_clampf(pl.y, -hy, hy);
    float qz = mt_clampf(pl.z, -hz, hz);
    mt_vec3 ql = cb_v3(qx, qy, qz);
    mt_vec3 dl = cb_v3_sub(pl, ql);
    float d2 = cb_v3_dot(dl, dl);
    float r2 = radius * radius;
    mt_vec3 nl, ptl;
    float pen;
    if (d2 > 0.0f) {
        if (!(d2 < r2)) return 0;
        float dist = mt_sqrt(d2);
        if (!(dist > 0.0f)) return 0;
        nl = cb_v3_scale(dl, 1.0f / dist);
        pen = radius - dist;
        ptl = ql;
    } else {
        float gx = hx - mt_fabsf(pl.x);
        float gy = hy - mt_fabsf(pl.y);
        float gz = hz - mt_fabsf(pl.z);
        float gap;
        int axis;
        if (gx <= gy && gx <= gz) { gap = gx; axis = 0; }
        else if (gy <= gz) { gap = gy; axis = 1; }
        else { gap = gz; axis = 2; }
        float sgn;
        ptl = pl;
        if (axis == 0) {
            sgn = (pl.x >= 0.0f) ? 1.0f : -1.0f;
            nl = cb_v3(sgn, 0.0f, 0.0f);
            ptl.x = sgn * hx;
        } else if (axis == 1) {
            sgn = (pl.y >= 0.0f) ? 1.0f : -1.0f;
            nl = cb_v3(0.0f, sgn, 0.0f);
            ptl.y = sgn * hy;
        } else {
            sgn = (pl.z >= 0.0f) ? 1.0f : -1.0f;
            nl = cb_v3(0.0f, 0.0f, sgn);
            ptl.z = sgn * hz;
        }
        pen = radius + gap;
    }
    if (!mt_is_finite(pen) || pen < 0.0f) return 0;
    mt_vec3 nw, pw;
    mt_quat_rotate_vec3(&nw, o->rot, nl);
    mt_quat_rotate_vec3(&pw, o->rot, ptl);
    *out_n = nw;
    *out_point = cb_v3_add(o->center, pw);
    *out_pen = pen;
    return 1;
}

static float aabb_point_dist2(const cb_bvh_node* n, mt_vec3 p) {
    float dx = 0.0f, dy = 0.0f, dz = 0.0f;
    if (p.x < n->mn[0]) dx = n->mn[0] - p.x;
    else if (p.x > n->mx[0]) dx = p.x - n->mx[0];
    if (p.y < n->mn[1]) dy = n->mn[1] - p.y;
    else if (p.y > n->mx[1]) dy = p.y - n->mx[1];
    if (p.z < n->mn[2]) dz = n->mn[2] - p.z;
    else if (p.z > n->mx[2]) dz = p.z - n->mx[2];
    return dx * dx + dy * dy + dz * dz;
}

static void contact_add(cb_contact* out, uint32_t* count, const cb_contact* c) {
    if (*count < CB_MAX_CONTACTS) {
        out[*count] = *c;
        (*count)++;
        return;
    }
    uint32_t worst = 0;
    float worst_pen = out[0].penetration;
    for (uint32_t i = 1; i < CB_MAX_CONTACTS; i++) {
        if (out[i].penetration < worst_pen) {
            worst_pen = out[i].penetration;
            worst = i;
        }
    }
    if (c->penetration > worst_pen) out[worst] = *c;
}

static void contact_sort(cb_contact* out, uint32_t count) {
    for (uint32_t i = 1; i < count; i++) {
        cb_contact key = out[i];
        uint32_t j = i;
        while (j > 0 && key.key < out[j - 1].key) {
            out[j] = out[j - 1];
            j--;
        }
        out[j] = key;
    }
}

static void add_mesh_contacts(const cb_world* w, uint32_t sphere_id, mt_vec3 center,
                              float radius, uint16_t base_flags, uint16_t material,
                              int16_t motor_index, cb_contact* out, uint32_t* count) {
    if (w->bvh == NULL || w->bvh_tri_count == 0) return;
    uint32_t stack[CB_BVH_STACK];
    uint32_t sp = 0;
    stack[sp++] = 0;
    while (sp > 0) {
        uint32_t ni = stack[--sp];
        const cb_bvh_node* n = &w->bvh[ni];
        float r2 = radius * radius;
        if (aabb_point_dist2(n, center) >= r2) continue;
        if (n->count_or_right == 0u) {
            uint32_t left = n->left_or_first;
            uint32_t right = left + 1u;
            float dl = aabb_point_dist2(&w->bvh[left], center);
            float dr = aabb_point_dist2(&w->bvh[right], center);
            int pushl = (dl < r2);
            int pushr = (dr < r2);
            if (pushl && pushr) {
                if (dl <= dr) {
                    if (sp + 2u <= CB_BVH_STACK) {
                        stack[sp++] = right;
                        stack[sp++] = left;
                    }
                } else {
                    if (sp + 2u <= CB_BVH_STACK) {
                        stack[sp++] = left;
                        stack[sp++] = right;
                    }
                }
            } else if (pushl) {
                if (sp < CB_BVH_STACK) stack[sp++] = left;
            } else if (pushr) {
                if (sp < CB_BVH_STACK) stack[sp++] = right;
            }
        } else {
            uint32_t first = n->left_or_first;
            uint32_t cnt = n->count_or_right;
            for (uint32_t k = 0; k < cnt; k++) {
                uint32_t tri = w->bvh_order[first + k];
                mt_vec3 a = tri_vertex(w, tri, 0);
                mt_vec3 b = tri_vertex(w, tri, 1);
                mt_vec3 c = tri_vertex(w, tri, 2);
                mt_vec3 nrm, pt;
                float pen;
                if (!sphere_triangle(center, radius, a, b, c, &nrm, &pt, &pen)) continue;
                cb_contact ct;
                memset(&ct, 0, sizeof(ct));
                ct.key = ((uint64_t)CB_KIND_STATIC << 56) |
                         ((uint64_t)tri << 24) | ((uint64_t)0 << 8) |
                         (uint64_t)sphere_id;
                ct.point = pt;
                ct.normal = nrm;
                ct.penetration = pen;
                ct.material = (tri < w->tri_count) ? w->tri_material[tri] : material;
                ct.flags = (uint16_t)(base_flags);
                ct.motor_index = motor_index;
                ct.other_vel = cb_v3(0.0f, 0.0f, 0.0f);
                contact_add(out, count, &ct);
            }
        }
    }
}

/* T-125: опорная база тела — 4 сферы радиуса body_radius_m в точках лучей
 * (arm_pos_m) вместо 3 коллинеарных сфер вдоль X. 4 точки образуют невырожденный
 * опорный многоугольник: нормальные реакции получают плечо и ограничивают
 * крен/тангаж при покое на земле. Винтовые сферы (CB_COL_PROPS) остаются в тех
 * же точках с радиусом prop_hit_radius_m. */
static uint32_t cb_build_primitives(const cb_world *w, uint32_t mask, mt_vec3 *offsets,
                                    float *radii, uint16_t *base_flags, int16_t *motor_idx) {
    uint32_t nprim = 0;
    float rb = w->desc.body_radius_m;
    for (uint32_t i = 0; i < CB_MAX_MOTORS; i++) {
        offsets[nprim] =
            cb_v3(w->desc.arm_pos_m[i][0], w->desc.arm_pos_m[i][1], w->desc.arm_pos_m[i][2]);
        radii[nprim] = rb;
        base_flags[nprim] = CB_CONTACT_BODY;
        motor_idx[nprim] = -1;
        nprim++;
    }
    if (mask & CB_COL_PROPS) {
        for (uint32_t i = 0; i < CB_MAX_MOTORS; i++) {
            offsets[nprim] = cb_v3(w->desc.arm_pos_m[i][0], w->desc.arm_pos_m[i][1],
                                   w->desc.arm_pos_m[i][2]);
            radii[nprim] = w->desc.prop_hit_radius_m;
            base_flags[nprim] = CB_CONTACT_PROP;
            motor_idx[nprim] = (int16_t)i;
            nprim++;
        }
    }
    return nprim;
}

/* Плоскость ground_y_m дублирует статический пол уровня (OBB/меш), когда её
 * контакт совпадает по нормали и глубине с контактом того же примитива. */
static int contact_matches_plane(const cb_contact *c, float plane_pen) {
    if (c->normal.y <= 0.99f)
        return 0;
    float d = c->penetration - plane_pen;
    if (d < 0.0f)
        d = -d;
    return d <= 1.0e-4f;
}

void cb_collect_contacts(const cb_world *w, mt_vec3 pos, mt_quat rot, cb_contact *out,
                         uint32_t *out_count) {
    uint32_t count = 0;
    uint32_t mask = w->desc.collision_mask;
    if (mask == 0u) {
        *out_count = 0;
        return;
    }

    mt_vec3 offsets[2u * CB_MAX_MOTORS];
    float radii[2u * CB_MAX_MOTORS];
    uint16_t base_flags[2u * CB_MAX_MOTORS];
    int16_t motor_idx[2u * CB_MAX_MOTORS];
    uint32_t nprim = cb_build_primitives(w, mask, offsets, radii, base_flags, motor_idx);

    for (uint32_t pi = 0; pi < nprim; pi++) {
        uint16_t sid = (uint16_t)pi;
        mt_vec3 off_w = mt_frd_to_world(rot, offsets[pi]);
        mt_vec3 center = cb_v3_add(pos, off_w);
        float radius = radii[pi];
        uint16_t bflags = base_flags[pi];
        int16_t midx = motor_idx[pi];

        if (mask & CB_COL_STATIC) {
            add_mesh_contacts(w, sid, center, radius, bflags, 0u, midx, out, &count);
        }

        if (mask & CB_COL_OBB) {
            float r2 = radius * radius;
            for (uint32_t oi = 0; oi < w->obb_count; oi++) {
                const cb_obb* o = &w->obbs[oi];
                if (!(point_aabb_dist2(o, center) < r2)) continue;
                mt_vec3 nrm, pt;
                float pen;
                if (!sphere_obb(center, radius, o, &nrm, &pt, &pen)) continue;
                cb_contact ct;
                memset(&ct, 0, sizeof(ct));
                ct.key = ((uint64_t)CB_KIND_OBB << 56) |
                         ((uint64_t)oi << 24) | ((uint64_t)0 << 8) | (uint64_t)sid;
                ct.point = pt;
                ct.normal = nrm;
                ct.penetration = pen;
                ct.material = o->material;
                ct.flags = (uint16_t)(bflags | CB_CONTACT_OBB);
                ct.motor_index = midx;
                ct.other_vel = o->vel;
                contact_add(out, &count, &ct);
            }
        }

        if (mask & CB_COL_STATIC) {
            float gy = w->desc.ground_y_m;
            float dist = center.y - gy;
            if (dist < radius) {
                float pen = radius - dist;
                int dup = 0;
                for (uint32_t ci = 0; ci < count; ci++) {
                    if ((uint32_t)(out[ci].key & 0xFFu) != (uint32_t)sid)
                        continue;
                    if (contact_matches_plane(&out[ci], pen)) {
                        dup = 1;
                        break;
                    }
                }
                if (!dup) {
                    cb_contact ct;
                    memset(&ct, 0, sizeof(ct));
                    ct.key = ((uint64_t)CB_KIND_GROUND << 56) | ((uint64_t)0 << 24) |
                             ((uint64_t)0 << 8) | (uint64_t)sid;
                    ct.point = cb_v3(center.x, gy, center.z);
                    ct.normal = cb_v3(0.0f, 1.0f, 0.0f);
                    ct.penetration = pen;
                    ct.material = 0u;
                    ct.flags = (uint16_t)(bflags | CB_CONTACT_GROUND);
                    ct.motor_index = midx;
                    ct.other_vel = cb_v3(0.0f, 0.0f, 0.0f);
                    contact_add(out, &count, &ct);
                }
            }
        }
    }

    contact_sort(out, count);
    *out_count = count;
}

/* ---------- nearest distance query (for CCD) ---------- */

static void box_closest(const cb_obb* o, mt_vec3 p, float* out_dist, mt_vec3* out_n,
                        uint16_t* out_mat, uint32_t* out_kind, uint32_t* out_idx) {
    mt_vec3 rel = cb_v3_sub(p, o->center);
    mt_vec3 pl;
    mt_quat_unrotate_vec3(&pl, o->rot, rel);
    float hx = o->half.x, hy = o->half.y, hz = o->half.z;
    float qx = mt_clampf(pl.x, -hx, hx);
    float qy = mt_clampf(pl.y, -hy, hy);
    float qz = mt_clampf(pl.z, -hz, hz);
    mt_vec3 dl = cb_v3(pl.x - qx, pl.y - qy, pl.z - qz);
    float d2 = cb_v3_dot(dl, dl);
    mt_vec3 nl;
    float dist;
    if (d2 > 0.0f) {
        dist = mt_sqrt(d2);
        if (dist > 0.0f) nl = cb_v3_scale(dl, 1.0f / dist);
        else nl = cb_v3(0.0f, 1.0f, 0.0f);
    } else {
        float gx = hx - mt_fabsf(pl.x);
        float gy = hy - mt_fabsf(pl.y);
        float gz = hz - mt_fabsf(pl.z);
        if (gx <= gy && gx <= gz) {
            float s = (pl.x >= 0.0f) ? 1.0f : -1.0f;
            nl = cb_v3(s, 0.0f, 0.0f);
        } else if (gy <= gz) {
            float s = (pl.y >= 0.0f) ? 1.0f : -1.0f;
            nl = cb_v3(0.0f, s, 0.0f);
        } else {
            float s = (pl.z >= 0.0f) ? 1.0f : -1.0f;
            nl = cb_v3(0.0f, 0.0f, s);
        }
        dist = 0.0f; /* inside solid box: immediate overlap */
    }
    mt_vec3 nw;
    mt_quat_rotate_vec3(&nw, o->rot, nl);
    *out_dist = dist;
    *out_n = nw;
    *out_mat = o->material;
    *out_kind = CB_KIND_OBB;
    *out_idx = 0u;
}

void cb_world_distance(const cb_world* w, mt_vec3 p, uint32_t mask, float* out_dist,
                       mt_vec3* out_normal, uint16_t* out_material,
                       uint32_t* out_kind, uint32_t* out_index) {
    float best_d = CB_BIG_F;
    mt_vec3 best_n = cb_v3(0.0f, 1.0f, 0.0f);
    uint16_t best_mat = 0u;
    uint32_t best_kind = CB_KIND_STATIC;
    uint32_t best_idx = 0u;

    if (mask & CB_COL_STATIC) {
        float gy = w->desc.ground_y_m;
        float d = p.y - gy;
        if (mt_is_finite(d) && d < best_d) {
            best_d = d;
            best_n = cb_v3(0.0f, 1.0f, 0.0f);
            best_mat = 0u;
            best_kind = CB_KIND_GROUND;
            best_idx = 0u;
        }
    }
    if (mask & CB_COL_OBB) {
        uint32_t obb_idx = 0u;
        for (uint32_t i = 0; i < w->obb_count; i++) {
            float d;
            mt_vec3 n;
            uint16_t mat;
            uint32_t kind, idx;
            if (best_d < CB_BIG_F) {
                float bd2 = point_aabb_dist2(&w->obbs[i], p);
                if (bd2 >= best_d * best_d) { obb_idx++; continue; }
            }
            box_closest(&w->obbs[i], p, &d, &n, &mat, &kind, &idx);
            if (mt_is_finite(d) && d < best_d) {
                best_d = d;
                best_n = n;
                best_mat = mat;
                best_kind = kind;
                best_idx = obb_idx;
            }
            obb_idx++;
        }
    }
    if ((mask & CB_COL_STATIC) && w->bvh != NULL && w->bvh_tri_count > 0 && best_d > 0.0f) {
        uint32_t stack[CB_BVH_STACK];
        uint32_t sp = 0;
        stack[sp++] = 0;
        float best_d2 = best_d * best_d;
        while (sp > 0) {
            uint32_t ni = stack[--sp];
            const cb_bvh_node* n = &w->bvh[ni];
            if (aabb_point_dist2(n, p) >= best_d2) continue;
            if (n->count_or_right == 0u) {
                uint32_t left = n->left_or_first;
                uint32_t right = left + 1u;
                float dl = aabb_point_dist2(&w->bvh[left], p);
                float dr = aabb_point_dist2(&w->bvh[right], p);
                int pushl = (dl < best_d2);
                int pushr = (dr < best_d2);
                if (pushl && pushr) {
                    if (dl <= dr) {
                        if (sp + 2u <= CB_BVH_STACK) {
                            stack[sp++] = right;
                            stack[sp++] = left;
                        }
                    } else {
                        if (sp + 2u <= CB_BVH_STACK) {
                            stack[sp++] = left;
                            stack[sp++] = right;
                        }
                    }
                } else if (pushl) {
                    if (sp < CB_BVH_STACK) stack[sp++] = left;
                } else if (pushr) {
                    if (sp < CB_BVH_STACK) stack[sp++] = right;
                }
            } else {
                uint32_t first = n->left_or_first;
                uint32_t cnt = n->count_or_right;
                for (uint32_t k = 0; k < cnt; k++) {
                    uint32_t tri = w->bvh_order[first + k];
                    mt_vec3 a = tri_vertex(w, tri, 0);
                    mt_vec3 b = tri_vertex(w, tri, 1);
                    mt_vec3 c = tri_vertex(w, tri, 2);
                    mt_vec3 q;
                    closest_point_tri(p, a, b, c, &q);
                    mt_vec3 dd = cb_v3_sub(p, q);
                    float d2 = cb_v3_dot(dd, dd);
                    if (d2 < best_d2) {
                        float dist = mt_sqrt(d2);
                        mt_vec3 nrm;
                        if (dist > 1.0e-7f) {
                            nrm = cb_v3_scale(dd, 1.0f / dist);
                        } else {
                            nrm = tri_normal(a, b, c);
                        }
                        best_d2 = d2;
                        best_d = dist;
                        best_n = nrm;
                        best_mat = (tri < w->tri_count) ? w->tri_material[tri] : 0u;
                        best_kind = CB_KIND_STATIC;
                        best_idx = tri;
                    }
                }
            }
        }
    }
    *out_dist = best_d;
    *out_normal = best_n;
    *out_material = best_mat;
    *out_kind = best_kind;
    *out_index = best_idx;
}

/* ---------- CCD ---------- */

int cb_ccd_sweep(const cb_world* w, mt_vec3 p0, mt_vec3 dpos, mt_quat rot,
                 float dt, float* out_t, cb_contact* out_contact) {
    (void)dt;
    uint32_t mask = w->desc.collision_mask;
    if (mask == 0u) return 0;
    float dlen = mt_vec3_len(dpos);
    if (!(dlen > 1.0e-6f) || !mt_is_finite(dlen)) return 0;

    mt_vec3 offsets[2u * CB_MAX_MOTORS];
    float radii[2u * CB_MAX_MOTORS];
    uint16_t base_flags[2u * CB_MAX_MOTORS];
    int16_t motor_idx[2u * CB_MAX_MOTORS];
    uint32_t nprim = cb_build_primitives(w, mask, offsets, radii, base_flags, motor_idx);

    float best_t = 2.0f;
    cb_contact best_ct;
    memset(&best_ct, 0, sizeof(best_ct));
    int found = 0;

    for (uint32_t pi = 0; pi < nprim; pi++) {
        mt_vec3 off_w = mt_frd_to_world(rot, offsets[pi]);
        mt_vec3 c0 = cb_v3_add(p0, off_w);
        float radius = radii[pi];
        float t = 0.0f;
        int hit = 0;
        float hdist = 0.0f;
        mt_vec3 hn = cb_v3(0.0f, 1.0f, 0.0f);
        uint16_t hmat = 0u;
        uint32_t hkind = CB_KIND_STATIC;
        uint32_t hidx = 0u;
        for (int it = 0; it < 8; it++) {
            mt_vec3 c = cb_v3_add(c0, cb_v3_scale(dpos, t));
            float dist;
            mt_vec3 nrm;
            uint16_t mat;
            uint32_t kind, idx;
            cb_world_distance(w, c, mask, &dist, &nrm, &mat, &kind, &idx);
            float d = dist - radius;
            if (!mt_is_finite(d)) break;
            if (d <= 1.0e-4f) {
                hit = 1;
                hdist = dist;
                hn = nrm;
                hmat = mat;
                hkind = kind;
                hidx = idx;
                break;
            }
            float step = d / dlen;
            if (!(step > 0.0f)) { hit = 1; hdist = dist; hn = nrm; hmat = mat;
                                  hkind = kind; hidx = idx; break; }
            t = t + step;
            if (t >= 1.0f) { t = 1.0f; break; }
        }
        if (hit && t < best_t) {
            best_t = t;
            found = 1;
            mt_vec3 c = cb_v3_add(c0, cb_v3_scale(dpos, t));
            mt_vec3 surf = cb_v3_sub(c, cb_v3_scale(hn, hdist));
            cb_contact ct;
            memset(&ct, 0, sizeof(ct));
            uint32_t sid = pi;
            ct.key = ((uint64_t)hkind << 56) | ((uint64_t)hidx << 24) |
                     ((uint64_t)0 << 8) | (uint64_t)sid;
            ct.point = surf;
            ct.normal = hn;
            float pen = radius - hdist;
            if (!(pen > 0.0f)) pen = 0.0f;
            ct.penetration = pen;
            ct.material = hmat;
            uint16_t fl = base_flags[pi];
            if (hkind == CB_KIND_GROUND) fl |= CB_CONTACT_GROUND;
            if (hkind == CB_KIND_OBB) fl |= CB_CONTACT_OBB;
            ct.flags = fl;
            ct.motor_index = motor_idx[pi];
            if (hkind == CB_KIND_OBB && hidx < w->obb_count) {
                ct.other_vel = w->obbs[hidx].vel;
            } else {
                ct.other_vel = cb_v3(0.0f, 0.0f, 0.0f);
            }
            best_ct = ct;
        }
    }
    if (!found) return 0;
    *out_t = best_t;
    *out_contact = best_ct;
    return 1;
}

/* ---------- contact solver ---------- */

static void get_material_params(const cb_world* w, uint16_t id, float* mu, float* e,
                                float* cs) {
    float f = 0.6f, r = 0.15f, c = 1.0f;
    if (w->materials != NULL && id < w->material_count) {
        f = w->materials[id].friction;
        r = w->materials[id].restitution;
        c = w->materials[id].crash_scale;
    }
    if (!mt_is_finite(f)) f = 0.6f;
    if (!mt_is_finite(r)) r = 0.15f;
    if (!mt_is_finite(c) || c <= 0.0f) c = 1.0f;
    *mu = f;
    *e = r;
    *cs = c;
}

static float effective_mass(const cb_world* w, mt_vec3 r_frd, mt_vec3 dir_world) {
    mt_vec3 dir_frd = mt_world_to_frd(w->rot, dir_world);
    mt_vec3 c = cb_v3_cross(r_frd, dir_frd);
    const float* J = w->inv_inertia;
    float j0 = J[0] * c.x + J[1] * c.y + J[2] * c.z;
    float j1 = J[3] * c.x + J[4] * c.y + J[5] * c.z;
    float j2 = J[6] * c.x + J[7] * c.y + J[8] * c.z;
    float krot = c.x * j0 + c.y * j1 + c.z * j2;
    float K = w->inv_mass + krot;
    if (!mt_is_finite(K) || K < 1.0e-9f) K = 1.0e-9f;
    return K;
}

static void apply_impulse(cb_world* w, mt_vec3 r_world, mt_vec3 J_world) {
    w->vel.x = w->vel.x + J_world.x * w->inv_mass;
    w->vel.y = w->vel.y + J_world.y * w->inv_mass;
    w->vel.z = w->vel.z + J_world.z * w->inv_mass;
    mt_vec3 tq_w = cb_v3_cross(r_world, J_world);
    mt_vec3 tq_f = mt_world_to_frd(w->rot, tq_w);
    const float* J = w->inv_inertia;
    float dx = J[0] * tq_f.x + J[1] * tq_f.y + J[2] * tq_f.z;
    float dy = J[3] * tq_f.x + J[4] * tq_f.y + J[5] * tq_f.z;
    float dz = J[6] * tq_f.x + J[7] * tq_f.y + J[8] * tq_f.z;
    w->omega.x = w->omega.x + dx;
    w->omega.y = w->omega.y + dy;
    w->omega.z = w->omega.z + dz;
}

static mt_vec3 body_point_vel(const cb_world* w, mt_vec3 r_frd) {
    mt_vec3 wr = cb_v3_cross(w->omega, r_frd);
    mt_vec3 vw = mt_frd_to_world(w->rot, wr);
    return cb_v3_add(w->vel, vw);
}

static void tangent_basis(mt_vec3 n, mt_vec3* t1, mt_vec3* t2) {
    mt_vec3 up = cb_v3(0.0f, 1.0f, 0.0f);
    float d = cb_v3_dot(n, up);
    if (mt_fabsf(d) < 0.99f) {
        *t1 = cb_v3_cross(n, up);
    } else {
        *t1 = cb_v3(1.0f, 0.0f, 0.0f);
    }
    mt_vec3_normalize(t1);
    if (!cb_vec_finite(*t1) || (t1->x == 0.0f && t1->y == 0.0f && t1->z == 0.0f)) {
        *t1 = cb_v3(1.0f, 0.0f, 0.0f);
    }
    *t2 = cb_v3_cross(n, *t1);
    mt_vec3_normalize(t2);
}

void cb_solve_contacts(cb_world* w, cb_contact* contacts, uint32_t count, float dt) {
    if (count == 0u) return;
    const cb_desc* d = &w->desc;
    uint32_t niter = d->contact_iterations;
    if (niter == 0u) niter = 8u;
    if (niter > 32u) niter = 32u;

    /* moment of inertia tensor product helper */
    float Iw[3];
    Iw[0] = w->inertia[0] * w->omega.x + w->inertia[1] * w->omega.y + w->inertia[2] * w->omega.z;
    Iw[1] = w->inertia[3] * w->omega.x + w->inertia[4] * w->omega.y + w->inertia[5] * w->omega.z;
    Iw[2] = w->inertia[6] * w->omega.x + w->inertia[7] * w->omega.y + w->inertia[8] * w->omega.z;
    float wIw = w->omega.x * Iw[0] + w->omega.y * Iw[1] + w->omega.z * Iw[2];
    float Er = 0.5f * wIw * 0.15f;
    if (!(Er >= 0.0f) || !mt_is_finite(Er)) Er = 0.0f;

    float max_energy = 0.0f;
    float max_pen = -1.0f;
    uint32_t max_pen_idx = 0u;
    int any_crash = 0;

    for (uint32_t ci = 0; ci < count; ci++) {
        cb_contact* c = &contacts[ci];
        mt_vec3 r_world = cb_v3_sub(c->point, w->pos);
        mt_vec3 r_frd = mt_world_to_frd(w->rot, r_world);
        mt_vec3 vb = body_point_vel(w, r_frd);
        mt_vec3 vrel = cb_v3_sub(vb, c->other_vel);
        float vn = cb_v3_dot(vrel, c->normal);
        float En = 0.0f;
        if (vn < 0.0f) {
            En = 0.5f * w->mass * vn * vn;
        }
        float E = En + Er;
        if (!mt_is_finite(E)) E = 0.0f;
        c->impact_energy = E;
        if (E > max_energy) max_energy = E;
        if (c->penetration > max_pen) {
            max_pen = c->penetration;
            max_pen_idx = ci;
        }

        float mu, e, cs;
        get_material_params(w, c->material, &mu, &e, &cs);
        if (c->flags & CB_CONTACT_BODY) {
            float thr = d->crash_energy_j * cs;
            if (mt_is_finite(thr) && E >= thr) any_crash = 1;
        }
        if (c->flags & CB_CONTACT_PROP) {
            float thr = d->prop_crash_energy_j * cs;
            mt_vec3 vtan = cb_v3_sub(vrel, cb_v3_scale(c->normal, vn));
            float vt = mt_vec3_len(vtan);
            int damaged = 0;
            if (mt_is_finite(thr) && E >= thr) damaged = 1;
            if (vt > 8.0f) damaged = 1;
            if (damaged && c->motor_index >= 0 && c->motor_index < (int16_t)CB_MAX_MOTORS) {
                w->prop_damage[c->motor_index] = 0.6f;
            }
        }
        w->contact_flags |= (uint32_t)c->flags;
        if (c->normal.y > 0.999f) w->contact_flags |= CB_CONTACT_GROUND;
    }

    if (count > 0u) {
        if (max_energy > w->last_impact_energy) w->last_impact_energy = max_energy;
        w->last_contact_point = contacts[max_pen_idx].point;
        w->last_contact_normal = contacts[max_pen_idx].normal;
    }
    if (any_crash && w->crash_state == 0u) {
        w->crash_state = 1u;
        w->crash_timer = 0.0f;
        w->flags |= CB_FLAG_CRASHED;
    }

    for (uint32_t it = 0; it < niter; it++) {
        for (uint32_t ci = 0; ci < count; ci++) {
            cb_contact* c = &contacts[ci];
            mt_vec3 r_world = cb_v3_sub(c->point, w->pos);
            mt_vec3 r_frd = mt_world_to_frd(w->rot, r_world);
            mt_vec3 vb = body_point_vel(w, r_frd);
            mt_vec3 vrel = cb_v3_sub(vb, c->other_vel);
            float vn = cb_v3_dot(vrel, c->normal);
            float mu, e, cs;
            get_material_params(w, c->material, &mu, &e, &cs);
            if (vn > -0.5f) e = 0.0f;
            float K = effective_mass(w, r_frd, c->normal);
            float desired = 0.0f;
            if (vn < 0.0f) {
                float num = -(1.0f + e) * vn;
                desired = num / K;
            }
            float jn_new = c->jn + desired;
            if (!(jn_new > 0.0f)) jn_new = 0.0f;
            float dj = jn_new - c->jn;
            c->jn = jn_new;
            if (dj != 0.0f) {
                mt_vec3 J = cb_v3_scale(c->normal, dj);
                apply_impulse(w, r_world, J);
            }
            if (mu > 0.0f && c->jn > 0.0f) {
                mt_vec3 t1, t2;
                tangent_basis(c->normal, &t1, &t2);
                for (int ti = 0; ti < 2; ti++) {
                    mt_vec3 t = (ti == 0) ? t1 : t2;
                    vb = body_point_vel(w, r_frd);
                    vrel = cb_v3_sub(vb, c->other_vel);
                    float vt = cb_v3_dot(vrel, t);
                    float Kt = effective_mass(w, r_frd, t);
                    float des_t = -(vt / Kt);
                    float old_t = (ti == 0) ? c->jt1 : c->jt2;
                    float new_t = old_t + des_t;
                    float lim = mu * c->jn;
                    if (new_t > lim) new_t = lim;
                    if (new_t < -lim) new_t = -lim;
                    float dtj = new_t - old_t;
                    if (ti == 0) c->jt1 = new_t; else c->jt2 = new_t;
                    if (dtj != 0.0f) {
                        mt_vec3 J = cb_v3_scale(t, dtj);
                        apply_impulse(w, r_world, J);
                    }
                }
            }
        }
    }

    float beta = d->contact_baumgarte;
    if (!mt_is_finite(beta) || beta < 0.0f) beta = 0.0f;
    if (beta > 1.0f) beta = 1.0f;
    float slop = d->contact_slop_m;
    if (!mt_is_finite(slop) || slop < 0.0f) slop = 0.0f;
    for (uint32_t ci = 0; ci < count; ci++) {
        const cb_contact* c = &contacts[ci];
        float pen = c->penetration - slop;
        if (pen > 0.0f) {
            float corr = beta * pen;
            w->pos.x = w->pos.x + c->normal.x * corr;
            w->pos.y = w->pos.y + c->normal.y * corr;
            w->pos.z = w->pos.z + c->normal.z * corr;
        }
    }
    (void)dt;
}

/* ---------- triggers ---------- */

static void trigger_hit_sort(cb_trigger_hit* hits, uint32_t n) {
    for (uint32_t i = 1; i < n; i++) {
        cb_trigger_hit key = hits[i];
        uint32_t j = i;
        while (j > 0) {
            const cb_trigger_hit* prev = &hits[j - 1];
            int less = (key.t_cross < prev->t_cross);
            int eq = (key.t_cross == prev->t_cross) && (key.trigger_id < prev->trigger_id);
            if (!less && !eq) break;
            hits[j] = hits[j - 1];
            j--;
        }
        hits[j] = key;
    }
}

void cb_triggers_step(cb_world* w, mt_vec3 p_prev, mt_vec3 p_now) {
    w->trig_hit_count = 0u;
    if (w->trigger_count == 0u) return;
    mt_vec3 seg = cb_v3_sub(p_now, p_prev);
    for (uint32_t i = 0; i < w->trigger_count; i++) {
        const cb_trigger_desc* t = &w->triggers[i];
        mt_vec3 a0, a1;
        mt_vec3 rel0 = cb_v3_sub(p_prev, t->center);
        mt_vec3 rel1 = cb_v3_sub(p_now, t->center);
        mt_quat_unrotate_vec3(&a0, t->rot, rel0);
        mt_quat_unrotate_vec3(&a1, t->rot, rel1);
        mt_vec3 nw = t->normal;
        mt_vec3 nl;
        mt_quat_unrotate_vec3(&nl, t->rot, nw);
        float d0 = cb_v3_dot(a0, nl);
        float d1 = cb_v3_dot(a1, nl);
        if (d0 == d1) continue;
        if ((d0 > 0.0f && d1 > 0.0f) || (d0 < 0.0f && d1 < 0.0f)) continue;
        float tparam = d0 / (d0 - d1);
        if (!(tparam >= 0.0f && tparam <= 1.0f)) continue;
        mt_vec3 q = cb_v3_add(a0, cb_v3_scale(cb_v3_sub(a1, a0), tparam));
        if (mt_fabsf(q.x) > t->half_extents.x) continue;
        if (mt_fabsf(q.y) > t->half_extents.y) continue;
        if (mt_fabsf(q.z) > t->half_extents.z) continue;
        cb_trigger_hit hit;
        memset(&hit, 0, sizeof(hit));
        hit.trigger_id = t->id;
        hit.flags = (d1 > d0) ? 1u : 2u;
        hit.tick = (uint32_t)w->tick;
        hit.t_cross = tparam;
        hit.point_world = cb_v3_add(p_prev, cb_v3_scale(seg, tparam));
        if (w->trig_hit_count < CB_TRIGGER_HITS_MAX) {
            w->trig_hits[w->trig_hit_count++] = hit;
        }
        if (t->is_checkpoint) {
            w->last_checkpoint.pos = hit.point_world;
            w->last_checkpoint.rot = w->rot;
            w->last_checkpoint.vel = cb_v3(0.0f, 0.0f, 0.0f);
            w->last_checkpoint.ang_vel = cb_v3(0.0f, 0.0f, 0.0f);
        }
    }
    trigger_hit_sort(w->trig_hits, w->trig_hit_count);
}

/* ---------- BVH build ---------- */

typedef struct {
    cb_world* w;
    float* centroids;     /* tri_count * 3 */
    uint32_t* order;      /* valid count */
    uint32_t* tmp;        /* valid count */
    cb_bvh_node* nodes;
    uint32_t next_free;
} cb_bvh_build_ctx;

static void radix_sort_range(cb_bvh_build_ctx* ctx, uint32_t l, uint32_t r,
                             int axis) {
    uint32_t n = r - l;
    if (n <= 1u) return;
    uint32_t count[256];
    for (int pass = 0; pass < 8; pass++) {
        for (int i = 0; i < 256; i++) count[i] = 0u;
        int shift = pass * 8;
        for (uint32_t i = 0; i < n; i++) {
            uint32_t tri = ctx->order[l + i];
            float cval = ctx->centroids[3u * tri + (uint32_t)axis];
            uint64_t key = ((uint64_t)float_to_mono(cval) << 32) | (uint64_t)tri;
            uint32_t byte = (uint32_t)((key >> shift) & 0xFFu);
            count[byte]++;
        }
        uint32_t sum = 0u;
        for (int i = 0; i < 256; i++) {
            uint32_t c = count[i];
            count[i] = sum;
            sum += c;
        }
        for (uint32_t i = 0; i < n; i++) {
            uint32_t tri = ctx->order[l + i];
            float cval = ctx->centroids[3u * tri + (uint32_t)axis];
            uint64_t key = ((uint64_t)float_to_mono(cval) << 32) | (uint64_t)tri;
            uint32_t byte = (uint32_t)((key >> shift) & 0xFFu);
            uint32_t pos = count[byte]++;
            ctx->tmp[pos] = tri;
        }
        for (uint32_t i = 0; i < n; i++) ctx->order[l + i] = ctx->tmp[i];
    }
}

static void build_node(cb_bvh_build_ctx* ctx, uint32_t ni, uint32_t l, uint32_t r,
                       uint32_t depth) {
    cb_bvh_node* node = &ctx->nodes[ni];
    const cb_world* w = ctx->w;
    float mnx = CB_BIG_F, mny = CB_BIG_F, mnz = CB_BIG_F;
    float mxx = -CB_BIG_F, mxy = -CB_BIG_F, mxz = -CB_BIG_F;
    uint32_t n = r - l;
    for (uint32_t i = l; i < r; i++) {
        uint32_t tri = ctx->order[i];
        mt_vec3 a = tri_vertex(w, tri, 0);
        mt_vec3 b = tri_vertex(w, tri, 1);
        mt_vec3 c = tri_vertex(w, tri, 2);
        float xs[3] = { a.x, b.x, c.x };
        float ys[3] = { a.y, b.y, c.y };
        float zs[3] = { a.z, b.z, c.z };
        for (int k = 0; k < 3; k++) {
            if (xs[k] < mnx) mnx = xs[k];
            if (xs[k] > mxx) mxx = xs[k];
            if (ys[k] < mny) mny = ys[k];
            if (ys[k] > mxy) mxy = ys[k];
            if (zs[k] < mnz) mnz = zs[k];
            if (zs[k] > mxz) mxz = zs[k];
        }
    }
    node->mn[0] = mnx; node->mn[1] = mny; node->mn[2] = mnz;
    node->mx[0] = mxx; node->mx[1] = mxy; node->mx[2] = mxz;

    if (n <= CB_BVH_LEAF_MAX || depth >= CB_BVH_MAX_DEPTH) {
        node->left_or_first = l;
        node->count_or_right = n;
        return;
    }

    float cmin[3] = { CB_BIG_F, CB_BIG_F, CB_BIG_F };
    float cmax[3] = { -CB_BIG_F, -CB_BIG_F, -CB_BIG_F };
    for (uint32_t i = l; i < r; i++) {
        uint32_t tri = ctx->order[i];
        for (int ax = 0; ax < 3; ax++) {
            float c = ctx->centroids[3u * tri + (uint32_t)ax];
            if (c < cmin[ax]) cmin[ax] = c;
            if (c > cmax[ax]) cmax[ax] = c;
        }
    }
    float dx = cmax[0] - cmin[0];
    float dy = cmax[1] - cmin[1];
    float dz = cmax[2] - cmin[2];
    int axis = 0;
    float best = dx;
    if (dy > best) { best = dy; axis = 1; }
    if (dz > best) { best = dz; axis = 2; }

    radix_sort_range(ctx, l, r, axis);
    uint32_t m = l + n / 2u;
    uint32_t left = ctx->next_free;
    ctx->next_free += 2u;
    node->left_or_first = left;
    node->count_or_right = 0u;
    build_node(ctx, left, l, m, depth + 1u);
    build_node(ctx, left + 1u, m, r, depth + 1u);
}

int cb_bvh_build(cb_world* w) {
    w->bvh = NULL;
    w->bvh_order = NULL;
    w->bvh_node_count = 0u;
    w->bvh_tri_count = 0u;
    if (w->tri_count == 0u) return 0;

    uint32_t valid = 0u;
    for (uint32_t t = 0; t < w->tri_count; t++) {
        mt_vec3 a = tri_vertex(w, t, 0);
        mt_vec3 b = tri_vertex(w, t, 1);
        mt_vec3 c = tri_vertex(w, t, 2);
        float a2 = tri_area2(a, b, c);
        if (mt_is_finite(a2) && a2 >= 1.0e-24f) valid++;
    }
    if (valid == 0u) return 0;

    float* centroids = (float*)cb_sys_alloc(w, (size_t)w->tri_count * 3u * sizeof(float), 16);
    uint32_t* order = (uint32_t*)cb_sys_alloc(w, (size_t)valid * sizeof(uint32_t), 16);
    uint32_t* tmp = (uint32_t*)cb_sys_alloc(w, (size_t)valid * sizeof(uint32_t), 16);
    cb_bvh_node* nodes = (cb_bvh_node*)cb_sys_alloc(w,
        (size_t)(2u * valid + 1u) * sizeof(cb_bvh_node), 16);
    uint32_t* final_order = (uint32_t*)cb_sys_alloc(w, (size_t)valid * sizeof(uint32_t), 16);
    int fail = (!centroids || !order || !tmp || !nodes || !final_order);
    if (fail) {
        cb_sys_free(w, centroids);
        cb_sys_free(w, order);
        cb_sys_free(w, tmp);
        cb_sys_free(w, nodes);
        cb_sys_free(w, final_order);
        return -1;
    }
    uint32_t oi = 0u;
    for (uint32_t t = 0; t < w->tri_count; t++) {
        mt_vec3 a = tri_vertex(w, t, 0);
        mt_vec3 b = tri_vertex(w, t, 1);
        mt_vec3 c = tri_vertex(w, t, 2);
        float a2 = tri_area2(a, b, c);
        if (!(mt_is_finite(a2) && a2 >= 1.0e-24f)) continue;
        float cx = (a.x + b.x + c.x) * (1.0f / 3.0f);
        float cy = (a.y + b.y + c.y) * (1.0f / 3.0f);
        float cz = (a.z + b.z + c.z) * (1.0f / 3.0f);
        centroids[3u * t + 0u] = cx;
        centroids[3u * t + 1u] = cy;
        centroids[3u * t + 2u] = cz;
        order[oi++] = t;
    }
    cb_bvh_build_ctx ctx;
    ctx.w = w;
    ctx.centroids = centroids;
    ctx.order = order;
    ctx.tmp = tmp;
    ctx.nodes = nodes;
    ctx.next_free = 1u;
    memset(&nodes[0], 0, sizeof(cb_bvh_node));
    build_node(&ctx, 0u, 0u, valid, 0u);
    uint32_t node_count = ctx.next_free;
    for (uint32_t i = 0; i < valid; i++) final_order[i] = order[i];

    cb_sys_free(w, centroids);
    cb_sys_free(w, order);
    cb_sys_free(w, tmp);

    cb_bvh_node* small_nodes = (cb_bvh_node*)cb_sys_alloc(w,
        (size_t)node_count * sizeof(cb_bvh_node), 16);
    if (!small_nodes) {
        cb_sys_free(w, nodes);
        cb_sys_free(w, final_order);
        return -1;
    }
    memcpy(small_nodes, nodes, (size_t)node_count * sizeof(cb_bvh_node));
    cb_sys_free(w, nodes);

    w->bvh = (cb_bvh_node*)small_nodes;
    w->bvh_node_count = node_count;
    w->bvh_order = final_order;
    w->bvh_tri_count = valid;
    return 0;
}

/* ---------- public queries ---------- */

int cb_raycast(const cb_world* w, mt_vec3 origin, mt_vec3 dir, float max_dist,
               float* out_t, mt_vec3* out_normal, uint16_t* out_material) {
    if (!w) return 0;
    if (!cb_vec_finite(origin) || !cb_vec_finite(dir) || !mt_is_finite(max_dist)) return 0;
    if (!(max_dist >= 0.0f)) return 0;
    float best_t = max_dist;
    int hit = 0;
    mt_vec3 best_n = cb_v3(0.0f, 1.0f, 0.0f);
    uint16_t best_mat = 0u;

    /* ground plane */
    if (mt_fabsf(dir.y) > 1.0e-12f) {
        float gy = w->desc.ground_y_m;
        float t = (gy - origin.y) / dir.y;
        if (t >= 0.0f && t <= best_t) {
            mt_vec3 n = cb_v3(0.0f, 1.0f, 0.0f);
            if (cb_v3_dot(n, dir) > 0.0f) n = cb_v3(0.0f, -1.0f, 0.0f);
            best_t = t;
            best_n = n;
            best_mat = 0u;
            hit = 1;
        }
    }

    /* static triangles */
    if (w->bvh != NULL && w->bvh_tri_count > 0) {
        uint32_t stack[CB_BVH_STACK];
        uint32_t sp = 0;
        stack[sp++] = 0;
        while (sp > 0) {
            uint32_t ni = stack[--sp];
            const cb_bvh_node* n = &w->bvh[ni];
            /* AABB slab test */
            float tn = 0.0f;
            float tf = best_t;
            int miss = 0;
            for (int ax = 0; ax < 3; ax++) {
                float o = (ax == 0) ? origin.x : ((ax == 1) ? origin.y : origin.z);
                float d = (ax == 0) ? dir.x : ((ax == 1) ? dir.y : dir.z);
                float mn = n->mn[ax];
                float mx = n->mx[ax];
                if (mt_fabsf(d) < 1.0e-12f) {
                    if (o < mn || o > mx) { miss = 1; break; }
                } else {
                    float inv = 1.0f / d;
                    float t1 = (mn - o) * inv;
                    float t2 = (mx - o) * inv;
                    if (t1 > t2) { float s = t1; t1 = t2; t2 = s; }
                    if (t1 > tn) tn = t1;
                    if (t2 < tf) tf = t2;
                    if (tn > tf) { miss = 1; break; }
                }
            }
            if (miss) continue;
            if (n->count_or_right == 0u) {
                uint32_t left = n->left_or_first;
                uint32_t right = left + 1u;
                if (sp + 2u <= CB_BVH_STACK) {
                    stack[sp++] = right;
                    stack[sp++] = left;
                }
            } else {
                uint32_t first = n->left_or_first;
                uint32_t cnt = n->count_or_right;
                for (uint32_t k = 0; k < cnt; k++) {
                    uint32_t tri = w->bvh_order[first + k];
                    mt_vec3 a = tri_vertex(w, tri, 0);
                    mt_vec3 b = tri_vertex(w, tri, 1);
                    mt_vec3 c = tri_vertex(w, tri, 2);
                    mt_vec3 e1 = cb_v3_sub(b, a);
                    mt_vec3 e2 = cb_v3_sub(c, a);
                    mt_vec3 pvec = cb_v3_cross(dir, e2);
                    float det = cb_v3_dot(e1, pvec);
                    if (mt_fabsf(det) < 1.0e-12f) continue;
                    float inv = 1.0f / det;
                    mt_vec3 tvec = cb_v3_sub(origin, a);
                    float u = cb_v3_dot(tvec, pvec) * inv;
                    if (u < 0.0f || u > 1.0f) continue;
                    mt_vec3 qvec = cb_v3_cross(tvec, e1);
                    float v = cb_v3_dot(dir, qvec) * inv;
                    if (v < 0.0f || (u + v) > 1.0f) continue;
                    float t = cb_v3_dot(e2, qvec) * inv;
                    if (t < 0.0f || t > best_t) continue;
                    mt_vec3 nrm = cb_v3_cross(e1, e2);
                    mt_vec3_normalize(&nrm);
                    if (cb_v3_dot(nrm, dir) > 0.0f) nrm = cb_v3_scale(nrm, -1.0f);
                    if (!hit || t < best_t) {
                        best_t = t;
                        best_n = nrm;
                        best_mat = (tri < w->tri_count) ? w->tri_material[tri] : 0u;
                        hit = 1;
                    }
                }
            }
        }
    }

    /* OBBs */
    for (uint32_t i = 0; i < w->obb_count; i++) {
        const cb_obb* o = &w->obbs[i];
        mt_vec3 rel = cb_v3_sub(origin, o->center);
        mt_vec3 ol, dl;
        mt_quat_unrotate_vec3(&ol, o->rot, rel);
        mt_quat_unrotate_vec3(&dl, o->rot, dir);
        float tmin = -CB_BIG_F, tmax = CB_BIG_F;
        int near_axis = 0;
        float near_sign = 1.0f;
        int miss = 0;
        float h[3] = { o->half.x, o->half.y, o->half.z };
        float po[3] = { ol.x, ol.y, ol.z };
        float pd[3] = { dl.x, dl.y, dl.z };
        for (int ax = 0; ax < 3; ax++) {
            if (mt_fabsf(pd[ax]) < 1.0e-12f) {
                if (po[ax] < -h[ax] || po[ax] > h[ax]) { miss = 1; break; }
            } else {
                float inv = 1.0f / pd[ax];
                float t1 = (-h[ax] - po[ax]) * inv;
                float t2 = (h[ax] - po[ax]) * inv;
                float sgn;
                if (t1 > t2) {
                    float s = t1; t1 = t2; t2 = s;
                    sgn = -1.0f;
                } else {
                    sgn = 1.0f;
                }
                if (t1 > tmin) {
                    tmin = t1;
                    near_axis = ax;
                    near_sign = sgn;
                }
                if (t2 < tmax) tmax = t2;
                if (tmin > tmax) { miss = 1; break; }
            }
        }
        if (miss || tmax < 0.0f) continue;
        float t = (tmin >= 0.0f) ? tmin : 0.0f;
        if (t > best_t) continue;
        mt_vec3 nl = cb_v3(0.0f, 0.0f, 0.0f);
        if (near_axis == 0) nl.x = near_sign;
        else if (near_axis == 1) nl.y = near_sign;
        else nl.z = near_sign;
        if (tmin < 0.0f) {
            nl = cb_v3_scale(dl, -1.0f);
            mt_vec3_normalize(&nl);
            if (!cb_vec_finite(nl)) nl = cb_v3(0.0f, 1.0f, 0.0f);
        }
        mt_vec3 nw;
        mt_quat_rotate_vec3(&nw, o->rot, nl);
        if (cb_v3_dot(nw, dir) > 0.0f) nw = cb_v3_scale(nw, -1.0f);
        if (!hit || t < best_t) {
            best_t = t;
            best_n = nw;
            best_mat = o->material;
            hit = 1;
        }
    }

    if (!hit) return 0;
    if (out_t) *out_t = best_t;
    if (out_normal) *out_normal = best_n;
    if (out_material) *out_material = best_mat;
    return 1;
}

int cb_overlap_sphere(const cb_world* w, mt_vec3 center, float radius) {
    if (!w) return 0;
    if (!cb_vec_finite(center) || !mt_is_finite(radius)) return 0;
    if (radius < 0.0f) radius = 0.0f;
    /* ground */
    float gy = w->desc.ground_y_m;
    if ((center.y - gy) < radius) return 1;
    /* OBBs */
    float r2 = radius * radius;
    for (uint32_t i = 0; i < w->obb_count; i++) {
        const cb_obb* o = &w->obbs[i];
        if (point_aabb_dist2(o, center) > r2) continue;
        mt_vec3 rel = cb_v3_sub(center, o->center);
        mt_vec3 pl;
        mt_quat_unrotate_vec3(&pl, o->rot, rel);
        float qx = mt_clampf(pl.x, -o->half.x, o->half.x);
        float qy = mt_clampf(pl.y, -o->half.y, o->half.y);
        float qz = mt_clampf(pl.z, -o->half.z, o->half.z);
        mt_vec3 dl = cb_v3(pl.x - qx, pl.y - qy, pl.z - qz);
        float d2 = cb_v3_dot(dl, dl);
        if (d2 < r2) return 1;
        if (d2 == 0.0f) return 1; /* center inside box */
    }
    /* triangles */
    if (w->bvh != NULL && w->bvh_tri_count > 0) {
        uint32_t stack[CB_BVH_STACK];
        uint32_t sp = 0;
        stack[sp++] = 0;
        while (sp > 0) {
            uint32_t ni = stack[--sp];
            const cb_bvh_node* n = &w->bvh[ni];
            if (aabb_point_dist2(n, center) >= r2) continue;
            if (n->count_or_right == 0u) {
                uint32_t left = n->left_or_first;
                uint32_t right = left + 1u;
                float dl = aabb_point_dist2(&w->bvh[left], center);
                float dr = aabb_point_dist2(&w->bvh[right], center);
                if (dl < r2) { if (sp < CB_BVH_STACK) stack[sp++] = left; }
                if (dr < r2) { if (sp < CB_BVH_STACK) stack[sp++] = right; }
            } else {
                uint32_t first = n->left_or_first;
                uint32_t cnt = n->count_or_right;
                for (uint32_t k = 0; k < cnt; k++) {
                    uint32_t tri = w->bvh_order[first + k];
                    mt_vec3 a = tri_vertex(w, tri, 0);
                    mt_vec3 b = tri_vertex(w, tri, 1);
                    mt_vec3 c = tri_vertex(w, tri, 2);
                    mt_vec3 q;
                    closest_point_tri(center, a, b, c, &q);
                    mt_vec3 dd = cb_v3_sub(center, q);
                    float d2 = cb_v3_dot(dd, dd);
                    if (d2 < r2) return 1;
                }
            }
        }
    }
    return 0;
}
