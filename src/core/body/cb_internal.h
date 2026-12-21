/* cb_internal.h — приватные типы и прототипы модуля core_body.
 * Не публичный заголовок: подключается только исходниками src/core/body/.
 */
#ifndef CB_INTERNAL_H
#define CB_INTERNAL_H

#include "mt_api/core_body.h"
#include "mt_api/core_math.h"
#include "mt_api/mt_constants.h"

#include <stdint.h>
#include <stddef.h>
#include <string.h>

/* xxHash64 и LE-хелперы поставляет библиотека core_math (mt_xxh64.c); её заголовок
 * приватный, поэтому объявляем символы на границе библиотек (DAG: core_body -> core_math). */
uint64_t mt_xxh64(const void* data, size_t len, uint64_t seed);
void mt_put_u32le(uint8_t* p, uint32_t v);
void mt_put_u64le(uint8_t* p, uint64_t v);
void mt_put_f32le(uint8_t* p, float v);

#define CB_MAX_CONTACTS     16u
#define CB_TRIGGER_HITS_MAX 8u
#define CB_BVH_LEAF_MAX     4u
#define CB_BVH_MAX_DEPTH    32u
#define CB_BVH_STACK        64u
#define CB_STATE_MAX_BYTES  768u

#define CB_KIND_STATIC  0u
#define CB_KIND_OBB     1u
#define CB_KIND_GROUND  2u

typedef struct {
    float mn[3];
    float mx[3];
    uint32_t left_or_first;
    uint32_t count_or_right;
} cb_bvh_node;

typedef struct {
    mt_vec3 center;
    mt_quat rot;
    mt_vec3 half;
    mt_vec3 vel;
    uint16_t material;
    uint16_t flags;
    float mass_kg;
    uint32_t pad_;
    /* T-121: консервативный world-AABB для broadphase (не хешируется). */
    float aabb_mn[3];
    float aabb_mx[3];
} cb_obb;

typedef struct {
    uint64_t key;
    mt_vec3 point;        /* world */
    mt_vec3 normal;       /* world, from surface to body */
    float penetration;
    float jn;
    float jt1;
    float jt2;
    float impact_energy;
    mt_vec3 other_vel;
    int16_t motor_index;   /* 0..3 for prop contacts, -1 otherwise */
    uint16_t material;
    uint16_t flags;
} cb_contact;

struct cb_world {
    /* --- configuration --- */
    cb_desc desc;
    cb_env env;
    uint8_t has_alloc;
    mt_alloc alloc;

    /* --- derived (computed on reset) --- */
    float mass;
    float inv_mass;
    float inertia[9];
    float inv_inertia[9];
    int has_offdiag;
    float k_mat[CB_MAX_MOTORS][CB_MAX_MOTORS];
    float disk_area;
    float hover_thrust;
    uint64_t seed;

    /* --- dynamic state (hashed) --- */
    uint64_t tick;
    mt_vec3 pos;
    mt_quat rot;
    mt_vec3 vel;
    mt_vec3 omega;
    float thrust_n[CB_MAX_MOTORS];
    float thrust_eff_n[CB_MAX_MOTORS];
    float v_i[CB_MAX_MOTORS];
    float phase_pw[2 * CB_MAX_MOTORS];
    float vrs_state[CB_MAX_MOTORS];
    float prop_damage[CB_MAX_MOTORS];
    float crash_timer;
    uint32_t crash_state;
    uint32_t flags;
    uint32_t contact_flags;
    int32_t nan_count;
    mt_pose last_checkpoint;
    mt_vec3 prev_pos;
    uint32_t renorm_counter;
    float last_dt;

    /* --- wind / turbulence state (hashed) --- */
    uint64_t gust_next_tick;
    uint64_t gust_t0;
    float gust_amp;
    float gust_dur;
    float gust_dir[2];
    mt_rng rng_gust;
    mt_rng rng_turb;
    float turb_state[5];
    float turb_coef[6];
    uint64_t turb_coef_tick;

    /* --- snapshot outputs (not hashed) --- */
    mt_vec3 accel_frd;
    mt_vec3 accel_world;
    mt_vec3 wind_world;
    float airspeed;
    float height_agl;
    float last_impact_energy;
    mt_vec3 last_contact_point;
    mt_vec3 last_contact_normal;

    /* --- geometry --- */
    int finalized;
    cb_material* materials;
    uint32_t material_count;
    float* verts;
    uint32_t vert_count;
    uint32_t vert_cap;
    uint32_t* indices;
    uint32_t tri_count;
    uint32_t tri_cap;
    uint16_t* tri_material;
    uint32_t tri_mat_cap;
    cb_obb* obbs;
    uint32_t obb_count;
    uint32_t obb_cap;
    cb_trigger_desc* triggers;
    uint32_t trigger_count;
    uint32_t trigger_cap;

    /* --- BVH --- */
    cb_bvh_node* bvh;
    uint32_t bvh_node_count;
    uint32_t bvh_tri_count;
    uint32_t* bvh_order;

    /* --- pending trigger hits --- */
    cb_trigger_hit trig_hits[CB_TRIGGER_HITS_MAX];
    uint32_t trig_hit_count;
};

/* --- memory (init/load only; never called in cb_step) --- */
void* cb_sys_alloc(cb_world* w, size_t size, size_t align);
void cb_sys_free(cb_world* w, void* ptr);
void* cb_sys_alloc_zero(cb_world* w, size_t size, size_t align);

/* --- small helpers --- */
static inline mt_vec3 cb_v3(float x, float y, float z) {
    mt_vec3 v;
    v.x = x; v.y = y; v.z = z;
    return v;
}
static inline mt_vec3 cb_v3_add(mt_vec3 a, mt_vec3 b) {
    return cb_v3(a.x + b.x, a.y + b.y, a.z + b.z);
}
static inline mt_vec3 cb_v3_sub(mt_vec3 a, mt_vec3 b) {
    return cb_v3(a.x - b.x, a.y - b.y, a.z - b.z);
}
static inline mt_vec3 cb_v3_scale(mt_vec3 a, float s) {
    return cb_v3(a.x * s, a.y * s, a.z * s);
}
static inline float cb_v3_dot(mt_vec3 a, mt_vec3 b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}
static inline mt_vec3 cb_v3_cross(mt_vec3 a, mt_vec3 b) {
    return cb_v3(a.y * b.z - a.z * b.y,
                 a.z * b.x - a.x * b.z,
                 a.x * b.y - a.y * b.x);
}
static inline int cb_finite(float x) { return mt_is_finite(x); }
static inline int cb_vec_finite(mt_vec3 v) {
    return cb_finite(v.x) && cb_finite(v.y) && cb_finite(v.z);
}
static inline int cb_quat_finite(mt_quat q) {
    return cb_finite(q.x) && cb_finite(q.y) && cb_finite(q.z) && cb_finite(q.w);
}

/* --- aero / env (cb_aero.c) --- */
float cb_effective_rho(const cb_world* w);
void cb_env_init(cb_world* w, uint64_t seed);
void cb_env_step_wind(cb_world* w, float dt);
void cb_env_sample_wind(const cb_world* w, mt_vec3 pos, uint64_t tick, mt_vec3* out);
void cb_aero_step(cb_world* w, const cb_actuation* act, float dt, int rotors,
                  mt_vec3* out_F_body, mt_vec3* out_M_body);
void cb_aero_airflow_sample(const cb_world* w, cb_airflow* out);
void cb_aero_recompute_derived(cb_world* w);
void cb_aero_init_phases(cb_world* w);
void cb_aero_vax_at(const cb_world* w, const mt_vec3* v_rel_body,
                    float v_ax[CB_MAX_MOTORS], mt_vec3 inplane[CB_MAX_MOTORS]);

/* --- collisions / BVH / triggers (cb_collide.c) --- */
void cb_obb_update_bounds(cb_obb* o);
void cb_geom_recompute_aabb(const cb_world* w, uint32_t obb_index,
                            float mn[3], float mx[3]);
void cb_collect_contacts(const cb_world* w, mt_vec3 pos, mt_quat rot,
                         cb_contact* out, uint32_t* out_count);
int cb_ccd_sweep(const cb_world* w, mt_vec3 p0, mt_vec3 dpos,
                 mt_quat rot, float dt, float* out_t, cb_contact* out_contact);
void cb_solve_contacts(cb_world* w, cb_contact* contacts, uint32_t count, float dt);
void cb_triggers_step(cb_world* w, mt_vec3 p_prev, mt_vec3 p_now);
void cb_world_distance(const cb_world* w, mt_vec3 p, uint32_t mask, float* out_dist,
                       mt_vec3* out_normal, uint16_t* out_material,
                       uint32_t* out_kind, uint32_t* out_index);
int cb_bvh_build(cb_world* w);

/* --- integrator / crash (cb_integrator.c) --- */
void cb_step_internal(cb_world* w, const cb_actuation* act, const cb_ext_wrench* wr,
                      float dt, int rotors);
void cb_respawn_internal(cb_world* w, const mt_pose* pose);
void cb_sanitize_state(cb_world* w);
int cb_normalize_quat_safe(mt_quat* q);

#endif /* CB_INTERNAL_H */
