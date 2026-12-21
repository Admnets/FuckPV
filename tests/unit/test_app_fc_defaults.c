/* test_app_fc_defaults.c — T-134: единый профиль ADR-040 и согласованные
 * дефолты приложения для cleanroom и Betaflight (desktop и web/WASM).
 *
 * Проверяются:
 *  - канонический газ висения 5" (MT_SIM_FC_HOVER_THROTTLE_US) в рабочем
 *    диапазоне и единый для обоих бэкендов;
 *  - mt_sim_fc_default_config: одинаковый FC/RC/IMU-профиль (ICM42688P +
 *    FC_IMU_INTERNAL, 8k/8k, High, CRSF 250 Гц/16 каналов, OSD/BB off,
 *    калиброванные sensor_sign/rot FRD→BF, tune=0) и детерминизм;
 *  - единый RC-ZOH таймлайн сценариев (ARM/газ) и стики по центру;
 *  - валидация/создание fc_ctx с этим конфигом.
 */
#include "mt_api/mt_api.h"
#include "mt_api/core_math.h"
#include "mt_api/core_physics.h"
#include "mt_api/fc_sitl.h"
#include "mt_default_desc.h"
#include "mt_sim_fc.h"

#include <stdio.h>
#include <string.h>

static int g_checks = 0;
static int g_fails = 0;

#define CHECK(cond, msg)                                                                           \
    do {                                                                                           \
        g_checks++;                                                                                \
        if (!(cond)) {                                                                             \
            printf("FAIL: %s\n", msg);                                                             \
            g_fails++;                                                                             \
        }                                                                                          \
    } while (0)

static int all_zero(const void *p, size_t n) {
    const uint8_t *b = (const uint8_t *)p;
    for (size_t i = 0; i < n; i++) {
        if (b[i] != 0u)
            return 0;
    }
    return 1;
}

static void test_hover_constant(void) {
    CHECK(MT_SIM_FC_HOVER_THROTTLE_US >= 1238u && MT_SIM_FC_HOVER_THROTTLE_US <= 1246u,
          "canonical hover throttle in 1238..1246 us (5\" ADR-040)");
    CHECK(MT_SIM_FC_SCEN_ARM_TICKS == MT_SIM_FC_BF_BOOT_TICKS,
          "scenario ARM tick unified with BF boot");
    CHECK(MT_SIM_FC_SCEN_THROTTLE_TICKS == MT_SIM_FC_BF_THROTTLE_TICK,
          "scenario throttle tick unified with BF boot+arm");
}

static void test_default_config(void) {
    cp_desc d;
    mt_default_desc(&d);
    fc_config a;
    fc_config b;
    memset(&a, 0xAA, sizeof(a));
    mt_sim_fc_default_config(&d, 777u, &a);
    mt_sim_fc_default_config(&d, 777u, &b);
    CHECK(memcmp(&a, &b, sizeof(a)) == 0, "default config deterministic");

    CHECK(a.struct_size == (uint32_t)sizeof(a), "struct_size");
    CHECK(a.abi_version == FC_SITL_ABI_VERSION, "abi_version");
    CHECK(a.master_seed == 777u, "master_seed passed through");
    CHECK(a.profile == (uint8_t)FC_PROFILE_HIGH, "profile HIGH");
    CHECK(a.loop_rate_hz == (uint16_t)FC_LOOP_8K, "loop 8 kHz");
    CHECK(a.gyro_model == (uint8_t)FC_GYRO_ICM42688P, "IMU profile: ICM42688P (both backends)");
    CHECK(a.imu_mode == (uint8_t)FC_IMU_INTERNAL, "IMU mode: realistic INTERNAL (both backends)");
    CHECK(a.rx.proto == (uint8_t)FC_RX_CRSF && a.rx.rate_hz == 250u && a.rx.baud == 420000u &&
              a.rx.channel_count == 16u,
          "RC profile: CRSF 250 Hz 16ch 420000");
    CHECK(a.osd.mode == (uint8_t)FC_OSD_MODE_NONE, "OSD none by default");
    CHECK(a.bb.enabled == 0u && a.bb.device == (uint8_t)FC_BB_DEVICE_NONE, "blackbox off");
    CHECK(all_zero(&a.tune, sizeof(a.tune)), "tune=0 (app must not bypass ADR-040 profile)");

    CHECK(a.board.sensor_rot_gyro[0] == 1.0f && a.board.sensor_rot_gyro[4] == 1.0f &&
              a.board.sensor_rot_gyro[8] == 1.0f && a.board.sensor_rot_gyro[1] == 0.0f,
          "gyro rot identity");
    CHECK(a.board.sensor_rot_acc[0] == 1.0f && a.board.sensor_rot_acc[4] == 1.0f &&
              a.board.sensor_rot_acc[8] == 1.0f && a.board.sensor_rot_acc[1] == 0.0f,
          "acc rot identity");
    CHECK(a.board.sensor_sign_gyro[0] == 1.0f && a.board.sensor_sign_gyro[1] == -1.0f &&
              a.board.sensor_sign_gyro[2] == -1.0f,
          "FRD->BF gyro signs {+1,-1,-1}");
    CHECK(a.board.sensor_sign_acc[0] == 1.0f && a.board.sensor_sign_acc[1] == -1.0f &&
              a.board.sensor_sign_acc[2] == 1.0f,
          "FRD->BF accel signs {+1,-1,+1}");
    CHECK(a.board.cell_count == d.powertrain.battery.cells_series, "cell_count from preset");
    CHECK(a.board.motor_pole_pairs == d.powertrain.motor[0].pole_pairs, "pole pairs from preset");

    char err[256] = {0};
    CHECK(fc_validate_config(&a, err, sizeof(err)) == 0,
          "default config valid for fc_validate_config");
    fc_ctx *fc = fc_create(&a, NULL);
    CHECK(fc != NULL, "fc_create with default config");
    if (fc)
        fc_destroy(fc);
}

static void test_rc_timeline(void) {
    fc_rc_input r;
    mt_sim_fc_fill_rc_bf(0u, (uint16_t)MT_SIM_FC_HOVER_THROTTLE_US, &r);
    CHECK(r.channel_count == 16u, "16 channels");
    CHECK(r.rc_us[0] == 1500u && r.rc_us[1] == 1500u && r.rc_us[3] == 1500u,
          "sticks centered at tick 0");
    CHECK(r.rc_us[2] == 1000u && r.rc_us[4] == 1000u, "boot: throttle/AUX1 low");
    mt_sim_fc_fill_rc_bf(MT_SIM_FC_SCEN_ARM_TICKS - 1u, (uint16_t)MT_SIM_FC_HOVER_THROTTLE_US, &r);
    CHECK(r.rc_us[2] == 1000u && r.rc_us[4] == 1000u, "before ARM tick still low");
    mt_sim_fc_fill_rc_bf(MT_SIM_FC_SCEN_ARM_TICKS, (uint16_t)MT_SIM_FC_HOVER_THROTTLE_US, &r);
    CHECK(r.rc_us[4] == 2000u && r.rc_us[2] == 1000u, "ARM tick: AUX1 high, throttle still low");
    mt_sim_fc_fill_rc_bf(MT_SIM_FC_SCEN_THROTTLE_TICKS - 1u, (uint16_t)MT_SIM_FC_HOVER_THROTTLE_US,
                         &r);
    CHECK(r.rc_us[2] == 1000u && r.rc_us[4] == 2000u, "before throttle tick low");
    mt_sim_fc_fill_rc_bf(MT_SIM_FC_SCEN_THROTTLE_TICKS, (uint16_t)MT_SIM_FC_HOVER_THROTTLE_US, &r);
    CHECK(r.rc_us[2] == MT_SIM_FC_HOVER_THROTTLE_US && r.rc_us[4] == 2000u,
          "throttle tick: canonical hover us");
    CHECK(r.rc_us[0] == 1500u && r.rc_us[1] == 1500u && r.rc_us[3] == 1500u,
          "sticks stay centered (no demo sticks in shared timeline)");
    mt_sim_fc_fill_rc_bf(200000u, (uint16_t)MT_SIM_FC_HOVER_THROTTLE_US, &r);
    CHECK(r.rc_us[2] == MT_SIM_FC_HOVER_THROTTLE_US && r.rc_us[5] == 1500u,
          "timeline steady after throttle tick");
}

int main(void) {
    test_hover_constant();
    test_default_config();
    test_rc_timeline();
    printf("app_fc_defaults checks=%d fails=%d\n", g_checks, g_fails);
    return g_fails == 0 ? 0 : 1;
}
