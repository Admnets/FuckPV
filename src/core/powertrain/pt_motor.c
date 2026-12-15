/* pt_motor.c — BLDC-мотор: DC-эквивалент с точной экспонентой, механика (в pt_world),
 * потери и двухузловая тепловая модель (motor_prop_model.md §3–§4).
 */
#include "pt_internal.h"

static float motor_kt_from_desc(const pt_motor_desc* d) {
    if (d->kt > 0.0f) return d->kt;
    if (d->kv > 0.0f) return 60.0f / (PT_TWO_PI_F * d->kv);
    return 1.0e-3f;
}

static float motor_r_eq(const pt_motor_desc* d, float t_winding_c) {
    float r = 2.0f * d->r_phase_ohm;
    return r * (1.0f + d->copper_alpha_per_k * (t_winding_c - 25.0f));
}

void pt_motor_init(pt_motor* m, const pt_motor_desc* d) {
    if (!m || !d) return;
    memset(m, 0, sizeof(*m));
    m->magic = PT_MOTOR_MAGIC;
    m->desc = *d;
    m->t_winding_c = d->temp_init_c;
    m->t_bell_c = d->temp_init_c;
}

void pt_motor_step(pt_motor* m, float v_bus, float esc_duty, float omega, float dt,
                   pt_motor_out* out) {
    if (!m || !out || m->magic != PT_MOTOR_MAGIC) {
        if (out) memset(out, 0, sizeof(*out));
        return;
    }
    const pt_motor_desc* d = &m->desc;
    pt_sanitize_f(&v_bus);
    pt_sanitize_f(&esc_duty);
    pt_sanitize_f(&omega);
    pt_sanitize_f(&dt);
    if (!(dt > 0.0f)) dt = PT_DT_S;
    esc_duty = mt_clampf(esc_duty, -1.0f, 1.0f);
    v_bus = mt_clampf(v_bus, 0.0f, 200.0f);
    omega = mt_clampf(omega, -PT_OMEGA_MAX, PT_OMEGA_MAX);

    float kt = motor_kt_from_desc(d);
    float ke = kt;

    /* температурная деградация магнитов */
    float over = m->t_bell_c > 100.0f ? (m->t_bell_c - 100.0f) : 0.0f;
    float derate = 1.0f - d->magnet_derate_per_k * over;
    derate = mt_clampf(derate, 0.5f, 1.0f);
    float kt_eff = kt * derate;

    float r_eq = motor_r_eq(d, m->t_winding_c);
    if (!(r_eq > 1.0e-6f)) r_eq = 1.0e-6f;
    float l_eq = 2.0f * d->l_phase_h;
    if (!(l_eq > 1.0e-9f)) l_eq = 1.0e-9f;

    float v_term = esc_duty * v_bus;
    float v_bemf = ke * omega;
    float i_ss = (v_term - v_bemf) / r_eq;
    float tau = l_eq / r_eq;
    float a_e = 1.0f - pt_1mexp(dt / tau);
    float i_new = i_ss + (m->current_a - i_ss) * a_e;
    i_new = pt_flush(i_new);

    /* электрический угол */
    float theta = m->theta_e + omega * (float)(d->pole_pairs ? d->pole_pairs : 1u) * dt;
    theta = mt_wrap_pi(theta);

    /* коггинг-рябь момента */
    float cog = 0.0f;
    if (d->cogging_nm > 0.0f) {
        cog = -d->cogging_nm * mt_sin(6.0f * theta);
    }
    float torque = kt_eff * i_new + cog;

    /* потери */
    float p_cu = i_new * i_new * r_eq;
    float f_e = (float)(d->pole_pairs ? d->pole_pairs : 1u) * mt_fabsf(omega) / PT_TWO_PI_F;
    float p_fe = (d->k_hyst_w_per_hz * f_e + d->k_eddy_w_per_hz2 * f_e * f_e) *
                 (1.0f + d->k_arm * i_new * i_new);
    if (p_fe < 0.0f) p_fe = 0.0f;
    float p_mech_loss = d->viscous_nm_s * omega * omega + d->friction_nm * mt_fabsf(omega);

    /* тепло: 2 узла (обмотка — колокол — среда) */
    float r_wb = d->r_winding_bell_k_w > 1.0e-6f ? d->r_winding_bell_k_w : 1.0e-6f;
    float r_ba_flow = d->r_bell_amb_k_w > 1.0e-6f ? d->r_bell_amb_k_w : 1.0e-6f;
    float r_ba_static = d->r_bell_amb_static_k_w > 1.0e-6f ? d->r_bell_amb_static_k_w : 1.0e-6f;
    float wf = mt_saturate(mt_fabsf(omega) / 200.0f);
    float r_ba = mt_lerp(r_ba_static, r_ba_flow, wf);
    float c_w = d->c_winding_j_k > 1.0e-6f ? d->c_winding_j_k : 1.0e-6f;
    float c_b = d->c_bell_j_k > 1.0e-6f ? d->c_bell_j_k : 1.0e-6f;
    float tw = m->t_winding_c;
    float tb = m->t_bell_c;
    float d_tw = (p_cu + 0.5f * p_fe - (tw - tb) / r_wb) / c_w * dt;
    float d_tb = ((tw - tb) / r_wb + 0.5f * p_fe - (tb - PT_AMB_C) / r_ba) / c_b * dt;
    tw = mt_clampf(tw + d_tw, -50.0f, 400.0f);
    tb = mt_clampf(tb + d_tb, -50.0f, 400.0f);

    /* запись состояния */
    m->omega = omega;
    m->current_a = i_new;
    m->theta_e = theta;
    m->t_winding_c = tw;
    m->t_bell_c = tb;
    m->copper_loss_w = p_cu;
    m->iron_loss_w = p_fe;
    m->mech_loss_w = p_mech_loss;
    m->v_back_emf_v = v_bemf;
    m->step_count++;

    out->torque_nm = torque;
    out->current_a = i_new;
    out->omega = omega;
    out->rpm = omega * 60.0f / PT_TWO_PI_F;
    out->back_emf_v = v_bemf;
    out->v_terminal_v = v_term;
    out->copper_loss_w = p_cu;
    out->iron_loss_w = p_fe;
    out->mech_loss_w = p_mech_loss;
    out->out_power_w = torque * omega;
    out->t_winding_c = tw;
    out->t_bell_c = tb;
    out->kt_eff = kt_eff;
}
