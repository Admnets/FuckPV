/* mt_api_core_body.h — 6-DoF rigid body, aerodynamics, collisions, world
 *
 * MultiTool FPV simulator, Agent 04, contract v0.2 (2026-12-14).
 * Install path: include/mt_api/core_body.h
 *
 * Module: core_body.  Dependencies: core_math (mt_api_math.h) only.
 * It NEVER includes core_powertrain.h: the powertrain is coupled through the
 * flat POD structs cb_actuation / cb_airflow below (C ABI, no pointers to
 * module-private types).
 *
 * Tick contract (see physics_model.md §5):
 *   1) cb_airflow_sample(w, &af)          // state -> powertrain input
 *   2) pt_step(pt, &pt_in_from_af, &pt_out)
 *   3) cb_step(w, &act_from_pt_out, dt)   // powertrain output -> body
 * dt is one of 1/8000, 1/4000, 1/2000 (exact binary constants).
 *
 * Determinism: all state lives in cb_world; every field that influences the
 * future is included in cb_hash().  No allocations after cb_create/cb_finalize.
 * No callbacks into this module from render/audio/ui.
 */
#ifndef MT_API_CORE_BODY_H
#define MT_API_CORE_BODY_H

#include <stdint.h>
#include <stddef.h>

#include "mt_api/mt_types.h"
#include "mt_api/core_math.h"

#ifdef __cplusplus
extern "C" {
#endif

#define CB_API_VERSION 0x0200u
#define CB_MAX_MOTORS 4u
#define CB_WORLD_MAGIC 0x4342574Cu /* "CBWL" */

typedef struct cb_world cb_world;   /* opaque, owned by core_body */

/* ------------------------------------------------------------------ */
/* 1. Enums and flags                                                  */
/* ------------------------------------------------------------------ */

/* contact_flags bits */
enum {
    CB_CONTACT_NONE   = 0u,
    CB_CONTACT_BODY   = 1u << 0,   /* capsule touched static/obb geometry   */
    CB_CONTACT_PROP   = 1u << 1,   /* a rotor disc touched geometry          */
    CB_CONTACT_GROUND = 1u << 2,   /* contact normal is world +Y             */
    CB_CONTACT_OBB    = 1u << 3,   /* dynamic OBB involved                   */
    CB_CONTACT_TRIGGER= 1u << 4    /* trigger volume crossed this tick       */
};

/* cb_state.flags bits */
enum {
    CB_FLAG_CRASHED     = 1u << 0,
    CB_FLAG_RESPAWNED   = 1u << 1,
    CB_FLAG_SAT_SPEED   = 1u << 2,
    CB_FLAG_SAT_RATE    = 1u << 3,
    CB_FLAG_NAN_REPLACED= 1u << 4,
    CB_FLAG_VRS_ON      = 1u << 5,
    CB_FLAG_GROUND_EFF  = 1u << 6,
    CB_FLAG_ON_GROUND   = 1u << 7
};

/* material_id (0..255) -> restitution / friction table, from level JSON */
typedef struct {
    float friction;        /* Coulomb mu, 0..1.5            */
    float restitution;     /* 0..0.6                        */
    float crash_scale;     /* multiplier for the energy threshold (thin props = 0.4) */
    float _pad;
} cb_material;

/* ------------------------------------------------------------------ */
/* 2. Descriptors                                                      */
/* ------------------------------------------------------------------ */

typedef struct {
    /* geometry: Betaflight order 0=FR, 1=RL, 2=FL, 3=RR */
    float arm_pos_m[CB_MAX_MOTORS][3];   /* motor positions, FRD, m        */
    float thrust_axis[3];                /* unit vector in FRD, (0,0,-1)   */
    float spin_dir[CB_MAX_MOTORS];       /* +1/-1 (informative, yaw torque comes from pt) */

    /* mass properties */
    float dry_mass_kg;
    float battery_mass_kg;               /* updated by the facade when the pack is swapped */
    float inertia_kgm2[3];               /* Ixx, Iyy, Izz (FRD), kg*m^2     */
    float inertia_offdiag[3];            /* Ixy, Ixz, Iyz, default 0       */
    mt_vec3 aero_cp_from_cg_m;           /* centre of pressure, FRD, default 0 */

    /* aerodynamics */
    float drag_area_m2[3];               /* CdA x/y/z, m^2                 */
    float k_wash;                        /* prop-wash drag boost, 0.12     */
    float k_interference;                /* inter-rotor downwash gain, 0.18*/
    float propwash_gain;                 /* 0..2, default 1                */
    float vrs_gain;                      /* 0..0.5, default 0.25           */
    float ground_effect_max;             /* clamp of f_GE, default 1.35    */
    float ground_h_min_frac;             /* clamp of h/R, default 0.75     */

    /* world */
    float gravity_m_s2;                  /* positive magnitude, 9.80665   */
    float rho_kg_m3;                     /* 1.225                          */
    float ground_y_m;                    /* ground plane (world Y)         */
    float max_speed_m_s;                 /* 60                             */
    float max_rate_rad_s;                /* 40                             */

    /* collision shape: compound of spheres + capsule along X_FRD */
    float body_radius_m;                 /* 0.085                          */
    float body_half_len_m;               /* 0.050 (capsule segment half-length) */
    float prop_radius_m;                 /* 0.065                          */
    float prop_hit_radius_m;             /* 0.055 (contact sphere of the prop) */
    uint32_t collision_mask;             /* CB_COL_* bitmask               */

    /* crash / respawn */
    float crash_energy_j;                /* 6.0                            */
    float prop_crash_energy_j;           /* 1.5                            */
    float crash_time_s;                  /* 0.35 — freeze + tumble         */
    float contact_slop_m;                /* 0.0005                         */
    float contact_baumgarte;             /* 0.2                            */
    uint8_t contact_iterations;           /* 8                              */
    uint8_t auto_respawn;                /* 1 = respawn to checkpoint after crash_time */
    uint8_t _pad[2];
} cb_desc;

enum {
    CB_COL_STATIC = 1u << 0,
    CB_COL_OBB    = 1u << 1,
    CB_COL_PROPS  = 1u << 2
};

/* Environment (weather) handed in by the facade; may change every tick. */
typedef struct {
    mt_vec3 wind_world_m_s;      /* mean wind at h_ref                 */
    float h_ref_m;               /* 10.0                              */
    float gust_amplitude_m_s;    /* 0..8, 0 = no gusts                */
    float turbulence_w20_m_s;    /* W20 wind for Dryden sigma, 0..15  */
    float sigma_scale;           /* 0..2, multiplies sigma            */
    float length_scale;          /* 0..2, multiplies L                */
    float rho_kg_m3;             /* air density (overrides desc if >0)*/
    uint8_t indoor;              /* 1 = no wind profile, no gusts     */
    uint8_t turbulence_enable;   /* 0/1                               */
    uint8_t _pad[2];
} cb_env;

/* ------------------------------------------------------------------ */
/* 3. Coupling with core_powertrain                                    */
/* ------------------------------------------------------------------ */

/* body -> powertrain: inflow at each rotor, FRD */
typedef struct {
    float    v_ax_m_s[CB_MAX_MOTORS];        /* + = into the disc from the suction side */
    mt_vec3  v_inplane_frd[CB_MAX_MOTORS];   /* tangential component                    */
    float    rho_kg_m3;                      /* density the body used                   */
} cb_airflow;

/* powertrain -> body: thrusts and moments already aggregated by pt_step */
typedef struct {
    float thrust_n[CB_MAX_MOTORS];      /* along the disc axis, N          */
    float gyro_torque_nm[3];            /* FRD, N*m                        */
    float yaw_torque_nm;                /* about +Z FRD, N*m               */
} cb_actuation;

/* powertrain -> body, legacy force/torque path (unit tests, no powertrain) */
typedef struct {
    mt_vec3 force_frd_n;                /* total external force, FRD       */
    mt_vec3 torque_frd_nm;              /* total external torque, FRD      */
} cb_ext_wrench;

/* ------------------------------------------------------------------ */
/* 4. World geometry                                                   */
/* ------------------------------------------------------------------ */

typedef struct {
    const float*    verts_xyz;   /* 3 * vert_count, float, m            */
    const uint32_t* indices;     /* 3 * tri_count                       */
    uint32_t vert_count;
    uint32_t tri_count;
    uint16_t material_id;        /* index into cb_materials             */
    uint16_t _pad;
} cb_mesh_desc;

typedef struct {
    mt_vec3 center;              /* world                               */
    mt_quat rot;                 /* body -> world                       */
    mt_vec3 half_extents;        /* local half sizes, m                 */
    uint16_t material_id;
    uint16_t flags;              /* CB_OBB_KINEMATIC, CB_OBB_STATIC     */
    float mass_kg;               /* 0 = infinite mass (kinematic)       */
    float _pad;
} cb_obb_desc;

enum {
    CB_OBB_STATIC    = 0u,
    CB_OBB_KINEMATIC = 1u << 0
};

/* Trigger volume: oriented box with a forward axis; not a collider. */
typedef struct {
    uint32_t id;                 /* level-defined id (gate/checkpoint)  */
    uint8_t  kind;               /* 0 = gate, 1 = checkpoint, 2 = finish */
    uint8_t  is_checkpoint;      /* 1 = respawn point after crossing    */
    uint16_t _pad;
    mt_vec3 center;              /* world                               */
    mt_vec3 normal;              /* crossing direction (unit)           */
    mt_vec3 half_extents;        /* box extents in the trigger frame    */
    mt_quat rot;                 /* trigger frame                       */
} cb_trigger_desc;

typedef struct {
    uint32_t trigger_id;
    uint32_t flags;              /* bit0 = forward crossing, bit1 = backward */
    uint32_t tick;
    float    t_cross;            /* 0..1 along the tick segment         */
    mt_vec3  point_world;
} cb_trigger_hit;

/* ------------------------------------------------------------------ */
/* 5. State / snapshot                                                 */
/* ------------------------------------------------------------------ */

/* Read-only snapshot for render/audio/ui and for fc_sitl sensors.
 * Layout is canonical (physics_model.md §8); cb_state_serialize writes the
 * hashable subset in a fixed order. */
typedef struct {
    mt_tick_t tick;
    mt_pose   pose;                 /* pos, rot (FRD->world), vel (world), ang_vel (FRD) */
    mt_vec3   omega_frd;            /* body rate, rad/s                                   */
    mt_vec3   accel_frd;            /* SPECIFIC FORCE in FRD (at rest: (0,0,-9.80665))    */
    mt_vec3   accel_world;          /* kinematic acceleration incl. gravity               */
    mt_vec3   wind_world;           /* wind + turbulence + gust at the drone              */
    float     thrust_n[CB_MAX_MOTORS];      /* commanded (from powertrain)                  */
    float     thrust_eff_n[CB_MAX_MOTORS];  /* after ground effect/VRS/propwash             */
    float     v_i_m_s[CB_MAX_MOTORS];       /* induced velocity                             */
    float     airspeed_m_s;         /* |v_rel| in body frame                              */
    float     impact_energy_j;      /* last contact impact energy (J)                     */
    float     g_load;               /* |accel_frd| / g                                    */
    float     height_agl_m;         /* rotor plane height above ground                    */
    uint32_t  contact_flags;
    uint32_t  flags;
    int32_t   nan_count;
    mt_vec3   last_contact_point;   /* world                                              */
    mt_vec3   last_contact_normal;  /* world                                              */
} cb_state;

/* ------------------------------------------------------------------ */
/* 6. Functions                                                        */
/* ------------------------------------------------------------------ */

/* Create a body world. Allocates from `alloc` (NULL => libc, init only).
 * // thread: init   // owns: returned handle   // deterministic: yes (no hidden state) */
cb_world* cb_create(const cb_desc* desc, const mt_alloc* alloc);

/* Destroy. // thread: shutdown   // owns: frees   // deterministic: n/a */
void cb_destroy(cb_world* w);

/* Reset dynamic state to `spawn` (pose, zero velocities, idle phases).
 * `seed` seeds the propwash phases and the gust scheduler.
 * // thread: sim   // owns: none   // deterministic: yes */
void cb_reset(cb_world* w, const cb_desc* desc, const mt_pose* spawn, uint64_t seed);

/* Validate a descriptor. Returns MT_OK or MT_ERR_CONFIG with a message.
 * // thread: init   // owns: err buffer   // deterministic: yes */
mt_status cb_validate(const cb_desc* desc, char* err, size_t err_cap);

/* --- geometry (before cb_finalize; allocates from the arena) --- */
mt_status cb_world_set_materials(cb_world* w, const cb_material* mats, uint32_t count);
mt_status cb_world_add_mesh(cb_world* w, const cb_mesh_desc* mesh);
mt_status cb_world_add_obb(cb_world* w, const cb_obb_desc* obb, uint32_t* out_index);
mt_status cb_world_add_trigger(cb_world* w, const cb_trigger_desc* trig, uint32_t* out_index);
/* Build the BVH and freeze the world. After this no geometry may be added.
 * // thread: load   // owns: arena   // deterministic: yes (median split, stable) */
mt_status cb_world_finalize(cb_world* w);
/* Move a kinematic OBB (gates, flags). Rebuilds its AABB, breaks nothing else. */
mt_status cb_world_move_obb(cb_world* w, uint32_t index, mt_vec3 center, mt_quat rot);

/* --- per-tick --- */

/* Sample the inflow at each rotor from the current body state (no state change).
 * Must be called before pt_step; the result goes into pt_in.
 * // thread: sim   // owns: out   // deterministic: yes   cost: ~0.07 us */
void cb_airflow_sample(const cb_world* w, cb_airflow* out);

/* Advance the body by dt (1/8000, 1/4000 or 1/2000 s). Consumes the powertrain
 * actuation for this tick, resolves contacts and triggers, integrates.
 * // thread: sim   // owns: none   // deterministic: yes   cost: ~1.0 us typ */
void cb_step(cb_world* w, const cb_actuation* act, float dt);

/* Legacy/simple path without a powertrain: apply a total wrench in FRD.
 * Added for unit tests and for headless physics checks; does not call aero
 * thrust logic (drag/ground effect still use the desc parameters).
 * // thread: sim   // owns: none   // deterministic: yes */
void cb_step_wrench(cb_world* w, const cb_ext_wrench* wr, float dt);

/* Set environment (wind/turbulence). Copied. May be called every tick.
 * // thread: sim   // owns: none   // deterministic: yes */
void cb_set_env(cb_world* w, const cb_env* env);

/* Copy the current snapshot. // thread: any (reads under the sim's ownership) */
void cb_get_state(const cb_world* w, cb_state* out);

/* --- queries --- */

/* Ray cast against static geometry + OBBs. Returns 1 on hit.
 * `out_t` = distance along `dir` (dir need not be unit). */
int cb_raycast(const cb_world* w, mt_vec3 origin, mt_vec3 dir, float max_dist,
               float* out_t, mt_vec3* out_normal, uint16_t* out_material);

/* Overlap of a sphere against the world (for spawn validation). 1 if overlapping. */
int cb_overlap_sphere(const cb_world* w, mt_vec3 center, float radius);

/* --- triggers --- */
/* Pop hits produced during the last cb_step (swept-segment crossing).
 * Returns the number written (<= cap); the internal list is cleared on read. */
uint32_t cb_trigger_poll(cb_world* w, cb_trigger_hit* out, uint32_t cap);

/* --- crash / respawn --- */
/* Set the respawn point (last crossed checkpoint). */
void cb_set_checkpoint(cb_world* w, const mt_pose* pose);
/* Force respawn now (manual reset / level restart). */
void cb_respawn(cb_world* w, const mt_pose* pose);
/* 1 if the body is in the crashed state. */
int cb_is_crashed(const cb_world* w);

/* --- hashing / serialisation --- */
/* xxHash64 of the canonical state layout (collision_and_world.md §7).
 * // thread: sim   // owns: none   // deterministic: yes */
uint64_t cb_hash(const cb_world* w);

/* Size in bytes of the canonical serialised state (fixed for this version). */
size_t cb_state_size(void);
/* Serialise into a caller buffer (little-endian, no padding). Returns bytes written. */
size_t cb_state_serialize(const cb_world* w, uint8_t* out, size_t cap);

#ifdef __cplusplus
}
#endif

#endif /* MT_API_CORE_BODY_H */
