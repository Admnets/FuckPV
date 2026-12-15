/* mt_default_desc.c — пресет 5" freestyle (research/03 presets + research/04 physics_model §8)
 * для headless-реплеев до появления загрузчика пресетов.
 */
#include "mt_default_desc.h"
#include <string.h>

static void default_body(cb_desc* d) {
    memset(d, 0, sizeof(*d));
    /* Betaflight order 0=FR, 1=RL, 2=FL, 3=RR, FRD; arm_len = 0.115 m (physics_model §8) */
    d->arm_pos_m[0][0] =  0.0813f; d->arm_pos_m[0][1] =  0.0813f; d->arm_pos_m[0][2] = 0.0f;
    d->arm_pos_m[1][0] = -0.0813f; d->arm_pos_m[1][1] = -0.0813f; d->arm_pos_m[1][2] = 0.0f;
    d->arm_pos_m[2][0] =  0.0813f; d->arm_pos_m[2][1] = -0.0813f; d->arm_pos_m[2][2] = 0.0f;
    d->arm_pos_m[3][0] = -0.0813f; d->arm_pos_m[3][1] =  0.0813f; d->arm_pos_m[3][2] = 0.0f;
    d->thrust_axis[0] = 0.0f; d->thrust_axis[1] = 0.0f; d->thrust_axis[2] = -1.0f;
    /* ADR-024: канон quad X для FR,RL,FL,RR — FR+RL CCW сверху, FL+RR CW. */
    d->spin_dir[0] = 1.0f; d->spin_dir[1] = 1.0f; d->spin_dir[2] = -1.0f; d->spin_dir[3] = -1.0f;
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

static void default_powertrain(cb_desc* b, pt_desc* d) {
    memset(d, 0, sizeof(*d));
    d->format_version = PT_API_VERSION;
    d->motor_count = 4;
    d->profile = 0;
    d->flags = PT_DESC_FLAG_NONE;
    pt_battery_desc_default(&d->battery, PT_CHEM_LIPO, 6, 1, 1.3f);
    for (uint32_t i = 0; i < PT_MAX_MOTORS; i++) {
        /* motor_2306_1750.json */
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
        /* prop_51466.json */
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
        /* ESC Bluejay (recommended_esc + типовые Bluejay v0.21) */
        pt_esc_desc* e = &d->esc[i];
        e->pwm_khz = 48;
        e->timing = 3; /* medium_high */
        e->demag = 1;  /* low */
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

void mt_default_desc(cp_desc* d) {
    memset(d, 0, sizeof(*d));
    d->struct_size = (uint32_t)sizeof(*d);
    d->abi_version = CP_API_VERSION;
    default_body(&d->body);
    default_powertrain(&d->body, &d->powertrain);
    d->master_seed = 1u;
}
