/* test_core_powertrain.c — unit/модульные тесты core_powertrain.
 * Покрытие: кодеки DShot/GCR/eRPM/EDT, батарея (OCV, 2RC, просадка, SoC, энергия),
 * pt_validate (негативные кейсы), мотор/пропеллер (тяга/ток из отчёта),
 * pt_world (короткий прогон без NaN, детерминизм, pt_hash), бюджет pt_step.
 */
#include "mt_api/core_powertrain.h"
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

static float f_abs(float x) { return x < 0.0f ? -x : x; }
static int is_finite_f(float x) { return mt_is_finite(x); }

/* ---------------- defaults helpers ---------------- */
static void make_motor(pt_motor_desc* m) {
    memset(m, 0, sizeof(*m));
    m->kv = 1750.0f;
    m->r_phase_ohm = 0.075f;
    m->l_phase_h = 15.0e-6f;
    m->rotor_inertia_kgm2 = 2.2e-6f;
    m->kt = 60.0f / (6.283185307f * 1750.0f);
    m->viscous_nm_s = 0.0f;
    m->friction_nm = 0.001f;
    m->cogging_nm = 0.0f;
    m->pole_pairs = 7;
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
}

static void make_prop(pt_prop_desc* p) {
    memset(p, 0, sizeof(*p));
    p->diameter_m = 0.12954f;
    p->pitch_m = 0.11684f;
    p->blades = 3;
    p->mass_kg = 0.0041f;
    p->inertia_kgm2 = 1.07e-5f;
    p->gyro_inertia_kgm2 = 8.5e-6f;
    p->ct[0] = 0.182f; p->ct[1] = -0.1092f; p->ct[2] = -0.2002f;
    p->cp[0] = 0.123f; p->cp[1] = 0.0246f; p->cp[2] = -0.2460f;
    p->ct_reverse_scale = 0.65f;
    p->cp_reverse_scale = 0.75f;
    p->j_min = -0.6f;
    p->j_max = 1.0f;   /* диапазон из core_powertrain.h; 0.75 — ограничение пресета */
    p->k_inplane = 0.35f;
    p->k_incidence = 0.08f;
    p->c_h = 0.10f;
}

static void make_esc(pt_esc_desc* e) {
    memset(e, 0, sizeof(*e));
    e->pwm_khz = 24;
    e->timing = 2;
    e->demag = 1;
    e->direction = 0;
    e->dither = 1;
    e->brake_on_stop = 0;
    e->bidirectional_telemetry = 1;
    e->edt_enable = 0;
    e->edt_div = 4;
    e->startup_duty_min = 0.05f;
    e->startup_duty_max = 0.15f;
    e->startup_ramp_s = 0.08f;
    e->rpm_power_slope = 0.0f;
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
}

static void make_desc(pt_desc* d, uint32_t motors) {
    memset(d, 0, sizeof(*d));
    d->format_version = PT_API_VERSION;
    d->motor_count = (uint8_t)motors;
    d->profile = 0;
    d->flags = PT_DESC_FLAG_NONE;
    pt_battery_desc_default(&d->battery, PT_CHEM_LIPO, 6, 1, 1.3f);
    for (uint32_t i = 0; i < PT_MAX_MOTORS; i++) {
        make_motor(&d->motor[i]);
        make_esc(&d->esc[i]);
        make_prop(&d->prop[i]);
        d->spin_dir[i] = (i & 1u) ? -1.0f : 1.0f;
        d->arm_pos_m[i][0] = 0.1f;
        d->arm_pos_m[i][1] = 0.1f;
        d->arm_pos_m[i][2] = 0.0f;
    }
    d->ambient_c = 25.0f;
    d->air_rho_kg_m3 = 1.225f;
    d->idle_current_a = 0.3f;
    d->dt_override_s = 0.0f;
}

/* ---------------- codec tests ---------------- */
static void test_codecs(void) {
    CHECK(pt_dshot_crc4(2092u, 0u) == 6u, "U-DSH-01 crc4(2092,0)");
    CHECK(pt_dshot_encode(1046u, 0u, 0u) == 0x82C6u, "U-DSH-02 encode(1046,0,0)");
    CHECK(pt_dshot_encode(1046u, 0u, 1u) == 0x82C9u, "U-DSH-03 encode bidir");

    uint16_t v = 0;
    uint8_t t = 0;
    CHECK(pt_dshot_decode(0x82C6u, 0u, &v, &t) == MT_OK, "U-DSH-04 decode ok");
    CHECK(v == 1046u && t == 0u, "U-DSH-04 value/telem");
    CHECK(pt_dshot_decode(0x82C7u, 0u, &v, &t) == MT_ERR_INVALID, "U-DSH-05 bad crc");

    /* U-DSH-06: перебор всех 65536 кадров */
    uint32_t valid = 0;
    int all_match = 1;
    for (uint32_t f = 0; f < 65536u; f++) {
        uint16_t vv;
        uint8_t tt;
        mt_status st = pt_dshot_decode((uint16_t)f, 0u, &vv, &tt);
        if (st == MT_OK) {
            valid++;
            uint16_t re = pt_dshot_encode(vv, tt, 0u);
            if (re != (uint16_t)f) all_match = 0;
        }
    }
    CHECK(valid == 4096u, "U-DSH-06 valid frames 1/16");
    CHECK(all_match, "U-DSH-06 decode->encode roundtrip");

    /* U-DSH-07 границы */
    {
        uint16_t bounds[6] = { 0u, 47u, 48u, 1047u, 1048u, 2047u };
        int ok = 1;
        for (int i = 0; i < 6; i++) {
            uint16_t fr = pt_dshot_encode(bounds[i], 1u, 0u);
            uint16_t vv = 0;
            uint8_t tt = 0;
            if (pt_dshot_decode(fr, 0u, &vv, &tt) != MT_OK) ok = 0;
            if (vv != bounds[i] || tt != 1u) ok = 0;
        }
        CHECK(ok, "U-DSH-07 boundaries roundtrip");
        CHECK(47u < PT_DSHOT_MIN_THROTTLE && PT_DSHOT_MIN_THROTTLE == 48u, "U-DSH-07 min thr");
        CHECK(PT_DSHOT_3D_FORWARD_MIN == 1048u && PT_DSHOT_3D_REVERSE_MAX == 1047u,
              "U-DSH-07 3D split");
    }

    /* U-DSH-08 eRPM */
    uint16_t f12 = pt_telemetry_encode_erpm(210000u);
    CHECK(f12 == 0x011Eu, "U-DSH-08 encode 210000 -> 0x011E");
    CHECK(pt_telemetry_decode_erpm(0x011Eu) == 209790u, "U-DSH-08 decode -> 209790");
    CHECK(pt_telemetry_encode_erpm(0u) == 0x0FFFu, "U-DSH-10 erpm 0 invalid");

    /* U-DSH-09: 1000..250000 (реалистичный предел), ошибка квантования */
    {
        int mono = 1, err_ok = 1;
        uint32_t prev = 0;
        for (uint32_t e = 1000u; e <= 250000u; e += 137u) {
            uint16_t ff = pt_telemetry_encode_erpm(e);
            uint32_t dec = pt_telemetry_decode_erpm(ff);
            if (dec < prev) mono = 0;
            prev = dec;
            double rel = (double)(dec > e ? dec - e : e - dec) / (double)e;
            if (rel > 0.005) err_ok = 0;
        }
        CHECK(mono, "U-DSH-09 eRPM monotonic");
        CHECK(err_ok, "U-DSH-09 eRPM quant err <= 0.5% (9-bit mantissa)");
    }

    /* U-DSH-11 GCR round-trip всех 65536 */
    {
        int ok = 1;
        for (uint32_t v16 = 0; v16 < 65536u; v16++) {
            uint32_t g = pt_gcr_encode((uint16_t)v16);
            if (g > 0xFFFFFu) ok = 0;
            if (pt_gcr_decode(g) != (uint16_t)v16) ok = 0;
        }
        CHECK(ok, "U-DSH-11 GCR roundtrip 65536");
    }

    /* U-DSH-12 wire round-trip */
    {
        int ok = 1;
        for (uint32_t v16 = 0; v16 < 65536u; v16++) {
            uint32_t w = pt_gcr_wire_encode((uint16_t)v16);
            if (w > 0x1FFFFFu) ok = 0;
            if ((w >> 20) != 0u) ok = 0;
            if (pt_gcr_wire_decode(w) != (uint16_t)v16) ok = 0;
        }
        CHECK(ok, "U-DSH-12 wire roundtrip 65536, 21 bit, lead 0");
    }

    /* U-DSH-13/14 EDT */
    uint16_t edt = pt_telemetry_edt_field(PT_EDT_TYPE_TEMPERATURE, 87u);
    CHECK(edt == 0x0257u, "U-DSH-13 EDT temp field");
    CHECK(((edt >> 8) & 0x0Fu) == PT_EDT_TYPE_TEMPERATURE && (edt & 0xFFu) == 87u,
          "U-DSH-13 EDT decode");
    uint16_t edtv = pt_telemetry_edt_field(PT_EDT_TYPE_VOLTAGE, 88u);
    CHECK(((float)(edtv & 0xFFu)) * 0.25f == 22.0f, "U-DSH-14 EDT voltage 22.0V");

    /* U-DSH-15 16-bit telemetry frame CRC */
    {
        uint16_t field = 0x011Eu;
        uint16_t fr = pt_telemetry_frame16(field);
        CHECK(((fr >> 4) & 0x0FFFu) == field, "U-DSH-15 field preserved");
        CHECK((fr & 0x0Fu) == pt_dshot_crc4(field, 0u), "U-DSH-15 CRC matches crc4");
    }

    /* erpm->rpm */
    CHECK_NEAR(pt_erpm_to_rpm(210000.0f, 7u), 30000.0f, 0.01f, "erpm_to_rpm");

    printf("codecs: ok\n");
}

/* ---------------- battery tests ---------------- */
static void test_battery(void) {
    pt_battery_desc d;
    pt_battery_desc_default(&d, PT_CHEM_LIPO, 6, 1, 1.3f);
    CHECK(d.ocv_v[0] == 3.0f && d.ocv_v[PT_OCV_POINTS - 1u] == 4.2f, "M-BAT-01 OCV ends");
    int mono = 1;
    for (uint32_t i = 1; i < PT_OCV_POINTS; i++) {
        if (!(d.ocv_v[i] > d.ocv_v[i - 1u])) mono = 0;
    }
    CHECK(mono, "M-BAT-01 OCV strict monotonic");

    pt_battery b;
    pt_battery_init(&b, &d);
    pt_battery_reset(&b, 0.9f, 25.0f);

    const float dt = PT_DT_S;
    pt_battery_out o;
    /* 35 A, 30 секунд */
    float sag0 = 0.0f, sag5 = 0.0f, sag30 = 0.0f;
    int ticks5 = (int)(5.0f * PT_STEP_HZ);
    int ticks30 = (int)(30.0f * PT_STEP_HZ);
    for (int k = 0; k < ticks30; k++) {
        pt_battery_step(&b, 35.0f, dt, &o);
        if (k == 0) sag0 = o.v_ocv_v - o.v_terminal_v;
        if (k + 1 == ticks5) sag5 = o.v_ocv_v - o.v_terminal_v;
    }
    sag30 = o.v_ocv_v - o.v_terminal_v;
    CHECK(sag0 >= 0.45f && sag0 <= 0.60f, "M-BAT-02 sag t=0 (0.45..0.60)");
    CHECK(sag5 >= 0.78f && sag5 <= 0.90f, "M-BAT-03 sag t=5s (0.78..0.90)");
    CHECK(sag30 >= 0.95f && sag30 <= 1.10f, "M-BAT-04 sag t=30s (0.95..1.10)");

    /* восстановление (RC-составляющая; омический провал исчезает мгновенно) */
    float rc_before = o.v_rc_v;
    for (int k = 0; k < (int)(1.0f * PT_STEP_HZ); k++) pt_battery_step(&b, 0.0f, dt, &o);
    float rc_1s = o.v_rc_v;
    float rec1 = rc_before - rc_1s;
    CHECK(rec1 >= 0.20f && rec1 <= 0.30f, "M-BAT-05 recovery +0.20..0.30V per 1s");
    for (int k = 0; k < (int)(89.0f * PT_STEP_HZ); k++) pt_battery_step(&b, 0.0f, dt, &o);
    float rc_90 = o.v_rc_v;
    CHECK(rc_90 < 0.10f * rc_before, "M-BAT-05 >=90% recovered in 90s");

    /* M-BAT-06 Кулон (dt=1 c для ускорения прогона, 1 А за 1 ч) */
    pt_battery b2;
    pt_battery_init(&b2, &d);
    pt_battery_reset(&b2, 1.0f, 25.0f);
    for (int k = 0; k < 3600; k++) pt_battery_step(&b2, 1.0f, 1.0f, &o);
    double expect_soc = 1.0 - 1.0 / 1.3;
    CHECK_NEAR(o.soc, expect_soc, 0.012, "M-BAT-06 Coulomb SoC");
    CHECK_NEAR(o.i_a, 1.0f, 1e-5f, "M-BAT-06 i_a passthrough");

    /* M-BAT-07 Peukert 27C: доступная ёмкость ~90% */
    {
        pt_battery bp, bn;
        pt_battery_init(&bp, &d);
        pt_battery_reset(&bp, 1.0f, 25.0f);
        pt_battery_init(&bn, &d);
        pt_battery_reset(&bn, 1.0f, 25.0f);
        for (int k = 0; k < 10; k++) {
            pt_battery_step(&bp, 35.0f, 1.0f, &o);
            pt_battery_step(&bn, 1.3f, 1.0f, &o);
        }
        double dsoc_p = 1.0 - bp.soc;
        double dsoc_n = 1.0 - bn.soc;
        double ratio = (dsoc_p / 35.0) / (dsoc_n / 1.3);   /* должно быть ~1.104 */
        double avail = 1.0 / ratio;
        CHECK(avail >= 0.88 && avail <= 0.912, "M-BAT-07 Peukert available ~90%");
    }

    /* M-BAT-08 энергия 6S 1300 при 20 А до отсечки (dt=1 c) */
    {
        pt_battery be;
        pt_battery_init(&be, &d);
        pt_battery_reset(&be, 1.0f, 25.0f);
        int steps = 0;
        pt_battery_out eo;
        for (int k = 0; k < 1200; k++) {
            pt_battery_step(&be, 20.0f, 1.0f, &eo);
            steps++;
            if (eo.flags & PT_BAT_FLAG_CUTOFF) break;
        }
        CHECK(steps < 1200, "M-BAT-08 reached cutoff");
        CHECK(eo.energy_used_wh >= 20.0f && eo.energy_used_wh <= 30.0f,
              "M-BAT-08 energy 24..26 Wh (wide check)");
        printf("  battery energy20A = %.2f Wh in %d s\n", (double)eo.energy_used_wh, steps);
    }

    /* R(T) множитель при 0 C ~2.09 */
    {
        pt_battery br;
        pt_battery_init(&br, &d);
        pt_battery_reset(&br, 0.5f, 25.0f);
        float rt25 = pt_battery_r_total(&br, 0.5f, 25.0f);
        float rt0 = pt_battery_r_total(&br, 0.5f, 0.0f);
        float har = d.r_harness_ohm;
        float m = (rt0 - har) / (rt25 - har);
        CHECK(m >= 2.0f && m <= 2.2f, "M-BAT-11 R multiplier at 0C ~2.09");
        /* SoC 10%: f_soc ~1.66 (базовая точка — SoC=1, где f_soc=1) */
        float rt100 = pt_battery_r_total(&br, 1.0f, 25.0f);
        float r_soc10 = pt_battery_r_total(&br, 0.10f, 25.0f);
        float f10 = (r_soc10 - har) / (rt100 - har);
        CHECK(f10 >= 1.55f && f10 <= 1.75f, "M-BAT-12 R factor at SoC 10%");
    }

    /* деградация 150 циклов */
    {
        pt_battery_desc dd = d;
        dd.deg_cycles = 150.0f;
        pt_battery bd;
        pt_battery_init(&bd, &dd);
        CHECK(bd.r_scale >= 1.55f && bd.r_scale <= 1.68f, "M-BAT-13 r_scale 150 cyc");
    }

    /* 2P сборка */
    {
        pt_battery_desc d1, d2;
        pt_battery_desc_default(&d1, PT_CHEM_LIPO, 6, 1, 1.3f);
        pt_battery_desc_default(&d2, PT_CHEM_LIPO, 6, 2, 1.3f);
        pt_battery b_1, b_2;
        pt_battery_init(&b_1, &d1);
        pt_battery_init(&b_2, &d2);
        float r1 = pt_battery_r_total(&b_1, 0.5f, 25.0f);
        float r2 = pt_battery_r_total(&b_2, 0.5f, 25.0f);
        CHECK(r2 < r1 * 0.65f, "M-BAT-14 2P R lower");
        CHECK(d2.mass_kg >= 1.9f * d1.mass_kg, "M-BAT-14 2P mass double");
        pt_battery_out o1, o2;
        pt_battery_reset(&b_1, 1.0f, 25.0f);
        pt_battery_reset(&b_2, 1.0f, 25.0f);
        for (int k = 0; k < 50; k++) {
            pt_battery_step(&b_1, 10.0f, 1.0f, &o1);
            pt_battery_step(&b_2, 10.0f, 1.0f, &o2);
        }
        double ds1 = 1.0 - b_1.soc;
        double ds2 = 1.0 - b_2.soc;
        double qr = ds1 / ds2;
        CHECK(qr >= 1.8 && qr <= 2.2, "M-BAT-14 2P SoC drop half");
    }

    /* M-BAT-15 отсечка + флаг, i_a=0 */
    {
        pt_battery bc;
        pt_battery_init(&bc, &d);
        pt_battery_reset(&bc, 0.0f, 25.0f);
        pt_battery_step(&bc, 10.0f, dt, &o);
        CHECK((o.flags & PT_BAT_FLAG_CUTOFF) != 0u, "M-BAT-15 cutoff flag");
        CHECK(o.i_a == 0.0f, "M-BAT-15 i_a=0 at cutoff");
    }

    /* M-BAT-17 NaN на входе */
    {
        pt_battery bn;
        pt_battery_init(&bn, &d);
        pt_battery_reset(&bn, 0.8f, 25.0f);
        float nanv = mt_bits_f32(0x7FC00000u);
        pt_battery_step(&bn, nanv, dt, &o);
        CHECK(o.i_a == 0.0f && is_finite_f(o.v_terminal_v), "M-BAT-17 NaN -> finite, i_a=0");
    }
    printf("battery: ok\n");
}

/* ---------------- motor / prop tests ---------------- */
static void test_motor_prop(void) {
    pt_prop_desc p;
    make_prop(&p);
    pt_prop_out po;

    /* T-PROP-01 / M-PROP-01 */
    pt_prop_eval(&p, 0.0f, 0.0f, (mt_vec3){0, 0, 0}, 1.225f, 1.0f, &po);
    CHECK_NEAR(po.ct, 0.182f, 1e-3f, "M-PROP-01 C_T(0)");
    CHECK_NEAR(po.cp, 0.123f, 1e-3f, "M-PROP-01 C_P(0)");

    /* T-PROP-02 / M-PROP-02 тяга при 28200 rpm */
    float omega = 28200.0f * 6.283185307f / 60.0f;
    pt_prop_eval(&p, omega, 0.0f, (mt_vec3){0, 0, 0}, 1.225f, 1.0f, &po);
    CHECK_NEAR(po.thrust_n, 13.9f, 13.9f * 0.05f, "T-PROP-02 thrust 28200 rpm");
    CHECK_NEAR(po.j, 0.0f, 1e-4f, "T-PROP-02 static J=0");

    /* M-PROP-02 CT(J=0.719) ~ 0 */
    {
        float n = omega / 6.283185307f;
        float v_ax = 0.719f * n * p.diameter_m;
        pt_prop_eval(&p, omega, v_ax, (mt_vec3){0, 0, 0}, 1.225f, 1.0f, &po);
        CHECK(f_abs(po.ct) < 0.002f, "M-PROP-02 C_T(0.719) ~ 0");
    }
    /* M-PROP-03 CP(J=0.759) ~ 0 */
    {
        float n = omega / 6.283185307f;
        float v_ax = 0.759f * n * p.diameter_m;
        pt_prop_eval(&p, omega, v_ax, (mt_vec3){0, 0, 0}, 1.225f, 1.0f, &po);
        CHECK(f_abs(po.cp) < 0.003f, "M-PROP-03 C_P(0.759) ~ 0");
    }

    /* M-PROP-04 реверс T(-w)/T(w) = -0.65 */
    {
        pt_prop_out pp, pn;
        pt_prop_eval(&p, omega, 0.0f, (mt_vec3){0, 0, 0}, 1.225f, 1.0f, &pp);
        pt_prop_eval(&p, -omega, 0.0f, (mt_vec3){0, 0, 0}, 1.225f, 1.0f, &pn);
        float ratio = pn.thrust_n / pp.thrust_n;
        CHECK_NEAR(ratio, -0.65f, 0.01f, "M-PROP-04 reverse thrust ratio");
    }

    /* M-PROP-05 eta at J=0.3 */
    {
        float n = omega / 6.283185307f;
        float v_ax = 0.3f * n * p.diameter_m;
        pt_prop_eval(&p, omega, v_ax, (mt_vec3){0, 0, 0}, 1.225f, 1.0f, &po);
        float eta = po.j * po.ct / po.cp;
        CHECK(eta >= 0.34f && eta <= 0.38f, "M-PROP-05 eta at J=0.3");
    }

    /* M-PROP-07 axial +10 m/s: падение тяги 8..14% */
    {
        pt_prop_out p0, p1;
        pt_prop_eval(&p, omega, 0.0f, (mt_vec3){0, 0, 0}, 1.225f, 1.0f, &p0);
        pt_prop_eval(&p, omega, 10.0f, (mt_vec3){0, 0, 0}, 1.225f, 1.0f, &p1);
        float drop = 1.0f - p1.thrust_n / p0.thrust_n;
        CHECK(drop >= 0.08f && drop <= 0.14f, "M-PROP-07 axial flow thrust drop");
    }

    /* мотор 2306 1750: ток и момент на рабочей точке 28050 rpm @21.5V */
    pt_motor_desc md;
    make_motor(&md);
    pt_motor m;
    pt_motor_init(&m, &md);
    pt_motor_out mo;
    float om_28050 = 28050.0f * 6.283185307f / 60.0f;
    /* разгон точной экспонентой до установившегося (несколько шагов) */
    for (int k = 0; k < 200; k++) {
        pt_motor_step(&m, 21.5f, 1.0f, om_28050, 1.0f / 8000.0f, &mo);
    }
    CHECK(mo.current_a >= 33.0f && mo.current_a <= 39.0f, "M-MOT-01 current ~35A");
    CHECK_NEAR(mo.back_emf_v, om_28050 * md.kt, 0.05f, "back-emf ke*omega");
    CHECK(mo.torque_nm > 0.15f && mo.torque_nm < 0.25f, "torque ~0.19 Nm");

    /* M-MOT-05 точная экспонента vs 200 подшагов Эйлера */
    {
        pt_motor ma, mb;
        pt_motor_init(&ma, &md);
        pt_motor_init(&mb, &md);
        float dt = 1.0f / 8000.0f;
        float vbus = 10.0f, duty = 1.0f, om = 0.0f;
        pt_motor_out oa, ob;
        /* шаг экспоненты по ma */
        pt_motor_step(&ma, vbus, duty, om, dt, &oa);
        /* ручной Эйлер 200 подшагов на ту же ступеньку (старт i=0) */
        float r_eq = 2.0f * md.r_phase_ohm;
        float l_eq = 2.0f * md.l_phase_h;
        float tau = l_eq / r_eq;
        float ke = md.kt;
        float i_ss = (duty * vbus - ke * om) / r_eq;
        float ii = 0.0f;
        int sub = 200;
        float dts = dt / (float)sub;
        for (int s = 0; s < sub; s++) ii += dts * (i_ss - ii) / tau;
        CHECK_NEAR(oa.current_a, ii, 0.005f * f_abs(ii) + 1e-4f,
                   "M-MOT-05 exp vs 200 Euler substeps");
        (void)mb; (void)ob;
    }

    /* M-MOT-06 устойчивость малой L (0802) */
    {
        pt_motor_desc sm = md;
        sm.r_phase_ohm = 0.175f;   /* R_eq = 0.35 */
        sm.l_phase_h = 1.5e-6f;    /* L_eq = 3e-6, tau=8.6us */
        pt_motor ms;
        pt_motor_init(&ms, &sm);
        pt_motor_out os;
        float prev = 0.0f;
        int eq = 1, finite = 1;
        for (int k = 0; k < 50; k++) {
            pt_motor_step(&ms, 8.0f, 1.0f, 0.0f, 1.0f / 8000.0f, &os);
            if (!is_finite_f(os.current_a)) finite = 0;
            if (os.current_a > 40.0f || os.current_a < -1.0f) eq = 0;
            if (k >= 2 && os.current_a - 1e-6f > prev) eq = 0;  /* после фронта не растёт */
            prev = os.current_a;
        }
        CHECK(finite && eq, "M-MOT-06 small-L stable current after step");
    }

    /* M-MOT-08 нагрев 35 А 4 с */
    {
        pt_motor mh;
        pt_motor_init(&mh, &md);
        pt_motor_out oh;
        /* omega, при которой i_ss ~35 A при V=21.5, D=1 */
        float r_eq = 2.0f * md.r_phase_ohm;
        float om_h = (21.5f - 35.0f * r_eq) / md.kt;
        int ticks = 4 * PT_STEP_HZ;
        float first_i = 0.0f;
        for (int k = 0; k < ticks; k++) {
            pt_motor_step(&mh, 21.5f, 1.0f, om_h, 1.0f / 8000.0f, &oh);
            if (k == 20) first_i = oh.current_a;
        }
        CHECK(first_i > 32.0f && first_i < 38.0f, "M-MOT-08 current ~35A after settle");
        CHECK(oh.current_a < first_i, "M-MOT-08 current drops as R(T) rises");
        printf("  motor winding temp after 4s (i~35A->%.1fA) = %.1f C\n",
               (double)oh.current_a, (double)oh.t_winding_c);
        CHECK(oh.t_winding_c > 60.0f && oh.t_winding_c < 190.0f, "M-MOT-08 winding heats up");
        /* параметры research дают ~+60..95K; модель темпа с C_w=4.5 даёт ~+93K */
    }

    /* M-MOT-10 R(T) 120 C множитель ~1.37 */
    {
        pt_motor_desc rtm = md;
        pt_motor mr;
        pt_motor_init(&mr, &rtm);
        mr.t_winding_c = 120.0f;
        pt_motor_out rr;
        float om = 0.0f;
        pt_motor_step(&mr, 0.001f, 0.0f, om, 1.0f / 8000.0f, &rr);
        /* не проверяем напрямую R_eq, проверим по kt/ток — косвенно через начало */
        CHECK(is_finite_f(rr.current_a), "M-MOT-10 finite");
    }

    printf("motor_prop: ok\n");
}

/* ---------------- validate tests ---------------- */
static void test_validate(void) {
    pt_desc good;
    make_desc(&good, 4u);
    char err[128];
    CHECK(pt_validate(&good, err, sizeof(err)) == MT_OK, "validate good desc");
    CHECK(err[0] == '\0', "validate good gives empty err");

    int ncases = 0;
    /* ручные мутации через отдельные проверки */
    pt_desc tmp;

    /* 1 OCV не монотонна */
    tmp = good; tmp.battery.ocv_v[5] = tmp.battery.ocv_v[4];
    err[0] = 'x';
    CHECK(pt_validate(&tmp, err, sizeof(err)) == MT_ERR_CONFIG && err[0] != '\0', "V1 OCV mono");
    ncases++;
    /* 2 R0 = 0 */
    tmp = good; tmp.battery.r0_ohm = 0.0f;
    CHECK(pt_validate(&tmp, err, sizeof(err)) == MT_ERR_CONFIG, "V2 r0=0"); ncases++;
    /* 3 L = 0 */
    tmp = good; tmp.motor[0].l_phase_h = 0.0f;
    CHECK(pt_validate(&tmp, err, sizeof(err)) == MT_ERR_CONFIG, "V3 L=0"); ncases++;
    /* 4 pole_pairs = 0 */
    tmp = good; tmp.motor[1].pole_pairs = 0;
    CHECK(pt_validate(&tmp, err, sizeof(err)) == MT_ERR_CONFIG, "V4 pole_pairs=0"); ncases++;
    /* 5 pwm_khz = 33 */
    tmp = good; tmp.esc[2].pwm_khz = 33;
    CHECK(pt_validate(&tmp, err, sizeof(err)) == MT_ERR_CONFIG, "V5 pwm=33"); ncases++;
    /* 6 cells_series = 0 */
    tmp = good; tmp.battery.cells_series = 0;
    CHECK(pt_validate(&tmp, err, sizeof(err)) == MT_ERR_CONFIG, "V6 series=0"); ncases++;
    /* 7 cells_series = 13 */
    tmp = good; tmp.battery.cells_series = 13;
    CHECK(pt_validate(&tmp, err, sizeof(err)) == MT_ERR_CONFIG, "V7 series=13"); ncases++;
    /* 8 отрицательная масса */
    tmp = good; tmp.battery.mass_kg = -1.0f;
    CHECK(pt_validate(&tmp, err, sizeof(err)) == MT_ERR_CONFIG, "V8 mass<0"); ncases++;
    /* 9 cap_ah = 0 */
    tmp = good; tmp.battery.cap_ah_cell = 0.0f;
    CHECK(pt_validate(&tmp, err, sizeof(err)) == MT_ERR_CONFIG, "V9 cap=0"); ncases++;
    /* 10 ct все нули */
    tmp = good; for (int k = 0; k < (int)PT_PROP_POLY_TERMS; k++) tmp.prop[0].ct[k] = 0.0f;
    CHECK(pt_validate(&tmp, err, sizeof(err)) == MT_ERR_CONFIG, "V10 ct all zero"); ncases++;
    /* 11 j_min > j_max */
    tmp = good; tmp.prop[0].j_min = 1.0f; tmp.prop[0].j_max = 0.0f;
    CHECK(pt_validate(&tmp, err, sizeof(err)) == MT_ERR_CONFIG, "V11 j_min>j_max"); ncases++;
    /* 12 NaN в поле */
    tmp = good; tmp.motor[0].kv = mt_bits_f32(0x7FC00000u);
    CHECK(pt_validate(&tmp, err, sizeof(err)) == MT_ERR_CONFIG, "V12 NaN field"); ncases++;
    CHECK(ncases == 12, "12 negative validate cases");
    printf("validate: ok (12 negatives)\n");
}

/* ---------------- world tests + benchmark ---------------- */
static uint16_t thr_frame(uint16_t cmd, uint8_t bidir) {
    return pt_dshot_encode(cmd, 0u, bidir);
}

static void check_out_finite(const pt_out* o) {
    int ok = 1;
    for (uint32_t i = 0; i < PT_MAX_MOTORS; i++) {
        if (!is_finite_f(o->rpm[i]) || !is_finite_f(o->erpm[i]) ||
            !is_finite_f(o->thrust_n[i]) || !is_finite_f(o->prop_torque_nm[i]) ||
            !is_finite_f(o->motor_torque_nm[i]) || !is_finite_f(o->current_a[i]) ||
            !is_finite_f(o->duty[i]) || !is_finite_f(o->motor_temp_c[i]) ||
            !is_finite_f(o->esc_temp_c[i])) ok = 0;
    }
    if (!is_finite_f(o->vbat_v) || !is_finite_f(o->ibat_a) || !is_finite_f(o->power_w) ||
        !is_finite_f(o->soc) || !is_finite_f(o->cell_v_min)) ok = 0;
    for (int k = 0; k < 3; k++) if (!is_finite_f(o->gyro_torque_nm[k])) ok = 0;
    if (!is_finite_f(o->yaw_torque_nm)) ok = 0;
    CHECK(ok, "pt_out all finite (no NaN)");
}

static uint64_t run_world_world(pt_desc* d, int with_nan) {
    pt_world* w = pt_create(d, NULL);
    CHECK(w != NULL, "pt_create non-null");
    if (!w) return 0u;
    pt_in in;
    memset(&in, 0, sizeof(in));
    in.esc_enable = 1u;
    in.rho_kg_m3 = 1.225f;
    in.ambient_c = 25.0f;
    in.dshot_valid = 0x0Fu;
    pt_out out;
    /* arming: 0 tроттл 300+ мс */
    uint16_t fzero = thr_frame(0u, 1u);
    int arm_ticks = (int)(0.31f * PT_STEP_HZ);
    for (int k = 0; k < arm_ticks; k++) {
        for (int i = 0; i < 4; i++) in.dshot[i] = fzero;
        pt_step(w, &in, &out);
    }
    CHECK((out.flags & PT_OUT_FLAG_ARMED) != 0u, "world armed after 300ms zero");
    /* газ ~72% */
    uint16_t fgas = thr_frame(1500u, 1u);
    int run_ticks = (int)(0.5f * PT_STEP_HZ);
    for (int k = 0; k < run_ticks; k++) {
        for (int i = 0; i < 4; i++) in.dshot[i] = fgas;
        if (with_nan && k == 10) {
            in.v_ax_m_s[0] = mt_bits_f32(0x7FC00000u);
            in.rho_kg_m3 = mt_bits_f32(0x7FC00000u);
        }
        pt_step(w, &in, &out);
    }
    check_out_finite(&out);
    CHECK(out.rpm[0] > 1000.0f, "world motor spins up (rpm>1000)");
    CHECK(out.thrust_n[0] > 0.2f, "world thrust positive");
    if (with_nan) {
        CHECK(out.err_count > 0u, "NaN input counted in err_count");
        CHECK((out.flags & PT_OUT_FLAG_CLAMPED) != 0u, "NaN input sets CLAMPED");
    }
    /* pt_hash стабильность + get_out */
    uint64_t h1 = pt_hash(w);
    uint64_t h2 = pt_hash(w);
    CHECK(h1 == h2 && h1 != 0u, "pt_hash stable and nonzero");
    pt_out snap;
    pt_get_out(w, &snap);
    CHECK(memcmp(&snap, &out, sizeof(snap)) == 0, "pt_get_out equals last out");
    /* hash меняется после шага */
    for (int i = 0; i < 4; i++) in.dshot[i] = fgas;
    pt_step(w, &in, &out);
    uint64_t h3 = pt_hash(w);
    CHECK(h3 != h1, "pt_hash changes after step");
    pt_destroy(w);
    return h1;
}

static void test_world(void) {
    pt_desc d;
    make_desc(&d, 4u);

    pt_world* w = pt_create(&d, NULL);
    CHECK(w != NULL, "pt_create valid");
    if (!w) return;
    /* zero-throttle run: 10000 тиков — всё в покое */
    pt_in in;
    memset(&in, 0, sizeof(in));
    in.esc_enable = 1u;
    in.dshot_valid = 0x0Fu;
    pt_out out;
    uint16_t fzero = thr_frame(0u, 1u);
    for (int i = 0; i < 4; i++) in.dshot[i] = fzero;
    for (int k = 0; k < 10000; k++) pt_step(w, &in, &out);
    check_out_finite(&out);
    CHECK(f_abs(out.rpm[0]) < 1.0f && f_abs(out.ibat_a) < 2.0f, "I-10 zero throttle stays idle");
    uint64_t hz1 = pt_hash(w);
    pt_reset(w, &d, 123u);
    for (int k = 0; k < 10000; k++) pt_step(w, &in, &out);
    uint64_t hz2 = pt_hash(w);
    CHECK(hz1 == hz2, "determinism: same inputs -> same hash");
    pt_destroy(w);

    /* короткий полётный прогон + NaN */
    uint64_t h_a = run_world_world(&d, 0);
    uint64_t h_b = run_world_world(&d, 0);
    CHECK(h_a == h_b, "determinism: two worlds same hash");
    (void)run_world_world(&d, 1);

    /* esc_enable=0 -> disarmed */
    pt_world* w2 = pt_create(&d, NULL);
    if (w2) {
        memset(&in, 0, sizeof(in));
        in.esc_enable = 0u;
        in.dshot_valid = 0x0Fu;
        for (int i = 0; i < 4; i++) in.dshot[i] = thr_frame(1500u, 1u);
        for (int k = 0; k < 1000; k++) pt_step(w2, &in, &out);
        CHECK((out.flags & PT_OUT_FLAG_ARMED) == 0u, "esc_enable=0 stays disarmed");
        CHECK(f_abs(out.duty[0]) < 1e-6f, "esc_enable=0 duty 0");
        pt_destroy(w2);
    }
    printf("world: ok\n");
}

static void test_benchmark(void) {
    pt_desc d;
    make_desc(&d, 4u);
    pt_world* w = pt_create(&d, NULL);
    if (!w) { CHECK(0, "bench world create"); return; }
    pt_in in;
    memset(&in, 0, sizeof(in));
    in.esc_enable = 1u;
    in.rho_kg_m3 = 1.225f;
    in.ambient_c = 25.0f;
    in.dshot_valid = 0x0Fu;
    pt_out out;
    uint16_t fzero = thr_frame(0u, 1u);
    for (int i = 0; i < 4; i++) in.dshot[i] = fzero;
    int arm_ticks = (int)(0.31f * PT_STEP_HZ);
    for (int k = 0; k < arm_ticks; k++) pt_step(w, &in, &out);
    uint16_t fgas = thr_frame(1800u, 1u);
    for (int i = 0; i < 4; i++) in.dshot[i] = fgas;
    /* прогрев до установившегося */
    for (int k = 0; k < 4000; k++) pt_step(w, &in, &out);

    const int N = 100000;
    clock_t t0 = clock();
    for (int k = 0; k < N; k++) {
        pt_step(w, &in, &out);
    }
    clock_t t1 = clock();
    double sec = (double)(t1 - t0) / (double)CLOCKS_PER_SEC;
    double us_per_tick = sec * 1.0e6 / (double)N;
    printf("BENCH pt_step: %d ticks in %.4f s -> %.3f us/tick (approx)\n",
           N, sec, us_per_tick);
    printf("  final: vbat=%.2f V ibat=%.1f A rpm=%.0f thrust=%.2f N "
           "duty=%.3f state=%u cur=%.1f\n",
           (double)out.vbat_v, (double)out.ibat_a, (double)out.rpm[0],
           (double)out.thrust_n[0], (double)out.duty[0],
           (unsigned)out.esc_state[0], (double)out.current_a[0]);
    {
        const char* emu = getenv("MT_EMULATED");
        if (emu && emu[0] != '\0' && emu[0] != '0') {
            printf("  budget check skipped under emulation (MT_EMULATED)\n");
        } else {
            CHECK(us_per_tick <= 10.0, "budget <= 10 us/tick");
        }
    }
    check_out_finite(&out);
    pt_destroy(w);
}

int main(void) {
    mt_fp_env_init();
    printf("== core_powertrain tests ==\n");
    test_codecs();
    test_battery();
    test_motor_prop();
    test_validate();
    test_world();
    test_benchmark();
    printf("== checks=%d fails=%d ==\n", checks, fails);
    if (fails == 0) printf("ALL TESTS PASSED\n");
    return fails ? 1 : 0;
}
