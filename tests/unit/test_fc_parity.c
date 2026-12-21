/* test_fc_parity.c — T-130/ADR-040: чистые функции приватного профиля BF 4.5.1.
 *
 * Проверяются дефолты, нормализация нулевых полей, валидация (границы и
 * конечность), формулы рейтов ACTUAL и динамического LPF, а также один
 * детерминированный шаг контроллера (моторный выход в [idle, 1]).
 */
#include "fc_parity.h"

#include <stdio.h>
#include <string.h>

static int checks = 0;
static int fails = 0;

#define CHECK(cond, msg)                                                                           \
    do {                                                                                           \
        checks++;                                                                                  \
        if (!(cond)) {                                                                             \
            printf("FAIL: %s\n", msg);                                                             \
            fails++;                                                                               \
        }                                                                                          \
    } while (0)

static void test_defaults(void) {
    fc_parity_profile p = fc_parity_default();
    CHECK(p.struct_size == (uint32_t)sizeof(p), "default struct_size");
    CHECK(p.version == FC_PARITY_PROFILE_VERSION, "default version");
    CHECK(p.rates_type == 0u, "rates ACTUAL");
    CHECK(p.rc_rate[0] == 7.0f && p.rate[0] == 67.0f, "rate defaults");
    /* BF 4.5.1 pid.h: ROLL 45/80/40/120, PITCH 47/84/46/125, YAW 45/80/0/120.
     * T-146 (ADR-040): yaw I = 20 (вместо BF-дефолта 80) — при исправленном
     * демпфировании yaw 2 1/с обеспечивает устойчивое слежение до 670 dps. */
    CHECK(p.pid_p[0] == 45.0f && p.pid_p[1] == 47.0f && p.pid_p[2] == 45.0f,
          "pid P defaults all axes");
    CHECK(p.pid_i[0] == 80.0f && p.pid_i[1] == 84.0f && p.pid_i[2] == 20.0f,
          "pid I defaults all axes (pitch 84, yaw 20 T-146)");
    CHECK(p.pid_d[0] == 40.0f && p.pid_d[1] == 46.0f && p.pid_d[2] == 0.0f,
          "pid D defaults all axes");
    CHECK(p.pid_ff[0] == 120.0f && p.pid_ff[1] == 125.0f && p.pid_ff[2] == 120.0f,
          "pid FF defaults all axes");
    CHECK(p.d_min[0] == 30.0f && p.d_min[1] == 34.0f && p.d_min[2] == 0.0f,
          "D_MIN defaults all axes");
    CHECK(p.gyro_lpf_min_hz == 250.0f && p.gyro_lpf_max_hz == 500.0f, "gyro dyn LPF");
    CHECK(p.dterm_lpf_min_hz == 75.0f && p.dterm_lpf2_hz == 150.0f, "dterm LPF");
    CHECK(p.pid_sum_limit == 500.0f && p.pid_sum_limit_yaw == 400.0f, "pidSum limits");
    CHECK(p.iterm_limit == 400.0f && p.iterm_windup_pct == 85.0f, "iterm limits");
    CHECK(p.mincheck_us == 1050.0f && p.minthrottle_us == 1070.0f, "throttle endpoints");
    CHECK(p.rc_center_us == 1500.0f && p.rc_deadband_us == 2.0f, "RC center/deadband");
    CHECK(p.rx_rate_hz == 250u, "default RX rate");
}

static void test_normalize_and_validate(void) {
    char err[128] = {0};
    fc_parity_profile p = fc_parity_default();
    CHECK(fc_parity_validate(&p, err, sizeof(err)) == 0, "default profile valid");
    CHECK(err[0] == '\0', "valid profile leaves no error text");

    fc_parity_profile zero;
    memset(&zero, 0, sizeof(zero));
    fc_parity_profile n;
    CHECK(fc_parity_normalize(&zero, &n) == 0, "zero profile normalises");
    CHECK(fc_parity_validate(&n, err, sizeof(err)) == 0, "normalised profile valid");
    CHECK(n.gyro_lpf_max_hz == p.gyro_lpf_max_hz, "zero gyro cutoff -> default");
    CHECK(n.pid_p[0] == p.pid_p[0], "zero PID -> default");
    CHECK(n.rc_rate[0] == p.rc_rate[0], "zero rate -> default");
    CHECK(n.rates_type == 0u && n.version == FC_PARITY_PROFILE_VERSION, "zero enums");

    fc_parity_profile bad = p;
    bad.struct_size = (uint32_t)sizeof(bad) - 4u;
    CHECK(fc_parity_validate(&bad, err, sizeof(err)) == -1 && err[0] != '\0',
          "struct_size mismatch rejected");
    bad = p;
    bad.version = FC_PARITY_PROFILE_VERSION + 1u;
    CHECK(fc_parity_validate(&bad, err, sizeof(err)) == -1, "version mismatch rejected");
    bad = p;
    bad.gyro_lpf_min_hz = MT_NAN;
    CHECK(fc_parity_validate(&bad, err, sizeof(err)) == -1, "NaN cutoff rejected");
    bad = p;
    bad.gyro_lpf_min_hz = -1.0f;
    CHECK(fc_parity_validate(&bad, err, sizeof(err)) == -1, "negative cutoff rejected");
    bad = p;
    bad.gyro_lpf_max_hz = 0.0f;
    CHECK(fc_parity_normalize(&bad, &n) == 0 && n.gyro_lpf_max_hz == p.gyro_lpf_max_hz,
          "zero field -> default before validation");
    bad = p;
    bad.rate_limit[0] = MT_INF;
    CHECK(fc_parity_validate(&bad, err, sizeof(err)) == -1, "Inf rate limit rejected");
    bad = p;
    bad.minthrottle_us = 3000.0f;
    CHECK(fc_parity_validate(&bad, err, sizeof(err)) == -1, "throttle order rejected");
    bad = p;
    bad.motor_idle = 0.9f;
    CHECK(fc_parity_validate(&bad, err, sizeof(err)) == -1, "motor idle+range rejected");
    bad = p;
    bad.rx_rate_hz = 1u;
    CHECK(fc_parity_validate(&bad, err, sizeof(err)) == -1, "RX rate rejected");
    CHECK(fc_parity_validate(NULL, err, sizeof(err)) == -1, "NULL profile rejected");
    CHECK(fc_parity_normalize(NULL, &n) == -1, "NULL source rejected");

    fc_parity_profile custom = p;
    custom.pid_p[0] = 60.0f;
    custom.rc_deadband_us = 5.0f;
    CHECK(fc_parity_normalize(&custom, &n) == 0, "custom profile normalises");
    CHECK(n.pid_p[0] == 60.0f && n.rc_deadband_us == 5.0f, "custom fields preserved");
}

static void test_formulas(void) {
    const fc_parity_profile p = fc_parity_default();
    float r1 = fc_parity_rates_actual_dps(0, 1.0f, &p);
    float r04 = fc_parity_rates_actual_dps(0, 0.4f, &p);
    CHECK(r1 > 669.9f && r1 < 670.1f, "ACTUAL full stick = 670 dps");
    CHECK(r04 > 123.9f && r04 < 124.1f, "ACTUAL 0.4 stick = 124 dps");
    /* T-146: рейты yaw не изменены — полный стик 670 dps (11.694 рад/с). */
    float ryaw = fc_parity_rates_actual_dps(2, 1.0f, &p);
    CHECK(ryaw > 669.9f && ryaw < 670.1f, "ACTUAL yaw full stick = 670 dps");
    CHECK(fc_parity_rates_actual_dps(0, -1.0f, &p) == -r1, "rates symmetric");
    CHECK(fc_parity_max_rate_dps(0, &p) == r1, "max rate = full stick");
    CHECK(fc_parity_dyn_lpf_cutoff(0.0f, 250.0f, 500.0f, 5.0f) == 250.0f,
          "dyn LPF at zero throttle");
    float mid = fc_parity_dyn_lpf_cutoff(0.5f, 250.0f, 500.0f, 5.0f);
    CHECK(mid > 250.0f && mid < 500.0f, "dyn LPF mid throttle");

    fc_parity_pt1 f1;
    fc_parity_pt1_init(&f1, 100.0f, 1.0f / 8000.0f);
    CHECK(f1.gain > 0.0f && f1.gain < 1.0f, "PT1 gain in (0,1)");
    float y = fc_parity_pt1_apply(&f1, 10.0f);
    CHECK(y > 0.0f && y < 10.0f, "PT1 approaches input");
    fc_parity_pt2 f2;
    fc_parity_pt2_init(&f2, 100.0f, 1.0f / 8000.0f);
    CHECK(fc_parity_pt2_apply(&f2, 10.0f) > 0.0f, "PT2 finite");
    fc_parity_pt3 f3;
    fc_parity_pt3_init(&f3, 100.0f, 1.0f / 8000.0f);
    fc_parity_pt3_seed(&f3, 7.0f);
    CHECK(fc_parity_pt3_apply(&f3, 7.0f) == 7.0f, "PT3 seed returns input");
    float thr = fc_parity_throttle_norm(1253u, &p);
    CHECK(thr > 0.26f && thr < 0.28f, "hover throttle in expected range");
}

static void test_ctrl_step(void) {
    fc_parity_profile p = fc_parity_default();
    fc_parity_ctrl c;
    fc_parity_ctrl_init(&c, &p, 1.0f / 8000.0f);
    uint16_t rc[16];
    for (int i = 0; i < 16; i++)
        rc[i] = 1500u;
    rc[2] = 1253u;
    rc[4] = 2000u;
    float gyro[3] = {0.0f, 0.0f, 0.0f};
    float cmd[4], sum[3], sp[3];
    for (uint32_t t = 0; t < 16000u; t++) {
        if (t == 8000u)
            rc[0] = 1700u;
        fc_parity_ctrl_step(&c, &p, rc, (t % 32u) == 0u, gyro, t / 8u, 1.0f / 8000.0f, cmd, sum,
                            sp);
        for (int i = 0; i < 4; i++) {
            CHECK(mt_is_finite(cmd[i]), "motor command finite");
            CHECK(cmd[i] >= p.motor_idle && cmd[i] <= 1.0f, "motor command bounded");
        }
        if (t == 15999u) {
            CHECK(c.filter_initialized && c.smoothing_seeded, "RC smoothing activated and seeded");
            CHECK(c.pid_sum[0] > 0.0f, "positive roll stick -> positive roll PID");
        }
    }
}

int main(void) {
    test_defaults();
    test_normalize_and_validate();
    test_formulas();
    test_ctrl_step();
    printf("== fc_parity checks=%d fails=%d ==\n", checks, fails);
    if (fails == 0)
        printf("ALL TESTS PASSED\n");
    return fails == 0 ? 0 : 1;
}
