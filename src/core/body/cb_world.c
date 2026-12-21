/* cb_world.c — жизненный цикл, валидация, геометрия, состояние, хеш/сериализация. */
#include "cb_internal.h"

/* libc-фолбэк только для cb_create/cb_destroy при alloc == NULL (не в тике). */
extern void* malloc(size_t size);
extern void free(void* ptr);

/* ---------- memory ---------- */

void* cb_sys_alloc(cb_world* w, size_t size, size_t align) {
    if (size == 0u) size = 1u;
    if (w->has_alloc) {
        return w->alloc.alloc(w->alloc.ctx, size, align);
    }
    return malloc(size);
}

void cb_sys_free(cb_world* w, void* ptr) {
    if (!ptr) return;
    if (w->has_alloc) {
        if (w->alloc.free) w->alloc.free(w->alloc.ctx, ptr);
    } else {
        free(ptr);
    }
}

void* cb_sys_alloc_zero(cb_world* w, size_t size, size_t align) {
    void* p = cb_sys_alloc(w, size, align);
    if (p) memset(p, 0, size);
    return p;
}

static int cb_ensure_cap(cb_world* w, void** ptr, uint32_t* cap, uint32_t need,
                         size_t elem, uint32_t used) {
    if (need <= *cap) return 0;
    uint32_t newcap = (*cap == 0u) ? 16u : *cap;
    while (newcap < need) {
        if (newcap > 0x40000000u) { newcap = need; break; }
        newcap *= 2u;
    }
    size_t bytes = (size_t)newcap * elem;
    void* np = cb_sys_alloc(w, bytes, 16);
    if (!np) return -1;
    if (*ptr && used > 0u) {
        memcpy(np, *ptr, (size_t)used * elem);
    }
    if (*ptr) cb_sys_free(w, *ptr);
    *ptr = np;
    *cap = newcap;
    return 0;
}

/* ---------- validation ---------- */

static mt_status cb_err(char* err, size_t cap, const char* msg) {
    if (err && cap) {
        size_t i = 0u;
        if (msg) {
            while (msg[i] != '\0' && i + 1u < cap) {
                err[i] = msg[i];
                i++;
            }
        }
        err[i] = '\0';
    }
    return MT_ERR_CONFIG;
}

static int fin(float x) { return mt_is_finite(x); }

mt_status cb_validate(const cb_desc* desc, char* err, size_t err_cap) {
    if (!desc) return cb_err(err, err_cap, "desc is NULL");
    if (err && err_cap) err[0] = '\0';

    if (!(fin(desc->dry_mass_kg) && desc->dry_mass_kg > 0.0f))
        return cb_err(err, err_cap, "dry_mass_kg must be > 0");
    if (!(fin(desc->battery_mass_kg) && desc->battery_mass_kg >= 0.0f))
        return cb_err(err, err_cap, "battery_mass_kg must be >= 0");
    float total = desc->dry_mass_kg + desc->battery_mass_kg;
    if (!(fin(total) && total > 0.0f))
        return cb_err(err, err_cap, "total mass invalid");

    for (uint32_t i = 0; i < CB_MAX_MOTORS; i++) {
        for (int k = 0; k < 3; k++) {
            if (!fin(desc->arm_pos_m[i][k]))
                return cb_err(err, err_cap, "arm_pos_m is not finite");
        }
        if (!fin(desc->spin_dir[i]))
            return cb_err(err, err_cap, "spin_dir is not finite");
    }
    if (!fin(desc->thrust_axis[0]) || !fin(desc->thrust_axis[1]) ||
        !fin(desc->thrust_axis[2]))
        return cb_err(err, err_cap, "thrust_axis is not finite");
    float ax2 = desc->thrust_axis[0] * desc->thrust_axis[0];
    float ay2 = desc->thrust_axis[1] * desc->thrust_axis[1];
    float az2 = desc->thrust_axis[2] * desc->thrust_axis[2];
    float an = mt_sqrt(ax2 + ay2 + az2);
    if (!(fin(an) && mt_fabsf(an - 1.0f) <= 1.0e-3f))
        return cb_err(err, err_cap, "thrust_axis must be a unit vector");

    if (!fin(desc->inertia_kgm2[0]) || !fin(desc->inertia_kgm2[1]) ||
        !fin(desc->inertia_kgm2[2]) || !(desc->inertia_kgm2[0] > 0.0f) ||
        !(desc->inertia_kgm2[1] > 0.0f) || !(desc->inertia_kgm2[2] > 0.0f))
        return cb_err(err, err_cap, "inertia_kgm2 must be finite and > 0");
    for (int i = 0; i < 3; i++) {
        if (!fin(desc->inertia_offdiag[i]))
            return cb_err(err, err_cap, "inertia_offdiag is not finite");
    }
    {
        float ixx = desc->inertia_kgm2[0];
        float iyy = desc->inertia_kgm2[1];
        float izz = desc->inertia_kgm2[2];
        float ixy = desc->inertia_offdiag[0];
        float ixz = desc->inertia_offdiag[1];
        float iyz = desc->inertia_offdiag[2];
        float m1 = ixx;
        float m2 = ixx * iyy - ixy * ixy;
        float c00 = iyy * izz - iyz * iyz;
        float c01 = ixz * iyz - ixy * izz;
        float c02 = ixy * iyz - ixz * iyy;
        float det = ixx * c00 + ixy * c01 + ixz * c02;
        if (!(m1 > 0.0f) || !(m2 > 0.0f) || !(det > 0.0f))
            return cb_err(err, err_cap, "inertia tensor is not positive definite");
    }
    if (!cb_vec_finite(desc->aero_cp_from_cg_m))
        return cb_err(err, err_cap, "aero_cp_from_cg_m is not finite");

    for (int i = 0; i < 3; i++) {
        if (!fin(desc->drag_area_m2[i]) || !(desc->drag_area_m2[i] > 0.0f) ||
            desc->drag_area_m2[i] > 100.0f)
            return cb_err(err, err_cap, "drag_area_m2 must be > 0 and finite");
    }
    if (!fin(desc->k_wash) || desc->k_wash < 0.0f || desc->k_wash > 1.0f)
        return cb_err(err, err_cap, "k_wash out of range [0,1]");
    if (!fin(desc->k_interference) || desc->k_interference < 0.0f ||
        desc->k_interference > 1.0f)
        return cb_err(err, err_cap, "k_interference out of range [0,1]");
    if (!fin(desc->propwash_gain) || desc->propwash_gain < 0.0f ||
        desc->propwash_gain > 2.0f)
        return cb_err(err, err_cap, "propwash_gain out of range [0,2]");
    if (!fin(desc->vrs_gain) || desc->vrs_gain < 0.0f || desc->vrs_gain > 0.5f)
        return cb_err(err, err_cap, "vrs_gain out of range [0,0.5]");
    if (!fin(desc->ground_effect_max) || desc->ground_effect_max < 1.0f ||
        desc->ground_effect_max > 10.0f)
        return cb_err(err, err_cap, "ground_effect_max out of range");
    if (!fin(desc->ground_h_min_frac) || desc->ground_h_min_frac <= 0.0f ||
        desc->ground_h_min_frac > 5.0f)
        return cb_err(err, err_cap, "ground_h_min_frac out of range");

    if (!fin(desc->gravity_m_s2) || desc->gravity_m_s2 <= 0.0f ||
        desc->gravity_m_s2 > 100.0f)
        return cb_err(err, err_cap, "gravity_m_s2 out of range");
    if (!fin(desc->rho_kg_m3) || desc->rho_kg_m3 <= 0.0f || desc->rho_kg_m3 > 100.0f)
        return cb_err(err, err_cap, "rho_kg_m3 out of range");
    if (!fin(desc->ground_y_m))
        return cb_err(err, err_cap, "ground_y_m is not finite");
    if (!fin(desc->max_speed_m_s) || desc->max_speed_m_s <= 0.0f ||
        desc->max_speed_m_s > 1000.0f)
        return cb_err(err, err_cap, "max_speed_m_s out of range");
    if (!fin(desc->max_rate_rad_s) || desc->max_rate_rad_s <= 0.0f ||
        desc->max_rate_rad_s > 1000.0f)
        return cb_err(err, err_cap, "max_rate_rad_s out of range");

    if (!fin(desc->body_radius_m) || desc->body_radius_m <= 0.0f ||
        desc->body_radius_m > 10.0f)
        return cb_err(err, err_cap, "body_radius_m out of range");
    if (!fin(desc->body_half_len_m) || desc->body_half_len_m < 0.0f ||
        desc->body_half_len_m > 10.0f)
        return cb_err(err, err_cap, "body_half_len_m out of range");
    if (!fin(desc->prop_radius_m) || desc->prop_radius_m <= 0.0f ||
        desc->prop_radius_m > 10.0f)
        return cb_err(err, err_cap, "prop_radius_m out of range");
    if (!fin(desc->prop_hit_radius_m) || desc->prop_hit_radius_m <= 0.0f ||
        desc->prop_hit_radius_m > desc->prop_radius_m * 2.0f)
        return cb_err(err, err_cap, "prop_hit_radius_m out of range");
    const uint32_t known_mask = CB_COL_STATIC | CB_COL_OBB | CB_COL_PROPS;
    if ((desc->collision_mask & ~known_mask) != 0u || desc->collision_mask == 0u)
        return cb_err(err, err_cap, "collision_mask invalid");

    if (!fin(desc->crash_energy_j) || desc->crash_energy_j <= 0.0f)
        return cb_err(err, err_cap, "crash_energy_j must be > 0");
    if (!fin(desc->prop_crash_energy_j) || desc->prop_crash_energy_j <= 0.0f)
        return cb_err(err, err_cap, "prop_crash_energy_j must be > 0");
    if (!fin(desc->crash_time_s) || desc->crash_time_s < 0.0f ||
        desc->crash_time_s > 100.0f)
        return cb_err(err, err_cap, "crash_time_s out of range");
    if (!fin(desc->contact_slop_m) || desc->contact_slop_m < 0.0f ||
        desc->contact_slop_m > 1.0f)
        return cb_err(err, err_cap, "contact_slop_m out of range");
    if (!fin(desc->contact_baumgarte) || desc->contact_baumgarte < 0.0f ||
        desc->contact_baumgarte > 1.0f)
        return cb_err(err, err_cap, "contact_baumgarte out of range");
    if (desc->contact_iterations == 0u || desc->contact_iterations > 64u)
        return cb_err(err, err_cap, "contact_iterations must be 1..64");
    if (desc->auto_respawn > 1u)
        return cb_err(err, err_cap, "auto_respawn must be 0 or 1");
    return MT_OK;
}

/* ---------- lifecycle ---------- */

static void cb_world_set_defaults(cb_world* w) {
    memset(&w->env, 0, sizeof(w->env));
    w->env.h_ref_m = 10.0f;
    w->env.sigma_scale = 1.0f;
    w->env.length_scale = 1.0f;
    w->env.rho_kg_m3 = 0.0f;
    w->env.indoor = 0u;
    w->env.turbulence_enable = 0u;
}

cb_world* cb_create(const cb_desc* desc, const mt_alloc* alloc) {
    if (!desc) return NULL;
    cb_world* w;
    uint8_t has_alloc = (alloc != NULL && alloc->alloc != NULL) ? 1u : 0u;
    if (has_alloc) {
        w = (cb_world*)alloc->alloc(alloc->ctx, sizeof(cb_world), 16);
    } else {
        w = (cb_world*)malloc(sizeof(cb_world));
    }
    if (!w) return NULL;
    memset(w, 0, sizeof(*w));
    w->has_alloc = has_alloc;
    if (has_alloc) w->alloc = *alloc;
    w->desc = *desc;
    cb_world_set_defaults(w);

    cb_material* mat = (cb_material*)cb_sys_alloc(w, sizeof(cb_material), 16);
    if (!mat) {
        cb_sys_free(w, w);
        return NULL;
    }
    mat[0].friction = 0.6f;
    mat[0].restitution = 0.15f;
    mat[0].crash_scale = 1.0f;
    mat[0]._pad = 0.0f;
    w->materials = mat;
    w->material_count = 1u;

    mt_pose spawn;
    memset(&spawn, 0, sizeof(spawn));
    mt_quat_identity(&spawn.rot);
    cb_reset(w, desc, &spawn, 0u);
    return w;
}

void cb_destroy(cb_world* w) {
    if (!w) return;
    cb_sys_free(w, w->materials);
    cb_sys_free(w, w->verts);
    cb_sys_free(w, w->indices);
    cb_sys_free(w, w->tri_material);
    cb_sys_free(w, w->obbs);
    cb_sys_free(w, w->triggers);
    cb_sys_free(w, w->bvh);
    cb_sys_free(w, w->bvh_order);
    if (w->has_alloc) {
        if (w->alloc.free) w->alloc.free(w->alloc.ctx, w);
    } else {
        free(w);
    }
}

void cb_reset(cb_world* w, const cb_desc* desc, const mt_pose* spawn, uint64_t seed) {
    if (!w) return;
    if (desc) w->desc = *desc;
    w->seed = seed;
    cb_aero_recompute_derived(w);

    mt_vec3 sp = cb_v3(0.0f, 0.0f, 0.0f);
    mt_quat sq;
    mt_quat_identity(&sq);
    if (spawn) {
        if (cb_vec_finite(spawn->pos)) sp = spawn->pos;
        if (cb_quat_finite(spawn->rot)) {
            sq = spawn->rot;
            float n = mt_quat_norm(sq);
            if (!(n > 1.0e-6f) || !mt_is_finite(n)) mt_quat_identity(&sq);
            else {
                float inv = 1.0f / n;
                sq.x *= inv; sq.y *= inv; sq.z *= inv; sq.w *= inv;
            }
        }
    }

    w->tick = 0u;
    w->pos = sp;
    w->rot = sq;
    w->vel = cb_v3(0.0f, 0.0f, 0.0f);
    w->omega = cb_v3(0.0f, 0.0f, 0.0f);
    for (uint32_t i = 0; i < CB_MAX_MOTORS; i++) {
        w->thrust_n[i] = 0.0f;
        w->thrust_eff_n[i] = 0.0f;
        w->v_i[i] = 0.0f;
        w->vrs_state[i] = 0.0f;
        w->prop_damage[i] = 0.0f;
    }
    for (uint32_t i = 0; i < 2u * CB_MAX_MOTORS; i++) w->phase_pw[i] = 0.0f;
    w->crash_timer = 0.0f;
    w->crash_state = 0u;
    w->flags = 0u;
    w->contact_flags = 0u;
    w->nan_count = 0;
    w->prev_pos = sp;
    w->renorm_counter = 0u;
    w->last_dt = MT_DT_S;
    w->last_checkpoint.pos = sp;
    w->last_checkpoint.rot = sq;
    w->last_checkpoint.vel = cb_v3(0.0f, 0.0f, 0.0f);
    w->last_checkpoint.ang_vel = cb_v3(0.0f, 0.0f, 0.0f);
    w->accel_frd = cb_v3(0.0f, 0.0f, 0.0f);
    w->accel_world = cb_v3(0.0f, 0.0f, 0.0f);
    w->wind_world = cb_v3(0.0f, 0.0f, 0.0f);
    w->airspeed = 0.0f;
    w->height_agl = 0.0f;
    w->last_impact_energy = 0.0f;
    w->last_contact_point = cb_v3(0.0f, 0.0f, 0.0f);
    w->last_contact_normal = cb_v3(0.0f, 0.0f, 0.0f);
    w->trig_hit_count = 0u;
    cb_aero_init_phases(w);
    cb_env_init(w, seed);
}

/* ---------- geometry ---------- */

void cb_obb_update_bounds(cb_obb* o) {
    if (!o) return;
    mt_vec3 ex = cb_v3(1.0f, 0.0f, 0.0f);
    mt_vec3 ey = cb_v3(0.0f, 1.0f, 0.0f);
    mt_vec3 ez = cb_v3(0.0f, 0.0f, 1.0f);
    mt_vec3 wx, wy, wz;
    mt_quat_rotate_vec3(&wx, o->rot, ex);
    mt_quat_rotate_vec3(&wy, o->rot, ey);
    mt_quat_rotate_vec3(&wz, o->rot, ez);
    float hx = o->half.x, hy = o->half.y, hz = o->half.z;
    float exx = (mt_fabsf(wx.x) * hx + mt_fabsf(wy.x) * hy + mt_fabsf(wz.x) * hz);
    float exy = (mt_fabsf(wx.y) * hx + mt_fabsf(wy.y) * hy + mt_fabsf(wz.y) * hz);
    float exz = (mt_fabsf(wx.z) * hx + mt_fabsf(wy.z) * hy + mt_fabsf(wz.z) * hz);
    exx = exx * 1.0001f + 1.0e-4f;
    exy = exy * 1.0001f + 1.0e-4f;
    exz = exz * 1.0001f + 1.0e-4f;
    o->aabb_mn[0] = o->center.x - exx;
    o->aabb_mn[1] = o->center.y - exy;
    o->aabb_mn[2] = o->center.z - exz;
    o->aabb_mx[0] = o->center.x + exx;
    o->aabb_mx[1] = o->center.y + exy;
    o->aabb_mx[2] = o->center.z + exz;
}

mt_status cb_world_set_materials(cb_world* w, const cb_material* mats, uint32_t count) {
    if (!w || !mats) return MT_ERR_INVALID;
    if (w->finalized) return MT_ERR_CONFIG;
    if (count == 0u || count > 256u) return MT_ERR_CONFIG;
    for (uint32_t i = 0; i < count; i++) {
        if (!fin(mats[i].friction) || mats[i].friction < 0.0f ||
            mats[i].friction > 1.5f)
            return MT_ERR_CONFIG;
        if (!fin(mats[i].restitution) || mats[i].restitution < 0.0f ||
            mats[i].restitution > 0.6f)
            return MT_ERR_CONFIG;
        if (!fin(mats[i].crash_scale) || mats[i].crash_scale <= 0.0f)
            return MT_ERR_CONFIG;
    }
    cb_material* nm = (cb_material*)cb_sys_alloc(w, (size_t)count * sizeof(cb_material), 16);
    if (!nm) return MT_ERR_NOMEM;
    for (uint32_t i = 0; i < count; i++) {
        nm[i].friction = mats[i].friction;
        nm[i].restitution = mats[i].restitution;
        nm[i].crash_scale = mats[i].crash_scale;
        nm[i]._pad = 0.0f;
    }
    cb_sys_free(w, w->materials);
    w->materials = nm;
    w->material_count = count;
    return MT_OK;
}

mt_status cb_world_add_mesh(cb_world* w, const cb_mesh_desc* mesh) {
    if (!w || !mesh) return MT_ERR_INVALID;
    if (w->finalized) return MT_ERR_CONFIG;
    if (!mesh->verts_xyz || !mesh->indices) return MT_ERR_CONFIG;
    if (mesh->vert_count == 0u || mesh->tri_count == 0u) return MT_ERR_CONFIG;
    if ((uint64_t)mesh->vert_count > 0x1FFFFFFFu) return MT_ERR_CONFIG;
    if ((uint64_t)mesh->tri_count > 0x1FFFFFFFu) return MT_ERR_CONFIG;
    if (mesh->material_id >= w->material_count) return MT_ERR_CONFIG;

    size_t nfloats = (size_t)mesh->vert_count * 3u;
    for (size_t i = 0; i < nfloats; i++) {
        if (!fin(mesh->verts_xyz[i])) return MT_ERR_CONFIG;
    }
    size_t nidx = (size_t)mesh->tri_count * 3u;
    for (size_t i = 0; i < nidx; i++) {
        if (mesh->indices[i] >= mesh->vert_count) return MT_ERR_CONFIG;
    }

    uint32_t old_verts = w->vert_count;
    uint32_t old_tris = w->tri_count;
    if (mesh->vert_count > 0xFFFFFFFFu - old_verts) return MT_ERR_CONFIG;
    if (mesh->tri_count > 0xFFFFFFFFu - old_tris) return MT_ERR_CONFIG;
    uint32_t new_verts = old_verts + mesh->vert_count;
    uint32_t new_tris = old_tris + mesh->tri_count;

    if (cb_ensure_cap(w, (void**)&w->verts, &w->vert_cap, new_verts,
                      sizeof(float), old_verts * 3u) != 0)
        return MT_ERR_NOMEM;
    if (cb_ensure_cap(w, (void**)&w->indices, &w->tri_cap, new_tris * 3u,
                      sizeof(uint32_t), old_tris * 3u) != 0)
        return MT_ERR_NOMEM;
    if (cb_ensure_cap(w, (void**)&w->tri_material, &w->tri_mat_cap, new_tris,
                      sizeof(uint16_t), old_tris) != 0)
        return MT_ERR_NOMEM;

    memcpy(w->verts + (size_t)old_verts * 3u, mesh->verts_xyz,
           nfloats * sizeof(float));
    for (size_t i = 0; i < nidx; i++) {
        w->indices[(size_t)old_tris * 3u + i] = mesh->indices[i] + old_verts;
    }
    for (uint32_t i = 0; i < mesh->tri_count; i++) {
        w->tri_material[old_tris + i] = mesh->material_id;
    }
    w->vert_count = new_verts;
    w->tri_count = new_tris;
    return MT_OK;
}

mt_status cb_world_add_obb(cb_world* w, const cb_obb_desc* obb, uint32_t* out_index) {
    if (!w || !obb) return MT_ERR_INVALID;
    if (w->finalized) return MT_ERR_CONFIG;
    if (!cb_vec_finite(obb->center) || !cb_vec_finite(obb->half_extents))
        return MT_ERR_CONFIG;
    if (!(obb->half_extents.x > 0.0f) || !(obb->half_extents.y > 0.0f) ||
        !(obb->half_extents.z > 0.0f))
        return MT_ERR_CONFIG;
    if (!cb_quat_finite(obb->rot)) return MT_ERR_CONFIG;
    mt_quat rot = obb->rot;
    float rn = mt_quat_norm(rot);
    if (!(rn > 1.0e-6f) || !mt_is_finite(rn)) return MT_ERR_CONFIG;
    float inv = 1.0f / rn;
    rot.x *= inv; rot.y *= inv; rot.z *= inv; rot.w *= inv;
    if (obb->flags & ~(uint16_t)CB_OBB_KINEMATIC) return MT_ERR_CONFIG;
    if (!fin(obb->mass_kg) || obb->mass_kg < 0.0f) return MT_ERR_CONFIG;

    if (cb_ensure_cap(w, (void**)&w->obbs, &w->obb_cap, w->obb_count + 1u,
                      sizeof(cb_obb), w->obb_count) != 0)
        return MT_ERR_NOMEM;
    cb_obb* o = &w->obbs[w->obb_count];
    memset(o, 0, sizeof(*o));
    o->center = obb->center;
    o->rot = rot;
    o->half = obb->half_extents;
    o->vel = cb_v3(0.0f, 0.0f, 0.0f);
    o->material = obb->material_id;
    o->flags = obb->flags;
    o->mass_kg = obb->mass_kg;
    cb_obb_update_bounds(o);
    if (out_index) *out_index = w->obb_count;
    w->obb_count++;
    return MT_OK;
}

mt_status cb_world_add_trigger(cb_world* w, const cb_trigger_desc* trig,
                               uint32_t* out_index) {
    if (!w || !trig) return MT_ERR_INVALID;
    if (w->finalized) return MT_ERR_CONFIG;
    if (!cb_vec_finite(trig->center) || !cb_vec_finite(trig->normal) ||
        !cb_vec_finite(trig->half_extents) || !cb_quat_finite(trig->rot))
        return MT_ERR_CONFIG;
    if (!(trig->half_extents.x > 0.0f) || !(trig->half_extents.y > 0.0f) ||
        !(trig->half_extents.z > 0.0f))
        return MT_ERR_CONFIG;
    if (trig->kind > 2u) return MT_ERR_CONFIG;
    mt_vec3 normal = trig->normal;
    float nn = mt_vec3_normalize(&normal);
    if (!(nn > 1.0e-6f) || !cb_vec_finite(normal)) return MT_ERR_CONFIG;
    mt_quat rot = trig->rot;
    float rn = mt_quat_norm(rot);
    if (!(rn > 1.0e-6f) || !mt_is_finite(rn)) return MT_ERR_CONFIG;
    float inv = 1.0f / rn;
    rot.x *= inv; rot.y *= inv; rot.z *= inv; rot.w *= inv;

    if (cb_ensure_cap(w, (void**)&w->triggers, &w->trigger_cap, w->trigger_count + 1u,
                      sizeof(cb_trigger_desc), w->trigger_count) != 0)
        return MT_ERR_NOMEM;
    cb_trigger_desc t = *trig;
    t.normal = normal;
    t.rot = rot;
    t._pad = 0u;
    w->triggers[w->trigger_count] = t;
    if (out_index) *out_index = w->trigger_count;
    w->trigger_count++;
    return MT_OK;
}

mt_status cb_world_finalize(cb_world* w) {
    if (!w) return MT_ERR_INVALID;
    if (w->finalized) return MT_OK;
    if (cb_bvh_build(w) != 0) return MT_ERR_NOMEM;
    w->finalized = 1;
    return MT_OK;
}

mt_status cb_world_move_obb(cb_world* w, uint32_t index, mt_vec3 center, mt_quat rot) {
    if (!w) return MT_ERR_INVALID;
    if (index >= w->obb_count) return MT_ERR_INVALID;
    if (!cb_vec_finite(center) || !cb_quat_finite(rot)) return MT_ERR_CONFIG;
    cb_obb* o = &w->obbs[index];
    if ((o->flags & CB_OBB_KINEMATIC) == 0u) return MT_ERR_CONFIG;
    float rn = mt_quat_norm(rot);
    if (!(rn > 1.0e-6f) || !mt_is_finite(rn)) return MT_ERR_CONFIG;
    float inv = 1.0f / rn;
    rot.x *= inv; rot.y *= inv; rot.z *= inv; rot.w *= inv;
    float dt = w->last_dt;
    if (!(dt > 0.0f) || !mt_is_finite(dt)) dt = MT_DT_S;
    mt_vec3 delta = cb_v3_sub(center, o->center);
    o->vel = cb_v3(delta.x / dt, delta.y / dt, delta.z / dt);
    o->center = center;
    o->rot = rot;
    cb_obb_update_bounds(o);
    return MT_OK;
}

/* ---------- per-tick helpers ---------- */

void cb_set_env(cb_world* w, const cb_env* env) {
    if (!w || !env) return;
    cb_env e = *env;
    if (!cb_vec_finite(e.wind_world_m_s)) e.wind_world_m_s = cb_v3(0.0f, 0.0f, 0.0f);
    if (!fin(e.h_ref_m) || e.h_ref_m <= 0.0f) e.h_ref_m = 10.0f;
    if (!fin(e.gust_amplitude_m_s) || e.gust_amplitude_m_s < 0.0f)
        e.gust_amplitude_m_s = 0.0f;
    if (e.gust_amplitude_m_s > 50.0f) e.gust_amplitude_m_s = 50.0f;
    if (!fin(e.turbulence_w20_m_s) || e.turbulence_w20_m_s < 0.0f)
        e.turbulence_w20_m_s = 0.0f;
    if (e.turbulence_w20_m_s > 50.0f) e.turbulence_w20_m_s = 50.0f;
    if (!fin(e.sigma_scale) || e.sigma_scale < 0.0f) e.sigma_scale = 0.0f;
    if (e.sigma_scale > 2.0f) e.sigma_scale = 2.0f;
    if (!fin(e.length_scale) || e.length_scale < 0.0f) e.length_scale = 0.0f;
    if (e.length_scale > 2.0f) e.length_scale = 2.0f;
    if (!fin(e.rho_kg_m3) || e.rho_kg_m3 < 0.0f) e.rho_kg_m3 = 0.0f;
    e.indoor = e.indoor ? 1u : 0u;
    e.turbulence_enable = e.turbulence_enable ? 1u : 0u;
    e._pad[0] = 0u;
    e._pad[1] = 0u;
    w->env = e;
}

void cb_get_state(const cb_world* w, cb_state* out) {
    if (!w || !out) return;
    memset(out, 0, sizeof(*out));
    out->tick = w->tick;
    out->pose.pos = w->pos;
    out->pose.rot = w->rot;
    out->pose.vel = w->vel;
    out->pose.ang_vel = w->omega;
    out->omega_frd = w->omega;
    out->accel_frd = w->accel_frd;
    out->accel_world = w->accel_world;
    out->wind_world = w->wind_world;
    for (uint32_t i = 0; i < CB_MAX_MOTORS; i++) {
        out->thrust_n[i] = w->thrust_n[i];
        out->thrust_eff_n[i] = w->thrust_eff_n[i];
        out->v_i_m_s[i] = w->v_i[i];
    }
    out->airspeed_m_s = w->airspeed;
    out->impact_energy_j = w->last_impact_energy;
    float g = w->desc.gravity_m_s2;
    if (!(g > 0.0f) || !mt_is_finite(g)) g = 9.80665f;
    out->g_load = mt_vec3_len(w->accel_frd) / g;
    if (!mt_is_finite(out->g_load)) out->g_load = 0.0f;
    out->height_agl_m = w->height_agl;
    out->contact_flags = w->contact_flags;
    out->flags = w->flags;
    out->nan_count = w->nan_count;
    out->last_contact_point = w->last_contact_point;
    out->last_contact_normal = w->last_contact_normal;
}

uint32_t cb_trigger_poll(cb_world* w, cb_trigger_hit* out, uint32_t cap) {
    if (!w) return 0u;
    uint32_t n = w->trig_hit_count;
    uint32_t written = 0u;
    if (out && cap > 0u) {
        written = (n < cap) ? n : cap;
        for (uint32_t i = 0; i < written; i++) out[i] = w->trig_hits[i];
    }
    w->trig_hit_count = 0u;
    return written;
}

void cb_set_checkpoint(cb_world* w, const mt_pose* pose) {
    if (!w || !pose) return;
    mt_vec3 pos = pose->pos;
    if (!cb_vec_finite(pos)) pos = cb_v3(0.0f, 0.0f, 0.0f);
    mt_quat rot = pose->rot;
    if (!cb_quat_finite(rot)) mt_quat_identity(&rot);
    float n = mt_quat_norm(rot);
    if (!(n > 1.0e-6f) || !mt_is_finite(n)) {
        mt_quat_identity(&rot);
    } else {
        float inv = 1.0f / n;
        rot.x *= inv; rot.y *= inv; rot.z *= inv; rot.w *= inv;
    }
    w->last_checkpoint.pos = pos;
    w->last_checkpoint.rot = rot;
    w->last_checkpoint.vel = cb_v3(0.0f, 0.0f, 0.0f);
    w->last_checkpoint.ang_vel = cb_v3(0.0f, 0.0f, 0.0f);
}

/* ---------- canonical serialisation and hash ---------- */

typedef struct {
    uint8_t* out;
    size_t o;
} cb_writer;

static void ws_u32(cb_writer* wr, uint32_t v) {
    if (wr->out) mt_put_u32le(wr->out + wr->o, v);
    wr->o += 4u;
}
static void ws_i32(cb_writer* wr, int32_t v) {
    ws_u32(wr, (uint32_t)v);
}
static void ws_u64(cb_writer* wr, uint64_t v) {
    if (wr->out) mt_put_u64le(wr->out + wr->o, v);
    wr->o += 8u;
}
static void ws_f32(cb_writer* wr, float v) {
    if (wr->out) mt_put_f32le(wr->out + wr->o, v);
    wr->o += 4u;
}
static void ws_vec3(cb_writer* wr, mt_vec3 v) {
    ws_f32(wr, v.x); ws_f32(wr, v.y); ws_f32(wr, v.z);
}
static void ws_quat(cb_writer* wr, mt_quat q) {
    ws_f32(wr, q.x); ws_f32(wr, q.y); ws_f32(wr, q.z); ws_f32(wr, q.w);
}
static void ws_pose(cb_writer* wr, const mt_pose* p) {
    ws_vec3(wr, p->pos);
    ws_quat(wr, p->rot);
    ws_vec3(wr, p->vel);
    ws_vec3(wr, p->ang_vel);
}
static void ws_rng(cb_writer* wr, const mt_rng* r) {
    for (int i = 0; i < 4; i++) ws_u64(wr, r->s[i]);
}

static void serialize_fields(const cb_world* w, cb_writer* wr) {
    ws_u64(wr, w->tick);
    ws_vec3(wr, w->pos);
    ws_quat(wr, w->rot);
    ws_vec3(wr, w->vel);
    ws_vec3(wr, w->omega);
    for (uint32_t i = 0; i < CB_MAX_MOTORS; i++) ws_f32(wr, w->thrust_n[i]);
    for (uint32_t i = 0; i < CB_MAX_MOTORS; i++) ws_f32(wr, w->thrust_eff_n[i]);
    for (uint32_t i = 0; i < CB_MAX_MOTORS; i++) ws_f32(wr, w->v_i[i]);
    for (uint32_t i = 0; i < 2u * CB_MAX_MOTORS; i++) ws_f32(wr, w->phase_pw[i]);
    for (uint32_t i = 0; i < CB_MAX_MOTORS; i++) ws_f32(wr, w->vrs_state[i]);
    ws_f32(wr, w->crash_timer);
    ws_u32(wr, w->crash_state);
    ws_u64(wr, w->gust_next_tick);
    ws_u64(wr, w->gust_t0);
    ws_f32(wr, w->gust_amp);
    ws_f32(wr, w->gust_dur);
    ws_f32(wr, w->gust_dir[0]);
    ws_f32(wr, w->gust_dir[1]);
    ws_rng(wr, &w->rng_gust);
    ws_rng(wr, &w->rng_turb);
    for (int i = 0; i < 5; i++) ws_f32(wr, w->turb_state[i]);
    for (int i = 0; i < 6; i++) ws_f32(wr, w->turb_coef[i]);
    ws_u64(wr, w->turb_coef_tick);
    /* env (explicit fields, no padding) */
    ws_vec3(wr, w->env.wind_world_m_s);
    ws_f32(wr, w->env.h_ref_m);
    ws_f32(wr, w->env.gust_amplitude_m_s);
    ws_f32(wr, w->env.turbulence_w20_m_s);
    ws_f32(wr, w->env.sigma_scale);
    ws_f32(wr, w->env.length_scale);
    ws_f32(wr, w->env.rho_kg_m3);
    ws_u32(wr, (uint32_t)w->env.indoor);
    ws_u32(wr, (uint32_t)w->env.turbulence_enable);
    ws_pose(wr, &w->last_checkpoint);
    ws_u32(wr, w->flags);
    ws_u32(wr, w->contact_flags);
    ws_i32(wr, w->nan_count);
    ws_u32(wr, w->renorm_counter);
    /* hidden state affecting future that is not in the snapshot */
    ws_u64(wr, w->seed);
    for (uint32_t i = 0; i < CB_MAX_MOTORS; i++) ws_f32(wr, w->prop_damage[i]);
    ws_f32(wr, w->last_dt);
}

static size_t cb_serialize_impl(const cb_world* w, uint8_t* out) {
    cb_writer wr;
    wr.out = out;
    wr.o = 0u;
    serialize_fields(w, &wr);
    return wr.o;
}

size_t cb_state_size(void) {
    cb_world dummy;
    memset(&dummy, 0, sizeof(dummy));
    return cb_serialize_impl(&dummy, NULL);
}

size_t cb_state_serialize(const cb_world* w, uint8_t* out, size_t cap) {
    if (!w || !out) return 0u;
    size_t need = cb_state_size();
    if (cap < need) return 0u;
    return cb_serialize_impl(w, out);
}

uint64_t cb_hash(const cb_world* w) {
    if (!w) return 0u;
    uint8_t buf[CB_STATE_MAX_BYTES];
    size_t need = cb_state_size();
    if (need > sizeof(buf)) return 0u;
    cb_serialize_impl(w, buf);
    return mt_xxh64(buf, need, 0u);
}
