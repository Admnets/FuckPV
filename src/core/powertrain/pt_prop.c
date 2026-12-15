/* pt_prop.c — пропеллер как нагрузка (модель из motor_prop_model.md §5). */
#include "pt_internal.h"

static float poly5(const float c[PT_PROP_POLY_TERMS], float j) {
    float p = c[4];
    p = p * j + c[3];
    p = p * j + c[2];
    p = p * j + c[1];
    p = p * j + c[0];
    return p;
}

void pt_prop_eval(const pt_prop_desc* p, float omega_rad_s, float v_ax_m_s,
                  mt_vec3 v_inplane_frd, float rho_kg_m3, float thrust_sign,
                  pt_prop_out* out) {
    if (!out) return;
    memset(out, 0, sizeof(*out));
    if (!p) return;
    float rho = rho_kg_m3 > 0.0f ? rho_kg_m3 : PT_RHO_DEFAULT;
    out->rho = rho;

    pt_sanitize_f(&omega_rad_s);
    pt_sanitize_f(&v_ax_m_s);
    pt_sanitize_f(&v_inplane_frd.x);
    pt_sanitize_f(&v_inplane_frd.y);
    pt_sanitize_f(&v_inplane_frd.z);
    pt_sanitize_f(&thrust_sign);

    float d = p->diameter_m > 1.0e-6f ? p->diameter_m : 1.0e-6f;
    float n = omega_rad_s / PT_TWO_PI_F;
    float n_abs = mt_fabsf(n);
    float n2 = n * n;
    out->n_rps = n_abs;
    out->tip_speed_m_s = mt_fabsf(omega_rad_s) * d * 0.5f;

    if (mt_fabsf(omega_rad_s) < 1.0e-3f) {
        out->j = 0.0f;
        out->ct = poly5(p->ct, 0.0f);
        out->cp = poly5(p->cp, 0.0f);
        return;
    }

    float v_in = mt_sqrt(v_inplane_frd.x * v_inplane_frd.x +
                         v_inplane_frd.y * v_inplane_frd.y +
                         v_inplane_frd.z * v_inplane_frd.z);
    float kin_v = p->k_inplane * v_in;
    float v_eff = mt_sqrt(v_ax_m_s * v_ax_m_s + kin_v * kin_v);
    float n_d = n_abs * d;
    float j = n_d > 1.0e-9f ? v_eff / n_d : 0.0f;
    if (v_ax_m_s < 0.0f) j = -j;
    j = mt_clampf(j, p->j_min, p->j_max);
    out->j = j;

    float ct = poly5(p->ct, j);
    float cp = poly5(p->cp, j);

    float sgn = (omega_rad_s > 0.0f) ? 1.0f : -1.0f;
    if (omega_rad_s < 0.0f) {
        ct *= p->ct_reverse_scale;
        cp *= p->cp_reverse_scale;
    }
    out->ct = ct;
    out->cp = cp;

    /* падение тяги от поперечного потока */
    float vr = n_d > 1.0e-9f ? v_in / n_d : 0.0f;
    float kappa = 1.0f - p->k_incidence * vr * vr;
    kappa = mt_clampf(kappa, 0.5f, 1.0f);

    float d4 = d * d * d * d;
    float d5 = d4 * d;
    float thrust_raw = ct * rho * n2 * d4 * kappa;
    float tsgn = (thrust_sign >= 0.0f) ? 1.0f : -1.0f;
    out->thrust_n = thrust_raw * sgn * tsgn;

    float q_mag = cp * rho * n2 * d5 / PT_TWO_PI_F;
    /* Q_prop = sign(omega) * C_P * rho * n^2 * D^5 / (2*pi) (motor_prop_model §3.5, §5);
     * pt_world замыкает omega_dot = (T_e - Q_prop)/J. */
    out->torque_nm = sgn * q_mag;
    out->power_shaft_w = out->torque_nm * omega_rad_s;

    /* H-сила в плоскости диска (магнитуда) */
    float h = p->c_h * mt_fabsf(thrust_raw) * vr;
    out->h_force_n = h;
}
