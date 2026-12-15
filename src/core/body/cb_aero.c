/* cb_aero.c — аэродинамика, ветер/турбулентность/порывы, воздушный поток на роторах. */
#include "cb_internal.h"

#define CB_TWO_PI_F MT_TWO_PI
#define CB_PI_F MT_PI_F

static float cb_clampf_safe(float v, float lo, float hi) {
    if (!mt_is_finite(v)) return lo;
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

float cb_effective_rho(const cb_world* w) {
    float r = w->env.rho_kg_m3;
    if (r > 0.0f && mt_is_finite(r)) return r;
    return w->desc.rho_kg_m3;
}

static mt_vec3 cb_axis_unit(const cb_world* w) {
    mt_vec3 a = cb_v3(w->desc.thrust_axis[0], w->desc.thrust_axis[1], w->desc.thrust_axis[2]);
    mt_vec3_normalize(&a);
    if (!cb_vec_finite(a)) a = cb_v3(0.0f, 0.0f, -1.0f);
    return a;
}

static mt_vec3 cb_arm_pos(const cb_world* w, int i) {
    return cb_v3(w->desc.arm_pos_m[i][0], w->desc.arm_pos_m[i][1],
                 w->desc.arm_pos_m[i][2]);
}

void cb_aero_recompute_derived(cb_world* w) {
    const cb_desc* d = &w->desc;
    /* normalize thrust axis in the world copy */
    mt_vec3 ax = cb_v3(d->thrust_axis[0], d->thrust_axis[1], d->thrust_axis[2]);
    float an = mt_vec3_normalize(&ax);
    if (!(an > 0.0f) || !cb_vec_finite(ax)) ax = cb_v3(0.0f, 0.0f, -1.0f);
    w->desc.thrust_axis[0] = ax.x;
    w->desc.thrust_axis[1] = ax.y;
    w->desc.thrust_axis[2] = ax.z;

    float mass = d->dry_mass_kg + d->battery_mass_kg;
    if (!(mass > 1e-6f) || !mt_is_finite(mass)) mass = 1e-6f;
    w->mass = mass;
    w->inv_mass = 1.0f / mass;

    /* inertia tensor (FRD): diag + symmetric off-diagonal Ixy, Ixz, Iyz */
    float ixx = d->inertia_kgm2[0];
    float iyy = d->inertia_kgm2[1];
    float izz = d->inertia_kgm2[2];
    float ixy = d->inertia_offdiag[0];
    float ixz = d->inertia_offdiag[1];
    float iyz = d->inertia_offdiag[2];
    float* I = w->inertia;
    I[0] = ixx; I[1] = ixy; I[2] = ixz;
    I[3] = ixy; I[4] = iyy; I[5] = iyz;
    I[6] = ixz; I[7] = iyz; I[8] = izz;
    w->has_offdiag = (ixy != 0.0f || ixz != 0.0f || iyz != 0.0f) ? 1 : 0;

    /* inverse of symmetric 3x3 via adjugate */
    float c00 = iyy * izz - iyz * iyz;
    float c01 = ixz * iyz - ixy * izz;
    float c02 = ixy * iyz - ixz * iyy;
    float c11 = ixx * izz - ixz * ixz;
    float c12 = ixy * ixz - ixx * iyz;
    float c22 = ixx * iyy - ixy * ixy;
    float det = ixx * c00 + ixy * c01 + ixz * c02;
    float* J = w->inv_inertia;
    if (mt_is_finite(det) && mt_fabsf(det) > 1e-12f) {
        float invdet = 1.0f / det;
        J[0] = c00 * invdet;
        J[1] = c01 * invdet;
        J[2] = c02 * invdet;
        J[3] = c01 * invdet;
        J[4] = c11 * invdet;
        J[5] = c12 * invdet;
        J[6] = c02 * invdet;
        J[7] = c12 * invdet;
        J[8] = c22 * invdet;
    } else {
        J[0] = (ixx > 1e-12f) ? (1.0f / ixx) : 0.0f;
        J[1] = 0.0f; J[2] = 0.0f;
        J[3] = 0.0f;
        J[4] = (iyy > 1e-12f) ? (1.0f / iyy) : 0.0f;
        J[5] = 0.0f;
        J[6] = 0.0f; J[7] = 0.0f;
        J[8] = (izz > 1e-12f) ? (1.0f / izz) : 0.0f;
    }

    float R = d->prop_radius_m;
    float R2 = R * R;
    w->disk_area = CB_PI_F * R2;
    w->hover_thrust = mass * d->gravity_m_s2 * 0.25f;

    /* interference matrix K[i][j] */
    for (uint32_t i = 0; i < CB_MAX_MOTORS; i++) {
        for (uint32_t j = 0; j < CB_MAX_MOTORS; j++) {
            if (i == j) {
                w->k_mat[i][j] = 0.0f;
                continue;
            }
            mt_vec3 pi = cb_arm_pos(w, i);
            mt_vec3 pj = cb_arm_pos(w, j);
            mt_vec3 dd = cb_v3_sub(pi, pj);
            float d2 = cb_v3_dot(dd, dd);
            float denom = R2 + d2;
            float k = 0.0f;
            if (denom > 1e-6f) {
                float geo = R2 / denom;
                float cosang = cb_v3_dot(ax, ax);
                if (cosang < 0.0f) cosang = 0.0f;
                k = d->k_interference * geo * cosang;
            }
            w->k_mat[i][j] = k;
        }
    }
}

void cb_aero_init_phases(cb_world* w) {
    mt_rng r;
    mt_rng_seed(&r, w->seed, 0x50574853ULL); /* "PWHS" */
    for (uint32_t i = 0; i < CB_MAX_MOTORS; i++) {
        float p1 = CB_TWO_PI_F * mt_rng_f32(&r);
        float p2 = CB_TWO_PI_F * mt_rng_f32(&r);
        p1 = p1 - CB_TWO_PI_F * mt_floorf(p1 / CB_TWO_PI_F);
        p2 = p2 - CB_TWO_PI_F * mt_floorf(p2 / CB_TWO_PI_F);
        float off = (float)i * 1.7f;
        p2 = p2 + off;
        if (p2 >= CB_TWO_PI_F) p2 = p2 - CB_TWO_PI_F;
        if (p2 >= CB_TWO_PI_F) p2 = p2 - CB_TWO_PI_F;
        if (p1 < 0.0f) p1 = p1 + CB_TWO_PI_F;
        if (p2 < 0.0f) p2 = p2 + CB_TWO_PI_F;
        w->phase_pw[2 * i] = p1;
        w->phase_pw[2 * i + 1] = p2;
    }
}

void cb_env_init(cb_world* w, uint64_t seed) {
    mt_rng_seed(&w->rng_gust, seed, 0x47555354ULL); /* "GUST" */
    mt_rng_seed(&w->rng_turb, seed, 0x54555242ULL); /* "TURB" */
    w->gust_t0 = 0;
    w->gust_amp = 0.0f;
    w->gust_dur = 0.0f;
    w->gust_dir[0] = 1.0f;
    w->gust_dir[1] = 0.0f;
    float r = mt_rng_f32(&w->rng_gust);
    float interval = 3.0f + 9.0f * r;
    float ticks_f = interval / MT_DT_S;
    int32_t ticks_i = mt_rinti(ticks_f);
    if (ticks_i < 1) ticks_i = 1;
    w->gust_next_tick = (uint64_t)ticks_i;
    for (int i = 0; i < 5; i++) w->turb_state[i] = 0.0f;
    for (int i = 0; i < 6; i++) w->turb_coef[i] = 0.0f;
    w->turb_coef_tick = 0;
}

static void cb_turb_update_coeffs(cb_world* w) {
    const cb_env* e = &w->env;
    for (int i = 0; i < 6; i++) w->turb_coef[i] = 0.0f;
    w->turb_coef_tick = w->tick;
    if (!e->turbulence_enable || e->indoor) return;
    float w20 = cb_clampf_safe(e->turbulence_w20_m_s, 0.0f, 50.0f);
    float ss = cb_clampf_safe(e->sigma_scale, 0.0f, 2.0f);
    float ls = cb_clampf_safe(e->length_scale, 0.0f, 2.0f);
    if (!(w20 > 0.0f) || !(ss > 0.0f) || !(ls > 0.01f)) return;

    float h = w->pos.y;
    if (!(h >= 0.5f)) h = 0.5f;
    if (h > 10000.0f) h = 10000.0f;
    float sigma_w = 0.1f * w20;
    float base = 0.177f + 0.000823f * h;
    if (!(base > 1e-3f)) base = 1e-3f;
    float b04 = mt_pow(base, 0.4f);
    float b12 = mt_pow(base, 1.2f);
    float sigma_u = sigma_w / b04;
    float L_u = h / b12;
    float L_w = h;
    if (L_w < 2.0f) L_w = 2.0f;
    float sig_w = sigma_w * ss;
    float sig_uv = sigma_u * ss;
    float Lu = L_u * ls;
    float Lw = L_w * ls;
    if (Lu < 0.1f) Lu = 0.1f;
    if (Lw < 0.1f) Lw = 0.1f;
    float V = mt_vec3_len(w->vel);
    if (!mt_is_finite(V)) V = 3.0f;
    if (V < 3.0f) V = 3.0f;

    float two_v = 2.0f * V;
    float pi_lu = CB_PI_F * Lu;
    float pi_lw = CB_PI_F * Lw;
    float len_u = V / Lu;
    float len_w = V / Lw;
    float su = two_v / pi_lu;
    float sw = two_v / pi_lw;
    if (!(su > 0.0f)) su = 0.0f;
    if (!(sw > 0.0f)) sw = 0.0f;
    float ku = sig_uv * mt_sqrt(su);
    float kv = sig_uv * mt_sqrt(su) * len_u;
    float kw = sig_w * mt_sqrt(sw) * len_w;
    /* prefix V/L, then sigma factor added as sqrt(2V/(pi L)) * V/L */
    float s_u = sig_uv * mt_sqrt(su);
    float s_v = s_u * len_u;
    float s_w = sig_w * mt_sqrt(sw) * len_w;
    (void)ku; (void)kv; (void)kw;
    w->turb_coef[0] = len_u;
    w->turb_coef[1] = s_u;
    w->turb_coef[2] = len_u;
    w->turb_coef[3] = s_v;
    w->turb_coef[4] = len_w;
    w->turb_coef[5] = s_w;
}

static void cb_gust_spawn(cb_world* w, float dt) {
    if (dt <= 0.0f || !mt_is_finite(dt)) dt = MT_DT_S;
    float r_int = mt_rng_f32(&w->rng_gust);
    float r_dur = mt_rng_f32(&w->rng_gust);
    float r_amp = mt_rng_f32(&w->rng_gust);
    float r_dir = mt_rng_f32(&w->rng_gust);
    float interval = 3.0f + 9.0f * r_int;
    float dur = 0.8f + 1.7f * r_dur;
    float ampmax = cb_clampf_safe(w->env.gust_amplitude_m_s, 0.0f, 50.0f);
    float amp = ampmax * (0.4f + 0.6f * r_amp);
    float base_ang = 0.0f;
    mt_vec3 mw = w->env.wind_world_m_s;
    float mh2 = mw.x * mw.x + mw.z * mw.z;
    if (mh2 > 1e-8f) base_ang = mt_atan2(mw.z, mw.x);
    float delta = (r_dir * 2.0f - 1.0f) * (30.0f * MT_DEG_TO_RAD);
    float ang = base_ang + delta;
    w->gust_dir[0] = mt_cos(ang);
    w->gust_dir[1] = mt_sin(ang);
    w->gust_amp = amp;
    w->gust_dur = dur;
    w->gust_t0 = w->tick;
    float ticks_f = interval / dt;
    int32_t ticks_i = mt_rinti(ticks_f);
    if (ticks_i < 1) ticks_i = 1;
    w->gust_next_tick = w->tick + (uint64_t)ticks_i;
}

static void cb_wind_eval(const cb_world* w, mt_vec3 pos, uint64_t tick, float dt,
                         mt_vec3* out) {
    *out = cb_v3(0.0f, 0.0f, 0.0f);
    const cb_env* e = &w->env;
    if (e->indoor) return;

    float h_ref = e->h_ref_m;
    if (!(h_ref > 0.1f) || !mt_is_finite(h_ref)) h_ref = 10.0f;
    float y = pos.y;
    if (!(y >= 0.5f) || !mt_is_finite(y)) y = 0.5f;
    float ratio_y = y / h_ref;
    float hfactor = mt_pow(ratio_y, 0.14f);
    if (!mt_is_finite(hfactor)) hfactor = 1.0f;

    mt_vec3 mean = cb_v3(e->wind_world_m_s.x * hfactor,
                         e->wind_world_m_s.y * hfactor,
                         e->wind_world_m_s.z * hfactor);
    if (!cb_vec_finite(mean)) mean = cb_v3(0.0f, 0.0f, 0.0f);

    mt_vec3 turb = cb_v3(0.0f, 0.0f, 0.0f);
    if (e->turbulence_enable) {
        float u = w->turb_state[0];
        float lat = w->turb_state[2];
        float vert = w->turb_state[4];
        float wx = e->wind_world_m_s.x;
        float wz = e->wind_world_m_s.z;
        float mh = mt_sqrt(wx * wx + wz * wz);
        mt_vec3 dir;
        if (mh > 1e-4f) {
            dir = cb_v3(wx / mh, 0.0f, wz / mh);
        } else {
            dir = cb_v3(1.0f, 0.0f, 0.0f);
        }
        mt_vec3 latdir = cb_v3(-dir.z, 0.0f, dir.x);
        mt_vec3 up = cb_v3(0.0f, 1.0f, 0.0f);
        mt_vec3 a = cb_v3_scale(dir, u);
        mt_vec3 b = cb_v3_scale(latdir, lat);
        mt_vec3 c = cb_v3_scale(up, vert);
        turb = cb_v3_add(cb_v3_add(a, b), c);
        if (!cb_vec_finite(turb)) turb = cb_v3(0.0f, 0.0f, 0.0f);
    }

    mt_vec3 gust = cb_v3(0.0f, 0.0f, 0.0f);
    if (e->gust_amplitude_m_s > 0.0f && tick >= w->gust_t0 && w->gust_dur > 0.0f) {
        float dt_use = dt;
        if (!(dt_use > 0.0f) || !mt_is_finite(dt_use)) dt_use = MT_DT_S;
        float tau = (float)(tick - w->gust_t0) * dt_use;
        if (tau >= 0.0f && tau < w->gust_dur) {
            float u = tau / w->gust_dur;
            float shape = 0.5f * (1.0f - mt_cos(CB_TWO_PI_F * u));
            float mag = w->gust_amp * shape * hfactor;
            gust.x = mag * w->gust_dir[0];
            gust.z = mag * w->gust_dir[1];
        }
    }

    mt_vec3 res = cb_v3_add(cb_v3_add(mean, turb), gust);
    if (!cb_vec_finite(res)) res = cb_v3(0.0f, 0.0f, 0.0f);
    *out = res;
}

void cb_env_sample_wind(const cb_world* w, mt_vec3 pos, uint64_t tick, mt_vec3* out) {
    cb_wind_eval(w, pos, tick, w->last_dt, out);
}

void cb_env_step_wind(cb_world* w, float dt) {
    if (dt <= 0.0f || !mt_is_finite(dt)) dt = MT_DT_S;
    const cb_env* e = &w->env;
    if (!e->indoor && e->turbulence_enable) {
        if (w->turb_coef_tick == 0 || ((w->tick & 1023u) == 0u)) {
            cb_turb_update_coeffs(w);
        }
        float xi1 = mt_rng_gauss(&w->rng_turb);
        float xi2 = mt_rng_gauss(&w->rng_turb);
        float xi3 = mt_rng_gauss(&w->rng_turb);
        float au = w->turb_coef[0];
        float ku = w->turb_coef[1];
        float wnv = w->turb_coef[2];
        float kv = w->turb_coef[3];
        float wnw = w->turb_coef[4];
        float kw = w->turb_coef[5];

        /* u: first order */
        float u0 = w->turb_state[0];
        float t1 = -(au * u0);
        float t2 = ku * xi1;
        float un = u0 + (t1 + t2) * dt;
        if (!mt_is_finite(un)) un = 0.0f;
        w->turb_state[0] = un;

        /* v: second order (x1, x2) */
        float x1 = w->turb_state[1];
        float x2 = w->turb_state[2];
        float a1 = -(wnv * wnv) * x1;
        float a2 = -(2.0f * wnv) * x2;
        float a3 = kv * xi2;
        float x2n = x2 + ((a1 + a2) + a3) * dt;
        float x1n = x1 + x2n * dt;
        if (!mt_is_finite(x1n) || !mt_is_finite(x2n)) { x1n = 0.0f; x2n = 0.0f; }
        w->turb_state[1] = x1n;
        w->turb_state[2] = x2n;

        /* w: second order (y1, y2) */
        float y1 = w->turb_state[3];
        float y2 = w->turb_state[4];
        float b1 = -(wnw * wnw) * y1;
        float b2 = -(2.0f * wnw) * y2;
        float b3 = kw * xi3;
        float y2n = y2 + ((b1 + b2) + b3) * dt;
        float y1n = y1 + y2n * dt;
        if (!mt_is_finite(y1n) || !mt_is_finite(y2n)) { y1n = 0.0f; y2n = 0.0f; }
        w->turb_state[3] = y1n;
        w->turb_state[4] = y2n;
    }

    if (!e->indoor && e->gust_amplitude_m_s > 0.0f && w->tick >= w->gust_next_tick) {
        cb_gust_spawn(w, dt);
    }

    cb_wind_eval(w, w->pos, w->tick, dt, &w->wind_world);
}

void cb_aero_vax_at(const cb_world* w, const mt_vec3* v_rel_body,
                    float v_ax[CB_MAX_MOTORS], mt_vec3 inplane[CB_MAX_MOTORS]) {
    mt_vec3 axis = cb_axis_unit(w);
    for (uint32_t i = 0; i < CB_MAX_MOTORS; i++) {
        float axcomp = cb_v3_dot(*v_rel_body, axis);
        float sum = 0.0f;
        for (uint32_t j = 0; j < CB_MAX_MOTORS; j++) {
            if (i == j) continue;
            float term = w->k_mat[i][j] * w->v_i[j];
            sum = sum + term;
        }
        float va = axcomp + sum;
        if (!mt_is_finite(va)) va = 0.0f;
        if (va > 60.0f) va = 60.0f;
        if (va < -60.0f) va = -60.0f;
        v_ax[i] = va;
        mt_vec3 tang = cb_v3(axis.x * axcomp, axis.y * axcomp, axis.z * axcomp);
        inplane[i] = cb_v3_sub(*v_rel_body, tang);
    }
}

void cb_aero_airflow_sample(const cb_world* w, cb_airflow* out) {
    if (!w || !out) return;
    mt_vec3 wind;
    cb_env_sample_wind(w, w->pos, w->tick, &wind);
    mt_vec3 vrel_w = cb_v3_sub(w->vel, wind);
    mt_vec3 vrel_b = mt_world_to_frd(w->rot, vrel_w);
    float v_ax[CB_MAX_MOTORS];
    mt_vec3 inpl[CB_MAX_MOTORS];
    cb_aero_vax_at(w, &vrel_b, v_ax, inpl);
    for (uint32_t i = 0; i < CB_MAX_MOTORS; i++) {
        out->v_ax_m_s[i] = v_ax[i];
        out->v_inplane_frd[i] = inpl[i];
    }
    out->rho_kg_m3 = cb_effective_rho(w);
}

static mt_vec3 cb_clamp_moment(mt_vec3 m, float limit) {
    float l2 = cb_v3_dot(m, m);
    if (!mt_is_finite(l2)) return cb_v3(0.0f, 0.0f, 0.0f);
    float lim2 = limit * limit;
    if (l2 > lim2) {
        float l = mt_sqrt(l2);
        if (l > 0.0f) {
            float s = limit / l;
            return cb_v3_scale(m, s);
        }
    }
    return m;
}

void cb_aero_step(cb_world* w, const cb_actuation* act, float dt, int rotors,
                  mt_vec3* out_F_body, mt_vec3* out_M_body) {
    const cb_desc* d = &w->desc;
    float rho = cb_effective_rho(w);
    if (!(rho > 0.0f) || !mt_is_finite(rho)) rho = 1.225f;
    mt_vec3 axis = cb_axis_unit(w);

    /* relative airflow */
    mt_vec3 wind = w->wind_world;
    mt_vec3 vrel_w = cb_v3_sub(w->vel, wind);
    mt_vec3 vrel_b = mt_world_to_frd(w->rot, vrel_w);
    float speed = mt_vec3_len(vrel_b);
    if (!mt_is_finite(speed)) speed = 0.0f;
    w->airspeed = speed;

    float v_ax[CB_MAX_MOTORS];
    mt_vec3 inpl[CB_MAX_MOTORS];
    cb_aero_vax_at(w, &vrel_b, v_ax, inpl);
    float ax_base = cb_v3_dot(vrel_b, axis);

    mt_vec3 F = cb_v3(0.0f, 0.0f, 0.0f);
    mt_vec3 M = cb_v3(0.0f, 0.0f, 0.0f);
    float sum_eff = 0.0f;
    int active = rotors && (w->crash_state == 0u);
    float W = w->mass * d->gravity_m_s2;
    float tmax = 3.0f * W;
    float A = w->disk_area;
    float R = d->prop_radius_m;
    float hmin_frac = d->ground_h_min_frac;
    if (!(hmin_frac > 0.0f) || !mt_is_finite(hmin_frac)) hmin_frac = 0.75f;
    float hmin = hmin_frac * R;
    float ge_max = d->ground_effect_max;
    if (!(ge_max >= 1.0f) || !mt_is_finite(ge_max)) ge_max = 1.0f;
    float hover = w->hover_thrust;
    if (!(hover > 1e-9f) || !mt_is_finite(hover)) hover = 1e-9f;

    float avg_rotor_y = 0.0f;
    for (uint32_t i = 0; i < CB_MAX_MOTORS; i++) {
        mt_vec3 arm = cb_arm_pos(w, i);
        mt_vec3 arm_w = mt_frd_to_world(w->rot, arm);
        mt_vec3 rw = cb_v3_add(w->pos, arm_w);
        float h = rw.y - d->ground_y_m;
        avg_rotor_y = avg_rotor_y + rw.y;

        float Tcmd = 0.0f;
        if (active && act) {
            float t = act->thrust_n[i];
            if (!mt_is_finite(t)) {
                w->nan_count++;
                w->flags |= CB_FLAG_NAN_REPLACED;
                t = 0.0f;
            }
            Tcmd = mt_clampf(t, 0.0f, tmax);
            if (!mt_is_finite(Tcmd)) Tcmd = 0.0f;
        }
        w->thrust_n[i] = Tcmd;

        float f_ge = 1.0f;
        float hc = h;
        if (!(hc >= hmin)) hc = hmin;
        float q = R / (4.0f * hc);
        float q2 = q * q;
        float denom = 1.0f - q2;
        if (denom < 1e-3f) denom = 1e-3f;
        f_ge = 1.0f / denom;
        if (!mt_is_finite(f_ge) || f_ge < 1.0f) f_ge = 1.0f;
        if (f_ge > ge_max) f_ge = ge_max;
        if (f_ge > 1.001f) w->flags |= CB_FLAG_GROUND_EFF;

        float ratio_i = Tcmd / hover;
        if (!mt_is_finite(ratio_i)) ratio_i = 0.0f;

        float v_h = 0.0f;
        if (Tcmd > 0.0f && A > 1e-9f) {
            float arg = Tcmd / (2.0f * rho * A);
            if (arg > 0.0f) v_h = mt_sqrt(arg);
        }
        float f_vrs = 1.0f;
        float v_down = -ax_base;
        float r_vrs = 0.0f;
        if (v_h > 1e-4f) r_vrs = v_down / v_h;
        if (!mt_is_finite(r_vrs)) r_vrs = 0.0f;
        w->vrs_state[i] = r_vrs;
        if (Tcmd > 0.0f && v_h > 1e-4f && d->vrs_gain > 0.0f) {
            if (r_vrs >= 0.45f && r_vrs <= 1.9f) {
                float dr = (r_vrs - 1.1f) / 0.45f;
                float ex = mt_exp(-(dr * dr));
                float rr = mt_clampf(ratio_i, 0.0f, 1.0f);
                float loss = d->vrs_gain * ex * rr;
                f_vrs = 1.0f - loss;
                if (!mt_is_finite(f_vrs)) f_vrs = 1.0f;
                if (f_vrs < 0.05f) f_vrs = 0.05f;
                if (f_vrs > 1.0f) f_vrs = 1.0f;
                if (f_vrs < 0.999f) w->flags |= CB_FLAG_VRS_ON;
            }
        }

        float delta_pw = 0.0f;
        float phi1 = w->phase_pw[2 * i];
        float phi2 = w->phase_pw[2 * i + 1];
        float I_pw = 0.0f;
        float vdn = v_down;
        if (vdn < 0.0f) vdn = 0.0f;
        float vdn_c = vdn / 8.0f;
        if (vdn_c > 1.0f) vdn_c = 1.0f;
        float rc = mt_clampf(ratio_i, 0.2f, 1.5f);
        float h_agl = h;
        if (h_agl < 0.0f) h_agl = 0.0f;
        float hf = 1.0f - h_agl / 4.0f;
        if (hf < 0.0f) hf = 0.0f;
        I_pw = vdn_c * rc * hf;
        if (!mt_is_finite(I_pw)) I_pw = 0.0f;
        if (rotors) {
            float s1 = mt_sin(phi1);
            float s2 = mt_sin(phi2);
            float w1 = 0.65f * s1;
            float w2 = 0.35f * s2;
            float amp = 0.12f * d->propwash_gain * I_pw;
            delta_pw = amp * (w1 + w2);
            if (!mt_is_finite(delta_pw)) delta_pw = 0.0f;
        }

        float pd = w->prop_damage[i];
        if (!(pd >= 0.0f) || !mt_is_finite(pd)) pd = 0.0f;
        float Teff = Tcmd * f_ge;
        Teff = Teff * f_vrs;
        float pw_mul = 1.0f + delta_pw;
        Teff = Teff * pw_mul;
        if (pd > 0.0f) Teff = Teff * pd;
        if (!mt_is_finite(Teff) || Teff < 0.0f) Teff = 0.0f;
        if (Teff > tmax * ge_max * 1.5f + 1.0f) {
            /* keep in sane bounds even with damage/GE */
            float lim = tmax * ge_max * 1.5f + 1.0f;
            if (Teff > lim) Teff = lim;
        }
        w->thrust_eff_n[i] = Teff;
        sum_eff = sum_eff + Teff;

        mt_vec3 fthr = cb_v3_scale(axis, Teff);
        F = cb_v3_add(F, fthr);
        mt_vec3 tq = cb_v3_cross(arm, fthr);
        M = cb_v3_add(M, tq);

        /* induced velocity from previous/current thrust */
        float vi = 0.0f;
        if (rotors && Tcmd > 0.0f && A > 1e-9f) {
            float va = v_ax[i];
            float va2 = va * va;
            float arg = 2.0f * Tcmd / (rho * A);
            float sarg = va2 + arg;
            if (sarg < 0.0f) sarg = 0.0f;
            float sq = mt_sqrt(sarg);
            vi = 0.5f * ((-va) + sq);
            if (!mt_is_finite(vi) || vi < 0.0f) vi = 0.0f;
            if (vi > 60.0f) vi = 60.0f;
        }
        w->v_i[i] = rotors ? vi : 0.0f;

        if (rotors) {
            float d1 = CB_TWO_PI_F * 17.0f * dt;
            float d2 = CB_TWO_PI_F * 29.0f * dt;
            float np1 = phi1 + d1;
            if (np1 >= CB_TWO_PI_F) np1 = np1 - CB_TWO_PI_F;
            if (np1 < 0.0f) np1 = 0.0f;
            float np2 = phi2 + d2;
            if (np2 >= CB_TWO_PI_F) np2 = np2 - CB_TWO_PI_F;
            if (np2 < 0.0f) np2 = 0.0f;
            w->phase_pw[2 * i] = np1;
            w->phase_pw[2 * i + 1] = np2;
        }
    }

    if (!rotors) {
        for (uint32_t i = 0; i < CB_MAX_MOTORS; i++) {
            w->thrust_n[i] = 0.0f;
            w->thrust_eff_n[i] = 0.0f;
            w->v_i[i] = 0.0f;
        }
    }
    w->height_agl = avg_rotor_y * 0.25f - d->ground_y_m;
    if (!(w->height_agl >= 0.0f) || !mt_is_finite(w->height_agl)) w->height_agl = 0.0f;

    /* body drag with projected CdA and prop-wash boost */
    if (speed > 1e-4f) {
        float Wden = W;
        if (!(Wden > 1e-9f)) Wden = 1e-9f;
        float tr = sum_eff / Wden;
        if (!mt_is_finite(tr)) tr = 0.0f;
        tr = mt_clampf(tr, 0.0f, 4.0f);
        float wash = 1.0f + d->k_wash * tr;
        float qdyn = 0.5f * rho * speed;
        float kx = qdyn * (d->drag_area_m2[0] * wash);
        float ky = qdyn * (d->drag_area_m2[1] * wash);
        float kz = qdyn * (d->drag_area_m2[2] * wash);
        float fdx = -(kx * vrel_b.x);
        float fdy = -(ky * vrel_b.y);
        float fdz = -(kz * vrel_b.z);
        mt_vec3 Fd = cb_v3(fdx, fdy, fdz);
        if (!cb_vec_finite(Fd)) Fd = cb_v3(0.0f, 0.0f, 0.0f);
        F = cb_v3_add(F, Fd);
        mt_vec3 cp = d->aero_cp_from_cg_m;
        mt_vec3 Md = cb_v3_cross(cp, Fd);
        M = cb_v3_add(M, Md);
    }

    if (active && act) {
        float yaw = act->yaw_torque_nm;
        if (!mt_is_finite(yaw)) {
            w->nan_count++;
            w->flags |= CB_FLAG_NAN_REPLACED;
            yaw = 0.0f;
        }
        mt_vec3 gy = cb_v3(act->gyro_torque_nm[0], act->gyro_torque_nm[1],
                           act->gyro_torque_nm[2]);
        if (!cb_vec_finite(gy)) {
            w->nan_count++;
            w->flags |= CB_FLAG_NAN_REPLACED;
            gy = cb_v3(0.0f, 0.0f, 0.0f);
        }
        M.x = M.x + gy.x;
        M.y = M.y + gy.y;
        M.z = M.z + (gy.z + yaw);
    }

    M = cb_clamp_moment(M, 20.0f);
    if (!cb_vec_finite(F)) F = cb_v3(0.0f, 0.0f, 0.0f);
    if (!cb_vec_finite(M)) M = cb_v3(0.0f, 0.0f, 0.0f);
    *out_F_body = F;
    *out_M_body = M;
}

void cb_airflow_sample(const cb_world* w, cb_airflow* out) {
    cb_aero_airflow_sample(w, out);
}
