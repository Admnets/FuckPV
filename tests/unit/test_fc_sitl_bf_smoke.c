/* SPDX-License-Identifier: MIT */
/* test_fc_sitl_bf_smoke.c — smoke-тест desktop-бэкенда Betaflight 4.5.1
 * (MT_FC_BACKEND=betaflight, ADR-025 / T-005).
 *
 * Проверяет контракт include/mt_api/fc_sitl.h поверх фасада fc_betaflight.c:
 * validate/create/reset/step 8000 тиков/set_rc/destroy дважды → одинаковый
 * fc_state_hash, без NaN, без крашей, fc_abi_version() == FC_SITL_ABI_VERSION,
 * безопасные заглушки MSP/BB/OSD и отсутствие аллокаций в тике.
 */
#include "mt_api/fc_sitl.h"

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

static fc_config make_cfg(void) {
    fc_config c;
    memset(&c, 0, sizeof(c));
    c.struct_size = (uint32_t)sizeof(c);
    c.abi_version = FC_SITL_ABI_VERSION;
    c.master_seed = 12345u;
    c.profile = (uint8_t)FC_PROFILE_HIGH;
    c.gyro_model = (uint8_t)FC_GYRO_IDEAL;
    c.imu_mode = (uint8_t)FC_IMU_EXTERNAL;
    c.loop_rate_hz = (uint16_t)FC_LOOP_8K;
    c.imu.odr_hz = 8000u;
    c.imu.gyro_fsr_dps = 2000.0f;
    c.imu.accel_fsr_g = 16.0f;
    c.imu.temperature_c = 25.0f;
    c.osd.mode = (uint8_t)FC_OSD_MODE_MAX7456;
    c.osd.cols = (uint8_t)FC_OSD_COLS;
    c.osd.rows = (uint8_t)FC_OSD_ROWS;
    c.osd.video_system = (uint8_t)FC_VIDEO_PAL;
    c.osd.framerate_hz = 12u;
    c.bb.enabled = 1u;
    c.bb.device = (uint8_t)FC_BB_DEVICE_FLASH;
    c.bb.flash_kb = 16384u;
    c.msp.rx_ring = (uint16_t)FC_MSP_RX_RING_DEFAULT;
    c.msp.tx_ring = (uint16_t)FC_MSP_TX_RING_DEFAULT;
    c.rx.proto = (uint8_t)FC_RX_CRSF;
    c.rx.channel_count = 16u;
    c.board.cell_count = 6u;
    c.board.motor_pole_pairs = 7u;
    c.board.flash_size_mb = 16u;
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

static fc_sensors make_sensors(uint64_t tick) {
    fc_sensors s;
    memset(&s, 0, sizeof(s));
    s.tick = tick;
    s.gyro_rad_s.x = 0.1f;
    s.gyro_rad_s.y = -0.2f;
    s.gyro_rad_s.z = 0.3f;
    s.accel_m_s2.z = 9.80665f;
    s.vbat_v = 22.2f;
    s.ibat_a = 5.0f;
    s.valid_mask = FC_SENSOR_VALID_GYRO | FC_SENSOR_VALID_ACCEL |
                   FC_SENSOR_VALID_VBAT | FC_SENSOR_VALID_IBAT;
    return s;
}

static int g_alloc_calls = 0;
static int g_free_calls = 0;
static int g_alloc_in_tick = 0;
static int g_in_tick = 0;

static void* smoke_alloc(void* ctx, size_t size, size_t align) {
    (void)ctx;
    (void)align;
    g_alloc_calls++;
    if (g_in_tick) g_alloc_in_tick++;
    return malloc(size);
}

static void smoke_free(void* ctx, void* ptr) {
    (void)ctx;
    g_free_calls++;
    if (g_in_tick) g_alloc_in_tick++;
    free(ptr);
}

static float out_max_abs(const fc_outputs* o) {
    float m = 0.0f;
    for (int i = 0; i < 4; i++) {
        float a = fabsf(o->motor_cmd[i]);
        if (a > m) m = a;
        float r = fabsf(o->motor_rpm[i]);
        if (r > m) m = r;
    }
    float b = fabsf(o->vbat_v);
    if (b > m) m = b;
    return m;
}

/* Полный прогон: disarmed 8000 тиков, затем ARM и ещё 8000 тиков. */
static uint64_t run_sequence(int run_idx) {
    fc_config cfg = make_cfg();
    mt_alloc al;
    memset(&al, 0, sizeof(al));
    al.alloc = smoke_alloc;
    al.free = smoke_free;
    g_alloc_calls = 0;
    g_free_calls = 0;

    fc_ctx* c = fc_create(&cfg, &al);
    CHECK(c != NULL, "fc_create");
    if (!c) return 0u;
    CHECK(g_alloc_calls == 1, "alloc called once in create");

    fc_rc_input rc = make_rc(1500u, 1000u);
    fc_set_rc(c, &rc);
    fc_sensors s;
    fc_outputs out;
    memset(&out, 0, sizeof(out));

    g_in_tick = 1;
    float max_abs = 0.0f;
    for (uint64_t t = 0; t < 8000u; t++) {
        s = make_sensors(t);
        fc_step(c, &s, &out);
        float m = out_max_abs(&out);
        if (m > max_abs) max_abs = m;
    }
    g_in_tick = 0;
    CHECK(out.flight_mode == (uint8_t)FC_FLIGHT_MODE_DISARMED, "disarmed mode initially");
    for (int i = 0; i < 4; i++) {
        CHECK(out.dshot[i] == 0u, "disarmed dshot == 0");
        CHECK(out.motor_cmd[i] == 0.0f, "disarmed motor_cmd == 0");
    }
    CHECK(isfinite(max_abs), "disarmed outputs finite");

    /* ARM по AUX1 (канал 5). */
    rc = make_rc(1600u, 2000u);
    fc_set_rc(c, &rc);
    g_in_tick = 1;
    for (uint64_t t = 8000u; t < 16000u; t++) {
        s = make_sensors(t);
        fc_step(c, &s, &out);
    }
    g_in_tick = 0;
    CHECK(out.flight_mode == (uint8_t)FC_FLIGHT_MODE_ARMED, "armed after AUX high");
    CHECK((out.status_flags & FC_STATUS_ARMED) != 0u, "status ARMED set");
    CHECK(out.loop_rate_hz == 8u, "loop_rate_hz == 8 kHz");
    for (int i = 0; i < 4; i++) {
        CHECK(out.dshot[i] == 0u, "T-005 slice: motors 0 (Betaflight loop not wired)");
    }
    CHECK(isfinite(out.vbat_v) && isfinite(out.ibat_a), "armed outputs finite");

    /* OSD/BB/MSP безопасные заглушки. */
    CHECK(fc_blackbox_size(c) == 0u, "blackbox_size == 0");
    CHECK(fc_blackbox_capacity(c) == 16384u * 1024u, "blackbox_capacity from flash_kb");
    CHECK(fc_blackbox_read(c, NULL, 0) == 0u, "blackbox_read == 0");
    CHECK(fc_msp_rx(c, NULL, 0) == 0u, "msp_rx == 0");
    CHECK(fc_msp_tx_pending(c) == 0u, "msp_tx_pending == 0");
    const fc_osd_frame* osd = fc_osd_get(c);
    CHECK(osd != NULL, "osd frame present when mode != NONE");
    size_t fsz = 0;
    const uint8_t* font = fc_osd_font(c, &fsz);
    CHECK(font != NULL && fsz == FC_OSD_FONT_BYTES, "osd font size");

    fc_stats st;
    fc_get_stats(c, &st);
    CHECK(st.loop_rate_hz == 8000u, "stats loop_rate_hz");

    uint64_t h = fc_state_hash(c);
    CHECK(h != 0u, "state_hash nonzero");

    g_in_tick = 1;
    fc_reset(c, &cfg);
    g_in_tick = 0;
    CHECK(fc_state_hash(c) != h, "reset changes state hash");

    fc_destroy(c);
    CHECK(g_free_calls == 1, "free called once in destroy");
    CHECK(g_alloc_in_tick == 0, "zero allocations inside fc_step/fc_reset");
    (void)run_idx;
    return h;
}

int main(void) {
    printf("== fc_sitl_bf smoke (Betaflight 4.5.1 desktop host-HAL) ==\n");

    CHECK(fc_abi_version() == FC_SITL_ABI_VERSION, "abi_version == FC_SITL_ABI_VERSION");
    const char* ver = fc_version_string();
    CHECK(ver != NULL, "version string non-null");
    if (ver) {
        CHECK(strstr(ver, "Betaflight 4.5.1") != NULL, "version mentions Betaflight 4.5.1");
        CHECK(strstr(ver, "desktop host-HAL") != NULL, "version mentions desktop host-HAL");
    }

    char err[128];
    fc_config cfg = make_cfg();
    CHECK(fc_validate_config(&cfg, err, sizeof(err)) == 0, "validate valid cfg");
    CHECK(err[0] == '\0', "valid cfg no error text");
    CHECK(fc_validate_config(NULL, err, sizeof(err)) == -1, "validate NULL cfg");
    fc_config bad = cfg;
    bad.struct_size = (uint32_t)sizeof(bad) - 4u;
    CHECK(fc_validate_config(&bad, err, sizeof(err)) == -1, "validate bad struct_size");
    bad = cfg;
    bad.abi_version = FC_SITL_ABI_VERSION + 1u;
    CHECK(fc_validate_config(&bad, err, sizeof(err)) == -1, "validate bad abi_version");
    bad = cfg;
    bad.loop_rate_hz = 3000u;
    CHECK(fc_validate_config(&bad, err, sizeof(err)) == -1, "validate bad loop_rate_hz");
    CHECK(fc_create(&bad, NULL) == NULL, "create rejects invalid cfg");

    uint64_t h1 = run_sequence(0);
    uint64_t h2 = run_sequence(1);
    CHECK(h1 == h2, "determinism: two independent runs give identical fc_state_hash");
    CHECK(h1 != 0u, "hash nonzero");

    printf("== checks=%d fails=%d ==\n", checks, fails);
    if (fails == 0) printf("ALL TESTS PASSED\n");
    return fails ? 1 : 0;
}
