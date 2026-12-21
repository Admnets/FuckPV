/* test_rc_center_throttle.c — T-128: единый центр RC и карта газ->мотор
 * для обеих сборок fc_sitl (cleanroom и Betaflight host-HAL).
 *
 * Проверки:
 *  - 1500 мкс и +-2 мкс deadband дают нулевой rc_command/нулевой момент
 *    (в BF — через bf_host_state.rc_command, в CR — по симметрии моторов);
 *  - +-5/+-10 мкс дают команду с ожидаемым знаком в обеих сборках;
 *  - таблица газ->motor_cmd совпадает с общим профилем fc_rc_parity.h;
 *  - hover при 1253 мкс и нейтральных стиках не создаёт вращения.
 *
 * Тест использует только публичный fc_sitl.h и приватный (внутри fc_sitl)
 * fc_rc_parity.h; include/mt_api не изменяется. На выходах сравниваются
 *motor_cmd (0..1), т.е. моторный выход после bf_to_contract-перестановки.
 */
#include "mt_api/fc_sitl.h"
#include "fc_rc_parity.h"

#if defined(MT_FC_BACKEND_BETAFLIGHT)
#include "bf_host.h"
#endif

#include <stdio.h>
#include <string.h>

static int fails = 0;
static int checks = 0;

#define CHECK(cond, msg)                                                                           \
    do {                                                                                           \
        checks++;                                                                                  \
        if (!(cond)) {                                                                             \
            printf("FAIL: %s (%s:%d)\n", msg, __FILE__, __LINE__);                                 \
            fails++;                                                                               \
        }                                                                                          \
    } while (0)

#define NEAR(a, b, tol) (((a) - (b) <= (tol)) && ((b) - (a) <= (tol)))

#if defined(MT_FC_BACKEND_BETAFLIGHT)
#define BACKEND_NAME "betaflight"
#elif defined(MT_FC_BACKEND_CLEANROOM)
#define BACKEND_NAME "cleanroom"
#else
#define BACKEND_NAME "unknown"
#endif

static fc_config make_cfg(void) {
    fc_config c;
    memset(&c, 0, sizeof(c));
    c.struct_size = (uint32_t)sizeof(c);
    c.abi_version = FC_SITL_ABI_VERSION;
    c.master_seed = 1u;
    c.profile = (uint8_t)FC_PROFILE_HIGH;
    c.gyro_model = (uint8_t)FC_GYRO_IDEAL;
    c.imu_mode = (uint8_t)FC_IMU_EXTERNAL; /* чистый сенсор в обеих сборках */
    c.loop_rate_hz = (uint16_t)FC_LOOP_8K;
    c.imu.odr_hz = 8000u;
    c.imu.gyro_fsr_dps = 2000.0f;
    c.imu.accel_fsr_g = 16.0f;
    c.imu.temperature_c = 25.0f;
    c.osd.mode = (uint8_t)FC_OSD_MODE_NONE;
    c.osd.cols = (uint8_t)FC_OSD_COLS;
    c.osd.rows = (uint8_t)FC_OSD_ROWS;
    c.osd.framerate_hz = 12u;
    c.bb.enabled = 0u;
    c.bb.device = (uint8_t)FC_BB_DEVICE_NONE;
    c.bb.flash_kb = 16384u;
    c.msp.rx_ring = (uint16_t)FC_MSP_RX_RING_DEFAULT;
    c.msp.tx_ring = (uint16_t)FC_MSP_TX_RING_DEFAULT;
    c.rx.proto = (uint8_t)FC_RX_CRSF;
    c.rx.rate_hz = 250u;
    c.rx.channel_count = 16u;
    c.board.cell_count = 6u;
    c.board.motor_pole_pairs = 7u;
    c.board.flash_size_mb = 16u;
    return c;
}

/* Один тик с нулевым гироскопом и заданными каналами. */
static void run_rc(fc_ctx *c, uint64_t *tick, uint16_t thr, uint16_t roll, uint16_t pitch,
                   uint16_t yaw, uint64_t n, fc_outputs *out) {
    fc_rc_input rc;
    memset(&rc, 0, sizeof(rc));
    for (int i = 0; i < 16; i++)
        rc.rc_us[i] = FC_PARITY_RC_CENTER_US;
    rc.rc_us[0] = roll;
    rc.rc_us[1] = pitch;
    rc.rc_us[2] = thr;
    rc.rc_us[3] = yaw;
    rc.rc_us[4] = 2000u; /* AUX1 ARM */
    rc.channel_count = 16u;
    fc_set_rc(c, &rc);
    for (uint64_t i = 0; i < n; i++) {
        fc_sensors s;
        memset(&s, 0, sizeof(s));
        s.tick = *tick;
        s.accel_m_s2.z = 9.80665f;
        s.vbat_v = 22.2f;
        s.ibat_a = 1.0f;
        s.valid_mask = FC_SENSOR_VALID_GYRO | FC_SENSOR_VALID_ACCEL | FC_SENSOR_VALID_VBAT |
                       FC_SENSOR_VALID_IBAT;
        fc_step(c, &s, out);
        (*tick)++;
    }
}

/* Общая процедура ARM: BF требует ~0.5 с RXLOSS-recovery + калибровку
 * гироскопа и низкий газ на момент взвода; CR просто ждёт AUX1 high. */
static void arm(fc_ctx *c, uint64_t *tick) {
    fc_outputs out;
    memset(&out, 0, sizeof(out));
    fc_rc_input rc;
    memset(&rc, 0, sizeof(rc));
    for (int i = 0; i < 16; i++)
        rc.rc_us[i] = FC_PARITY_RC_CENTER_US;
    rc.rc_us[2] = 1000u;
    rc.rc_us[4] = 1000u;
    rc.channel_count = 16u;
    fc_set_rc(c, &rc);
    fc_sensors s;
    memset(&s, 0, sizeof(s));
    s.accel_m_s2.z = 9.80665f;
    s.vbat_v = 22.2f;
    s.valid_mask =
        FC_SENSOR_VALID_GYRO | FC_SENSOR_VALID_ACCEL | FC_SENSOR_VALID_VBAT | FC_SENSOR_VALID_IBAT;
    for (uint64_t i = 0; i < 5000u; i++) {
        s.tick = *tick;
        fc_step(c, &s, &out);
        (*tick)++;
    }
    rc.rc_us[4] = 2000u;
    fc_set_rc(c, &rc);
    for (uint64_t i = 0; i < 700u; i++) {
        s.tick = *tick;
        fc_step(c, &s, &out);
        (*tick)++;
    }
}

static float motor_moment(const fc_outputs *o, int axis) {
    const float m[4] = {o->motor_cmd[0], o->motor_cmd[1], o->motor_cmd[2], o->motor_cmd[3]};
    if (axis == 0)
        return (m[1] + m[2]) - (m[0] + m[3]); /* roll  */
    if (axis == 1)
        return (m[0] + m[2]) - (m[1] + m[3]); /* pitch */
    return (m[0] + m[1]) - (m[2] + m[3]);     /* yaw   */
}

/* Таблица газ->мотор: обе сборки обязаны попадать в общий профиль. */
static void test_throttle_table(void) {
    static const uint16_t us_table[] = {1000u, 1050u, 1100u, 1200u, 1239u,
                                        1253u, 1500u, 1800u, 2000u};
    for (unsigned i = 0; i < sizeof(us_table) / sizeof(us_table[0]); i++) {
        fc_config cfg = make_cfg();
        fc_ctx *c = fc_create(&cfg, NULL);
        CHECK(c != NULL, "throttle table create");
        if (!c)
            continue;
        uint64_t t = 0u;
        fc_outputs out;
        memset(&out, 0, sizeof(out));
        arm(c, &t);
        run_rc(c, &t, us_table[i], FC_PARITY_RC_CENTER_US, FC_PARITY_RC_CENTER_US,
               FC_PARITY_RC_CENTER_US, 300u, &out);
        float sum = 0.0f;
        const uint64_t n = 64u;
        for (uint64_t k = 0; k < n; k++) {
            run_rc(c, &t, us_table[i], FC_PARITY_RC_CENTER_US, FC_PARITY_RC_CENTER_US,
                   FC_PARITY_RC_CENTER_US, 1u, &out);
            sum += out.motor_cmd[0] + out.motor_cmd[1] + out.motor_cmd[2] + out.motor_cmd[3];
        }
        const float got = sum / (4.0f * (float)n);
        const float want = fc_parity_throttle_unit(us_table[i]);
        /* CR точно следует профилю; BF host-HAL добавляет 1 мкс PWM-квантование,
         * dyn-idle и sag-компенсацию (Level A допуск PO 2..5%, здесь ≤1.1%). */
        printf("TABLE backend=%s us=%u motor_cmd=%.5f profile=%.5f\n", BACKEND_NAME,
               (unsigned)us_table[i], got, want);
#if defined(MT_FC_BACKEND_BETAFLIGHT)
        const float tol = 0.012f;
#else
        const float tol = 0.006f;
#endif
        CHECK(out.flight_mode == (uint8_t)FC_FLIGHT_MODE_ARMED, "throttle table armed");
        CHECK(NEAR(got, want, tol), "throttle table matches common profile");
        for (int j = 1; j < 4; j++) {
            CHECK(NEAR(out.motor_cmd[j], out.motor_cmd[0], 0.006f),
                  "throttle table motors symmetric at center");
        }
        fc_destroy(c);
    }
}

/* Центры 1500 +-0/2/5/10 мкс по каждой из осей. */
static void test_centers(void) {
    static const int16_t offsets[] = {-10, -5, -2, 0, 2, 5, 10};
    for (int axis = 0; axis < 3; axis++) {
        for (unsigned k = 0; k < sizeof(offsets) / sizeof(offsets[0]); k++) {
            fc_config cfg = make_cfg();
            fc_ctx *c = fc_create(&cfg, NULL);
            CHECK(c != NULL, "center create");
            if (!c)
                continue;
            uint64_t t = 0u;
            fc_outputs out;
            memset(&out, 0, sizeof(out));
            arm(c, &t);
            uint16_t stick[3] = {FC_PARITY_RC_CENTER_US, FC_PARITY_RC_CENTER_US,
                                 FC_PARITY_RC_CENTER_US};
            const int16_t off = offsets[k];
            stick[axis] = (uint16_t)((int)FC_PARITY_RC_CENTER_US + off);
            /* Низкий газ здесь убирает зависимость от RC-smoothing (T-127):
             * проверяется только момент от стика. */
            run_rc(c, &t, 1000u, stick[0], stick[1], stick[2], 200u, &out);
            const float mom = motor_moment(&out, axis);
            const int inside =
                off >= -(int)FC_PARITY_RC_DEADBAND_US && off <= (int)FC_PARITY_RC_DEADBAND_US;
            /* T-092: высокий канал pitch (положительное смещение) => нос вниз. */
            const int want_sign = (axis == 1) ? -((off > 0) - (off < 0)) : ((off > 0) - (off < 0));
            printf("CENTER backend=%s axis=%d off=%+d moment=%+.5f inside=%d\n", BACKEND_NAME, axis,
                   (int)off, mom, inside);
            if (inside) {
                CHECK(mom < 0.006f && mom > -0.006f, "center deadband -> zero moment");
            } else {
                CHECK(want_sign != 0 &&
                          ((mom > 0.0005f && want_sign > 0) || (mom < -0.0005f && want_sign < 0)),
                      "center offset -> signed moment");
            }
#if defined(MT_FC_BACKEND_BETAFLIGHT)
            bf_host_state hs;
            memset(&hs, 0, sizeof(hs));
            bf_host_get_state(&hs);
            printf("CENTER_BF axis=%d off=%+d rc_command=%+.5f\n", axis, (int)off,
                   hs.rc_command[axis]);
            /* Sign rcCommand в BF: ROLL/PITCH по каналу, YAW инвертирован. */
            const int rc_sign = (axis == 2) ? -((off > 0) - (off < 0)) : ((off > 0) - (off < 0));
            if (inside) {
                CHECK(hs.rc_command[axis] == 0.0f, "BF rc_command exactly zero at center");
            } else {
                CHECK(((hs.rc_command[axis] > 0.0f) == (rc_sign > 0)) &&
                          (hs.rc_command[axis] < 0.0f) == (rc_sign < 0),
                      "BF rc_command sign follows stick");
            }
#endif
            fc_destroy(c);
        }
    }
}

/* Говер с нейтральными стиками: все моторы равны, вращения нет. */
static void test_hover_no_rotation(void) {
    fc_config cfg = make_cfg();
    fc_ctx *c = fc_create(&cfg, NULL);
    CHECK(c != NULL, "hover create");
    if (!c)
        return;
    uint64_t t = 0u;
    fc_outputs out;
    memset(&out, 0, sizeof(out));
    arm(c, &t);
    run_rc(c, &t, 1253u, FC_PARITY_RC_CENTER_US, FC_PARITY_RC_CENTER_US, FC_PARITY_RC_CENTER_US,
           400u, &out);
    CHECK(out.flight_mode == (uint8_t)FC_FLIGHT_MODE_ARMED, "hover armed");
    for (int j = 1; j < 4; j++) {
        CHECK(NEAR(out.motor_cmd[j], out.motor_cmd[0], 0.006f),
              "hover motors symmetric (no rotation)");
    }
#if defined(MT_FC_BACKEND_BETAFLIGHT)
    bf_host_state hs;
    memset(&hs, 0, sizeof(hs));
    bf_host_get_state(&hs);
    CHECK(hs.rc_command[0] == 0.0f && hs.rc_command[1] == 0.0f && hs.rc_command[2] == 0.0f,
          "hover BF rc_command roll/pitch/yaw exactly zero");
#endif
    fc_destroy(c);
}

int main(void) {
    test_throttle_table();
    test_centers();
    test_hover_no_rotation();
    printf("rc_center_throttle backend=%s checks=%d fails=%d\n", BACKEND_NAME, checks, fails);
    return fails ? 1 : 0;
}
