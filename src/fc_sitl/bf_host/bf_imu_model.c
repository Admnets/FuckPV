/* SPDX-License-Identifier: GPL-3.0-or-later */
/* bf_imu_model.c — детерминированная модель шума и вибраций IMU для
 * desktop-бэкенда Betaflight 4.5.1 (T-015, research/02_fc_sitl/imu_model.md).
 *
 * Модель живёт внутри fc_sitl_bf (host-файл, линкуется с core_math) и
 * вызывается из fc_vspi.c для FC_IMU_INTERNAL на реальных чипах
 * (ICM42688P/BMI270; FC_GYRO_IDEAL — без шума, FC_IMU_EXTERNAL — значения
 * fc_sensors как есть). Уравнение измерения (imu_model §2/§5.5):
 *
 *   gyro:  M_g*x -> +bias(0,T)+OU -> +ARW -> +v_rot -> +v_frame -> +broadband
 *          -> *S_g -> AAF(biquad) -> UI(first-order) -> quantize/clamp
 *   accel: x -> +bias -> +noise -> +motor vibration -> *S_a -> AAF
 *          -> quantize/clamp
 *
 * Только float32/int, strict-FP флаги, без libm (core_math: mt_sin/mt_exp/
 * mt_roundf/mt_rng_*), без time/rand/malloc/getenv, 0 аллокаций в тике.
 * Все потоки RNG — mt_rng (SplitMix64+xoshiro256**) от master_seed;
 * состояние модели (RNG, OU bias, фазы, фильтры, misalignment) входит в
 * fc_state_hash через bf_host_imu_model_state().
 *
 * Упрощения (документированы в docs/handoff/fc_sitl.md):
 *  - непрерывная часть считается на сетке 8 кГц (fc_step);
 *  - гармоники/резонанс — скалярная сумма, добавляется одинаково по осям;
 *  - AAF — Butterworth 2-го порядка на единой fc = aaf_cutoff_hz для
 *    гироскопа и акселерометра; UI-фильтр — 1-й порядок только для гироскопа
 *    с fc = 0.25*ODR*(ui_filter_bw/15), 0 — выключен;
 *  - broadband и accel_vibration — белый гауссов шум на отсчёт;
 *  - blade_count ограничен [0,64], resonance Q <= 50, f0 < 3600 Гц.
 */
#include "bf_host.h"

#include "mt_api/core_math.h"

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define IMU_DT            0.000125f /* 1/8000 c */
#define IMU_DPS_TO_RAD    (MT_PI_F / 180.0f)
#define IMU_G             9.80665f
#define IMU_PHASE_TO_RAD  (MT_TWO_PI / 4294967296.0f)
#define IMU_PHASE_INC     (4294967296.0f * IMU_DT)
#define IMU_FSR_MAX_DPS   2000.0f
#define IMU_AAF_FC_MAX    3600.0f   /* < 0.45*8000 */
#define IMU_RES_Q_MAX     50.0f
#define IMU_BLADE_MAX     64.0f

enum {
    STREAM_ARW = 1,
    STREAM_BI = 2,
    STREAM_ACC = 3,
    STREAM_VIB = 4,
    STREAM_MISALIGN = 5,
    STREAM_PSI = 6,
    STREAM_BUS = 7
};

typedef struct {
    uint8_t enabled;
    uint8_t configured;
    uint8_t quantize;
    uint8_t clamp_enable;
    uint8_t aaf_on;
    uint8_t ui_on;
    uint8_t res_on[3];
    uint8_t bi_on;
    uint8_t pole_pairs;
    uint8_t reserved0;
    uint32_t odr_hz;

    float gyro_fsr_dps;
    float accel_fsr_g;
    float gyro_fsr_rad;
    float accel_fsr_mps2;
    float gyro_q_rad;
    float accel_q_mps2;

    float arw_sigma_rad;
    float bi_a;
    float bi_coeff;
    float bias0_dps;
    float temp_coeff;
    float config_temp_c;
    float gyro_scale;
    float accel_scale;

    float accel_noise_sigma;
    float accel_bias;
    float broadband_rad;
    float accel_vib;

    float harmonic[4][3];
    float blade_count[4];
    float imbalance[4];
    float frame_coupling;
    float rotor_min_hz;
    float rotor_max_hz;

    float aaf_b0;
    float aaf_b1;
    float aaf_b2;
    float aaf_a1;
    float aaf_a2;
    float ui_alpha;
    float res_b0[3];
    float res_b1[3];
    float res_b2[3];
    float res_a1[3];
    float res_a2[3];
} bf_imu_model_cfg;

typedef struct {
    mt_rng rng_arw;
    mt_rng rng_bi;
    mt_rng rng_acc;
    mt_rng rng_vib;
    mt_rng rng_misalign;
    mt_rng rng_psi;
    mt_rng rng_bus;

    float ou_bias[3];
    float psi2[4];
    float psi3[4];
    uint32_t phase[4];
    float misalign[9];

    float g_aaf[3][2];
    float a_aaf[3][2];
    float g_ui[3];
    float res_z[3][2];

    float inp_cmd[4];
    float inp_erpm[4];
    float temp_c;
    uint8_t temp_valid;
    uint8_t reserved0[3];

    uint32_t status;
    uint32_t overflow_count;
    uint32_t ticks;
} bf_imu_model_state_s;

static bf_imu_model_cfg g_cfg;
static bf_imu_model_state_s g_st;

static float imu_sanitize(float x) {
    return mt_is_finite(x) ? mt_flushf(x) : 0.0f;
}

static float imu_clamp(float x, float lo, float hi) {
    if (!(x == x)) return lo;
    if (x < lo) return lo;
    if (x > hi) return hi;
    return x;
}

static float imu_pos(float x, float def) {
    float v = imu_sanitize(x);
    return v > 0.0f ? v : def;
}

static float imu_copysign(float mag, float sgn) {
    return mt_copysignf(mag, sgn);
}

static void imu_rng_seed_all(uint64_t seed) {
    mt_rng_seed(&g_st.rng_arw, seed, (uint64_t)STREAM_ARW);
    mt_rng_seed(&g_st.rng_bi, seed, (uint64_t)STREAM_BI);
    mt_rng_seed(&g_st.rng_acc, seed, (uint64_t)STREAM_ACC);
    mt_rng_seed(&g_st.rng_vib, seed, (uint64_t)STREAM_VIB);
    mt_rng_seed(&g_st.rng_misalign, seed, (uint64_t)STREAM_MISALIGN);
    mt_rng_seed(&g_st.rng_psi, seed, (uint64_t)STREAM_PSI);
    mt_rng_seed(&g_st.rng_bus, seed, (uint64_t)STREAM_BUS);
}

void bf_host_imu_model_configure(const bf_host_init_cfg* cfg) {
    memset(&g_cfg, 0, sizeof(g_cfg));
    memset(&g_st, 0, sizeof(g_st));
    g_st.temp_valid = 0u;
    if (!cfg) return;

    const uint64_t seed = cfg->master_seed;
    imu_rng_seed_all(seed);

    g_cfg.configured = 1u;
    /* FC_GYRO_IDEAL — без шума; FC_IMU_EXTERNAL — значения fc_sensors как есть. */
    g_cfg.enabled = (cfg->imu_mode == 1u && cfg->gyro_model != 0u) ? 1u : 0u;
    g_cfg.quantize = cfg->quantize ? 1u : 0u;
    g_cfg.clamp_enable = cfg->clamp_enable ? 1u : 0u;
    g_cfg.pole_pairs = cfg->motor_pole_pairs ? cfg->motor_pole_pairs : 7u;

    uint32_t odr = (uint32_t)cfg->odr_hz;
    if (odr < 1000u || odr > 8000u) odr = 8000u;
    g_cfg.odr_hz = odr;

    g_cfg.gyro_fsr_dps = imu_pos(cfg->gyro_fsr_dps, IMU_FSR_MAX_DPS);
    g_cfg.accel_fsr_g = imu_pos(cfg->accel_fsr_g, 16.0f);
    g_cfg.gyro_fsr_rad = g_cfg.gyro_fsr_dps * IMU_DPS_TO_RAD;
    g_cfg.accel_fsr_mps2 = g_cfg.accel_fsr_g * IMU_G;
    g_cfg.gyro_q_rad = g_cfg.gyro_fsr_rad / 32768.0f;
    g_cfg.accel_q_mps2 = g_cfg.accel_fsr_mps2 / 32768.0f;

    const float sqrt_bw = mt_sqrt((float)odr * 0.5f);
    const float arw_dps = imu_sanitize(cfg->gyro_arw_dps_sqrthz);
    g_cfg.arw_sigma_rad = arw_dps * sqrt_bw * IMU_DPS_TO_RAD;
    const float acc_dens = imu_sanitize(cfg->accel_noise_density_mps2_sqrthz);
    g_cfg.accel_noise_sigma = acc_dens * sqrt_bw;

    /* Bias instability: точная дискретизация OU (imu_model §3.2). */
    {
        const float sigma = imu_sanitize(cfg->gyro_bias_instability_dps);
        const float tau = imu_sanitize(cfg->gyro_bias_tau_s);
        if (sigma > 0.0f && tau > 0.0f) {
            float a = mt_exp(-IMU_DT / tau);
            if (!(a > 0.0f) || a > 1.0f) a = 1.0f;
            float one_minus = 1.0f - a * a;
            if (one_minus < 0.0f) one_minus = 0.0f;
            g_cfg.bi_on = 1u;
            g_cfg.bi_a = a;
            g_cfg.bi_coeff = sigma * IMU_DPS_TO_RAD * mt_sqrt(one_minus);
        }
    }

    g_cfg.bias0_dps = imu_sanitize(cfg->gyro_bias0_dps);
    g_cfg.temp_coeff = imu_sanitize(cfg->gyro_temp_coeff_dps_per_c);
    g_cfg.config_temp_c = mt_is_finite(cfg->temperature_c) ? cfg->temperature_c : 25.0f;
    g_st.temp_c = g_cfg.config_temp_c;

    {
        const float ppm = imu_sanitize(cfg->gyro_scale_error_ppm);
        g_cfg.gyro_scale = 1.0f + ppm * 1.0e-6f;
        const float appm = imu_sanitize(cfg->accel_scale_error_ppm);
        g_cfg.accel_scale = 1.0f + appm * 1.0e-6f;
        if (!(g_cfg.gyro_scale > 0.0f)) g_cfg.gyro_scale = 1.0f;
        if (!(g_cfg.accel_scale > 0.0f)) g_cfg.accel_scale = 1.0f;
    }
    g_cfg.accel_bias = imu_sanitize(cfg->accel_bias_mps2);
    g_cfg.broadband_rad = imu_pos(cfg->broadband_dps, 0.0f) * IMU_DPS_TO_RAD;
    g_cfg.accel_vib = imu_pos(cfg->accel_vibration_mps2, 0.0f);
    g_cfg.frame_coupling = imu_pos(cfg->frame_coupling_dps, 0.0f);
    g_cfg.rotor_min_hz = imu_pos(cfg->rotor_min_hz, 0.0f);
    g_cfg.rotor_max_hz = imu_pos(cfg->rotor_max_hz, 0.0f);

    for (int m = 0; m < 4; m++) {
        for (int h = 0; h < 3; h++) {
            g_cfg.harmonic[m][h] = imu_pos(cfg->motor_harmonic_dps[m][h], 0.0f);
        }
        g_cfg.blade_count[m] = imu_clamp(imu_sanitize(cfg->blade_count[m]),
                                         0.0f, IMU_BLADE_MAX);
        g_cfg.imbalance[m] = imu_clamp(imu_sanitize(cfg->imbalance[m]), 0.0f, 1.0f);
    }

    /* Misalignment: M = I + E, E_ij ~ N(0, (mrad)^2), i != j (imu_model §3.4). */
    {
        const float mrad = imu_pos(cfg->gyro_misalignment_mrad, 0.0f);
        for (int i = 0; i < 3; i++) {
            for (int j = 0; j < 3; j++) {
                g_st.misalign[i * 3 + j] = (i == j) ? 1.0f : 0.0f;
            }
        }
        if (mrad > 0.0f) {
            const float sigma = mrad * 1.0e-3f;
            for (int i = 0; i < 3; i++) {
                for (int j = 0; j < 3; j++) {
                    if (i == j) continue;
                    g_st.misalign[i * 3 + j] = mt_rng_gauss(&g_st.rng_misalign) * sigma;
                }
            }
        }
    }

    /* Фиксированные фазовые сдвиги гармоник (psi2/psi3) из потока PSI. */
    for (int m = 0; m < 4; m++) {
        g_st.psi2[m] = mt_rng_f32(&g_st.rng_psi) * MT_TWO_PI;
        g_st.psi3[m] = mt_rng_f32(&g_st.rng_psi) * MT_TWO_PI;
    }

    /* AAF: Butterworth 2-го порядка (imu_model §5.1). */
    if (cfg->aaf_cutoff_hz != 0u) {
        float fc = (float)cfg->aaf_cutoff_hz;
        if (fc > IMU_AAF_FC_MAX) fc = IMU_AAF_FC_MAX;
        if (fc > 10.0f) {
            const float w = MT_PI_F * fc * IMU_DT;
            const float cw = mt_cos(w);
            const float k = mt_sin(w) / (cw > 1.0e-4f ? cw : 1.0e-4f);
            const float q = 0.70710678f;
            const float kk = k * k;
            const float den = 1.0f + k / q + kk;
            g_cfg.aaf_b0 = kk / den;
            g_cfg.aaf_b1 = 2.0f * g_cfg.aaf_b0;
            g_cfg.aaf_b2 = g_cfg.aaf_b0;
            g_cfg.aaf_a1 = 2.0f * (kk - 1.0f) / den;
            g_cfg.aaf_a2 = (1.0f - k / q + kk) / den;
            g_cfg.aaf_on = 1u;
        }
    }

    /* UI-фильтр: 1-й порядок, fc = 0.25*ODR*(bw/15); bw=0 — выключен. */
    {
        uint32_t bw = cfg->ui_filter_bw;
        if (bw > 15u) bw = 15u;
        if (bw > 0u) {
            const float fc_ui = 0.25f * (float)odr * ((float)bw / 15.0f);
            const float alpha = 1.0f - mt_exp(-MT_TWO_PI * fc_ui * IMU_DT);
            if (alpha > 0.0f) {
                if (alpha > 1.0f) g_cfg.ui_alpha = 1.0f;
                else g_cfg.ui_alpha = alpha;
                g_cfg.ui_on = 1u;
            }
        }
    }

    /* Резонансы рамы: RBJ bandpass (constant 0 dB peak), imu_model §4.2. */
    for (int k = 0; k < 3; k++) {
        float f0 = imu_pos(cfg->frame_resonance_hz[k], 0.0f);
        float q = imu_pos(cfg->frame_q[k], 0.0f);
        if (f0 <= 0.0f || q <= 0.0f || f0 >= IMU_AAF_FC_MAX) continue;
        if (q > IMU_RES_Q_MAX) q = IMU_RES_Q_MAX;
        const float w0 = MT_TWO_PI * f0 * IMU_DT;
        const float sn = mt_sin(w0);
        const float cs = mt_cos(w0);
        const float alpha = sn / (2.0f * q);
        const float a0 = 1.0f + alpha;
        if (!(a0 > 0.0f)) continue;
        g_cfg.res_b0[k] = alpha / a0;
        g_cfg.res_b1[k] = 0.0f;
        g_cfg.res_b2[k] = -alpha / a0;
        g_cfg.res_a1[k] = -2.0f * cs / a0;
        g_cfg.res_a2[k] = (1.0f - alpha) / a0;
        g_cfg.res_on[k] = 1u;
    }
}

void bf_host_imu_set_drive(const float motor_cmd[4], const float esc_erpm[4],
                           uint8_t pole_pairs, float temperature_c,
                           uint8_t temp_valid) {
    for (int i = 0; i < 4; i++) {
        const float c = motor_cmd ? motor_cmd[i] : 0.0f;
        g_st.inp_cmd[i] = imu_clamp(imu_sanitize(c), 0.0f, 1.0f);
        const float e = esc_erpm ? esc_erpm[i] : 0.0f;
        g_st.inp_erpm[i] = imu_pos(e, 0.0f);
    }
    if (pole_pairs != 0u) g_cfg.pole_pairs = pole_pairs;
    if (temp_valid && mt_is_finite(temperature_c)) {
        g_st.temp_valid = 1u;
        g_st.temp_c = mt_flushf(temperature_c);
    } else {
        g_st.temp_valid = 0u;
        g_st.temp_c = g_cfg.config_temp_c;
    }
}

float bf_host_imu_bus_jitter(float jitter_us) {
    if (!(jitter_us > 0.0f) || !mt_is_finite(jitter_us)) return 0.0f;
    const float u = mt_rng_f32(&g_st.rng_bus);
    return (u * 2.0f - 1.0f) * jitter_us;
}

uint32_t bf_host_imu_status(void) {
    return g_st.status;
}

/* Biquad DF2T (общие коэффициенты AAF); состояние — 2 float. */
static float imu_biquad(float x, float b0, float b1, float b2, float a1, float a2,
                        float* z1, float* z2) {
    float y = b0 * x + *z1;
    float n1 = b1 * x - a1 * y + *z2;
    float n2 = b2 * x - a2 * y;
    *z1 = mt_flushf(n1);
    *z2 = mt_flushf(n2);
    return mt_flushf(y);
}

static uint32_t imu_phase_inc(float f_hz) {
    if (!(f_hz > 0.0f)) return 0u;
    if (f_hz > 4000.0f) f_hz = 4000.0f;
    const float v = f_hz * IMU_PHASE_INC + 0.5f;
    if (!(v >= 1.0f)) return 0u;
    if (v > 4294967040.0f) return 4294967040u;
    return (uint32_t)v;
}

void bf_host_imu_model_step(float gyro_rad_s[3], float accel_m_s2[3]) {
    if (!gyro_rad_s || !accel_m_s2) return;
    g_st.status = 0u;
    if (!g_cfg.configured || !g_cfg.enabled) return;

    g_st.ticks++;

    float g[3], a[3];
    for (int i = 0; i < 3; i++) {
        g[i] = imu_sanitize(gyro_rad_s[i]);
        a[i] = imu_sanitize(accel_m_s2[i]);
    }

    /* ---- Гироскоп: порядок операций imu_model §5.5 ---- */
    /* 1) M * x (misalignment) */
    float gm[3];
    for (int i = 0; i < 3; i++) {
        const float* row = &g_st.misalign[i * 3];
        gm[i] = row[0] * g[0] + row[1] * g[1] + row[2] * g[2];
    }

    /* 2) bias: turn-on + temperature + OU (bias instability) */
    const float temp = g_st.temp_c;
    const float bias_rad = (g_cfg.bias0_dps + g_cfg.temp_coeff * (temp - 25.0f)) *
                           IMU_DPS_TO_RAD;
    if (g_cfg.bi_on) {
        for (int i = 0; i < 3; i++) {
            const float xi = mt_rng_gauss(&g_st.rng_bi);
            g_st.ou_bias[i] = mt_flushf(g_cfg.bi_a * g_st.ou_bias[i] +
                                        g_cfg.bi_coeff * xi);
        }
    }
    for (int i = 0; i < 3; i++) {
        gm[i] = gm[i] + bias_rad + (g_cfg.bi_on ? g_st.ou_bias[i] : 0.0f);
    }

    /* 3) ARW: белый шум с σ = N_d * sqrt(ODR/2) */
    if (g_cfg.arw_sigma_rad > 0.0f) {
        for (int i = 0; i < 3; i++) {
            gm[i] = gm[i] + g_cfg.arw_sigma_rad * mt_rng_gauss(&g_st.rng_arw);
        }
    }

    /* 4) Вибрация моторов/винтов: гармоники 1x/2x/blade-pass */
    float total_dps = 0.0f;
    float cmd_sum = 0.0f;
    for (int m = 0; m < 4; m++) {
        const float cmd = g_st.inp_cmd[m];
        cmd_sum += cmd;
        if (cmd <= 0.0f) continue; /* остановленный мотор не вибрирует */
        const float imb = g_cfg.imbalance[m];
        float f_hz = 0.0f;
        if (g_st.inp_erpm[m] > 0.0f && g_cfg.pole_pairs > 0u) {
            f_hz = g_st.inp_erpm[m] / ((float)g_cfg.pole_pairs * 60.0f);
        } else if (g_cfg.rotor_max_hz > g_cfg.rotor_min_hz) {
            f_hz = g_cfg.rotor_min_hz +
                   cmd * (g_cfg.rotor_max_hz - g_cfg.rotor_min_hz);
        } else if (g_cfg.rotor_max_hz > 0.0f) {
            f_hz = cmd * g_cfg.rotor_max_hz;
        }
        const uint32_t inc = imu_phase_inc(f_hz);
        g_st.phase[m] += inc;
        const float phi = (float)g_st.phase[m] * IMU_PHASE_TO_RAD;
        const float s1 = mt_sin(phi);
        const float s2 = mt_sin(2.0f * phi + g_st.psi2[m]);
        const float s3 = mt_sin(g_cfg.blade_count[m] * phi + g_st.psi3[m]);
        const float h1 = g_cfg.harmonic[m][0];
        const float h2 = g_cfg.harmonic[m][1];
        const float h3 = g_cfg.harmonic[m][2];
        const float a1_amp = h1 * (0.2f + 0.8f * cmd * cmd) * (1.0f + 0.5f * imb);
        const float a2_amp = h2 * (0.1f + 0.9f * cmd * cmd) * (1.0f + imb);
        const float a3_amp = h3 * cmd * mt_sqrt(cmd);
        const float v = a1_amp * s1 + a2_amp * s2 + a3_amp * s3;
        total_dps = total_dps + v;
    }
    float v_frame_dps = 0.0f;
    if (total_dps != 0.0f && g_cfg.frame_coupling > 0.0f) {
        const float x = g_cfg.frame_coupling * total_dps;
        for (int k = 0; k < 3; k++) {
            if (!g_cfg.res_on[k]) continue;
            const float y = imu_biquad(x, g_cfg.res_b0[k], g_cfg.res_b1[k],
                                       g_cfg.res_b2[k], g_cfg.res_a1[k],
                                       g_cfg.res_a2[k],
                                       &g_st.res_z[k][0], &g_st.res_z[k][1]);
            v_frame_dps = v_frame_dps + y;
        }
    }
    const float v_rot_rad = total_dps * IMU_DPS_TO_RAD;
    const float v_frame_rad = v_frame_dps * IMU_DPS_TO_RAD;
    for (int i = 0; i < 3; i++) {
        gm[i] = gm[i] + v_rot_rad + v_frame_rad;
    }

    /* 4b) broadband vibration floor */
    if (g_cfg.broadband_rad > 0.0f) {
        for (int i = 0; i < 3; i++) {
            gm[i] = gm[i] + g_cfg.broadband_rad * mt_rng_gauss(&g_st.rng_vib);
        }
    }

    /* 6) scale error */
    if (g_cfg.gyro_scale != 1.0f) {
        for (int i = 0; i < 3; i++) gm[i] = gm[i] * g_cfg.gyro_scale;
    }

    /* 7) AAF biquad */
    if (g_cfg.aaf_on) {
        for (int i = 0; i < 3; i++) {
            gm[i] = imu_biquad(gm[i], g_cfg.aaf_b0, g_cfg.aaf_b1, g_cfg.aaf_b2,
                               g_cfg.aaf_a1, g_cfg.aaf_a2,
                               &g_st.g_aaf[i][0], &g_st.g_aaf[i][1]);
        }
    }

    /* 8) UI filter (first-order low-pass) */
    if (g_cfg.ui_on) {
        for (int i = 0; i < 3; i++) {
            const float y = mt_flushf(g_st.g_ui[i] +
                                      g_cfg.ui_alpha * (gm[i] - g_st.g_ui[i]));
            g_st.g_ui[i] = y;
            gm[i] = y;
        }
    }

    /* 10/11) quantize + clamp/overflow по FSR */
    const float gyro_lim = g_cfg.gyro_fsr_rad;
    for (int i = 0; i < 3; i++) {
        if (g_cfg.quantize && g_cfg.gyro_q_rad > 0.0f) {
            gm[i] = mt_roundf(gm[i] / g_cfg.gyro_q_rad) * g_cfg.gyro_q_rad;
        }
        const float ab = mt_fabsf(gm[i]);
        if (ab > 0.98f * gyro_lim) g_st.status |= 1u;
        if (g_cfg.clamp_enable && ab > gyro_lim) {
            gm[i] = imu_copysign(gyro_lim, gm[i]);
        }
        gyro_rad_s[i] = mt_flushf(gm[i]);
    }

    /* ---- Акселерометр ---- */
    float am[3];
    for (int i = 0; i < 3; i++) am[i] = a[i] + g_cfg.accel_bias;
    if (g_cfg.accel_noise_sigma > 0.0f) {
        for (int i = 0; i < 3; i++) {
            am[i] = am[i] + g_cfg.accel_noise_sigma * mt_rng_gauss(&g_st.rng_acc);
        }
    }
    const float cmd_mean = cmd_sum * 0.25f;
    if (g_cfg.accel_vib > 0.0f && cmd_mean > 0.0f) {
        for (int i = 0; i < 3; i++) {
            am[i] = am[i] + g_cfg.accel_vib * cmd_mean * mt_rng_gauss(&g_st.rng_vib);
        }
    }
    if (g_cfg.accel_scale != 1.0f) {
        for (int i = 0; i < 3; i++) am[i] = am[i] * g_cfg.accel_scale;
    }
    if (g_cfg.aaf_on) {
        for (int i = 0; i < 3; i++) {
            am[i] = imu_biquad(am[i], g_cfg.aaf_b0, g_cfg.aaf_b1, g_cfg.aaf_b2,
                               g_cfg.aaf_a1, g_cfg.aaf_a2,
                               &g_st.a_aaf[i][0], &g_st.a_aaf[i][1]);
        }
    }
    const float acc_lim = g_cfg.accel_fsr_mps2;
    for (int i = 0; i < 3; i++) {
        if (g_cfg.quantize && g_cfg.accel_q_mps2 > 0.0f) {
            am[i] = mt_roundf(am[i] / g_cfg.accel_q_mps2) * g_cfg.accel_q_mps2;
        }
        const float ab = mt_fabsf(am[i]);
        if (ab > 0.98f * acc_lim) g_st.status |= 2u;
        if (g_cfg.clamp_enable && ab > acc_lim) {
            am[i] = imu_copysign(acc_lim, am[i]);
        }
        accel_m_s2[i] = mt_flushf(am[i]);
    }
    if (g_st.status) g_st.overflow_count++;

    /* Акселерометр без UI-фильтра (UI-фильтр — гироскопный, imu_model §5.2). */
}

/* --------------------------------------------------------------------- */
/* Сериализация состояния модели (LE) для fc_state_hash.                 */
/* --------------------------------------------------------------------- */

typedef struct {
    uint8_t* p;
    size_t n;
    size_t cap;
    int overflow;
} imu_sbuf;

static void sb_u32(imu_sbuf* b, uint32_t v) {
    if (b->n + 4u > b->cap) { b->overflow = 1; return; }
    b->p[b->n++] = (uint8_t)(v & 0xFFu);
    b->p[b->n++] = (uint8_t)((v >> 8) & 0xFFu);
    b->p[b->n++] = (uint8_t)((v >> 16) & 0xFFu);
    b->p[b->n++] = (uint8_t)((v >> 24) & 0xFFu);
}

static void sb_u64(imu_sbuf* b, uint64_t v) {
    sb_u32(b, (uint32_t)(v & 0xFFFFFFFFu));
    sb_u32(b, (uint32_t)(v >> 32));
}

static void sb_f32(imu_sbuf* b, float v) {
    sb_u32(b, mt_f32_bits(v));
}

static void sb_rng(imu_sbuf* b, const mt_rng* r) {
    for (int i = 0; i < 4; i++) sb_u64(b, r->s[i]);
}

size_t bf_host_imu_model_state(uint8_t* out, size_t cap) {
    if (!out) return 0u;
    /* Неактивная модель (IDEAL/EXTERNAL) не имеет состояния в хеше. */
    if (!g_cfg.configured || !g_cfg.enabled) return 0u;
    imu_sbuf b;
    b.p = out;
    b.n = 0u;
    b.cap = cap;
    b.overflow = 0;

    sb_rng(&b, &g_st.rng_arw);
    sb_rng(&b, &g_st.rng_bi);
    sb_rng(&b, &g_st.rng_acc);
    sb_rng(&b, &g_st.rng_vib);
    sb_rng(&b, &g_st.rng_misalign);
    sb_rng(&b, &g_st.rng_psi);
    sb_rng(&b, &g_st.rng_bus);
    for (int i = 0; i < 3; i++) sb_f32(&b, g_st.ou_bias[i]);
    for (int i = 0; i < 4; i++) sb_f32(&b, g_st.psi2[i]);
    for (int i = 0; i < 4; i++) sb_f32(&b, g_st.psi3[i]);
    for (int i = 0; i < 4; i++) sb_u32(&b, g_st.phase[i]);
    for (int i = 0; i < 9; i++) sb_f32(&b, g_st.misalign[i]);
    for (int i = 0; i < 3; i++) {
        sb_f32(&b, g_st.g_aaf[i][0]);
        sb_f32(&b, g_st.g_aaf[i][1]);
        sb_f32(&b, g_st.a_aaf[i][0]);
        sb_f32(&b, g_st.a_aaf[i][1]);
        sb_f32(&b, g_st.g_ui[i]);
    }
    for (int k = 0; k < 3; k++) {
        sb_f32(&b, g_st.res_z[k][0]);
        sb_f32(&b, g_st.res_z[k][1]);
    }
    sb_u32(&b, g_st.status);
    sb_u32(&b, g_st.overflow_count);
    sb_u32(&b, g_st.ticks);
    return b.overflow ? 0u : b.n;
}
