/* SPDX-License-Identifier: MIT */
/* test_fc_sitl_bf_imu_noise.c — тесты полной детерминированной модели
 * шума/вибраций IMU desktop-бэкенда Betaflight 4.5.1 (T-015, imu_model.md).
 *
 * Проверяется:
 *  (а) FC_GYRO_IDEAL — нулевой шум даже при FC_IMU_INTERNAL и ненулевых
 *      параметрах; нулевые параметры INTERNAL → нулевой шум; FC_IMU_EXTERNAL —
 *      значения fc_sensors как есть (только квантование/насыщение);
 *  (б) INTERNAL с параметрами: ненулевой конечный шум, ARW RMS в разумном
 *      диапазоне, broadband растёт с параметром, accel noise/bias/scale;
 *  (в) OU bias instability ограничен и меняется; температурный дрейф влияет
 *      по знаку (cfg.imu.temperature_c и sensor temperature при VALID_TEMP);
 *  (г) вибрации: при motor_cmd>0 появляются гармоники; резонанс рамы меняет
 *      отклик при frame_coupling>0; motor off → вибраций нет; accel_vibration;
 *  (д) детерминизм 2× прогона (одинаковый fc_state_hash и identical registers),
 *      разные seed → разные значения; RNG-состояние входит в хеш;
 *  (е) нет NaN/выхода за FSR-насыщение, флаг FC_STATUS_GYRO_OVERFLOW;
 *  (ж) 0 аллокаций в тике;
 *  (з) AAF (biquad 2-го порядка) и UI-фильтр (1-й порядок) реально включены
 *      при ненулевых aaf_cutoff_hz / ui_filter_bw;
 *  (и) калиброванный маппинг FRD (0,0,-g) → сенсорный +g по настраиваемым signs.
 */
#include "mt_api/fc_sitl.h"
#include "bf_host.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails = 0;
static int checks = 0;

#define CHECK(cond, msg)                                                       \
    do {                                                                       \
        checks++;                                                              \
        if (!(cond)) {                                                         \
            printf("FAIL: %s (%s:%d)\n", msg, __FILE__, __LINE__);             \
            fails++;                                                           \
        }                                                                      \
    } while (0)

#define G_CONST 9.80665f

static fc_config make_cfg(uint8_t model, uint8_t imu_mode) {
    fc_config c;
    memset(&c, 0, sizeof(c));
    c.struct_size = (uint32_t)sizeof(c);
    c.abi_version = FC_SITL_ABI_VERSION;
    c.master_seed = 12345u;
    c.profile = (uint8_t)FC_PROFILE_HIGH;
    c.gyro_model = model;
    c.imu_mode = imu_mode;
    c.loop_rate_hz = (uint16_t)FC_LOOP_8K;
    c.imu.odr_hz = 8000u;
    c.imu.gyro_fsr_dps = 2000.0f;
    c.imu.accel_fsr_g = 16.0f;
    c.imu.temperature_c = 25.0f;
    c.osd.mode = (uint8_t)FC_OSD_MODE_NONE;
    c.osd.cols = (uint8_t)FC_OSD_COLS;
    c.osd.rows = (uint8_t)FC_OSD_ROWS;
    c.osd.framerate_hz = 12u;
    c.rx.proto = (uint8_t)FC_RX_CRSF;
    c.rx.channel_count = 16u;
    c.board.cell_count = 6u;
    c.board.motor_pole_pairs = 7u;
    c.board.gyro_spi_bus = 1u;
    c.board.flash_size_mb = 16u;
    for (int i = 0; i < 3; i++) {
        c.board.sensor_sign_gyro[i] = 1.0f;
        c.board.sensor_sign_acc[i] = 1.0f;
    }
    return c;
}

static fc_rc_input make_rc(void) {
    fc_rc_input r;
    memset(&r, 0, sizeof(r));
    for (int i = 0; i < 16; i++) r.rc_us[i] = 1500u;
    r.rc_us[2] = 1000u;
    r.rc_us[4] = 1000u;
    r.channel_count = 16u;
    return r;
}

static fc_sensors make_sensors(uint64_t tick) {
    fc_sensors s;
    memset(&s, 0, sizeof(s));
    s.tick = tick;
    s.accel_m_s2.z = G_CONST;
    s.vbat_v = 22.2f;
    s.ibat_a = 5.0f;
    s.valid_mask = FC_SENSOR_VALID_GYRO | FC_SENSOR_VALID_ACCEL |
                   FC_SENSOR_VALID_VBAT | FC_SENSOR_VALID_IBAT;
    return s;
}

static int16_t be16(const uint8_t* p) {
    return (int16_t)(((uint16_t)p[0] << 8) | (uint16_t)p[1]);
}

static int16_t le16(const uint8_t* p) {
    return (int16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static void read_counts(const fc_ctx* c, uint8_t model, int16_t g[3], int16_t a[3]) {
    (void)c;
    const int bmi = (model == (uint8_t)FC_GYRO_BMI270);
    uint8_t gb[6] = { 0 }, ab[6] = { 0 };
    (void)bf_host_vspi_read_burst(bmi ? 0x12u : 0x25u, gb, 6);
    (void)bf_host_vspi_read_burst(bmi ? 0x0Cu : 0x1Fu, ab, 6);
    for (int i = 0; i < 3; i++) {
        g[i] = bmi ? le16(&gb[i * 2]) : be16(&gb[i * 2]);
        a[i] = bmi ? le16(&ab[i * 2]) : be16(&ab[i * 2]);
    }
}

/* Параметры полного шумового сценария (ICM42688P/BMI270 датащитные значения). */
static void set_full_noise(fc_config* c) {
    c->imu.gyro_arw_dps_sqrthz = 0.0028f;
    c->imu.gyro_bias_instability_dps = 0.01f;
    c->imu.gyro_bias_tau_s = 300.0f;
    c->imu.gyro_bias0_dps = 0.05f;
    c->imu.gyro_scale_error_ppm = 500.0f;
    c->imu.gyro_misalignment_mrad = 1.0f;
    c->imu.accel_noise_density_mps2_sqrthz = 0.0007f;
    c->imu.accel_bias_mps2 = 0.02f;
    c->imu.accel_scale_error_ppm = 300.0f;
    c->imu.temperature_c = 27.0f;
    c->imu.temp_coeff_dps_per_c = 0.002f;
    c->imu.aaf_cutoff_hz = 258u;
    c->imu.ui_filter_bw = 15u;
    c->imu.quantize = 1u;
    c->imu.clamp_enable = 1u;
    for (int m = 0; m < 4; m++) {
        c->vib.motor_harmonic_dps[m][0] = 1.5f;
        c->vib.motor_harmonic_dps[m][1] = 0.8f;
        c->vib.motor_harmonic_dps[m][2] = 2.0f;
        c->vib.blade_count[m] = 3.0f;
        c->vib.imbalance[m] = 0.2f;
    }
    c->vib.frame_resonance_hz[0] = 120.0f;
    c->vib.frame_resonance_hz[1] = 175.0f;
    c->vib.frame_resonance_hz[2] = 240.0f;
    c->vib.frame_q[0] = 10.0f;
    c->vib.frame_q[1] = 10.0f;
    c->vib.frame_q[2] = 10.0f;
    c->vib.frame_coupling_dps = 0.5f;
    c->vib.broadband_dps = 0.15f;
    c->vib.accel_vibration_mps2 = 1.5f;
    c->vib.rotor_min_hz = 100.0f;
    c->vib.rotor_max_hz = 400.0f;
}

typedef struct {
    uint64_t hash;
    uint64_t digest;
    uint32_t overflow_flag;
    double g_rms[3];
    double g_mean[3];
    double a_rms[3];
    double a_mean[3];
    int16_t g_min[3], g_max[3];
    int16_t a_min[3], a_max[3];
    int16_t g_last[3], a_last[3];
    int nan_seen;
} run_stats;

static uint64_t fnv_u64(uint64_t h, uint64_t v) {
    for (int i = 0; i < 8; i++) {
        h ^= (v >> (8 * i)) & 0xFFu;
        h *= 1099511628211ULL;
    }
    return h;
}

/* Прогон N тиков с постоянной командой моторов; сбор статистики по counts. */
static int run_stats_case(const fc_config* cfg, uint64_t n_ticks, float motor_cmd,
                          run_stats* out) {
    memset(out, 0, sizeof(*out));
    const uint8_t model = cfg->gyro_model;
    fc_ctx* c = fc_create(cfg, NULL);
    if (!c) return 0;
    fc_rc_input rc = make_rc();
    fc_set_rc(c, &rc);
    fc_outputs o;
    memset(&o, 0, sizeof(o));
    double sum[3] = { 0.0, 0.0, 0.0 };
    double sq[3] = { 0.0, 0.0, 0.0 };
    double asum[3] = { 0.0, 0.0, 0.0 };
    double asq[3] = { 0.0, 0.0, 0.0 };
    for (int i = 0; i < 3; i++) {
        out->g_min[i] = 32767;
        out->g_max[i] = -32768;
        out->a_min[i] = 32767;
        out->a_max[i] = -32768;
    }
    uint64_t digest = 1469598103934665603ULL;
    for (uint64_t t = 0; t < n_ticks; t++) {
        fc_sensors s = make_sensors(t);
        for (int i = 0; i < 4; i++) s.motor_cmd[i] = motor_cmd;
        fc_step(c, &s, &o);
        int16_t g[3], a[3];
        read_counts(c, model, g, a);
        for (int i = 0; i < 3; i++) {
            if (g[i] < out->g_min[i]) out->g_min[i] = g[i];
            if (g[i] > out->g_max[i]) out->g_max[i] = g[i];
            if (a[i] < out->a_min[i]) out->a_min[i] = a[i];
            if (a[i] > out->a_max[i]) out->a_max[i] = a[i];
            sum[i] += (double)g[i];
            sq[i] += (double)g[i] * (double)g[i];
            asum[i] += (double)a[i];
            asq[i] += (double)a[i] * (double)a[i];
            out->g_last[i] = g[i];
            out->a_last[i] = a[i];
        }
        digest = fnv_u64(digest, (uint64_t)(uint16_t)g[0]);
        digest = fnv_u64(digest, (uint64_t)(uint16_t)g[1]);
        digest = fnv_u64(digest, (uint64_t)(uint16_t)g[2]);
        digest = fnv_u64(digest, (uint64_t)(uint16_t)a[0]);
        digest = fnv_u64(digest, (uint64_t)(uint16_t)a[1]);
        digest = fnv_u64(digest, (uint64_t)(uint16_t)a[2]);
        if (!isfinite(o.motor_cmd[0]) || !isfinite(o.motor_cmd[1]) ||
            !isfinite(o.motor_cmd[2]) || !isfinite(o.motor_cmd[3])) {
            out->nan_seen = 1;
        }
    }
    const double inv = 1.0 / (double)n_ticks;
    for (int i = 0; i < 3; i++) {
        const double m = sum[i] * inv;
        const double am = asum[i] * inv;
        out->g_mean[i] = m;
        out->a_mean[i] = am;
        double var = sq[i] * inv - m * m;
        double avar = asq[i] * inv - am * am;
        out->g_rms[i] = sqrt(var > 0.0 ? var : 0.0);
        out->a_rms[i] = sqrt(avar > 0.0 ? avar : 0.0);
    }
    out->hash = fc_state_hash(c);
    out->digest = digest;
    out->overflow_flag = (o.status_flags & FC_STATUS_GYRO_OVERFLOW) ? 1u : 0u;
    fc_destroy(c);
    return 1;
}

/* --------------------------------------------------------------------- */
/* (а) Режимы: IDEAL / нулевые параметры / EXTERNAL                       */
/* --------------------------------------------------------------------- */

static void test_modes(void) {
    printf("-- (a) режимы IDEAL / нулевые параметры / EXTERNAL --\n");
    /* IDEAL при IMU_INTERNAL и ненулевых параметрах → строго без шума. */
    fc_config cfg = make_cfg((uint8_t)FC_GYRO_IDEAL, (uint8_t)FC_IMU_INTERNAL);
    set_full_noise(&cfg);
    run_stats r1, r2;
    CHECK(run_stats_case(&cfg, 400u, 0.7f, &r1), "IDEAL run create");
    CHECK(run_stats_case(&cfg, 400u, 0.7f, &r2), "IDEAL run 2 create");
    int ideal_gyro_zero = 1, ideal_acc_exact = 1;
    for (int i = 0; i < 3; i++) {
        if (r1.g_min[i] != 0 || r1.g_max[i] != 0) ideal_gyro_zero = 0;
    }
    if (r1.a_min[0] != 0 || r1.a_max[0] != 0 ||
        r1.a_min[1] != 0 || r1.a_max[1] != 0 ||
        r1.a_min[2] != 2048 || r1.a_max[2] != 2048) {
        ideal_acc_exact = 0;
    }
    CHECK(ideal_gyro_zero, "IDEAL: gyro registers strictly zero (no noise)");
    CHECK(ideal_acc_exact, "IDEAL: accel registers exact (0,0,+2048)");
    CHECK(r1.hash != 0u && r1.hash == r2.hash, "IDEAL: deterministic hash");

    /* INTERNAL с нулевыми параметрами cfg->imu/vib → нулевой шум. */
    cfg = make_cfg((uint8_t)FC_GYRO_ICM42688P, (uint8_t)FC_IMU_INTERNAL);
    CHECK(run_stats_case(&cfg, 300u, 0.0f, &r1), "zero-params INTERNAL run");
    int zero_ok = 1;
    for (int i = 0; i < 3; i++) {
        if (r1.g_min[i] != 0 || r1.g_max[i] != 0) zero_ok = 0;
    }
    if (r1.a_min[0] != 0 || r1.a_max[0] != 0 ||
        r1.a_min[1] != 0 || r1.a_max[1] != 0 ||
        r1.a_min[2] != 2048 || r1.a_max[2] != 2048) {
        zero_ok = 0;
    }
    CHECK(zero_ok, "INTERNAL zero params -> zero noise (exact counts)");

    /* FC_IMU_EXTERNAL: значения из fc_sensors как есть (только квантование/насыщение). */
    cfg = make_cfg((uint8_t)FC_GYRO_ICM42688P, (uint8_t)FC_IMU_EXTERNAL);
    set_full_noise(&cfg);
    cfg.imu.quantize = 0u;
    fc_ctx* c = fc_create(&cfg, NULL);
    CHECK(c != NULL, "EXTERNAL create");
    if (c) {
        fc_rc_input rc = make_rc();
        fc_set_rc(c, &rc);
        fc_outputs o;
        memset(&o, 0, sizeof(o));
        const float gx = 0.5f, gy = -0.25f, gz = 1.0f;
        const float ax = 1.0f, ay = 2.0f, az = 3.0f;
        int exact_ok = 1;
        for (uint64_t t = 0; t < 50u; t++) {
            fc_sensors s = make_sensors(t);
            s.gyro_rad_s.x = gx;
            s.gyro_rad_s.y = gy;
            s.gyro_rad_s.z = gz;
            s.accel_m_s2.x = ax;
            s.accel_m_s2.y = ay;
            s.accel_m_s2.z = az;
            for (int i = 0; i < 4; i++) s.motor_cmd[i] = 0.7f;
            fc_step(c, &s, &o);
            int16_t g[3], a[3];
            read_counts(c, (uint8_t)FC_GYRO_ICM42688P, g, a);
            const double exp_g[3] = {
                (double)gx * 57.29577951308232 / (2000.0 / 32768.0),
                (double)gy * 57.29577951308232 / (2000.0 / 32768.0),
                (double)gz * 57.29577951308232 / (2000.0 / 32768.0)
            };
            const double exp_a[3] = {
                (double)ax / (16.0 * 9.80665 / 32768.0),
                (double)ay / (16.0 * 9.80665 / 32768.0),
                (double)az / (16.0 * 9.80665 / 32768.0)
            };
            for (int i = 0; i < 3; i++) {
                if (fabs((double)g[i] - exp_g[i]) > 1.5) exact_ok = 0;
                if (fabs((double)a[i] - exp_a[i]) > 1.5) exact_ok = 0;
            }
        }
        CHECK(exact_ok, "EXTERNAL: values as-is (only quantization/clamp)");
        fc_destroy(c);
    }
}

/* --------------------------------------------------------------------- */
/* (б) Статистика шума: ARW / broadband / accel                           */
/* --------------------------------------------------------------------- */

static void test_noise_statistics(void) {
    printf("-- (b) ARW / broadband / accel noise+bias+scale --\n");
    const double lsb_dps = 2000.0 / 32768.0;

    /* ARW: σ_sample = N_d * sqrt(ODR/2) = 0.0028 * sqrt(4000) ≈ 0.177 dps. */
    fc_config cfg = make_cfg((uint8_t)FC_GYRO_ICM42688P, (uint8_t)FC_IMU_INTERNAL);
    cfg.imu.gyro_arw_dps_sqrthz = 0.0028f;
    cfg.imu.quantize = 1u;
    cfg.imu.clamp_enable = 1u;
    run_stats st;
    CHECK(run_stats_case(&cfg, 4000u, 0.0f, &st), "ARW run");
    const double arw_rms_dps = st.g_rms[0] * lsb_dps;
    printf("   ARW rms=%.4f dps (expected ~0.177), mean=%.5f, hash=%016llx\n",
           arw_rms_dps, st.g_mean[0] * lsb_dps, (unsigned long long)st.hash);
    CHECK(arw_rms_dps > 0.08 && arw_rms_dps < 0.35,
          "ARW RMS in reasonable range around N_d*sqrt(ODR/2)");
    CHECK(fabs(st.g_mean[0] * lsb_dps) < 0.06, "ARW zero mean (|mean| small)");
    CHECK(st.g_max[0] > 0 && st.g_min[0] < 0, "ARW produces signed noise");
    CHECK(st.g_rms[1] > 0.5 && st.g_rms[2] > 0.5, "ARW present on all axes");
    CHECK(st.overflow_flag == 0u, "ARW: no gyro overflow flag");
    CHECK(st.nan_seen == 0, "ARW: outputs finite");

    /* Broadband: σ растёт с параметром (0.12 → 0.6 dps). */
    fc_config lo = make_cfg((uint8_t)FC_GYRO_ICM42688P, (uint8_t)FC_IMU_INTERNAL);
    lo.vib.broadband_dps = 0.12f;
    lo.imu.quantize = 1u;
    fc_config hi = lo;
    hi.vib.broadband_dps = 0.6f;
    run_stats sl, sh;
    CHECK(run_stats_case(&lo, 2000u, 0.0f, &sl), "broadband low run");
    CHECK(run_stats_case(&hi, 2000u, 0.0f, &sh), "broadband high run");
    printf("   broadband rms counts: low=%.2f high=%.2f (ratio %.2f)\n",
           sl.g_rms[0], sh.g_rms[0], sl.g_rms[0] > 0.0 ? sh.g_rms[0] / sl.g_rms[0] : 0.0);
    CHECK(sl.g_rms[1] > 0.5, "broadband low nonzero");
    CHECK(sh.g_rms[1] > sl.g_rms[1] * 2.0, "broadband RMS grows with parameter");
    CHECK(sh.g_max[0] > sl.g_max[0], "broadband amplitude grows with parameter");

    /* Accel: noise density 70 µg/√Hz → σ ≈ 0.0434 m/s² ≈ 9.1 LSB. */
    fc_config ac = make_cfg((uint8_t)FC_GYRO_ICM42688P, (uint8_t)FC_IMU_INTERNAL);
    ac.imu.accel_noise_density_mps2_sqrthz = 0.0007f;
    run_stats sa;
    CHECK(run_stats_case(&ac, 4000u, 0.0f, &sa), "accel noise run");
    printf("   accel noise rms=%.2f counts (expected ~9.1)\n", sa.a_rms[0]);
    CHECK(sa.a_rms[0] > 3.0 && sa.a_rms[0] < 20.0,
          "accel noise RMS reasonable");
    CHECK(sa.a_rms[2] > 3.0, "accel noise present on Z");
    CHECK(fabs(sa.a_mean[2] - 2048.0) < 30.0, "accel rest Z mean ~+2048");

    /* Accel bias и scale error. */
    fc_config ab = make_cfg((uint8_t)FC_GYRO_ICM42688P, (uint8_t)FC_IMU_INTERNAL);
    ab.imu.accel_bias_mps2 = 0.5f;
    ab.imu.accel_scale_error_ppm = 100000.0f; /* +10% */
    run_stats sb;
    CHECK(run_stats_case(&ab, 50u, 0.0f, &sb), "accel bias/scale run");
    /* x = 0.5*1.1 = 0.55 m/s², z = (9.80665+0.5)*1.1 = 11.337 m/s² */
    const double exp_ax = 0.55 / (16.0 * 9.80665 / 32768.0);
    const double exp_az = (9.80665 + 0.5) * 1.1 / (16.0 * 9.80665 / 32768.0);
    printf("   accel bias/scale: x=%.1f (exp %.1f), z=%.1f (exp %.1f)\n",
           (double)sb.a_last[0], exp_ax, (double)sb.a_last[2], exp_az);
    CHECK(fabs((double)sb.a_last[0] - exp_ax) <= 3.0, "accel bias+scale x counts");
    CHECK(fabs((double)sb.a_last[2] - exp_az) <= 5.0, "accel bias+scale z counts");

    /* Gyro scale error и misalignment: ненулевая матрица меняет оси. */
    fc_config gm = make_cfg((uint8_t)FC_GYRO_ICM42688P, (uint8_t)FC_IMU_INTERNAL);
    gm.imu.gyro_scale_error_ppm = 50000.0f; /* +5% */
    run_stats sg;
    CHECK(run_stats_case(&gm, 20u, 0.0f, &sg), "gyro scale run (zero input)");
    /* Проверка scale на ненулевой вход: отдельный короткий прогон. */
    gm.board.sensor_sign_gyro[0] = 1.0f;
    {
        fc_ctx* c = fc_create(&gm, NULL);
        if (c) {
            fc_rc_input rc = make_rc();
            fc_set_rc(c, &rc);
            fc_outputs o;
            memset(&o, 0, sizeof(o));
            fc_sensors s = make_sensors(0u);
            s.gyro_rad_s.x = 1.0f;
            fc_step(c, &s, &o);
            int16_t g[3], a[3];
            read_counts(c, (uint8_t)FC_GYRO_ICM42688P, g, a);
            const double exp_counts = 1.05 * 57.29577951308232 / lsb_dps;
            printf("   gyro scale +5%%: x=%d (exp %.1f)\n", (int)g[0], exp_counts);
            CHECK(fabs((double)g[0] - exp_counts) <= 3.0, "gyro scale error ppm applied");
            fc_destroy(c);
        }
    }
    fc_config mis = make_cfg((uint8_t)FC_GYRO_ICM42688P, (uint8_t)FC_IMU_INTERNAL);
    mis.imu.gyro_misalignment_mrad = 5.0f;
    {
        fc_ctx* c = fc_create(&mis, NULL);
        if (c) {
            fc_rc_input rc = make_rc();
            fc_set_rc(c, &rc);
            fc_outputs o;
            memset(&o, 0, sizeof(o));
            int cross_seen = 0;
            for (uint64_t t = 0; t < 10u; t++) {
                fc_sensors s = make_sensors(t);
                s.gyro_rad_s.x = 1.0f;
                fc_step(c, &s, &o);
                int16_t g[3], a[3];
                read_counts(c, (uint8_t)FC_GYRO_ICM42688P, g, a);
                if (g[1] != 0 || g[2] != 0) cross_seen = 1;
            }
            CHECK(cross_seen, "gyro misalignment produces cross-axis coupling");
            fc_destroy(c);
        }
    }
}

/* --------------------------------------------------------------------- */
/* (в) OU bias instability и температурный дрейф                          */
/* --------------------------------------------------------------------- */

static void test_bias_and_temp(void) {
    printf("-- (c) OU bias instability / temperature drift --\n");
    const double lsb_dps = 2000.0 / 32768.0;

    fc_config cfg = make_cfg((uint8_t)FC_GYRO_ICM42688P, (uint8_t)FC_IMU_INTERNAL);
    cfg.imu.gyro_bias_instability_dps = 0.5f;
    cfg.imu.gyro_bias_tau_s = 10.0f;
    run_stats st;
    CHECK(run_stats_case(&cfg, 8000u, 0.0f, &st), "OU run");
    printf("   OU: min=%d max=%d counts (σ_BI=0.5 dps ≈ 8.2 LSB)\n",
           (int)st.g_min[0], (int)st.g_max[0]);
    CHECK(st.g_min[0] != st.g_max[0], "OU bias varies over time");
    CHECK(st.g_max[0] > 0 || st.g_min[0] < 0, "OU bias nonzero");
    /* Ограниченность: |bias| << 10 dps (20σ стационарного OU). */
    CHECK(abs((int)st.g_max[0]) < 170 && abs((int)st.g_min[0]) < 170,
          "OU bias bounded (|bias| < 10 dps)");
    CHECK((int)st.g_max[0] - (int)st.g_min[0] < 200,
          "OU bias peak-to-peak bounded");

    /* Temperature drift: +0.02 dps/°C * ΔT. */
    fc_config th = make_cfg((uint8_t)FC_GYRO_ICM42688P, (uint8_t)FC_IMU_INTERNAL);
    th.imu.temp_coeff_dps_per_c = 0.02f;
    th.imu.temperature_c = 35.0f; /* +10°C → +0.2 dps ≈ +3.28 LSB */
    fc_config tc = th;
    tc.imu.temperature_c = 15.0f; /* -10°C → -0.2 dps */
    run_stats sh, sc;
    CHECK(run_stats_case(&th, 20u, 0.0f, &sh), "temp hot run");
    CHECK(run_stats_case(&tc, 20u, 0.0f, &sc), "temp cold run");
    printf("   temp drift: hot=%d cold=%d counts\n",
           (int)sh.g_last[0], (int)sc.g_last[0]);
    CHECK(sh.g_last[0] > 1, "hot (+10°C) produces positive bias");
    CHECK(sc.g_last[0] < -1, "cold (-10°C) produces negative bias");
    CHECK(abs((int)(sh.g_last[0] + sc.g_last[0])) <= 2,
          "temp drift symmetric around 25°C");
    CHECK(abs(sh.g_last[0]) >= 2, "temp drift magnitude matches coeff*ΔT");

    /* Динамическая температура датчика (VALID_TEMP) имеет приоритет над cfg. */
    fc_ctx* c = fc_create(&th, NULL);
    CHECK(c != NULL, "sensor temp ctx");
    if (c) {
        fc_rc_input rc = make_rc();
        fc_set_rc(c, &rc);
        fc_outputs o;
        memset(&o, 0, sizeof(o));
        fc_sensors s = make_sensors(0u);
        s.temperature_c = 45.0f; /* +20°C → +0.4 dps ≈ +6.55 LSB */
        s.valid_mask |= FC_SENSOR_VALID_TEMP;
        fc_step(c, &s, &o);
        int16_t g[3], a[3];
        read_counts(c, (uint8_t)FC_GYRO_ICM42688P, g, a);
        printf("   sensor temp 45°C: x=%d counts (expected ~+6.5)\n", (int)g[0]);
        CHECK(g[0] > 4, "VALID_TEMP sensor temperature drives bias");
        CHECK(g[0] > sh.g_last[0], "sensor temp 45°C > cfg temp 35°C bias");
        (void)lsb_dps;
        fc_destroy(c);
    }
}

/* --------------------------------------------------------------------- */
/* (г) Вибрации моторов, резонанс рамы, accel vibration                   */
/* --------------------------------------------------------------------- */

static void test_vibrations(void) {
    printf("-- (g) motor harmonics / frame resonance / accel vibration --\n");
    fc_config cfg = make_cfg((uint8_t)FC_GYRO_ICM42688P, (uint8_t)FC_IMU_INTERNAL);
    for (int m = 0; m < 4; m++) {
        cfg.vib.motor_harmonic_dps[m][0] = 2.0f;
        cfg.vib.motor_harmonic_dps[m][1] = 1.0f;
        cfg.vib.motor_harmonic_dps[m][2] = 1.5f;
        cfg.vib.blade_count[m] = 3.0f;
        cfg.vib.imbalance[m] = 0.2f;
    }
    cfg.vib.rotor_min_hz = 100.0f;
    cfg.vib.rotor_max_hz = 400.0f;
    cfg.imu.clamp_enable = 1u;

    run_stats off, on;
    CHECK(run_stats_case(&cfg, 2000u, 0.0f, &off), "motor off run");
    CHECK(run_stats_case(&cfg, 2000u, 0.5f, &on), "motor on run");
    printf("   vibration: off rms=%.2f on rms=%.2f counts (max %d)\n",
           off.g_rms[0], on.g_rms[0], (int)on.g_max[0]);
    int off_zero = 1;
    for (int i = 0; i < 3; i++) {
        if (off.g_min[i] != 0 || off.g_max[i] != 0) off_zero = 0;
    }
    CHECK(off_zero, "motor_cmd=0 -> no vibration (gyro registers zero)");
    CHECK(on.g_rms[1] > 3.0, "motor_cmd>0 -> nonzero harmonic vibration");
    CHECK(on.g_min[0] != on.g_max[0], "motor vibration varies over time");
    CHECK(on.g_mean[0] > -50.0 && on.g_mean[0] < 50.0,
          "harmonic vibration zero-mean-ish");
    CHECK(on.hash != off.hash, "vibration affects state hash");
    CHECK(on.overflow_flag == 0u, "vibration: no overflow at realistic amplitudes");

    /* Резонанс рамы: f = rotor_min + cmd*(max-min) = 250 Гц при cmd=0.5. */
    fc_config res = cfg;
    res.vib.rotor_min_hz = 200.0f;
    res.vib.rotor_max_hz = 300.0f;
    fc_config base = res;
    base.vib.frame_coupling_dps = 0.0f;
    res.vib.frame_resonance_hz[0] = 250.0f;
    res.vib.frame_q[0] = 10.0f;
    res.vib.frame_resonance_hz[1] = 0.0f;
    res.vib.frame_resonance_hz[2] = 0.0f;
    res.vib.frame_coupling_dps = 2.0f;
    base.vib.frame_resonance_hz[0] = 250.0f;
    base.vib.frame_q[0] = 10.0f;
    base.vib.frame_resonance_hz[1] = 0.0f;
    base.vib.frame_resonance_hz[2] = 0.0f;
    run_stats sbase, sres, sres_off;
    CHECK(run_stats_case(&base, 2000u, 0.5f, &sbase), "resonance base run");
    CHECK(run_stats_case(&res, 2000u, 0.5f, &sres), "resonance on run");
    printf("   resonance 250Hz: base rms=%.2f res rms=%.2f counts\n",
           sbase.g_rms[0], sres.g_rms[0]);
    CHECK(sres.g_rms[0] > sbase.g_rms[0] * 1.02,
          "frame resonance (coupling>0) changes vibration response");
    CHECK(run_stats_case(&res, 500u, 0.0f, &sres_off), "resonance motor off");
    CHECK(sres_off.g_rms[0] == 0.0, "frame resonance has no output with motors off");

    /* Акселерометр: accel_vibration_mps2 от моторов. */
    fc_config av = make_cfg((uint8_t)FC_GYRO_ICM42688P, (uint8_t)FC_IMU_INTERNAL);
    av.vib.accel_vibration_mps2 = 1.5f;
    run_stats av_off, av_on;
    CHECK(run_stats_case(&av, 1000u, 0.0f, &av_off), "accel vib off run");
    CHECK(run_stats_case(&av, 1000u, 0.5f, &av_on), "accel vib on run");
    printf("   accel vibration: off rms=%.2f on rms=%.2f counts\n",
           av_off.a_rms[0], av_on.a_rms[0]);
    CHECK(av_off.a_min[0] == 0 && av_off.a_max[0] == 0,
          "accel vibration off with motor_cmd=0");
    CHECK(av_on.a_rms[0] > 20.0, "accel vibration nonzero with motor_cmd>0");
}

/* --------------------------------------------------------------------- */
/* (д) Детерминизм, seed, RNG-состояние в хеше                            */
/* --------------------------------------------------------------------- */

static void test_determinism_seed(void) {
    printf("-- (d) determinism / seed / RNG state in hash --\n");
    fc_config cfg = make_cfg((uint8_t)FC_GYRO_ICM42688P, (uint8_t)FC_IMU_INTERNAL);
    set_full_noise(&cfg);
    run_stats a1, a2, b;
    CHECK(run_stats_case(&cfg, 500u, 0.6f, &a1), "det run 1");
    CHECK(run_stats_case(&cfg, 500u, 0.6f, &a2), "det run 2");
    CHECK(a1.hash != 0u && a1.hash == a2.hash, "same seed -> same fc_state_hash");
    CHECK(a1.digest == a2.digest, "same seed -> identical register sequence");
    CHECK(memcmp(a1.g_last, a2.g_last, sizeof(a1.g_last)) == 0 &&
          memcmp(a1.a_last, a2.a_last, sizeof(a1.a_last)) == 0,
          "same seed -> identical final registers");

    fc_config seed2 = cfg;
    seed2.master_seed = 987654321u;
    CHECK(run_stats_case(&seed2, 500u, 0.6f, &b), "det seed2 run");
    CHECK(b.hash != a1.hash, "different seed -> different fc_state_hash");
    CHECK(b.digest != a1.digest, "different seed -> different register sequence");

    /* Даже при нулевых параметрах RNG-состояние модели входит в хеш. */
    fc_config z1 = make_cfg((uint8_t)FC_GYRO_ICM42688P, (uint8_t)FC_IMU_INTERNAL);
    fc_config z2 = z1;
    z2.master_seed = 555u;
    run_stats zs1, zs2;
    CHECK(run_stats_case(&z1, 20u, 0.0f, &zs1), "zero seed1 run");
    CHECK(run_stats_case(&z2, 20u, 0.0f, &zs2), "zero seed2 run");
    CHECK(zs1.g_max[0] == 0 && zs2.g_max[0] == 0, "zero params still zero noise");
    CHECK(zs1.hash != zs2.hash, "RNG state (seed) included in fc_state_hash");

    /* BMI270 INTERNAL также детерминирован. */
    fc_config bmi = make_cfg((uint8_t)FC_GYRO_BMI270, (uint8_t)FC_IMU_INTERNAL);
    set_full_noise(&bmi);
    run_stats mb1, mb2;
    CHECK(run_stats_case(&bmi, 300u, 0.6f, &mb1), "BMI det run1");
    CHECK(run_stats_case(&bmi, 300u, 0.6f, &mb2), "BMI det run2");
    CHECK(mb1.hash != 0u && mb1.hash == mb2.hash && mb1.digest == mb2.digest,
          "BMI270 INTERNAL deterministic");
    CHECK(mb1.g_rms[1] > 0.0, "BMI270 INTERNAL produces noise");
}

/* --------------------------------------------------------------------- */
/* (е) Насыщение/NaN                                                      */
/* --------------------------------------------------------------------- */

static void test_saturation_nan(void) {
    printf("-- (e) FSR saturation / overflow flag / NaN --\n");
    fc_config cfg = make_cfg((uint8_t)FC_GYRO_ICM42688P, (uint8_t)FC_IMU_INTERNAL);
    cfg.imu.quantize = 1u;
    cfg.imu.clamp_enable = 1u;
    cfg.imu.gyro_arw_dps_sqrthz = 0.0028f;
    fc_ctx* c = fc_create(&cfg, NULL);
    CHECK(c != NULL, "saturation ctx");
    if (c) {
        fc_rc_input rc = make_rc();
        fc_set_rc(c, &rc);
        fc_outputs o;
        memset(&o, 0, sizeof(o));
        fc_sensors s = make_sensors(0u);
        s.gyro_rad_s.x = 1000.0f;
        s.gyro_rad_s.y = -1000.0f;
        s.accel_m_s2.x = 1000.0f;
        fc_step(c, &s, &o);
        int16_t g[3], a[3];
        read_counts(c, (uint8_t)FC_GYRO_ICM42688P, g, a);
        printf("   saturation: gyro=(%d,%d,%d) acc=(%d,%d,%d) status=0x%x\n",
               (int)g[0], (int)g[1], (int)g[2], (int)a[0], (int)a[1], (int)a[2],
               (unsigned)o.status_flags);
        CHECK(g[0] >= 32760, "gyro +FSR saturates near +32767");
        CHECK(g[1] <= -32760, "gyro -FSR saturates near -32767");
        CHECK(a[0] >= 32760, "accel +FSR saturates near +32767");
        for (int i = 0; i < 3; i++) {
            CHECK(g[i] >= -32768 && g[i] <= 32767, "gyro counts within int16 FSR");
            CHECK(a[i] >= -32768 && a[i] <= 32767, "accel counts within int16 FSR");
        }
        CHECK((o.status_flags & FC_STATUS_GYRO_OVERFLOW) != 0u,
              "FC_STATUS_GYRO_OVERFLOW set at >0.98 FSR");
        CHECK(isfinite(o.motor_cmd[0]) && isfinite(o.motor_cmd[1]) &&
              isfinite(o.motor_cmd[2]) && isfinite(o.motor_cmd[3]),
              "outputs finite at saturation");
        fc_destroy(c);
    }

    /* NaN входы: санитизация, без NaN в регистрах/выходах. */
    c = fc_create(&cfg, NULL);
    CHECK(c != NULL, "nan ctx");
    if (c) {
        fc_rc_input rc = make_rc();
        fc_set_rc(c, &rc);
        fc_outputs o;
        memset(&o, 0, sizeof(o));
        volatile float z = 0.0f;
        const float nanv = z / z;
        int ok = 1;
        for (uint64_t t = 0; t < 100u; t++) {
            fc_sensors s = make_sensors(t);
            s.gyro_rad_s.x = (t & 1u) ? nanv : 0.5f;
            s.gyro_rad_s.y = (t & 2u) ? nanv : -0.5f;
            s.accel_m_s2.z = (t & 4u) ? nanv : G_CONST;
            s.motor_cmd[0] = (t & 8u) ? nanv : 0.3f;
            fc_step(c, &s, &o);
            int16_t g[3], a[3];
            read_counts(c, (uint8_t)FC_GYRO_ICM42688P, g, a);
            (void)g;
            (void)a;
            for (int i = 0; i < 4; i++) {
                if (!isfinite(o.motor_cmd[i]) ||
                    o.motor_cmd[i] < 0.0f || o.motor_cmd[i] > 1.0f) ok = 0;
            }
            if (!isfinite(o.vbat_v) || !isfinite(o.ibat_a)) ok = 0;
        }
        CHECK(ok, "NaN inputs sanitized; registers/outputs finite");
        CHECK(fc_state_hash(c) != 0u, "NaN stress state hash nonzero");
        fc_destroy(c);
    }
}

/* --------------------------------------------------------------------- */
/* (з) AAF и UI-фильтр                                                    */
/* --------------------------------------------------------------------- */

static void run_step_response(const fc_config* cfg, int16_t first_g[3],
                              int16_t late_g[3]) {
    fc_ctx* c = fc_create(cfg, NULL);
    if (!c) return;
    fc_rc_input rc = make_rc();
    fc_set_rc(c, &rc);
    fc_outputs o;
    memset(&o, 0, sizeof(o));
    for (uint64_t t = 0; t < 400u; t++) {
        fc_sensors s = make_sensors(t);
        s.gyro_rad_s.x = 1.0f;
        fc_step(c, &s, &o);
        int16_t g[3], a[3];
        read_counts(c, (uint8_t)FC_GYRO_ICM42688P, g, a);
        if (t == 1u) { first_g[0] = g[0]; first_g[1] = g[1]; first_g[2] = g[2]; }
        if (t == 399u) { late_g[0] = g[0]; late_g[1] = g[1]; late_g[2] = g[2]; }
    }
    fc_destroy(c);
}

static void test_filters(void) {
    printf("-- (h) AAF biquad / UI filter --\n");
    fc_config plain = make_cfg((uint8_t)FC_GYRO_ICM42688P, (uint8_t)FC_IMU_INTERNAL);
    fc_config aaf = plain;
    aaf.imu.aaf_cutoff_hz = 258u;
    fc_config ui = plain;
    ui.imu.ui_filter_bw = 15u;
    int16_t p_first[3], p_late[3], a_first[3], a_late[3], u_first[3], u_late[3];
    memset(p_first, 0, sizeof(p_first));
    memset(p_late, 0, sizeof(p_late));
    run_step_response(&plain, p_first, p_late);
    run_step_response(&aaf, a_first, a_late);
    run_step_response(&ui, u_first, u_late);
    const double steady = 57.29577951308232 / (2000.0 / 32768.0); /* 938.7 */
    printf("   step 1 rad/s: plain first=%d late=%d; AAF first=%d late=%d; UI first=%d late=%d (steady %.0f)\n",
           (int)p_first[0], (int)p_late[0], (int)a_first[0], (int)a_late[0],
           (int)u_first[0], (int)u_late[0], steady);
    CHECK(fabs((double)p_first[0] - steady) <= 3.0, "plain: immediate step response");
    CHECK(a_first[0] > 0 && a_first[0] < (int)(steady * 0.5),
          "AAF 258Hz: slow biquad settling (first tick much below steady)");
    CHECK(a_late[0] > (int)(steady * 0.9) && a_late[0] < (int)(steady * 1.1),
          "AAF DC gain = 1 (late response ~ steady)");
    CHECK(u_first[0] > (int)(steady * 0.5) && u_first[0] < (int)(steady * 0.98),
          "UI filter bw=15: first-order partial step");
    CHECK(u_late[0] > (int)(steady * 0.98) && u_late[0] < (int)(steady * 1.02),
          "UI filter converges to steady state");
}

/* --------------------------------------------------------------------- */
/* (и) FRD rest mapping с настраиваемыми signs                            */
/* --------------------------------------------------------------------- */

static void test_frd_mapping(void) {
    printf("-- (i) FRD rest (0,0,-g) -> sensor +g mapping --\n");
    /* Контрактный вход fc_sensors в покое (0,0,+g), default signs {+1,-1,+1}. */
    fc_config cfg = make_cfg((uint8_t)FC_GYRO_ICM42688P, (uint8_t)FC_IMU_INTERNAL);
    cfg.imu.quantize = 1u;
    run_stats st;
    CHECK(run_stats_case(&cfg, 50u, 0.0f, &st), "rest +g run");
    CHECK(st.a_last[2] == 2048 && st.a_last[0] == 0 && st.a_last[1] == 0,
          "rest (0,0,+g) -> (0,0,+2048)");

    /* FRD-вход (0,0,-g) с калиброванным sign_acc={+1,-1,-1} -> (0,0,+2048). */
    fc_config frd = make_cfg((uint8_t)FC_GYRO_ICM42688P, (uint8_t)FC_IMU_INTERNAL);
    frd.board.sensor_sign_acc[0] = 1.0f;
    frd.board.sensor_sign_acc[1] = -1.0f;
    frd.board.sensor_sign_acc[2] = -1.0f;
    frd.imu.quantize = 1u;
    fc_ctx* c = fc_create(&frd, NULL);
    CHECK(c != NULL, "FRD mapping ctx");
    if (c) {
        fc_rc_input rc = make_rc();
        fc_set_rc(c, &rc);
        fc_outputs o;
        memset(&o, 0, sizeof(o));
        fc_sensors s = make_sensors(0u);
        s.accel_m_s2.z = -G_CONST; /* FRD-покой: (0,0,-g) */
        fc_step(c, &s, &o);
        int16_t g[3], a[3];
        read_counts(c, (uint8_t)FC_GYRO_ICM42688P, g, a);
        CHECK(a[2] == 2048 && a[0] == 0 && a[1] == 0,
              "FRD (0,0,-g) with calibrated signs -> (0,0,+2048)");
        fc_destroy(c);
    }

    /* С шумом: покой -> (0,0,+g)+шум (среднее ~2048, ненулевой разброс). */
    fc_config noisy = make_cfg((uint8_t)FC_GYRO_ICM42688P, (uint8_t)FC_IMU_INTERNAL);
    noisy.imu.accel_noise_density_mps2_sqrthz = 0.0007f;
    run_stats sn;
    CHECK(run_stats_case(&noisy, 2000u, 0.0f, &sn), "rest noisy run");
    CHECK(fabs(sn.a_mean[2] - 2048.0) < 30.0, "rest + noise: Z mean ~ +2048");
    CHECK(sn.a_rms[2] > 2.0, "rest + noise: nonzero accel noise on Z");
}

/* --------------------------------------------------------------------- */
/* (ж) 0 аллокаций в тике                                                 */
/* --------------------------------------------------------------------- */

static int g_alloc_calls = 0;
static int g_free_calls = 0;
static int g_alloc_in_tick = 0;
static int g_in_tick = 0;

static void* t_alloc(void* ctx, size_t size, size_t align) {
    (void)ctx;
    (void)align;
    g_alloc_calls++;
    if (g_in_tick) g_alloc_in_tick++;
    return malloc(size);
}

static void t_free(void* ctx, void* ptr) {
    (void)ctx;
    g_free_calls++;
    if (g_in_tick) g_alloc_in_tick++;
    free(ptr);
}

static void test_zero_alloc(void) {
    printf("-- (f) zero allocations in tick --\n");
    fc_config cfg = make_cfg((uint8_t)FC_GYRO_ICM42688P, (uint8_t)FC_IMU_INTERNAL);
    set_full_noise(&cfg);
    mt_alloc al;
    memset(&al, 0, sizeof(al));
    al.alloc = t_alloc;
    al.free = t_free;
    g_alloc_calls = 0;
    g_free_calls = 0;
    g_alloc_in_tick = 0;
    fc_ctx* c = fc_create(&cfg, &al);
    CHECK(c != NULL, "alloc ctx create");
    if (!c) return;
    CHECK(g_alloc_calls == 1, "alloc called once in create");
    fc_rc_input rc = make_rc();
    fc_set_rc(c, &rc);
    fc_outputs o;
    memset(&o, 0, sizeof(o));
    g_in_tick = 1;
    for (uint64_t t = 0; t < 500u; t++) {
        fc_sensors s = make_sensors(t);
        for (int i = 0; i < 4; i++) s.motor_cmd[i] = 0.6f;
        fc_step(c, &s, &o);
    }
    g_in_tick = 0;
    CHECK(g_alloc_in_tick == 0, "zero allocations inside fc_step (full IMU model)");
    (void)fc_state_hash(c);
    fc_destroy(c);
    CHECK(g_free_calls == 1, "free called once in destroy");
}

int main(void) {
    printf("== fc_sitl_bf IMU noise/vibration model test (T-015) ==\n");
    test_modes();
    test_noise_statistics();
    test_bias_and_temp();
    test_vibrations();
    test_determinism_seed();
    test_saturation_nan();
    test_filters();
    test_frd_mapping();
    test_zero_alloc();
    printf("== checks=%d fails=%d ==\n", checks, fails);
    if (fails == 0) printf("ALL TESTS PASSED\n");
    return fails ? 1 : 0;
}
