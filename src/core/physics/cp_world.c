/* cp_world.c — реальный фасад core_physics: cb_world + pt_world + env + cp_state.
 *
 * Tick order (research/04_aerodynamics/report.md §5.6, determinism_spec.md §4.2):
 *   1) cp.tick += 1
 *   2) cb_airflow_sample(body) -> airflow
 *   3) pt_in from cp_esc_input + airflow + body rate
 *   4) pt_step(pt, &pt_in, &pt_out)
 *   5) pt_gyro_torque(pt, &pt_in, gyro)
 *   6) cb_actuation from pt_out (+ gyro)
 *   7) cb_set_env(body, env)
 *   8) cb_step(body, &act, MT_DT_S)
 *   9) cp_state snapshot = cb_state + pt_out; store for cp_get_state
 *
 * Determinism: float32 only (no double/libm), 0 allocations in cp_step,
 * fixed order, POD copies. Allocations only in cp_create/cp_destroy.
 * fc is not used in Stage 1: fc slot is NULL, fc_hash part = 0.
 */
#include "mt_api/core_physics.h"
#include "mt_api/core_math.h"
#include "mt_api/mt_constants.h"
#include "cp_world_geom.h"

#include <string.h>

/* libc-фолбэк только для cp_create/cp_destroy при alloc == NULL (не в тике). */
extern void* malloc(size_t size);
extern void free(void* ptr);

/* Символы core_math (граница библиотек; тот же приём, что в cb_internal.h). */
uint64_t mt_xxh64(const void* data, size_t len, uint64_t seed);
void mt_put_u64le(uint8_t* p, uint64_t v);

#define CP_ENV_TURB_W20_M_S 6.0f
#define CP_ENV_H_REF_M      10.0f

struct cp_world {
    cp_desc desc;
    cb_world* body;
    pt_world* pt;
    const void* fc;            /* Stage 1: всегда NULL (fc не подключён) */
    cp_env_state env;          /* желаемое окружение (cp_set_env) */
    cb_env cb_env_cur;         /* последнее применённое cb_env */
    uint8_t has_alloc;
    uint8_t _pad[7];
    mt_alloc alloc;
    uint64_t master_seed;
    uint64_t tick;
    mt_vec3 body_rate_rad_s;   /* omega_frd на начало текущего тика */
    cp_state last_state;       /* последний снапшот */
};

static void cp_err_set(char* err, size_t cap, const char* msg) {
    if (!err || cap == 0u) return;
    size_t i = 0u;
    if (msg) {
        while (msg[i] != '\0' && i + 1u < cap) {
            err[i] = msg[i];
            i++;
        }
    }
    err[i] = '\0';
}

static size_t cp_err_append(char* err, size_t cap, size_t pos, const char* msg) {
    if (!err || cap == 0u) return pos;
    size_t i = 0u;
    if (msg) {
        while (msg[i] != '\0' && pos + 1u < cap) {
            err[pos] = msg[i];
            pos++;
            i++;
        }
    }
    err[pos] = '\0';
    return pos;
}

static int cp_fin(float x) { return mt_is_finite(x); }

/* cp_env_state -> cb_env. turbulence_sigma > 0 включает турбулентность с фиксированным
 * W20 = 6 м/с и sigma_scale = 1 (в Stage 1 величина 0..1 не масштабирует интенсивность);
 * turbulence_seed зарезервировано (ADR-030 §3): поле игнорируется, seed турбулентности
 * задаётся аргументом cp_reset/master_seed через cb_reset. Поведение в тике не меняется. */
static void cp_env_build(const cp_env_state* es, cb_env* out) {
    memset(out, 0, sizeof(*out));
    float wx = es->wind[0];
    float wy = es->wind[1];
    float wz = es->wind[2];
    if (!cp_fin(wx)) wx = 0.0f;
    if (!cp_fin(wy)) wy = 0.0f;
    if (!cp_fin(wz)) wz = 0.0f;
    out->wind_world_m_s.x = wx;
    out->wind_world_m_s.y = wy;
    out->wind_world_m_s.z = wz;
    out->h_ref_m = CP_ENV_H_REF_M;
    out->gust_amplitude_m_s = 0.0f;
    float ts = es->turbulence_sigma;
    if (!cp_fin(ts) || ts < 0.0f) ts = 0.0f;
    if (ts > 1.0f) ts = 1.0f;
    out->turbulence_w20_m_s = ts > 0.0f ? CP_ENV_TURB_W20_M_S : 0.0f;
    out->sigma_scale = 1.0f;
    out->length_scale = 1.0f;
    out->rho_kg_m3 = 0.0f;
    out->indoor = 0u;
    out->turbulence_enable = ts > 0.0f ? 1u : 0u;
    out->_pad[0] = 0u;
    out->_pad[1] = 0u;
}

static void cp_env_apply(cp_world* w) {
    cp_env_build(&w->env, &w->cb_env_cur);
    cb_set_env(w->body, &w->cb_env_cur);
}

static void cp_fill_state(cp_world* w, const pt_out* po_in, cp_state* out) {
    cb_state bs;
    pt_out po;
    cb_get_state(w->body, &bs);
    if (po_in) {
        po = *po_in;
    } else {
        pt_get_out(w->pt, &po);
    }
    w->body_rate_rad_s = bs.omega_frd;

    memset(out, 0, sizeof(*out));
    out->tick = w->tick;
    out->pose = bs.pose;
    out->accel_body = bs.accel_frd;
    out->gyro_body = bs.omega_frd;
    for (uint32_t i = 0; i < 4u; i++) {
        out->rpm[i] = po.rpm[i];
        out->erpm[i] = po.erpm[i];
        out->motor_cmd_applied[i] = po.duty[i];
        out->thrust_n[i] = po.thrust_n[i];
        out->thrust_eff_n[i] = bs.thrust_eff_n[i];
        out->torque_nm[i] = po.prop_torque_nm[i];
        out->esc_temp_c[i] = po.esc_temp_c[i];
        out->v_i_m_s[i] = bs.v_i_m_s[i];
    }
    out->vbat_v = po.vbat_v;
    out->ibat_a = po.ibat_a;
    out->soc = po.soc;
    out->temp_cell_c = po.cell_temp_c;
    out->airspeed_m_s = bs.airspeed_m_s;
    out->contact_flags = bs.contact_flags;
    out->energy_used_wh = po.energy_used_wh;
    out->wind_world = bs.wind_world;
    out->g_load = bs.g_load;
    out->height_agl_m = bs.height_agl_m;
    out->impact_energy_j = bs.impact_energy_j;
    /* Биты 0..7 = CB_FLAG_* (совпадают с CP_STATE_FLAG_*); 8..11 — агрегаты
     * powertrain/контакта (ADR-030 §2). В cp_state_hash не входят. */
    uint32_t flags = bs.flags;
    if (bs.contact_flags != 0u) flags |= CP_STATE_FLAG_CONTACT;
    for (uint32_t i = 0; i < PT_MAX_MOTORS; i++) {
        if (po.esc_fault[i] != 0u) {
            flags |= CP_STATE_FLAG_ESC_FAULT;
            break;
        }
    }
    if (po.flags & PT_OUT_FLAG_BAT_CUTOFF) flags |= CP_STATE_FLAG_BAT_CUTOFF;
    if (po.flags & PT_OUT_FLAG_SIGNAL_LOST) flags |= CP_STATE_FLAG_SIGNAL_LOST;
    out->flags = flags;
    out->nan_count = bs.nan_count;
    out->reserved0 = 0u;
    out->last_contact_point = bs.last_contact_point;
    out->last_contact_normal = bs.last_contact_normal;
    out->pt_err_count = po.err_count;
}

/* ---------------- lifecycle ---------------- */

cp_world* cp_create(const cp_desc* desc, const mt_alloc* alloc) {
    if (!desc) return NULL;
    if (cp_validate(desc, NULL, 0u) != MT_OK) return NULL;
    cp_world* w;
    uint8_t has_alloc = (alloc != NULL && alloc->alloc != NULL) ? 1u : 0u;
    if (has_alloc) {
        w = (cp_world*)alloc->alloc(alloc->ctx, sizeof(cp_world), 8u);
    } else {
        w = (cp_world*)malloc(sizeof(cp_world));
    }
    if (!w) return NULL;
    memset(w, 0, sizeof(*w));
    w->has_alloc = has_alloc;
    if (has_alloc) w->alloc = *alloc;
    w->desc = *desc;
    w->master_seed = desc->master_seed;
    w->fc = NULL;

    w->body = cb_create(&desc->body, alloc);
    if (!w->body) {
        if (w->has_alloc) {
            if (w->alloc.free) w->alloc.free(w->alloc.ctx, w);
        } else {
            free(w);
        }
        return NULL;
    }
    w->pt = pt_create(&desc->powertrain, alloc);
    if (!w->pt) {
        cb_destroy(w->body);
        if (w->has_alloc) {
            if (w->alloc.free) w->alloc.free(w->alloc.ctx, w);
        } else {
            free(w);
        }
        return NULL;
    }
    cp_reset(w, &w->desc, desc->master_seed);
    return w;
}

void cp_destroy(cp_world* w) {
    if (!w) return;
    if (w->body) cb_destroy(w->body);
    if (w->pt) pt_destroy(w->pt);
    if (w->has_alloc) {
        if (w->alloc.free) w->alloc.free(w->alloc.ctx, w);
    } else {
        free(w);
    }
}

void cp_reset(cp_world* w, const cp_desc* desc, uint64_t seed) {
    if (!w) return;
    if (desc) {
        if (desc != &w->desc) {
            if (cp_validate(desc, NULL, 0u) != MT_OK) return;
            w->desc = *desc;
        } else {
            if (cp_validate(&w->desc, NULL, 0u) != MT_OK) return;
        }
    }
    w->master_seed = seed;
    w->tick = 0u;
    w->body_rate_rad_s.x = 0.0f;
    w->body_rate_rad_s.y = 0.0f;
    w->body_rate_rad_s.z = 0.0f;

    mt_pose spawn;
    memset(&spawn, 0, sizeof(spawn));
    /* Spawn-поза из desc (ADR-030 §1): pos = spawn_pos (нулевой = (0,0,0));
     * spawn_rot нулевой -> каноническая уровневая ориентация ADR-020 §2
     * (FRD->world, вперёд=-Z, вправо=+X, вниз=-Y), иначе — заданная единичная. */
    spawn.pos = w->desc.spawn_pos;
    if (w->desc.spawn_rot.x == 0.0f && w->desc.spawn_rot.y == 0.0f &&
        w->desc.spawn_rot.z == 0.0f && w->desc.spawn_rot.w == 0.0f) {
        spawn.rot.x = 0.5f;
        spawn.rot.y = 0.5f;
        spawn.rot.z = -0.5f;
        spawn.rot.w = 0.5f;
    } else {
        spawn.rot = w->desc.spawn_rot;
    }
    cb_reset(w->body, &w->desc.body, &spawn, seed);
    pt_reset(w->pt, &w->desc.powertrain, seed);
    cp_env_apply(w);
    cp_fill_state(w, NULL, &w->last_state);
}

void cp_set_env(cp_world* w, const cp_env_state* env) {
    if (!w || !env) return;
    memset(&w->env, 0, sizeof(w->env));
    w->env.wind[0] = env->wind[0];
    w->env.wind[1] = env->wind[1];
    w->env.wind[2] = env->wind[2];
    w->env.turbulence_sigma = env->turbulence_sigma;
    w->env.turbulence_seed = env->turbulence_seed;
    w->env.reserved = 0u;
    for (int i = 0; i < 3; i++) {
        if (!cp_fin(w->env.wind[i])) w->env.wind[i] = 0.0f;
    }
    if (!cp_fin(w->env.turbulence_sigma) || w->env.turbulence_sigma < 0.0f)
        w->env.turbulence_sigma = 0.0f;
    if (w->env.turbulence_sigma > 1.0f) w->env.turbulence_sigma = 1.0f;
    cp_env_apply(w);
}

void cp_get_desc(const cp_world* w, cp_desc* out) {
    if (!w || !out) return;
    *out = w->desc;
}

/* ---------------- private geometry extension (cp_world_geom.h, T-094) ---------------- */

mt_status cp_world_set_materials(cp_world* w, const cb_material* mats, uint32_t count) {
    if (!w || !w->body) return MT_ERR_INVALID;
    return cb_world_set_materials(w->body, mats, count);
}

mt_status cp_world_add_obb(cp_world* w, const cb_obb_desc* obb, uint32_t* out_index) {
    if (!w || !w->body) return MT_ERR_INVALID;
    return cb_world_add_obb(w->body, obb, out_index);
}

mt_status cp_world_finalize_geometry(cp_world* w) {
    if (!w || !w->body) return MT_ERR_INVALID;
    return cb_world_finalize(w->body);
}

/* ---------------- step ---------------- */

void cp_step(cp_world* w, const cp_esc_input* in, cp_state* out) {
    if (!w) return;
    w->tick++;

    cb_airflow af;
    cb_airflow_sample(w->body, &af);

    pt_in pi;
    memset(&pi, 0, sizeof(pi));
    uint8_t dv = in ? (uint8_t)(in->dshot_valid & 0x0Fu) : 0u;
    if (dv != 0u) {
        pi.esc_enable = 1u;
        pi.dshot_valid = dv;
        for (uint32_t i = 0; i < PT_MAX_MOTORS; i++) {
            uint16_t val = in->dshot[i];
            if (val > 2047u) val = 2047u;
            uint8_t bidir = w->desc.powertrain.esc[i].bidirectional_telemetry;
            pi.dshot[i] = pt_dshot_encode(val, 0u, bidir);
            pi.turtle_mode[i] = in->turtle_mode[i] ? 1u : 0u;
        }
    }
    for (uint32_t i = 0; i < PT_MAX_MOTORS; i++) {
        pi.v_ax_m_s[i] = af.v_ax_m_s[i];
        pi.v_inplane_frd[i] = af.v_inplane_frd[i];
    }
    pi.body_rate_rad_s = w->body_rate_rad_s;
    pi.rho_kg_m3 = af.rho_kg_m3;
    pi.ambient_c = -999.0f;

    pt_out po;
    pt_step(w->pt, &pi, &po);

    float gyro[3];
    pt_gyro_torque(w->pt, &pi, gyro);

    cb_actuation act;
    memset(&act, 0, sizeof(act));
    for (uint32_t i = 0; i < CB_MAX_MOTORS; i++) {
        act.thrust_n[i] = po.thrust_n[i];
    }
    act.gyro_torque_nm[0] = gyro[0];
    act.gyro_torque_nm[1] = gyro[1];
    act.gyro_torque_nm[2] = gyro[2];
    act.yaw_torque_nm = po.yaw_torque_nm;

    cp_env_apply(w);
    cb_step(w->body, &act, MT_DT_S);

    cp_state st;
    cp_fill_state(w, &po, &st);
    w->last_state = st;
    if (out) *out = st;
}

void cp_get_state(const cp_world* w, cp_state* out) {
    if (!w || !out) return;
    *out = w->last_state;
}

uint64_t cp_state_hash(const cp_world* w) {
    if (!w) return 0u;
    uint8_t buf[32];
    mt_put_u64le(buf + 0, w->tick);
    mt_put_u64le(buf + 8, cb_hash(w->body));
    mt_put_u64le(buf + 16, pt_hash(w->pt));
    mt_put_u64le(buf + 24, 0u); /* fc_hash: fc не подключён в Stage 1 */
    return mt_xxh64(buf, 32u, 0u);
}

/* ---------------- validation ---------------- */

mt_status cp_validate(const cp_desc* desc, char* err, size_t err_cap) {
    if (err && err_cap) err[0] = '\0';
    if (!desc) {
        cp_err_set(err, err_cap, "cp_desc is NULL");
        return MT_ERR_CONFIG;
    }
    if (desc->struct_size != (uint32_t)sizeof(cp_desc)) {
        cp_err_set(err, err_cap, "struct_size mismatch");
        return MT_ERR_CONFIG;
    }
    if (desc->abi_version != CP_API_VERSION) {
        cp_err_set(err, err_cap, "abi_version mismatch");
        return MT_ERR_CONFIG;
    }
    char eb[160];
    char ep[160];
    eb[0] = '\0';
    ep[0] = '\0';
    mt_status sb = cb_validate(&desc->body, eb, sizeof(eb));
    mt_status sp = pt_validate(&desc->powertrain, ep, sizeof(ep));

    /* --- ADR-030 §1: spawn-поза --- */
    int spawn_ok = 1;
    const char* spawn_msg = "invalid";
    int rot_zero = (desc->spawn_rot.x == 0.0f && desc->spawn_rot.y == 0.0f &&
                    desc->spawn_rot.z == 0.0f && desc->spawn_rot.w == 0.0f);
    if (!mt_is_finite(desc->spawn_pos.x) || !mt_is_finite(desc->spawn_pos.y) ||
        !mt_is_finite(desc->spawn_pos.z) || !mt_is_finite(desc->spawn_rot.x) ||
        !mt_is_finite(desc->spawn_rot.y) || !mt_is_finite(desc->spawn_rot.z) ||
        !mt_is_finite(desc->spawn_rot.w)) {
        spawn_ok = 0;
        spawn_msg = "spawn_pos/spawn_rot must be finite";
    } else if (!rot_zero) {
        float q2 = desc->spawn_rot.x * desc->spawn_rot.x +
                   desc->spawn_rot.y * desc->spawn_rot.y +
                   desc->spawn_rot.z * desc->spawn_rot.z +
                   desc->spawn_rot.w * desc->spawn_rot.w;
        if (q2 < 0.999f || q2 > 1.001f) {
            spawn_ok = 0;
            spawn_msg = "spawn_rot |q|^2 must be in 1±1e-3";
        }
    }

    if (sb == MT_OK && sp == MT_OK && spawn_ok) return MT_OK;

    size_t pos = 0u;
    if (err && err_cap) err[0] = '\0';
    if (sb != MT_OK) {
        pos = cp_err_append(err, err_cap, pos, "body: ");
        pos = cp_err_append(err, err_cap, pos, eb[0] ? eb : "invalid");
    }
    if (sp != MT_OK) {
        if (sb != MT_OK) pos = cp_err_append(err, err_cap, pos, "; ");
        pos = cp_err_append(err, err_cap, pos, "powertrain: ");
        pos = cp_err_append(err, err_cap, pos, ep[0] ? ep : "invalid");
    }
    if (!spawn_ok) {
        if (sb != MT_OK || sp != MT_OK) pos = cp_err_append(err, err_cap, pos, "; ");
        pos = cp_err_append(err, err_cap, pos, "spawn: ");
        pos = cp_err_append(err, err_cap, pos, spawn_msg);
    }
    (void)pos;
    return MT_ERR_CONFIG;
}
