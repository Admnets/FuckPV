/* test_core_physics.c — unit-тесты фасада core_physics (cp_world.c).
 * Покрывает: cp_validate (негативные кейсы, агрегация ошибок), создание валидного
 * cp_desc (пресет 5" freestyle: research/03 presets + research/04 physics_model §8),
 * висение (замкнутый по вертикальной скорости газ), свободное падение (нулевой вход),
 * NaN-входы/окружение, cp_state_hash (канон §4.2, стабильность, чувствительность),
 * бюджет cp_step (1e5 тиков).
 */
#include "mt_api/core_physics.h"
#include "mt_api/core_math.h"
#include "mt_api/mt_constants.h"
#include "mt_xxh64.h"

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

/* ---------------- preset 5" freestyle ---------------- */

static void make_body(cb_desc* d) {
    memset(d, 0, sizeof(*d));
    /* Betaflight order 0=FR, 1=RL, 2=FL, 3=RR, FRD; arm_len = 0.115 m (physics_model §8) */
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

/* ---------------- validate ---------------- */

static void test_validate(void) {
    cp_desc good = make_desc();
    char err[512];
    CHECK(cp_validate(&good, err, sizeof(err)) == MT_OK, "V0 valid desc -> MT_OK");

    CHECK(cp_validate(NULL, err, sizeof(err)) == MT_ERR_CONFIG && err[0] != '\0',
          "V1 NULL desc");

    cp_desc zero;
    memset(&zero, 0, sizeof(zero));
    CHECK(cp_validate(&zero, err, sizeof(err)) == MT_ERR_CONFIG && err[0] != '\0',
          "V2 zeroed cp_desc (as in Stage 0 headless)");
    CHECK(cp_create(&zero, NULL) == NULL, "V2 cp_create rejects zeroed desc");

    cp_desc bad = make_desc();
    bad.struct_size = 0;
    CHECK(cp_validate(&bad, err, sizeof(err)) == MT_ERR_CONFIG, "V3 struct_size=0");

    bad = make_desc();
    bad.abi_version = 0;
    CHECK(cp_validate(&bad, err, sizeof(err)) == MT_ERR_CONFIG, "V4 abi_version mismatch");

    /* корректные struct_size/abi, но пустое тело */
    bad = make_desc();
    memset(&bad.body, 0, sizeof(bad.body));
    CHECK(cp_validate(&bad, err, sizeof(err)) == MT_ERR_CONFIG, "V5 zeroed body");
    CHECK(strstr(err, "body:") != NULL, "V5 err mentions body");

    bad = make_desc();
    memset(&bad.powertrain, 0, sizeof(bad.powertrain));
    CHECK(cp_validate(&bad, err, sizeof(err)) == MT_ERR_CONFIG, "V6 zeroed powertrain");
    CHECK(strstr(err, "powertrain:") != NULL, "V6 err mentions powertrain");

    bad = make_desc();
    memset(&bad.body, 0, sizeof(bad.body));
    memset(&bad.powertrain, 0, sizeof(bad.powertrain));
    CHECK(cp_validate(&bad, err, sizeof(err)) == MT_ERR_CONFIG, "V7 both invalid");
    CHECK(strstr(err, "body:") != NULL && strstr(err, "powertrain:") != NULL,
          "V7 errors aggregated");

    bad = make_desc();
    bad.body.dry_mass_kg = 0.0f;
    CHECK(cp_validate(&bad, err, sizeof(err)) == MT_ERR_CONFIG, "V8 bad dry_mass");

    bad = make_desc();
    bad.body.thrust_axis[2] = -2.0f;
    CHECK(cp_validate(&bad, err, sizeof(err)) == MT_ERR_CONFIG, "V9 thrust_axis not unit");

    bad = make_desc();
    bad.body.arm_pos_m[0][0] = MT_NAN;
    CHECK(cp_validate(&bad, err, sizeof(err)) == MT_ERR_CONFIG, "V10 NaN arm_pos");

    bad = make_desc();
    bad.powertrain.battery.r0_ohm = 0.0f;
    CHECK(cp_validate(&bad, err, sizeof(err)) == MT_ERR_CONFIG, "V11 powertrain bad r0");

    bad = make_desc();
    bad.powertrain.prop[0].ct[0] = 0.0f;
    bad.powertrain.prop[0].ct[1] = 0.0f;
    bad.powertrain.prop[0].ct[2] = 0.0f;
    CHECK(cp_validate(&bad, err, sizeof(err)) == MT_ERR_CONFIG, "V12 prop ct all zero");

    bad = make_desc();
    bad.powertrain.motor[3].kv = MT_NAN;
    CHECK(cp_validate(&bad, err, sizeof(err)) == MT_ERR_CONFIG, "V13 NaN motor kv");

    cp_world* wv = cp_create(&good, NULL);
    CHECK(wv != NULL, "V14 cp_create valid");
    cp_destroy(wv);
    printf("validate: ok\n");
}

/* ---------------- ADR-030: spawn-поза ---------------- */

static void test_spawn_pose(void) {
    /* кастомная неканоническая поза сдвигает pose против канона */
    cp_desc d = make_desc();
    d.spawn_pos.x = 10.0f;
    d.spawn_pos.y = 5.0f;
    d.spawn_pos.z = -3.0f;
    /* единичный quat: yaw 90° вокруг +Y (FRD->world), |q|^2 = 0.5+0.5 = 1 */
    d.spawn_rot.x = 0.0f;
    d.spawn_rot.y = 0.70710678f;
    d.spawn_rot.z = 0.0f;
    d.spawn_rot.w = 0.70710678f;
    CHECK(cp_validate(&d, NULL, 0) == MT_OK, "SP0 custom pose valid");
    cp_world* w = cp_create(&d, NULL);
    CHECK(w != NULL, "SP0 create with custom pose");
    if (!w) return;
    cp_state st;
    cp_get_state(w, &st);
    CHECK_NEAR(st.pose.pos.x, 10.0, 1e-4, "SP1 pos.x from spawn_pos");
    CHECK_NEAR(st.pose.pos.y, 5.0, 1e-4, "SP1 pos.y from spawn_pos");
    CHECK_NEAR(st.pose.pos.z, -3.0, 1e-4, "SP1 pos.z from spawn_pos");
    CHECK_NEAR(st.pose.rot.y, 0.70710678f, 1e-5, "SP1 rot.y from spawn_rot");
    CHECK_NEAR(st.pose.rot.w, 0.70710678f, 1e-5, "SP1 rot.w from spawn_rot");
    CHECK_NEAR(st.pose.rot.x, 0.0, 1e-5, "SP1 rot.x zero for yaw-90");

    /* каноническая нулевая поза -> прежний результат (pos 0,0,0; уровня quat) */
    cp_desc d0 = make_desc();
    cp_world* w0 = cp_create(&d0, NULL);
    CHECK(w0 != NULL, "SP2 default create");
    if (w0) {
        cp_state st0;
        cp_get_state(w0, &st0);
        CHECK(st0.pose.pos.x == 0.0f && st0.pose.pos.y == 0.0f && st0.pose.pos.z == 0.0f,
              "SP2 canon pos (0,0,0)");
        CHECK(st0.pose.rot.x == 0.5f && st0.pose.rot.y == 0.5f &&
              st0.pose.rot.z == -0.5f && st0.pose.rot.w == 0.5f,
              "SP2 canon level quat (0.5,0.5,-0.5,0.5)");
        CHECK(cp_state_hash(w0) != 0u, "SP2 canon hash nonzero at reset");
        cp_destroy(w0);
    }

    /* cp_reset с той же кастомной позой восстанавливает её */
    cp_destroy(w);
    w = cp_create(&d, NULL);
    CHECK(w != NULL, "SP3 recreate");
    if (w) {
        cp_reset(w, &d, 1u);
        cp_get_state(w, &st);
        CHECK_NEAR(st.pose.pos.x, 10.0, 1e-4, "SP3 reset restores spawn_pos.x");
        CHECK_NEAR(st.pose.rot.w, 0.70710678f, 1e-5, "SP3 reset restores spawn_rot.w");
        cp_destroy(w);
    }
    printf("spawn_pose: ok\n");
}

static void test_validate_spawn(void) {
    char err[512];

    cp_desc g = make_desc();
    g.spawn_pos.x = 3.0f; g.spawn_pos.y = -2.0f; g.spawn_pos.z = 1.0f;
    g.spawn_rot.x = 0.5f; g.spawn_rot.y = 0.5f; g.spawn_rot.z = -0.5f; g.spawn_rot.w = 0.5f;
    CHECK(cp_validate(&g, err, sizeof(err)) == MT_OK, "VS0 unit spawn_rot ok");

    cp_desc bad = make_desc();
    bad.spawn_pos.x = MT_NAN;
    CHECK(cp_validate(&bad, err, sizeof(err)) == MT_ERR_CONFIG &&
          strstr(err, "spawn") != NULL, "VS1 NaN spawn_pos rejected");
    CHECK(cp_create(&bad, NULL) == NULL, "VS1 cp_create rejects NaN spawn_pos");

    bad = make_desc();
    bad.spawn_rot.z = MT_INF;
    CHECK(cp_validate(&bad, err, sizeof(err)) == MT_ERR_CONFIG &&
          strstr(err, "spawn") != NULL, "VS2 Inf spawn_rot rejected");

    /* не единичный spawn_rot (масштаб 2): |q|^2 = 4 */
    bad = make_desc();
    bad.spawn_rot.x = 1.0f; bad.spawn_rot.w = 0.0f;   /* |q|^2 = 1 */
    bad.spawn_rot.x = 2.0f;                            /* |q|^2 = 4 */
    CHECK(cp_validate(&bad, err, sizeof(err)) == MT_ERR_CONFIG &&
          strstr(err, "spawn") != NULL, "VS3 non-unit spawn_rot rejected");

    /* чуть вне допуска 1±1e-3: |q|^2 = 1 + 2e-3 */
    bad = make_desc();
    bad.spawn_rot.w = 1.001f;
    CHECK(cp_validate(&bad, err, sizeof(err)) == MT_ERR_CONFIG,
          "VS4 |q|^2 slightly over 1+1e-3 rejected");

    /* нулевой spawn_rot (канон) и нулевой pos допустимы */
    bad = make_desc();
    CHECK(cp_validate(&bad, err, sizeof(err)) == MT_OK, "VS5 zero spawn_rot/pos ok");

    /* нефинитный spawn_rot наряду с битым телом -> spawn упомянут в агрегате */
    bad = make_desc();
    bad.body.dry_mass_kg = 0.0f;
    bad.spawn_rot.y = MT_NAN;
    CHECK(cp_validate(&bad, err, sizeof(err)) == MT_ERR_CONFIG &&
          strstr(err, "spawn") != NULL, "VS6 spawn error aggregated with body error");
    printf("validate_spawn: ok\n");
}

/* ---------------- hash canon ---------------- */

static uint64_t expected_hash(const cp_desc* d, uint64_t seed) {
    cb_world* bw = cb_create(&d->body, NULL);
    pt_world* pw = pt_create(&d->powertrain, NULL);
    mt_pose spawn;
    memset(&spawn, 0, sizeof(spawn));
    spawn.rot.x = 0.5f;
    spawn.rot.y = 0.5f;
    spawn.rot.z = -0.5f;
    spawn.rot.w = 0.5f;
    cb_reset(bw, &d->body, &spawn, seed);
    pt_reset(pw, &d->powertrain, seed);
    uint8_t buf[32];
    mt_put_u64le(buf + 0, 0u);
    mt_put_u64le(buf + 8, cb_hash(bw));
    mt_put_u64le(buf + 16, pt_hash(pw));
    mt_put_u64le(buf + 24, 0u);
    uint64_t h = mt_xxh64(buf, 32u, 0u);
    cb_destroy(bw);
    pt_destroy(pw);
    return h;
}

static void test_hash(void) {
    cp_desc d = make_desc();
    cp_world* w = cp_create(&d, NULL);
    CHECK(w != NULL, "H0 create");
    if (!w) return;

    uint64_t h = cp_state_hash(w);
    uint64_t he = expected_hash(&d, d.master_seed);
    CHECK(h == he && h != 0u, "H1 cp_state_hash matches §4.2 canon at reset");

    uint64_t h2 = cp_state_hash(w);
    CHECK(h == h2, "H2 hash stable without step");
    cp_state st;
    cp_get_state(w, &st);
    CHECK(st.tick == 0 && st.pose.rot.w == 0.5f && st.pose.rot.x == 0.5f, "H2 reset snapshot (level quat)");

    cp_esc_input in;
    memset(&in, 0, sizeof(in));
    cp_step(w, &in, &st);
    uint64_t h3 = cp_state_hash(w);
    CHECK(h3 != h, "H3 hash changes after step");

    /* два одинаковых мира с одинаковым входом -> одинаковый хеш */
    cp_world* w2 = cp_create(&d, NULL);
    CHECK(w2 != NULL, "H4 create 2");
    if (w2) {
        cp_state st2;
        for (int k = 0; k < 500; k++) {
            cp_step(w2, &in, &st2);
        }
        /* w уже сделал 1 тик, доведём до 500 */
        for (int k = 1; k < 500; k++) cp_step(w, &in, &st);
        CHECK(cp_state_hash(w) == cp_state_hash(w2), "H4 two worlds same hash");

        /* тот же мир, но ненулевой вход -> хеш другой */
        cp_esc_input in2;
        memset(&in2, 0, sizeof(in2));
        in2.dshot_valid = 0x0F;
        for (int i = 0; i < 4; i++) in2.dshot[i] = 600;
        cp_step(w2, &in2, &st2);
        cp_step(w, &in, &st);
        CHECK(cp_state_hash(w) != cp_state_hash(w2), "H5 different input -> different hash");

        cp_reset(w2, &d, d.master_seed);
        CHECK(cp_state_hash(w2) == he, "H6 reset restores initial hash");
        cp_destroy(w2);
    }
    cp_destroy(w);
    printf("hash: ok\n");
}

/* ---------------- free fall ---------------- */

static void test_free_fall(void) {
    cp_desc d = make_desc();
    cp_world* w = cp_create(&d, NULL);
    CHECK(w != NULL, "F0 create");
    if (!w) return;

    cp_esc_input in;
    memset(&in, 0, sizeof(in)); /* dshot_valid=0 -> pt disarmed, zero thrust */
    cp_state st;
    for (int k = 0; k < 800; k++) cp_step(w, &in, &st);

    float g = d.body.gravity_m_s2;
    float expect_v = -g * 0.1f;
    /* полунеявный Эйлер: v = -g*n*dt, drag при 1 м/с мал (~0.1 %) */
    CHECK_NEAR(st.pose.vel.y, expect_v, 0.05, "F1 free fall vy after 0.1 s");
    CHECK(st.pose.pos.y < -0.04f && st.pose.pos.y > -0.06f, "F1 free fall y after 0.1 s");
    CHECK(st.tick == 800u, "F1 tick counter");

    for (int k = 800; k < 8000; k++) cp_step(w, &in, &st);
    CHECK(st_finite(&st), "F2 free fall state finite");
    CHECK(st.nan_count == 0, "F2 free fall nan_count=0");
    CHECK(st.pose.vel.y < -5.0f, "F2 descending after 1 s");
    CHECK(st.pose.pos.y < -3.0f, "F2 fell after 1 s");
    CHECK(st.thrust_n[0] == 0.0f && st.thrust_eff_n[0] == 0.0f, "F2 zero thrust disarmed");

    cp_state gs;
    cp_get_state(w, &gs);
    CHECK(memcmp(&gs, &st, sizeof(st)) == 0, "F3 cp_get_state equals last out");

    /* NULL input == zero input */
    cp_state stn;
    cp_step(w, NULL, &stn);
    CHECK(st_finite(&stn) && stn.tick == 8001u, "F4 NULL input handled");
    cp_destroy(w);
    printf("free_fall: ok\n");
}

/* ---------------- hover ---------------- */

static void test_hover(void) {
    cp_desc d = make_desc();
    cp_world* w = cp_create(&d, NULL);
    CHECK(w != NULL, "HV0 create");
    if (!w) return;

    cp_esc_input in;
    memset(&in, 0, sizeof(in));
    cp_state st;
    /* arming: 0 газ, 300+ мс (все кадры валидны) */
    in.dshot_valid = 0x0F;
    for (int k = 0; k < 2600; k++) cp_step(w, &in, &st);

    float mass = d.body.dry_mass_kg + d.body.battery_mass_kg;
    float mg = mass * d.body.gravity_m_s2;
    float base = 560.0f;
    int n_total = 32000; /* 4 s */
    double sum_thrust = 0.0;
    double sum_vy = 0.0;
    int n_last = 4000;
    float h0 = 0.0f;
    float min_h = 1e9f, max_h = -1e9f;
    float max_abs_vy = 0.0f;
    int finite_ok = 1;

    for (int k = 0; k < n_total; k++) {
        float vy = st.pose.vel.y;
        base += (-vy) * 0.010f;
        if (base < 48.0f) base = 48.0f;
        if (base > 2047.0f) base = 2047.0f;
        float gas = base - vy * 120.0f;
        if (gas < 48.0f) gas = 48.0f;
        if (gas > 2047.0f) gas = 2047.0f;
        uint16_t gval = (uint16_t)gas;
        for (int i = 0; i < 4; i++) in.dshot[i] = gval;
        cp_step(w, &in, &st);
        if (!st_finite(&st)) finite_ok = 0;
        if (k == n_total - n_last) h0 = st.pose.pos.y;
        if (k >= n_total - n_last) {
            float ts = 0.0f;
            for (int i = 0; i < 4; i++) ts += st.thrust_n[i];
            sum_thrust += (double)ts;
            sum_vy += (double)st.pose.vel.y;
            float ay = st.pose.vel.y < 0.0f ? -st.pose.vel.y : st.pose.vel.y;
            if (ay > max_abs_vy) max_abs_vy = ay;
            if (st.pose.pos.y < min_h) min_h = st.pose.pos.y;
            if (st.pose.pos.y > max_h) max_h = st.pose.pos.y;
        }
    }
    double mean_thrust = sum_thrust / (double)n_last;
    double mean_vy = sum_vy / (double)n_last;
    printf("hover: gas=%.1f mean_thrust=%.3f N (mg=%.3f N) mean_vy=%.4f m/s "
           "max|vy|=%.4f dh=%.4f m\n",
           (double)base, mean_thrust, (double)mg, mean_vy, (double)max_abs_vy,
           (double)(max_h - min_h));

    CHECK(finite_ok, "HV1 hover state finite all ticks");
    CHECK(st.nan_count == 0, "HV1 hover nan_count=0");
    CHECK_NEAR(mean_thrust, (double)mg, (double)mg * 0.05, "HV2 mean thrust ~ mg (+-5%)");
    CHECK(max_abs_vy < 0.15f, "HV3 |vy| small during hover window");
    CHECK((double)max_h - (double)min_h < 0.2, "HV3 height drift small");
    (void)h0;
    cp_destroy(w);
    printf("hover: ok\n");
}

/* ---------------- NaN / env ---------------- */

static void test_nan_env(void) {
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
    in.dshot_valid = 0x0F;
    for (int i = 0; i < 4; i++) in.dshot[i] = 500;
    in.motor_cmd[0] = MT_NAN;
    cp_state st;
    int finite_ok = 1;
    for (int k = 0; k < 2000; k++) {
        cp_step(w, &in, &st);
        if (!st_finite(&st)) finite_ok = 0;
    }
    CHECK(finite_ok, "N1 NaN env/input -> finite state");
    CHECK(st.nan_count == 0, "N1 NaN env sanitized before physics (nan_count=0)");

    /* нормальное окружение: ветер и турбулентность */
    env.wind[0] = 5.0f; env.wind[1] = 0.0f; env.wind[2] = -2.0f;
    env.turbulence_sigma = 0.5f;
    cp_set_env(w, &env);
    for (int k = 0; k < 4000; k++) {
        cp_step(w, &in, &st);
    }
    CHECK(st_finite(&st), "N2 wind+turbulence finite");
    CHECK(st.nan_count == 0, "N2 wind+turbulence nan_count=0");
    CHECK(mt_is_finite(st.wind_world.x), "N2 wind_world finite");
    cp_destroy(w);
    printf("nan_env: ok\n");
}

/* ---------------- ADR-030: флаги состояния и pt_err_count ---------------- */

static void test_state_flags(void) {
    /* CONTACT/CRASHED/ON_GROUND: удар о землю (auto_respawn=0) */
    cp_desc d = make_desc();
    d.body.ground_y_m = -1.5f;
    d.body.auto_respawn = 0u;
    cp_world* w = cp_create(&d, NULL);
    CHECK(w != NULL, "FL0 create crash");
    if (w) {
        cp_esc_input in;
        memset(&in, 0, sizeof(in));
        cp_state st;
        int saw_contact = 0, saw_crashed = 0, saw_ground = 0;
        long long first_contact_tick = -1;
        for (uint64_t k = 1; k <= 12000u; k++) {
            cp_step(w, &in, &st);
            if (st.contact_flags != 0u && first_contact_tick < 0) {
                /* на этом же тике обязан стоять агрегированный CONTACT */
                CHECK((st.flags & CP_STATE_FLAG_CONTACT) != 0u,
                      "FL1 CONTACT set together with contact_flags");
                first_contact_tick = (long long)k;
            }
            if (st.flags & CP_STATE_FLAG_CONTACT) saw_contact = 1;
            if (st.flags & CP_STATE_FLAG_CRASHED) saw_crashed = 1;
            if (st.flags & CP_STATE_FLAG_ON_GROUND) saw_ground = 1;
        }
        printf("flags crash: first_contact=%lld CONTACT=%d CRASHED=%d ON_GROUND=%d\n",
               (long long)first_contact_tick, saw_contact, saw_crashed, saw_ground);
        CHECK(first_contact_tick > 0, "FL1 ground contact occurred");
        CHECK(saw_contact, "FL1 CP_STATE_FLAG_CONTACT over run");
        CHECK(saw_crashed, "FL1 CP_STATE_FLAG_CRASHED over run");
        /* бит ON_GROUND (== CB_FLAG_ON_GROUND) сохранён в bits 0..7 */
        CHECK(saw_ground, "FL1 CP_STATE_FLAG_ON_GROUND set");
        cp_destroy(w);
    }

    /* SIGNAL_LOST: арминг 4 ESC, затем мотор 0 перестаёт получать кадры */
    cp_desc d2 = make_desc();
    cp_world* w2 = cp_create(&d2, NULL);
    CHECK(w2 != NULL, "FL2 create siglost");
    if (w2) {
        cp_esc_input in;
        memset(&in, 0, sizeof(in));
        in.dshot_valid = 0x0Fu;
        cp_state st;
        int saw_sl = 0;
        for (uint64_t k = 1; k <= 2600u; k++) cp_step(w2, &in, &st); /* arm all, zero gas */
        in.dshot_valid = 0x0Eu; /* мотор 0 без валидных кадров */
        for (uint64_t k = 0; k <= 3000u; k++) {
            cp_step(w2, &in, &st);
            if (st.flags & CP_STATE_FLAG_SIGNAL_LOST) saw_sl = 1;
        }
        printf("flags siglost: SIGNAL_LOST=%d err_count=%u\n", saw_sl,
               (unsigned)st.pt_err_count);
        CHECK(saw_sl, "FL2 CP_STATE_FLAG_SIGNAL_LOST set after frame loss");
        CHECK(st.pt_err_count == 0u, "FL2 normal run pt_err_count=0");
        cp_destroy(w2);
    }

    /* pt_err_count: маппинг присутствует; фасад санитизирует весь вход до pt (R14),
     * поэтому в публичном cp_step err_count не растёт (проверяем 0 на стресс-прогоне). */
    cp_desc d3 = make_desc();
    cp_world* w3 = cp_create(&d3, NULL);
    CHECK(w3 != NULL, "FL3 create err_count");
    if (w3) {
        cp_env_state env;
        memset(&env, 0, sizeof(env));
        env.wind[0] = MT_NAN;
        env.turbulence_sigma = MT_INF;
        cp_set_env(w3, &env);
        cp_esc_input in;
        memset(&in, 0, sizeof(in));
        in.dshot_valid = 0x0Fu;
        for (int i = 0; i < 4; i++) in.dshot[i] = 700u;
        in.motor_cmd[0] = MT_NAN;
        cp_state st;
        uint32_t max_err = 0u;
        for (uint64_t k = 1; k <= 4000u; k++) {
            cp_step(w3, &in, &st);
            if (st.pt_err_count > max_err) max_err = st.pt_err_count;
        }
        printf("flags err_count: max_pt_err_count=%u finite=%d\n",
               (unsigned)max_err, st_finite(&st));
        CHECK(st_finite(&st), "FL3 state finite under NaN env/input");
        CHECK(max_err == 0u, "FL3 facade hardens input: pt_err_count stays 0");
        cp_destroy(w3);
    }
    printf("state_flags: ok\n");
}

/* ---------------- benchmark ---------------- */

static void test_benchmark(void) {
    cp_desc d = make_desc();
    cp_world* w = cp_create(&d, NULL);
    if (!w) { CHECK(0, "B0 create"); return; }

    cp_esc_input in;
    memset(&in, 0, sizeof(in));
    in.dshot_valid = 0x0F;
    cp_state st;
    for (int k = 0; k < 2600; k++) cp_step(w, &in, &st);
    uint16_t gas = 510u;
    for (int i = 0; i < 4; i++) in.dshot[i] = gas;
    for (int k = 0; k < 4000; k++) cp_step(w, &in, &st);

    const int N = 100000;
    clock_t t0 = clock();
    for (int k = 0; k < N; k++) {
        cp_step(w, &in, &st);
    }
    clock_t t1 = clock();
    double sec = (double)(t1 - t0) / (double)CLOCKS_PER_SEC;
    double us_per_tick = sec * 1.0e6 / (double)N;
    printf("BENCH cp_step: %d ticks in %.4f s -> %.3f us/tick (approx)\n",
           N, sec, us_per_tick);
    printf("  final: y=%.2f vy=%.3f vbat=%.2f ibat=%.1f rpm0=%.0f thrust0=%.2f N "
           "nan=%d\n",
           (double)st.pose.pos.y, (double)st.pose.vel.y, (double)st.vbat_v,
           (double)st.ibat_a, (double)st.rpm[0], (double)st.thrust_n[0],
           (int)st.nan_count);
    {
        const char* emu = getenv("MT_EMULATED");
        if (emu && emu[0] != '\0' && emu[0] != '0') {
            printf("  B1 budget check skipped under emulation (MT_EMULATED)\n");
        } else {
            CHECK(us_per_tick <= 25.0, "B1 budget <= 25 us/tick");
        }
    }
    CHECK(st_finite(&st), "B1 bench final state finite");
    CHECK(st.nan_count == 0, "B1 bench nan_count=0");
    cp_destroy(w);
}

int main(void) {
    mt_fp_env_init();
    printf("== core_physics tests ==\n");
    test_validate();
    test_validate_spawn();
    test_spawn_pose();
    test_hash();
    test_free_fall();
    test_hover();
    test_nan_env();
    test_state_flags();
    test_benchmark();
    printf("== checks=%d fails=%d ==\n", checks, fails);
    if (fails == 0) printf("ALL TESTS PASSED\n");
    return fails ? 1 : 0;
}
