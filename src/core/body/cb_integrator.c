/* cb_integrator.c — cb_step/cb_step_wrench, интегратор, насыщения, краш/респавн, NaN-политика. */
#include "cb_internal.h"

static float cb_fix_f32(cb_world* w, float v) {
    if (!mt_is_finite(v)) {
        w->nan_count++;
        w->flags |= CB_FLAG_NAN_REPLACED;
        return 0.0f;
    }
    return mt_flushf(v);
}

int cb_normalize_quat_safe(mt_quat* q) {
    if (!cb_quat_finite(*q)) {
        mt_quat_identity(q);
        return 0;
    }
    float n = mt_quat_norm(*q);
    if (!(n > 1.0e-6f) || !mt_is_finite(n)) {
        mt_quat_identity(q);
        return 0;
    }
    float inv = 1.0f / n;
    q->x = q->x * inv;
    q->y = q->y * inv;
    q->z = q->z * inv;
    q->w = q->w * inv;
    if (!cb_quat_finite(*q)) {
        mt_quat_identity(q);
        return 0;
    }
    return 1;
}

void cb_sanitize_state(cb_world* w) {
    if (!w) return;
    w->pos.x = cb_fix_f32(w, w->pos.x);
    w->pos.y = cb_fix_f32(w, w->pos.y);
    w->pos.z = cb_fix_f32(w, w->pos.z);
    w->vel.x = cb_fix_f32(w, w->vel.x);
    w->vel.y = cb_fix_f32(w, w->vel.y);
    w->vel.z = cb_fix_f32(w, w->vel.z);
    w->omega.x = cb_fix_f32(w, w->omega.x);
    w->omega.y = cb_fix_f32(w, w->omega.y);
    w->omega.z = cb_fix_f32(w, w->omega.z);
    if (!cb_quat_finite(w->rot)) {
        w->nan_count++;
        w->flags |= CB_FLAG_NAN_REPLACED;
        mt_quat_identity(&w->rot);
    } else {
        w->rot.x = cb_fix_f32(w, w->rot.x);
        w->rot.y = cb_fix_f32(w, w->rot.y);
        w->rot.z = cb_fix_f32(w, w->rot.z);
        w->rot.w = cb_fix_f32(w, w->rot.w);
    }
    float qn = mt_quat_norm(w->rot);
    if (!(qn > 1.0e-6f) || !mt_is_finite(qn)) {
        mt_quat_identity(&w->rot);
    } else if (mt_fabsf(qn - 1.0f) > 1.0e-3f) {
        cb_normalize_quat_safe(&w->rot);
    }
    for (uint32_t i = 0; i < CB_MAX_MOTORS; i++) {
        w->thrust_n[i] = cb_fix_f32(w, w->thrust_n[i]);
        w->thrust_eff_n[i] = cb_fix_f32(w, w->thrust_eff_n[i]);
        w->v_i[i] = cb_fix_f32(w, w->v_i[i]);
        w->vrs_state[i] = cb_fix_f32(w, w->vrs_state[i]);
        w->prop_damage[i] = cb_fix_f32(w, w->prop_damage[i]);
    }
    for (uint32_t i = 0; i < 2 * CB_MAX_MOTORS; i++) {
        w->phase_pw[i] = cb_fix_f32(w, w->phase_pw[i]);
    }
    w->crash_timer = cb_fix_f32(w, w->crash_timer);
    if (w->crash_timer < 0.0f) w->crash_timer = 0.0f;
    w->airspeed = cb_fix_f32(w, w->airspeed);
    w->height_agl = cb_fix_f32(w, w->height_agl);
    w->wind_world.x = cb_fix_f32(w, w->wind_world.x);
    w->wind_world.y = cb_fix_f32(w, w->wind_world.y);
    w->wind_world.z = cb_fix_f32(w, w->wind_world.z);
    w->accel_world.x = cb_fix_f32(w, w->accel_world.x);
    w->accel_world.y = cb_fix_f32(w, w->accel_world.y);
    w->accel_world.z = cb_fix_f32(w, w->accel_world.z);
    w->accel_frd.x = cb_fix_f32(w, w->accel_frd.x);
    w->accel_frd.y = cb_fix_f32(w, w->accel_frd.y);
    w->accel_frd.z = cb_fix_f32(w, w->accel_frd.z);
    if (!cb_vec_finite(w->last_checkpoint.pos)) {
        w->last_checkpoint.pos = cb_v3(0.0f, 0.0f, 0.0f);
    }
    if (!cb_quat_finite(w->last_checkpoint.rot)) {
        mt_quat_identity(&w->last_checkpoint.rot);
    } else {
        float n = mt_quat_norm(w->last_checkpoint.rot);
        if (!(n > 1.0e-6f) || !mt_is_finite(n)) mt_quat_identity(&w->last_checkpoint.rot);
        else {
            float inv = 1.0f / n;
            w->last_checkpoint.rot.x *= inv;
            w->last_checkpoint.rot.y *= inv;
            w->last_checkpoint.rot.z *= inv;
            w->last_checkpoint.rot.w *= inv;
        }
    }
}

void cb_respawn_internal(cb_world* w, const mt_pose* pose) {
    if (!w) return;
    const mt_pose* p = pose ? pose : &w->last_checkpoint;
    mt_vec3 pos = p->pos;
    if (!cb_vec_finite(pos)) pos = cb_v3(0.0f, 0.0f, 0.0f);
    mt_quat rot = p->rot;
    if (!cb_quat_finite(rot)) mt_quat_identity(&rot);
    float n = mt_quat_norm(rot);
    if (!(n > 1.0e-6f) || !mt_is_finite(n)) {
        mt_quat_identity(&rot);
    } else {
        float inv = 1.0f / n;
        rot.x *= inv; rot.y *= inv; rot.z *= inv; rot.w *= inv;
    }
    w->pos = pos;
    w->rot = rot;
    w->vel = cb_v3(0.0f, 0.0f, 0.0f);
    w->omega = cb_v3(0.0f, 0.0f, 0.0f);
    for (uint32_t i = 0; i < CB_MAX_MOTORS; i++) {
        w->thrust_n[i] = 0.0f;
        w->thrust_eff_n[i] = 0.0f;
        w->v_i[i] = 0.0f;
        w->vrs_state[i] = 0.0f;
        w->prop_damage[i] = 0.0f;
    }
    cb_aero_init_phases(w);
    w->crash_state = 0u;
    w->crash_timer = 0.0f;
    w->prev_pos = w->pos;
    w->contact_flags = 0u;
    w->flags &= ~(uint32_t)(CB_FLAG_CRASHED | CB_FLAG_SAT_SPEED | CB_FLAG_SAT_RATE |
                            CB_FLAG_VRS_ON | CB_FLAG_GROUND_EFF | CB_FLAG_ON_GROUND);
    w->flags |= CB_FLAG_RESPAWNED;
    w->last_contact_point = cb_v3(0.0f, 0.0f, 0.0f);
    w->last_contact_normal = cb_v3(0.0f, 0.0f, 0.0f);
    w->last_impact_energy = 0.0f;
    w->accel_frd = cb_v3(0.0f, 0.0f, 0.0f);
    w->accel_world = cb_v3(0.0f, 0.0f, 0.0f);
    w->airspeed = 0.0f;
    w->renorm_counter = 0u;
}

void cb_respawn(cb_world* w, const mt_pose* pose) {
    if (!w) return;
    cb_respawn_internal(w, pose ? pose : &w->last_checkpoint);
}

int cb_is_crashed(const cb_world* w) {
    if (!w) return 0;
    return (w->crash_state != 0u || (w->flags & CB_FLAG_CRASHED) != 0u) ? 1 : 0;
}

static void clamp_vec_len(cb_world* w, mt_vec3* v, float maxlen, uint32_t flag) {
    if (!(maxlen > 0.0f) || !mt_is_finite(maxlen)) return;
    float l2 = cb_v3_dot(*v, *v);
    if (!mt_is_finite(l2)) return;
    float m2 = maxlen * maxlen;
    if (l2 > m2) {
        float l = mt_sqrt(l2);
        if (l > 0.0f && mt_is_finite(l)) {
            float s = maxlen / l;
            v->x *= s; v->y *= s; v->z *= s;
            w->flags |= flag;
        }
    }
}

static void clamp_omega(cb_world* w, mt_vec3* om, float maxr) {
    if (!(maxr > 0.0f) || !mt_is_finite(maxr)) return;
    if (!mt_is_finite(om->x) || !mt_is_finite(om->y) || !mt_is_finite(om->z)) return;
    if (om->x > maxr) { om->x = maxr; w->flags |= CB_FLAG_SAT_RATE; }
    if (om->x < -maxr) { om->x = -maxr; w->flags |= CB_FLAG_SAT_RATE; }
    if (om->y > maxr) { om->y = maxr; w->flags |= CB_FLAG_SAT_RATE; }
    if (om->y < -maxr) { om->y = -maxr; w->flags |= CB_FLAG_SAT_RATE; }
    if (om->z > maxr) { om->z = maxr; w->flags |= CB_FLAG_SAT_RATE; }
    if (om->z < -maxr) { om->z = -maxr; w->flags |= CB_FLAG_SAT_RATE; }
}

void cb_step_internal(cb_world* w, const cb_actuation* act, const cb_ext_wrench* wr,
                      float dt, int rotors) {
    if (!w) return;
    if (!(dt > 0.0f) || !mt_is_finite(dt)) dt = MT_DT_S;
    w->last_dt = dt;

    w->tick = w->tick + 1u;

    uint32_t clear_mask = (uint32_t)(CB_FLAG_RESPAWNED | CB_FLAG_SAT_SPEED |
                                     CB_FLAG_SAT_RATE | CB_FLAG_VRS_ON |
                                     CB_FLAG_GROUND_EFF | CB_FLAG_ON_GROUND);
    w->flags &= ~clear_mask;
    if (w->crash_state == 0u) w->flags &= ~(uint32_t)CB_FLAG_CRASHED;
    else w->flags |= CB_FLAG_CRASHED;
    w->contact_flags = 0u;

    int crashed_at_start = (w->crash_state != 0u);
    mt_vec3 vel_start = w->vel;
    mt_vec3 p_prev = w->pos;
    w->prev_pos = p_prev;

    cb_env_step_wind(w, dt);

    mt_vec3 F_body = cb_v3(0.0f, 0.0f, 0.0f);
    mt_vec3 M_body = cb_v3(0.0f, 0.0f, 0.0f);
    if (wr != NULL) {
        cb_aero_step(w, NULL, dt, 0, &F_body, &M_body);
        mt_vec3 fw = wr->force_frd_n;
        mt_vec3 tw = wr->torque_frd_nm;
        if (!cb_vec_finite(fw)) {
            w->nan_count++;
            w->flags |= CB_FLAG_NAN_REPLACED;
            fw = cb_v3(0.0f, 0.0f, 0.0f);
        }
        if (!cb_vec_finite(tw)) {
            w->nan_count++;
            w->flags |= CB_FLAG_NAN_REPLACED;
            tw = cb_v3(0.0f, 0.0f, 0.0f);
        }
        F_body = cb_v3_add(F_body, fw);
        M_body = cb_v3_add(M_body, tw);
    } else {
        cb_actuation zero_act;
        memset(&zero_act, 0, sizeof(zero_act));
        cb_aero_step(w, act ? act : &zero_act, dt, rotors, &F_body, &M_body);
    }

    const cb_desc* d = &w->desc;
    float g = d->gravity_m_s2;
    if (!(g > 0.0f) || !mt_is_finite(g)) g = 9.80665f;

    /* T-092/ADR-039: роторное ротационное демпфирование (демпфер винтов). В
     * physics_model.md §5.2 принято ∂ω̇/∂ω ≈ 8 1/с для 5" рамы (крен); в
     * реализации член отсутствовал, из-за чего rate-контур не имел
     * естественного затухания и дефолтные PID Betaflight давали автоколебание.
     * T-146: для yaw то же значение 8 1/с применено ошибочно — касательная
     * скорость от yaw (ω·r ~ 1.3 м/с при 670 °/с) на порядок меньше окружной
     * скорости винта (~60 м/с), поэтому демпфирование yaw существенно меньше
     * (консервативная оценка 2 1/с). Из-за 8 1/с на yaw момент сопротивления
     * ограничивал установившийся yaw ~206–234 °/с вместо рейтовых 670 °/с.
     * Момент ∝ тяге (исчезает без вращения винтов). */
    if (rotors) {
        float sw = 0.0f;
        for (uint32_t i = 0; i < CB_MAX_MOTORS; i++) sw += w->thrust_eff_n[i];
        float weight = w->mass * g;
        float ratio = 0.0f;
        if (weight > 1.0e-6f && mt_is_finite(sw) && sw > 0.0f) ratio = sw / weight;
        if (ratio > 1.5f) ratio = 1.5f;
        float damp_rp = 8.0f * ratio;
        float damp_yaw = 2.0f * ratio;
        if (mt_is_finite(damp_rp) && damp_rp > 0.0f) {
            M_body.x -= damp_rp * w->inertia[0] * w->omega.x;
            M_body.y -= damp_rp * w->inertia[4] * w->omega.y;
        }
        if (mt_is_finite(damp_yaw) && damp_yaw > 0.0f)
            M_body.z -= damp_yaw * w->inertia[8] * w->omega.z;
    }

    /* translational: semi-implicit Euler */
    mt_vec3 a_body = cb_v3_scale(F_body, w->inv_mass);
    mt_vec3 a_world_kin = mt_frd_to_world(w->rot, a_body);
    a_world_kin.y = a_world_kin.y - g;
    if (!cb_vec_finite(a_world_kin)) a_world_kin = cb_v3(0.0f, -g, 0.0f);
    mt_vec3 vel_new = cb_v3_add(w->vel, cb_v3_scale(a_world_kin, dt));
    if (!cb_vec_finite(vel_new)) vel_new = w->vel;
    w->vel = vel_new;

    /* position with optional CCD */
    mt_vec3 dpos = cb_v3_scale(w->vel, dt);
    if (!cb_vec_finite(dpos)) dpos = cb_v3(0.0f, 0.0f, 0.0f);
    float speed = mt_vec3_len(w->vel);
    int did_ccd = 0;
    if (mt_is_finite(speed) && speed > 8.0f && d->collision_mask != 0u) {
        float t_hit = 0.0f;
        cb_contact ccd_ct;
        if (cb_ccd_sweep(w, p_prev, dpos, w->rot, dt, &t_hit, &ccd_ct)) {
            if (t_hit >= 0.0f && t_hit < 1.0f) {
                w->pos = cb_v3_add(p_prev, cb_v3_scale(dpos, t_hit));
                cb_solve_contacts(w, &ccd_ct, 1u, dt);
                float rem = 1.0f - t_hit;
                mt_vec3 rem_dpos = cb_v3_scale(w->vel, dt * rem);
                w->pos = cb_v3_add(w->pos, rem_dpos);
                did_ccd = 1;
            }
        }
    }
    if (!did_ccd) {
        w->pos = cb_v3_add(p_prev, dpos);
    }

    /* discrete contacts at the resulting position */
    cb_contact contacts[CB_MAX_CONTACTS];
    uint32_t ncontacts = 0u;
    cb_collect_contacts(w, w->pos, w->rot, contacts, &ncontacts);
    if (ncontacts > 0u) {
        cb_solve_contacts(w, contacts, ncontacts, dt);
    }

    /* limits: speed, position */
    clamp_vec_len(w, &w->vel, d->max_speed_m_s, CB_FLAG_SAT_SPEED);
    if (mt_is_finite(w->pos.x)) {
        if (w->pos.x > 10000.0f) w->pos.x = 10000.0f;
        if (w->pos.x < -10000.0f) w->pos.x = -10000.0f;
    }
    if (mt_is_finite(w->pos.y)) {
        if (w->pos.y > 10000.0f) w->pos.y = 10000.0f;
        if (w->pos.y < -10000.0f) w->pos.y = -10000.0f;
    }
    if (mt_is_finite(w->pos.z)) {
        if (w->pos.z > 10000.0f) w->pos.z = 10000.0f;
        if (w->pos.z < -10000.0f) w->pos.z = -10000.0f;
    }

    /* rotational: Euler's equations */
    mt_vec3 Iw;
    if (!w->has_offdiag) {
        Iw.x = w->inertia[0] * w->omega.x;
        Iw.y = w->inertia[4] * w->omega.y;
        Iw.z = w->inertia[8] * w->omega.z;
    } else {
        const float* I = w->inertia;
        Iw.x = I[0] * w->omega.x + I[1] * w->omega.y + I[2] * w->omega.z;
        Iw.y = I[3] * w->omega.x + I[4] * w->omega.y + I[5] * w->omega.z;
        Iw.z = I[6] * w->omega.x + I[7] * w->omega.y + I[8] * w->omega.z;
    }
    mt_vec3 gyro = cb_v3_cross(w->omega, Iw);
    mt_vec3 torque = cb_v3_sub(M_body, gyro);
    const float* J = w->inv_inertia;
    mt_vec3 wdot;
    wdot.x = J[0] * torque.x + J[1] * torque.y + J[2] * torque.z;
    wdot.y = J[3] * torque.x + J[4] * torque.y + J[5] * torque.z;
    wdot.z = J[6] * torque.x + J[7] * torque.y + J[8] * torque.z;
    if (!cb_vec_finite(wdot)) wdot = cb_v3(0.0f, 0.0f, 0.0f);
    w->omega = cb_v3_add(w->omega, cb_v3_scale(wdot, dt));
    clamp_omega(w, &w->omega, d->max_rate_rad_s);

    /* quaternion: exact exponential map, renorm every 64 ticks */
    if (cb_quat_finite(w->rot)) {
        mt_quat_integrate_gyro(&w->rot, w->omega, dt);
        w->renorm_counter = w->renorm_counter + 1u;
        if (w->renorm_counter >= MT_QUAT_RENORM_INTERVAL) {
            w->renorm_counter = 0u;
            cb_normalize_quat_safe(&w->rot);
        }
    } else {
        mt_quat_identity(&w->rot);
        w->nan_count++;
        w->flags |= CB_FLAG_NAN_REPLACED;
    }

    /* triggers on the swept center segment */
    cb_triggers_step(w, p_prev, w->pos);
    if (w->trig_hit_count > 0u) w->contact_flags |= CB_CONTACT_TRIGGER;

    if (w->contact_flags & CB_CONTACT_GROUND) w->flags |= CB_FLAG_ON_GROUND;

    /* crash timer and auto respawn */
    int respawned_this_tick = 0;
    if (w->crash_state != 0u) {
        if (crashed_at_start) w->crash_timer = w->crash_timer + dt;
        if (!mt_is_finite(w->crash_timer)) w->crash_timer = 0.0f;
        float ct = d->crash_time_s;
        if (!(ct >= 0.0f) || !mt_is_finite(ct)) ct = 0.0f;
        if (w->crash_timer >= ct && d->auto_respawn) {
            cb_respawn_internal(w, &w->last_checkpoint);
            respawned_this_tick = 1;
        } else if (w->crash_timer > ct + 1.0f) {
            w->crash_timer = ct + 1.0f;
        }
    }

    cb_sanitize_state(w);

    /* specific force / kinematic acceleration snapshot */
    if (respawned_this_tick) {
        w->accel_world = cb_v3(0.0f, 0.0f, 0.0f);
        w->accel_frd = cb_v3(0.0f, 0.0f, 0.0f);
    } else {
        float inv_dt = 1.0f / dt;
        mt_vec3 dv = cb_v3_sub(w->vel, vel_start);
        mt_vec3 aw = cb_v3_scale(dv, inv_dt);
        if (!cb_vec_finite(aw)) aw = cb_v3(0.0f, 0.0f, 0.0f);
        w->accel_world = aw;
        mt_vec3 sf_w = cb_v3(aw.x, aw.y + g, aw.z);
        mt_vec3 sf_f = mt_world_to_frd(w->rot, sf_w);
        if (!cb_vec_finite(sf_f)) sf_f = cb_v3(0.0f, 0.0f, 0.0f);
        w->accel_frd = sf_f;
    }
}

void cb_step(cb_world* w, const cb_actuation* act, float dt) {
    if (!w) return;
    cb_step_internal(w, act, NULL, dt, 1);
}

void cb_step_wrench(cb_world* w, const cb_ext_wrench* wr, float dt) {
    if (!w) return;
    cb_step_internal(w, NULL, wr, dt, 0);
}
