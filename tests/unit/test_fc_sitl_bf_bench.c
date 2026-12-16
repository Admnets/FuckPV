/* SPDX-License-Identifier: GPL-3.0-or-later */
/* test_fc_sitl_bf_bench.c — T-016 (AUDIT-006 A-005): воспроизводимый
 * bench-harness desktop-бэкенда Betaflight 4.5.1 (MT_FC_BACKEND=betaflight).
 *
 * Измеряется процессорное время fc_step (clock()/CLOCKS_PER_SEC) для четырёх
 * конфигураций (armed, 8 кГц, N=100000 тиков после прогрева/взвода):
 *   bf_armed_pid  — контур Betaflight (PID/фильтры/микшер), ICM42688P,
 *                   FC_IMU_EXTERNAL, CRSF, без OSD/BB/MSP;
 *   bf_msp_crsf_rpm — то же + MSP/CLI VCP, CRSF RX 250 Гц, bidir DShot
 *                   telemetry и RPM-фильтр (как в fc_sitl_bf_msp);
 *   bf_osd_bb     — OSD MAX7456 (12 Гц) + Blackbox на W25Q128/flashfs
 *                   (sample_rate_div=4, high_resolution=1, flash_kb=16384);
 *   bf_imu_noise  — FC_IMU_INTERNAL с полной моделью IMU-шума/вибраций T-015
 *                   (+ MSP/CRSF/DShot/RPM, как в fc_sitl_bf_imu_noise).
 *
 * Тест информативный: порогов по времени нет (только очень щедрая sanity
 * проверка конечности/ARM/hash), детерминизм FC не затрагивается. Строки
 * `BENCH <сценарий>: <x> us/tick ...` попадают в лог ctest/CI.
 */
#include "mt_api/fc_sitl.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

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

enum bench_kind {
    BENCH_ARMED_PID = 0,
    BENCH_MSP_CRSF_RPM = 1,
    BENCH_OSD_BB = 2,
    BENCH_IMU_NOISE = 3
};

static fc_config make_cfg(enum bench_kind kind) {
    fc_config c;
    memset(&c, 0, sizeof(c));
    c.struct_size = (uint32_t)sizeof(c);
    c.abi_version = FC_SITL_ABI_VERSION;
    c.master_seed = 12345u;
    c.profile = (uint8_t)FC_PROFILE_HIGH;
    c.gyro_model = (uint8_t)FC_GYRO_ICM42688P;
    c.imu_mode = (uint8_t)FC_IMU_EXTERNAL;
    c.loop_rate_hz = (uint16_t)FC_LOOP_8K;
    c.imu.odr_hz = 8000u;
    c.imu.gyro_fsr_dps = 2000.0f;
    c.imu.accel_fsr_g = 16.0f;
    c.imu.temperature_c = 25.0f;
    c.osd.mode = (uint8_t)FC_OSD_MODE_NONE;
    c.osd.cols = (uint8_t)FC_OSD_COLS;
    c.osd.rows = (uint8_t)FC_OSD_ROWS;
    c.osd.video_system = (uint8_t)FC_VIDEO_PAL;
    c.osd.framerate_hz = 12u;
    c.bb.enabled = 0u;
    c.bb.device = (uint8_t)FC_BB_DEVICE_FLASH;
    c.bb.flash_kb = 16384u;
    c.msp.enabled = 0u;
    c.msp.rx_ring = (uint16_t)FC_MSP_RX_RING_DEFAULT;
    c.msp.tx_ring = 32768u;
    c.rx.proto = (uint8_t)FC_RX_CRSF;
    c.rx.rate_hz = 250u;
    c.rx.baud = 420000u;
    c.rx.channel_count = 16u;
    c.board.cell_count = 6u;
    c.board.motor_pole_pairs = 7u;
    c.board.gyro_spi_bus = 1u;
    c.board.osd_spi_bus = 2u;
    c.board.flash_spi_bus = 3u;
    c.board.flash_size_mb = 16u;
    c.bus.gyro_spi_hz = 24000000u;
    c.bus.osd_spi_hz = 10000000u;
    c.bus.flash_spi_hz = 24000000u;

    if (kind == BENCH_MSP_CRSF_RPM || kind == BENCH_IMU_NOISE) {
        c.msp.enabled = 1u;
        c.enable_dshot_telemetry = 1u;
        c.enable_rpm_filter = 1u;
    }
    if (kind == BENCH_OSD_BB) {
        c.gyro_model = (uint8_t)FC_GYRO_IDEAL;
        c.osd.mode = (uint8_t)FC_OSD_MODE_MAX7456;
        c.bb.enabled = 1u;
        c.bb.sample_rate_div = 4u;
        c.bb.high_resolution = 1u;
        c.bb.flash_kb = 16384u;
    }
    if (kind == BENCH_IMU_NOISE) {
        c.imu_mode = (uint8_t)FC_IMU_INTERNAL;
        c.imu.temperature_c = 27.0f;
        c.imu.gyro_arw_dps_sqrthz = 0.0028f;
        c.imu.gyro_bias_instability_dps = 0.01f;
        c.imu.gyro_bias_tau_s = 300.0f;
        c.imu.gyro_bias0_dps = 0.05f;
        c.imu.gyro_scale_error_ppm = 500.0f;
        c.imu.gyro_misalignment_mrad = 1.0f;
        c.imu.accel_noise_density_mps2_sqrthz = 0.0007f;
        c.imu.accel_bias_mps2 = 0.02f;
        c.imu.accel_scale_error_ppm = 300.0f;
        c.imu.temp_coeff_dps_per_c = 0.002f;
        c.imu.aaf_cutoff_hz = 258u;
        c.imu.ui_filter_bw = 15u;
        c.imu.quantize = 1u;
        c.imu.clamp_enable = 1u;
        for (int m = 0; m < 4; m++) {
            c.vib.motor_harmonic_dps[m][0] = 1.5f;
            c.vib.motor_harmonic_dps[m][1] = 0.8f;
            c.vib.motor_harmonic_dps[m][2] = 2.0f;
            c.vib.blade_count[m] = 3.0f;
            c.vib.imbalance[m] = 0.2f;
        }
        c.vib.frame_resonance_hz[0] = 120.0f;
        c.vib.frame_resonance_hz[1] = 175.0f;
        c.vib.frame_resonance_hz[2] = 240.0f;
        c.vib.frame_q[0] = 10.0f;
        c.vib.frame_q[1] = 10.0f;
        c.vib.frame_q[2] = 10.0f;
        c.vib.frame_coupling_dps = 0.5f;
        c.vib.broadband_dps = 0.15f;
        c.vib.accel_vibration_mps2 = 1.5f;
        c.vib.rotor_min_hz = 100.0f;
        c.vib.rotor_max_hz = 400.0f;
    }
    return c;
}

static fc_rc_input make_rc(uint16_t thr, uint16_t aux) {
    fc_rc_input r;
    memset(&r, 0, sizeof(r));
    for (int i = 0; i < 16; i++) r.rc_us[i] = 1500u;
    r.rc_us[2] = thr;
    r.rc_us[4] = aux;
    r.channel_count = 16u;
    return r;
}

static void fill_sensors(fc_sensors* s, uint64_t t, enum bench_kind kind) {
    static const float erpm[4] = { 35000.0f, 42000.0f, 28000.0f, 49000.0f };
    static const float temp[4] = { 42.0f, 43.0f, 44.0f, 45.0f };
    memset(s, 0, sizeof(*s));
    s->tick = t;
    s->accel_m_s2.z = 9.80665f;
    s->vbat_v = 22.2f;
    s->ibat_a = 5.0f;
    s->valid_mask = FC_SENSOR_VALID_GYRO | FC_SENSOR_VALID_ACCEL |
                    FC_SENSOR_VALID_VBAT | FC_SENSOR_VALID_IBAT;
    if (kind == BENCH_MSP_CRSF_RPM || kind == BENCH_IMU_NOISE) {
        for (int k = 0; k < 4; k++) {
            s->esc_erpm[k] = erpm[k];
            s->esc_temp_c[k] = temp[k];
            s->motor_cmd[k] = 0.5f;
        }
        s->valid_mask |= FC_SENSOR_VALID_RPM | FC_SENSOR_VALID_TEMP;
        s->temperature_c = 27.0f;
    }
}

static int outputs_finite(const fc_outputs* o) {
    for (int i = 0; i < 4; i++) {
        if (!isfinite(o->motor_cmd[i]) || !isfinite(o->motor_rpm[i])) return 0;
        if (o->motor_cmd[i] < 0.0f || o->motor_cmd[i] > 1.0f) return 0;
        if (o->dshot[i] > 2047u) return 0;
    }
    return isfinite(o->vbat_v) && isfinite(o->ibat_a);
}

static void run_bench(const char* name, enum bench_kind kind, int n_ticks) {
    fc_config cfg = make_cfg(kind);
    fc_ctx* c = fc_create(&cfg, NULL);
    CHECK(c != NULL, "bench: fc_create");
    if (!c) return;

    fc_outputs out;
    memset(&out, 0, sizeof(out));
    uint64_t t = 0u;
    fc_rc_input rc = make_rc(1000u, 1000u);
    fc_set_rc(c, &rc);
    for (int warm = 0; warm < 5000; warm++) {
        fc_sensors s;
        fill_sensors(&s, t++, kind);
        fc_step(c, &s, &out);
    }
    rc = make_rc(1000u, 2000u);
    fc_set_rc(c, &rc);
    for (int arm = 0; arm < 500; arm++) {
        fc_sensors s;
        fill_sensors(&s, t++, kind);
        fc_step(c, &s, &out);
    }
    rc = make_rc(1500u, 2000u);
    fc_set_rc(c, &rc);
    for (int pre = 0; pre < 500; pre++) {
        fc_sensors s;
        fill_sensors(&s, t++, kind);
        fc_step(c, &s, &out);
    }

    const clock_t c0 = clock();
    for (int i = 0; i < n_ticks; i++) {
        fc_sensors s;
        fill_sensors(&s, t++, kind);
        fc_step(c, &s, &out);
    }
    const clock_t c1 = clock();

    const double total_s =
        (double)(c1 - c0) / (double)(CLOCKS_PER_SEC > 0 ? CLOCKS_PER_SEC : 1);
    const double us_per_tick =
        (double)(c1 - c0) * 1e6 / ((double)(CLOCKS_PER_SEC > 0 ? CLOCKS_PER_SEC : 1) *
                                   (double)n_ticks);
    const int armed = out.flight_mode == (uint8_t)FC_FLIGHT_MODE_ARMED;
    const int finite = outputs_finite(&out);
    const unsigned long long hash = (unsigned long long)fc_state_hash(c);

    /* Информативный harness: без порогов по времени; только sanity. */
    CHECK(armed == 1, "bench: armed after warmup/ARM sequence");
    CHECK(finite == 1, "bench: finite outputs");
    CHECK(us_per_tick >= 0.0 && total_s >= 0.0, "bench: non-negative timing");
    CHECK(c1 >= c0, "bench: monotonic clock()");
    CHECK(n_ticks >= 20000, "bench: N >= 20000");
    CHECK(hash != 0u, "bench: non-zero fc_state_hash");

    printf("BENCH %s: %.3f us/tick (N=%d, total=%.3f s, armed=%d, finite=%d)\n",
           name, us_per_tick, n_ticks, total_s, armed, finite);
    fflush(stdout);
    fc_destroy(c);
}

int main(void) {
    setvbuf(stdout, NULL, _IONBF, 0);
    printf("== fc_sitl_bf bench (T-016/A-005, clock()/CLOCKS_PER_SEC) ==\n");
    run_bench("bf_armed_pid", BENCH_ARMED_PID, 100000);
    run_bench("bf_msp_crsf_rpm", BENCH_MSP_CRSF_RPM, 100000);
    run_bench("bf_osd_bb", BENCH_OSD_BB, 100000);
    run_bench("bf_imu_noise", BENCH_IMU_NOISE, 100000);
    printf("== bench checks=%d fails=%d ==\n", checks, fails);
    return fails ? 1 : 0;
}
