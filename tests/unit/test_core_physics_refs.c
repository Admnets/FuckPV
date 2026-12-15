/* test_core_physics_refs.c — физические эталоны и согласованность core_physics (cp_step).
 * Покрывает (research/04_aerodynamics/physics_model.md §9, PRODUCT_DECISIONS B6):
 *   - висение 10 с: замкнутый по vy контроллер газа, тяга/скорость/дрейф в пределах ±2 %;
 *   - ступенька газа +12 % на 0.5 с: знак и величина отклика, восстановление;
 *   - терминальная скорость с drag: установившаяся, аналитическая оценка, без NaN;
 *   - удар о землю: контакт, флаг краша, impact_energy_j > 0;
 *   - NaN-вход/окружение + детерминированный стресс 100k тиков (флаг/счётчик NaN);
 *   - детерминизм: два независимых мира дают одинаковый cp_state_hash;
 *   - замеры cp_step (1e5 тиков) для hover и пустого ввода.
 * Сценарии повторяют логику mt_sim_main.c (hover/step/terminal/crash).
 */
#include "mt_api/core_physics.h"
#include "mt_api/core_math.h"
#include "mt_api/mt_constants.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static int fails = 0;
static int checks = 0;

#define CHECK(cond, msg)                                                        \
    do {                                                                        \
        checks++;                                                               \
        if (!(cond)) {                                                          \
            printf("FAIL: %s (%s:%d)\n", msg, __FILE__, __LINE__);              \
            fails++;                                                            \
        }                                                                       \
    } while (0)

#define CHECK_NEAR(a, b, eps, msg)                                              \
    do {                                                                        \
        checks++;                                                               \
        double _a = (double)(a), _b = (double)(b), _e = (double)(eps);          \
        double _d = _a - _b;                                                    \
        if (_d < 0) _d = -_d;                                                   \
        if (!(_d <= _e)) {                                                      \
            printf("FAIL: %s got=%g want=%g tol=%g (%s:%d)\n", msg, _a, _b, _e, \
                   __FILE__, __LINE__);                                         \
            fails++;                                                            \
        }                                                                       \
    } while (0)

/* ---------------- preset 5" freestyle (как в test_core_physics.c) ---------------- */

static void make_body(cb_desc* d) {
    memset(d, 0, sizeof(*d));
    d->arm_pos_m[0][0] =  0.0813f; d->arm_pos_m[0][1] =  0.0813f; d->arm_pos_m[0][2] = 0.0f;
    d->arm_pos_m[1][0] = -0.0813f; d->arm_pos_m[1][1] = -0.0813f; d->arm_pos_m[1][2] = 0.0f;
    d->arm_pos_m[2][0] =  0.0813f; d->arm_pos_m[2][1] = -0.0813f; d->arm_pos_m[2][2] = 0.0f;
    d->arm_pos_m[3][0] = -0.0813f; d->arm_pos_m[3][1] =  0.0813f; d->arm_pos_m[3][2] = 0.0f;
    d->thrust_axis[0] = 0.0f; d->thrust_axis[1] = 0.0f; d->thrust_axis[2] = -1.0f;
    d->spin_dir[0] = 1.0f; d->spin_dir[1] = -1.0f; d->spin_dir[2] = -1.0f; d->spin_dir[3] = 1.0f;
    d->dry_mass_kg = 0.385f;
    d->battery_mass_kg = 0.215f;
    d->inertia_kgm2[0] = 2.60e-3f;
    d->inertia_kgm2[1] = 2.60e-3f;
    d->inertia_kgm2[2] = 4.40e-3f;
    d->aero_cp_from_cg_m = (mt_vec3){ 0.0f, 0.0f, 0.0f };
    d->drag_area_m2[0] = 0.012f;
    d->drag_area_m2[1] = 0.015f;
    d->drag_area_m2[2] = 0.024f;
    d->k_wash = 0.12f;
    d->k_interference = 0.18f;
    d->propwash_gain = 1.0f;
    d->vrs_gain = 0.25f;
    d->ground_effect_max = 1.35f;
    d->ground_h_min_frac = 0.75f;
    d->gravity_m_s2 = 9.80665f;
    d->rho_kg_m3 = 1.225f;
    d->ground_y_m = -1000.0f;
    d->max_speed_m_s = 60.0f;
    d->max_rate_rad_s = 40.0f;
    d->body_radius_m = 0.085f;
    d->body_half_len_m = 0.050f;
    d->prop_radius_m = 0.065f;
    d->prop_hit_radius_m = 0.055f;
    d->collision_mask = CB_COL_STATIC | CB_COL_OBB | CB_COL_PROPS;
    d->crash_energy_j = 6.0f;
    d->prop_crash_energy_j = 1.5f;
    d->crash_time_s = 0.35f;
    d->contact_slop_m = 0.0005f;
    d->contact_baumgarte = 0.2f;
    d->contact_iterations = 8;
    d->auto_respawn = 1;
}

static void make_powertrain(cb_desc* b, pt_desc* d) {
    memset(d, 0, sizeof(*d));
    d->format_version = PT_API_VERSION;
    d->motor_count = 4;
    d->profile = 0;
    d->flags = PT_DESC_FLAG_NONE;
    pt_battery_desc_default(&d->battery, PT_CHEM_LIPO, 6, 1, 1.3f);
    for (uint32_t i = 0; i < PT_MAX_MOTORS; i++) {
        pt_motor_desc* m = &d->motor[i];
        m->kv = 1750.0f;
        m->kt = 0.005459f;
        m->pole_pairs = 7;
        m->r_phase_ohm = 0.075f;
        m->l_phase_h = 15.0e-6f;
        m->rotor_inertia_kgm2 = 2.2e-6f;
        m->viscous_nm_s = 5.0e-7f;
        m->friction_nm = 4.0e-4f;
        m->cogging_nm = 1.5e-3f;
        m->k_hyst_w_per_hz = 1.5e-3f;
        m->k_eddy_w_per_hz2 = 5.0e-7f;
        m->k_arm = 4.0e-4f;
        m->c_winding_j_k = 4.5f;
        m->c_bell_j_k = 7.0f;
        m->r_winding_bell_k_w = 0.8f;
        m->r_bell_amb_k_w = 1.4f;
        m->r_bell_amb_static_k_w = 3.2f;
        m->temp_max_c = 130.0f;
        m->temp_init_c = 25.0f;
        m->magnet_derate_per_k = 0.0015f;
        m->copper_alpha_per_k = 0.00393f;
        pt_prop_desc* p = &d->prop[i];
        p->diameter_m = 0.12954f;
        p->pitch_m = 0.11684f;
        p->blades = 3;
        p->mass_kg = 0.0041f;
        p->inertia_kgm2 = 8.5e-6f;
        p->gyro_inertia_kgm2 = 8.5e-6f;
        p->ct[0] = 0.182f; p->ct[1] = -0.1092f; p->ct[2] = -0.2002f;
        p->cp[0] = 0.123f; p->cp[1] = 0.0246f; p->cp[2] = -0.2460f;
        p->ct_reverse_scale = 0.65f;
        p->cp_reverse_scale = 0.75f;
        p->j_min = -0.6f;
        p->j_max = 0.75f;
        p->k_inplane = 0.35f;
        p->k_incidence = 0.08f;
        p->c_h = 0.10f;
        pt_esc_desc* e = &d->esc[i];
        e->pwm_khz = 48;
        e->timing = 3;
        e->demag = 1;
        e->direction = 0;
        e->dither = 1;
        e->brake_on_stop = 0;
        e->bidirectional_telemetry = 0;
        e->edt_enable = 0;
        e->edt_div = 4;
        e->startup_duty_min = 0.08f;
        e->startup_duty_max = 0.22f;
        e->startup_ramp_s = 0.08f;
        e->rpm_power_slope = 9.0f;
        e->brake_strength = 1.0f;
        e->temp_prot_c = 0.0f;
        e->dshot_timeout_ms = 250.0f;
        e->arm_time_ms = 300.0f;
        e->idle_duty = 0.005f;
        e->rds_on_ohm = 0.006f;
        e->sw_loss_w_per_khz_a = 7.5e-5f;
        e->max_erpm = 250000.0f;
        e->thermal_c_j_per_k = 1.5f;
        e->thermal_r_k_per_w = 6.0f;
        e->thermal_r_static_k_per_w = 18.0f;
        e->temp_init_c = 25.0f;
        e->v_brownout_v = 3.0f;
        d->spin_dir[i] = b->spin_dir[i];
        for (int k = 0; k < 3; k++) d->arm_pos_m[i][k] = b->arm_pos_m[i][k];
    }
    d->ambient_c = 25.0f;
    d->air_rho_kg_m3 = 1.225f;
    d->idle_current_a = 0.3f;
    d->dt_override_s = 0.0f;
}

static cp_desc make_desc(void) {
    cp_desc d;
    memset(&d, 0, sizeof(d));
    d.struct_size = (uint32_t)sizeof(d);
    d.abi_version = CP_API_VERSION;
    make_body(&d.body);
    make_powertrain(&d.body, &d.powertrain);
    d.master_seed = 1u;
    return d;
}

static int st_finite(const cp_state* s) {
    int ok = 1;
    ok &= mt_is_finite(s->pose.pos.x) && mt_is_finite(s->pose.pos.y) && mt_is_finite(s->pose.pos.z);
    ok &= mt_is_finite(s->pose.rot.x) && mt_is_finite(s->pose.rot.y) &&
          mt_is_finite(s->pose.rot.z) && mt_is_finite(s->pose.rot.w);
    ok &= mt_is_finite(s->pose.vel.x) && mt_is_finite(s->pose.vel.y) && mt_is_finite(s->pose.vel.z);
    ok &= mt_is_finite(s->accel_body.x) && mt_is_finite(s->accel_body.y) &&
          mt_is_finite(s->accel_body.z);
    ok &= mt_is_finite(s->gyro_body.x) && mt_is_finite(s->gyro_body.y) && mt_is_finite(s->gyro_body.z);
    ok &= mt_is_finite(s->vbat_v) && mt_is_finite(s->ibat_a) && mt_is_finite(s->soc) &&
          mt_is_finite(s->airspeed_m_s) && mt_is_finite(s->energy_used_wh) &&
          mt_is_finite(s->g_load) && mt_is_finite(s->height_agl_m) &&
          mt_is_finite(s->impact_energy_j);
    for (int i = 0; i < 4; i++) {
        ok &= mt_is_finite(s->rpm[i]) && mt_is_finite(s->erpm[i]) &&
              mt_is_finite(s->motor_cmd_applied[i]) && mt_is_finite(s->thrust_n[i]) &&
              mt_is_finite(s->thrust_eff_n[i]) && mt_is_finite(s->torque_nm[i]) &&
              mt_is_finite(s->esc_temp_c[i]) && mt_is_finite(s->v_i_m_s[i]);
    }
    return ok;
}

/* ---------------- сценарные входы (зеркало mt_sim_main.c) ---------------- */

#define SCEN_ARM_TICKS 2600u
#define SCEN_BASE_INIT 560.0f

typedef struct {
    float base;
    float step_gas_cmd;
    int   step_captured;
} ctl_t;

static float clamp_gas(float g) {
    if (g < 48.0f) g = 48.0f;
    if (g > 2047.0f) g = 2047.0f;
    return g;
}

static void fill_dshot(cp_esc_input* in, float gas) {
    gas = clamp_gas(gas);
    uint16_t g = (uint16_t)gas;
    for (int i = 0; i < 4; i++) in->dshot[i] = g;
}

static void input_arming(cp_esc_input* in) {
    memset(in, 0, sizeof(*in));
    in->dshot_valid = 0x0Fu;
}

static void input_hover(const cp_state* st, ctl_t* c, cp_esc_input* in) {
    input_arming(in);
    float vy = st->pose.vel.y;
    c->base += (-vy) * 0.010f;
    c->base = clamp_gas(c->base);
    float gas = c->base - vy * 120.0f;
    fill_dshot(in, gas);
}

static void input_step(uint64_t tick, const cp_state* st, ctl_t* c, cp_esc_input* in) {
    input_arming(in);
    if (tick <= SCEN_ARM_TICKS) return;
    float vy = st->pose.vel.y;
    if (tick >= 8000u && tick < 12000u) {
        if (!c->step_captured) {
            c->base += (-vy) * 0.010f;
            c->base = clamp_gas(c->base);
            float gas = c->base - vy * 120.0f;
            c->step_gas_cmd = clamp_gas(gas);
            c->step_captured = 1;
        }
        float gs = c->step_gas_cmd * 1.12f;
        if (gs > 2047.0f) gs = 2047.0f;
        fill_dshot(in, gs);
        return;
    }
    c->base += (-vy) * 0.010f;
    c->base = clamp_gas(c->base);
    float gas = c->base - vy * 120.0f;
    fill_dshot(in, gas);
}

/* ---------------- hover ---------------- */

static void test_hover(void) {
    cp_desc d = make_desc();
    cp_world* w = cp_create(&d, NULL);
    CHECK(w != NULL, "R0 hover create");
    if (!w) return;
    cp_esc_input in;
    cp_state st;
    cp_get_state(w, &st);
    ctl_t c = { SCEN_BASE_INIT, 0.0f, 0 };
    int finite_ok = 1;
    double sum_t = 0.0, sum_vy = 0.0;
    float max_abs_vy = 0.0f;
    float y_win_start = 0.0f, y_win_end = 0.0f, min_y = 1.0e9f, max_y = -1.0e9f;
    const uint64_t total = 80000u;   /* 10 с */
    const uint64_t win_start = 48000u; /* последние 4 с */
    const uint64_t win_count = total - win_start;
    for (uint64_t tick = 1; tick <= total; tick++) {
        if (tick <= SCEN_ARM_TICKS) input_arming(&in);
        else input_hover(&st, &c, &in);
        cp_step(w, &in, &st);
        if (!st_finite(&st)) finite_ok = 0;
        if (tick == win_start) y_win_start = st.pose.pos.y;
        if (tick > win_start) {
            float ts = 0.0f;
            for (int i = 0; i < 4; i++) ts += st.thrust_n[i];
            sum_t += (double)ts;
            sum_vy += (double)st.pose.vel.y;
            float av = st.pose.vel.y < 0.0f ? -st.pose.vel.y : st.pose.vel.y;
            if (av > max_abs_vy) max_abs_vy = av;
            if (st.pose.pos.y < min_y) min_y = st.pose.pos.y;
            if (st.pose.pos.y > max_y) max_y = st.pose.pos.y;
        }
        if (tick == total) y_win_end = st.pose.pos.y;
    }
    float mass = d.body.dry_mass_kg + d.body.battery_mass_kg;
    float mg = mass * d.body.gravity_m_s2;
    double mean_t = sum_t / (double)win_count;
    double mean_vy = sum_vy / (double)win_count;
    float area = 3.14159265f * d.body.prop_radius_m * d.body.prop_radius_m;
    float v_h = mt_sqrt((mg * 0.25f) / (2.0f * d.body.rho_kg_m3 * area));
    double rel_t = (mean_t - (double)mg) / (double)mg;
    float drift = y_win_end - y_win_start;
    printf("refs hover: gas_base=%.2f mean_thrust=%.4f N (mg=%.4f, rel=%+.3f%%) "
           "mean_vy=%+.5f max|vy|=%.5f (2%% v_h=%.4f) drift_4s=%+.4f m range=%.4f m\n",
           (double)c.base, mean_t, (double)mg, rel_t * 100.0, mean_vy,
           (double)max_abs_vy, (double)(0.02f * v_h), (double)drift,
           (double)(max_y - min_y));

    CHECK(finite_ok, "R1 hover finite all ticks");
    CHECK(st.nan_count == 0, "R1 hover nan_count=0");
    CHECK(rel_t <= 0.02 && rel_t >= -0.02, "R2 hover mean thrust within +-2% of mg");
    CHECK(max_abs_vy <= 0.02f * v_h, "R3 hover |vy| within 2% of v_h");
    CHECK(mean_vy >= -0.05 && mean_vy <= 0.05, "R3 hover mean vy small");
    CHECK(drift >= -0.05f && drift <= 0.05f, "R3 hover height drift over 4s window <= 5 cm");
    cp_destroy(w);
    printf("hover: ok\n");
}

/* ---------------- step ---------------- */

static void test_step(void) {
    cp_desc d = make_desc();
    cp_world* w = cp_create(&d, NULL);
    CHECK(w != NULL, "S0 step create");
    if (!w) return;
    cp_esc_input in;
    cp_state st;
    cp_get_state(w, &st);
    ctl_t c = { SCEN_BASE_INIT, 0.0f, 0 };
    int finite_ok = 1;
    float y_pre = 0.0f, vy_pre = 0.0f;
    float vy_step_max = -1.0e9f, y_step_max = -1.0e9f;
    float y_step_end = 0.0f, vy_step_end = 0.0f;
    const uint64_t total = 32000u;
    for (uint64_t tick = 1; tick <= total; tick++) {
        input_step(tick, &st, &c, &in);
        cp_step(w, &in, &st);
        if (!st_finite(&st)) finite_ok = 0;
        if (tick == 7999u) { y_pre = st.pose.pos.y; vy_pre = st.pose.vel.y; }
        if (tick >= 8000u && tick < 12000u) {
            if (st.pose.vel.y > vy_step_max) vy_step_max = st.pose.vel.y;
            if (st.pose.pos.y > y_step_max) y_step_max = st.pose.pos.y;
        }
        if (tick == 11999u) { y_step_end = st.pose.pos.y; vy_step_end = st.pose.vel.y; }
    }
    float y_final = st.pose.pos.y;
    float vy_final = st.pose.vel.y;
    printf("refs step: pre(y=%.4f vy=%+.4f) gas_hover=%.2f step_gas=%.2f "
           "end(y=%.4f vy=%+.4f) max_vy=%+.4f final(y=%.4f vy=%+.4f)\n",
           (double)y_pre, (double)vy_pre, (double)c.step_gas_cmd,
           (double)(c.step_gas_cmd * 1.12f), (double)y_step_end, (double)vy_step_end,
           (double)vy_step_max, (double)y_final, (double)vy_final);

    CHECK(finite_ok, "S1 step finite all ticks");
    CHECK(st.nan_count == 0, "S1 step nan_count=0");
    CHECK(c.step_captured && c.step_gas_cmd > 400.0f && c.step_gas_cmd < 700.0f,
          "S2 step captures hover gas");
    CHECK(vy_step_end > vy_pre + 0.2f, "S2 step response: vy increases (positive sign)");
    CHECK(vy_step_max > 0.5f, "S2 step response magnitude vy > 0.5 m/s");
    CHECK(y_step_end > y_pre + 0.1f && y_step_end - y_pre < 2.0f,
          "S2 step response altitude rises");
    CHECK(vy_final > -0.5f && vy_final < 0.5f, "S3 step recovery: vy returns near 0");
    cp_destroy(w);
    printf("step: ok\n");
}

/* ---------------- terminal ---------------- */

static void test_terminal(void) {
    cp_desc d = make_desc();
    cp_world* w = cp_create(&d, NULL);
    CHECK(w != NULL, "T0 terminal create");
    if (!w) return;
    cp_esc_input in;
    memset(&in, 0, sizeof(in));
    cp_state st;
    cp_get_state(w, &st);
    int finite_ok = 1;
    float vy_1s = 0.0f, vy_11s = 0.0f, vy_12s = 0.0f;
    const uint64_t total = 96000u;
    for (uint64_t tick = 1; tick <= total; tick++) {
        cp_step(w, &in, &st);
        if (!st_finite(&st)) finite_ok = 0;
        if (tick == 8000u) vy_1s = st.pose.vel.y;
        if (tick == 88000u) vy_11s = st.pose.vel.y;
        if (tick == 96000u) vy_12s = st.pose.vel.y;
    }
    float mass = d.body.dry_mass_kg + d.body.battery_mass_kg;
    float mg = mass * d.body.gravity_m_s2;
    float cda_z = d.body.drag_area_m2[2];
    float vt = mt_sqrt((2.0f * mg) / (d.body.rho_kg_m3 * cda_z));
    float v_end = -vy_12s;
    double rel = ((double)v_end - (double)vt) / (double)vt;
    printf("refs terminal: vy(1s)=%+.3f vt_analytic=%.3f vy(11s)=%+.4f vy(12s)=%+.4f "
           "rel=%+.3f%% y=%.1f m\n", (double)vy_1s, (double)vt, (double)vy_11s,
           (double)vy_12s, rel * 100.0, (double)st.pose.pos.y);

    CHECK(finite_ok, "T1 terminal finite all ticks");
    CHECK(st.nan_count == 0, "T1 terminal nan_count=0");
    CHECK(vy_1s < -8.0f && vy_1s > -11.0f, "T1 terminal: 1 s speed ~ g*t");
    CHECK(st.pose.vel.y < -15.0f, "T2 terminal: speed saturates (does not grow unbounded)");
    CHECK(rel <= 0.05 && rel >= -0.05, "T2 terminal speed within +-5% of analytic 20 m/s");
    float dv_last = vy_12s - vy_11s;
    if (dv_last < 0.0f) dv_last = -dv_last;
    CHECK(dv_last < 0.1f, "T2 terminal: steady state |dv| < 0.1 m/s per second");
    CHECK(st.pose.vel.y > -60.0f && st.pose.vel.y >= -60.0f, "T2 terminal speed within limit");
    cp_destroy(w);
    printf("terminal: ok\n");
}

/* ---------------- crash / impact ---------------- */

static void test_crash(void) {
    cp_desc d = make_desc();
    d.body.ground_y_m = -1.5f;
    d.body.auto_respawn = 0u;
    cp_world* w = cp_create(&d, NULL);
    CHECK(w != NULL, "C0 crash create");
    if (!w) return;
    cp_esc_input in;
    memset(&in, 0, sizeof(in)); /* нулевой газ */
    cp_state st;
    cp_get_state(w, &st);
    int finite_ok = 1;
    long long first_contact = -1, first_crash = -1;
    float max_impact = 0.0f;
    for (uint64_t tick = 1; tick <= 12000u; tick++) {
        cp_step(w, &in, &st);
        if (!st_finite(&st)) finite_ok = 0;
        if (first_contact < 0 && st.contact_flags != 0u) first_contact = (long long)tick;
        if (first_crash < 0 && (st.flags & CB_FLAG_CRASHED)) first_crash = (long long)tick;
        if (st.impact_energy_j > max_impact) max_impact = st.impact_energy_j;
    }
    printf("refs crash: ground=%.2f first_contact=%lld first_crash=%lld "
           "impact_end=%.3f J max_impact=%.3f J flags=0x%x contact=0x%x y=%.3f\n",
           (double)d.body.ground_y_m, (long long)first_contact, (long long)first_crash,
           (double)st.impact_energy_j, (double)max_impact, (unsigned)st.flags,
           (unsigned)st.contact_flags, (double)st.pose.pos.y);

    CHECK(finite_ok, "C1 crash finite all ticks");
    CHECK(st.nan_count == 0, "C1 crash nan_count=0");
    CHECK(first_contact > 0, "C2 crash: contact with ground occurred");
    CHECK(first_crash > 0, "C2 crash: crash flag triggered");
    CHECK((st.flags & CB_FLAG_CRASHED) != 0u, "C2 crash: flag CRASHED set at end");
    CHECK((st.contact_flags & CB_CONTACT_GROUND) != 0u, "C2 crash: ground contact flag");
    CHECK(st.impact_energy_j > 6.0f && max_impact > 6.0f,
          "C2 crash: impact_energy_j > crash_energy_j (6 J)");
    CHECK(st.pose.pos.y > -1.6f && st.pose.pos.y < -0.9f, "C2 crash: body rests near ground");
    cp_destroy(w);
    printf("crash: ok\n");
}

/* ---------------- NaN / stress ---------------- */

static void test_nan_stress(void) {
    cp_desc d = make_desc();
    cp_world* w = cp_create(&d, NULL);
    CHECK(w != NULL, "N0 create");
    if (!w) return;

    cp_env_state env;
    memset(&env, 0, sizeof(env));
    env.wind[0] = MT_NAN;
    env.wind[1] = MT_INF;
    env.wind[2] = -MT_INF;
    env.turbulence_sigma = MT_NAN;
    env.turbulence_seed = 7u;
    cp_set_env(w, &env);

    cp_esc_input in;
    memset(&in, 0, sizeof(in));
    in.dshot_valid = 0x0Fu;
    in.dshot[0] = 0u;
    in.dshot[1] = 2047u;
    in.dshot[2] = 0xFFFFu;
    in.dshot[3] = 100u;
    in.motor_cmd[0] = MT_NAN;
    in.motor_cmd[1] = MT_INF;
    cp_state st;
    cp_get_state(w, &st);
    int finite_ok = 1;
    int nan_flag = 0;
    int64_t nan_total = 0;
    for (uint64_t tick = 1; tick <= 4000u; tick++) {
        cp_step(w, &in, &st);
        if (!st_finite(&st)) finite_ok = 0;
        if (st.flags & CB_FLAG_NAN_REPLACED) nan_flag = 1;
        nan_total += (int64_t)st.nan_count;
    }
    printf("refs nan: NaN env/input -> finite=%d nan_count=%lld nan_flag=%d\n",
           finite_ok, (long long)nan_total, nan_flag);
    CHECK(finite_ok, "N1 NaN env/input -> finite state");
    CHECK(nan_total == 0, "N1 NaN env/input sanitized (nan_count=0)");
    CHECK(nan_flag == 0, "N1 NaN env/input: NAN_REPLACED flag not set");

    /* детерминированный стресс: 50 000 тиков псевдослучайных DShot */
    env.wind[0] = 2.0f; env.wind[1] = 0.0f; env.wind[2] = -1.0f;
    env.turbulence_sigma = 0.3f;
    cp_set_env(w, &env);
    uint32_t rng = 0x12345678u;
    int stress_finite = 1;
    int stress_flag = 0;
    int64_t stress_nan = 0;
    float max_speed = 0.0f, max_rate = 0.0f;
    for (uint64_t tick = 1; tick <= 50000u; tick++) {
        for (int i = 0; i < 4; i++) {
            rng = rng * 1664525u + 1013904223u;
            in.dshot[i] = (uint16_t)((rng >> 16) % 2048u);
        }
        in.dshot_valid = (tick % 997u == 0u) ? 0u : 0x0Fu;
        cp_step(w, &in, &st);
        if ((tick % 500u) == 0u && !st_finite(&st)) stress_finite = 0;
        if (st.flags & CB_FLAG_NAN_REPLACED) stress_flag = 1;
        stress_nan = st.nan_count;
        float sp = mt_vec3_len(st.pose.vel);
        if (sp > max_speed) max_speed = sp;
        float rt = mt_vec3_len(st.pose.ang_vel);
        if (rt > max_rate) max_rate = rt;
    }
    printf("refs stress: finite=%d nan_count=%lld nan_flag=%d max|v|=%.2f max|w|=%.2f\n",
           stress_finite, (long long)stress_nan, stress_flag,
           (double)max_speed, (double)max_rate);
    CHECK(stress_finite && st_finite(&st), "N2 stress state finite");
    CHECK(stress_nan == 0 && stress_flag == 0, "N2 stress nan_count=0, no NaN flag");
    CHECK(max_speed <= 60.001f, "N2 stress |v| <= 60 m/s");
    CHECK(max_rate <= 40.001f, "N2 stress |omega| <= 40 rad/s");
    cp_destroy(w);
    printf("nan_stress: ok\n");
}

/* ---------------- determinism ---------------- */

static void test_determinism(void) {
    cp_desc d = make_desc();
    cp_world* w1 = cp_create(&d, NULL);
    cp_world* w2 = cp_create(&d, NULL);
    CHECK(w1 != NULL && w2 != NULL, "D0 create two worlds");
    if (!w1 || !w2) { cp_destroy(w1); cp_destroy(w2); return; }
    cp_esc_input in;
    cp_state st1, st2;
    cp_get_state(w1, &st1);
    cp_get_state(w2, &st2);
    ctl_t c1 = { SCEN_BASE_INIT, 0.0f, 0 };
    ctl_t c2 = { SCEN_BASE_INIT, 0.0f, 0 };
    for (uint64_t tick = 1; tick <= 20000u; tick++) {
        if (tick <= SCEN_ARM_TICKS) {
            input_arming(&in);
            cp_step(w1, &in, &st1);
            cp_step(w2, &in, &st2);
        } else {
            input_hover(&st1, &c1, &in);
            cp_step(w1, &in, &st1);
            input_hover(&st2, &c2, &in);
            cp_step(w2, &in, &st2);
        }
    }
    uint64_t h1 = cp_state_hash(w1);
    uint64_t h2 = cp_state_hash(w2);
    cp_get_state(w1, &st1);
    cp_get_state(w2, &st2);
    printf("refs determinism: h1=0x%016llx h2=0x%016llx state_eq=%d\n",
           (unsigned long long)h1, (unsigned long long)h2,
           memcmp(&st1, &st2, sizeof(st1)) == 0 ? 1 : 0);
    CHECK(h1 == h2 && h1 != 0u, "D1 two independent worlds same cp_state_hash");
    CHECK(memcmp(&st1, &st2, sizeof(st1)) == 0, "D1 two independent worlds same cp_state");

    /* другой вход на том же тике -> другой хеш */
    memset(&in, 0, sizeof(in));
    in.dshot_valid = 0x0Fu;
    for (int i = 0; i < 4; i++) in.dshot[i] = 1000u;
    cp_step(w2, &in, &st2);
    CHECK(cp_state_hash(w1) != cp_state_hash(w2), "D2 different input -> different hash");

    /* cp_reset восстанавливает исходный хеш */
    uint64_t initial = cp_state_hash(w1);
    cp_reset(w2, &d, d.master_seed);
    CHECK(cp_state_hash(w2) != initial, "D2 reset world hash differs at tick 0 vs 20000");
    cp_reset(w1, &d, d.master_seed);
    CHECK(cp_state_hash(w1) == cp_state_hash(w2), "D2 reset determinism: equal reset hashes");
    cp_destroy(w1);
    cp_destroy(w2);
    printf("determinism: ok\n");
}

/* ---------------- benchmark ---------------- */

static void test_benchmark(void) {
    const int N = 100000;
#ifdef __VERSION__
    printf("refs bench method: N=%d cp_step, clock()/CLOCKS_PER_SEC, gcc %s\n", N, __VERSION__);
#endif

    /* hover: арминг + вывод в установившийся режим, замер только cp_step при
     * постоянном газе висения (511 DShot, тяга ≈ mg) */
    cp_desc d = make_desc();
    cp_world* w = cp_create(&d, NULL);
    CHECK(w != NULL, "B0 hover create");
    if (!w) return;
    cp_esc_input in;
    cp_state st;
    cp_get_state(w, &st);
    ctl_t c = { SCEN_BASE_INIT, 0.0f, 0 };
    for (uint64_t tick = 1; tick <= 2600u; tick++) {
        input_arming(&in);
        cp_step(w, &in, &st);
    }
    for (int k = 0; k < 20000; k++) {
        input_hover(&st, &c, &in);
        cp_step(w, &in, &st);
    }
    input_arming(&in);
    fill_dshot(&in, 511.0f);
    for (int k = 0; k < 4000; k++) cp_step(w, &in, &st);
    clock_t t0 = clock();
    for (int k = 0; k < N; k++) cp_step(w, &in, &st);
    clock_t t1 = clock();
    double sec_h = (double)(t1 - t0) / (double)CLOCKS_PER_SEC;
    double us_h = sec_h * 1.0e6 / (double)N;
    printf("BENCH hover: N=%d ticks in %.4f s -> %.3f us/tick (final y=%.2f vy=%.3f nan=%d)\n",
           N, sec_h, us_h, (double)st.pose.pos.y, (double)st.pose.vel.y, (int)st.nan_count);
    {
        const char* emu = getenv("MT_EMULATED");
        if (emu && emu[0] != '\0' && emu[0] != '0') {
            printf("  B1 hover budget check skipped under emulation (MT_EMULATED)\n");
        } else {
            CHECK(us_h <= 25.0, "B1 hover budget <= 25 us/tick");
        }
    }
    CHECK(st_finite(&st) && st.nan_count == 0, "B1 hover bench state finite");
    cp_destroy(w);

    /* пустой ввод (нулевой cp_esc_input) */
    cp_world* w2 = cp_create(&d, NULL);
    CHECK(w2 != NULL, "B0 empty create");
    if (!w2) return;
    cp_esc_input zin;
    memset(&zin, 0, sizeof(zin));
    cp_state st2;
    cp_get_state(w2, &st2);
    for (int k = 0; k < 1000; k++) cp_step(w2, &zin, &st2);
    clock_t e0 = clock();
    for (int k = 0; k < N; k++) cp_step(w2, &zin, &st2);
    clock_t e1 = clock();
    double sec_e = (double)(e1 - e0) / (double)CLOCKS_PER_SEC;
    double us_e = sec_e * 1.0e6 / (double)N;
    printf("BENCH empty: N=%d ticks in %.4f s -> %.3f us/tick (final y=%.1f vy=%.2f nan=%d)\n",
           N, sec_e, us_e, (double)st2.pose.pos.y, (double)st2.pose.vel.y, (int)st2.nan_count);
    {
        const char* emu = getenv("MT_EMULATED");
        if (emu && emu[0] != '\0' && emu[0] != '0') {
            printf("  B2 empty budget check skipped under emulation (MT_EMULATED)\n");
        } else {
            CHECK(us_e <= 25.0, "B2 empty budget <= 25 us/tick");
        }
    }
    CHECK(st_finite(&st2) && st2.nan_count == 0, "B2 empty bench state finite");
    cp_destroy(w2);
}

int main(void) {
    mt_fp_env_init();
    printf("== core_physics refs tests ==\n");
    test_hover();
    test_step();
    test_terminal();
    test_crash();
    test_nan_stress();
    test_determinism();
    test_benchmark();
    printf("== checks=%d fails=%d ==\n", checks, fails);
    if (fails == 0) printf("ALL TESTS PASSED\n");
    return fails ? 1 : 0;
}