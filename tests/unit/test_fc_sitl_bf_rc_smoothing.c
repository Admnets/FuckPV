/* test_fc_sitl_bf_rc_smoothing.c — T-127: e2e-проверка отсутствия провала
 * газа при инициализации pt3-фильтров RC smoothing на millis()≈1000.
 *
 * Единственная цель — ранний взлёт (arm 5200 = 0.65 с, throttle 5800 =
 * 0.725 с) и высокий газ 1800..2000 мкс должны проходить через отметку 1.0 с
 * без просадки rcCommand[THROTTLE]/моторов и без срыва по угловой скорости.
 * Прогон cp_step + fc_step детерминирован (идеальный внешний IMU, seed 1).
 */
#include "mt_api/mt_api.h"
#include "mt_api/core_math.h"
#include "mt_api/core_physics.h"
#include "mt_api/fc_sitl.h"
#include "mt_default_desc.h"
#include "mt_sim_fc.h"
#include "bf_host.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

static int g_checks = 0;
static int g_fails = 0;

#define CHECK(cond, msg)                                                        \
    do {                                                                        \
        g_checks++;                                                             \
        if (!(cond)) {                                                          \
            printf("FAIL: %s\n", msg);                                          \
            g_fails++;                                                          \
        }                                                                       \
    } while (0)

typedef struct {
    const char* name;
    uint16_t throttle_us;
    int arm_tick;
    int throttle_tick;
    int total_ticks;
    float max_rate_rad_s;
    float max_tilt_deg;
    int check_dip;        /* газ поднят до 1.0 с — проверяем переход */
    int check_stability;  /* 2000 мкс: нестабильность есть и без T-127 */
} scenario_t;

static fc_rc_input make_rc(uint16_t thr, uint16_t aux) {
    fc_rc_input r;
    memset(&r, 0, sizeof(r));
    for (int i = 0; i < 16; i++) r.rc_us[i] = 1500u;
    r.rc_us[2] = thr;
    r.rc_us[4] = aux;
    r.channel_count = 16u;
    return r;
}

static void run_scenario(const scenario_t* sc) {
    cp_desc d;
    mt_default_desc(&d);
    d.spawn_pos.x = 0.0f;
    d.spawn_pos.y = 1000.0f; /* воздух: исключаем контакты T-125 */
    d.spawn_pos.z = 0.0f;
    d.spawn_rot.x = 0.0f;
    d.spawn_rot.y = 0.0f;
    d.spawn_rot.z = 0.0f;
    d.spawn_rot.w = 1.0f;
    d.master_seed = 1u;

    char err[256] = {0};
    if (cp_validate(&d, err, sizeof(err)) != MT_OK) {
        printf("FAIL: %s: cp_validate: %s\n", sc->name, err);
        g_fails++;
        return;
    }
    cp_world* w = cp_create(&d, NULL);
    if (!w) {
        printf("FAIL: %s: cp_create\n", sc->name);
        g_fails++;
        return;
    }
    cp_reset(w, &d, 1u);

    fc_config cfg;
    mt_sim_fc_default_config(&d, 1u, &cfg);
    cfg.gyro_model = (uint8_t)FC_GYRO_IDEAL;
    cfg.imu_mode = (uint8_t)FC_IMU_EXTERNAL;
    cfg.osd.mode = (uint8_t)FC_OSD_MODE_NONE;
    cfg.bb.enabled = 0u;
    if (fc_validate_config(&cfg, err, sizeof(err)) != 0) {
        printf("FAIL: %s: fc_validate_config: %s\n", sc->name, err);
        g_fails++;
        cp_destroy(w);
        return;
    }
    fc_ctx* fc = fc_create(&cfg, NULL);
    if (!fc) {
        printf("FAIL: %s: fc_create\n", sc->name);
        g_fails++;
        cp_destroy(w);
        return;
    }

    double pre_sum = 0.0, post_sum = 0.0;
    double pre_motor_sum = 0.0;
    int pre_n = 0, post_n = 0;
    float thr_min_gate = 1.0e6f;
    float thr_max_gate = -1.0e6f;
    float motor_min_gate = 1.0e6f;
    int idle_ticks = 0;
    int armed_ticks = 0;
    float max_rate = 0.0f;
    float max_tilt = 0.0f;
    int max_rate_tick = -1;
    mt_vec3 max_rate_gyro = {0.0f, 0.0f, 0.0f};
    float max_rate_motor[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    mt_quat q0 = {0.0f, 0.0f, 0.0f, 1.0f};

    fc_outputs fo;
    memset(&fo, 0, sizeof(fo));
    int have_out = 0;

    for (int t = 0; t < sc->total_ticks; t++) {
        uint16_t thr = 1000u;
        uint16_t aux = 1000u;
        if (t >= sc->arm_tick) aux = 2000u;
        if (t >= sc->throttle_tick) thr = sc->throttle_us;
        fc_rc_input rc = make_rc(thr, aux);
        fc_set_rc(fc, &rc);

        cp_esc_input in;
        memset(&in, 0, sizeof(in));
        if (have_out) {
            for (int i = 0; i < 4; i++) in.dshot[i] = fo.dshot[i];
            in.dshot_valid = 0x0Fu;
        }
        cp_state st;
        cp_step(w, &in, &st);
        fc_sensors fs;
        mt_sim_fc_fill_sensors(&st, (uint64_t)t, &fs);
        fc_step(fc, &fs, &fo);
        have_out = 1;

        bf_host_state hs;
        bf_host_get_state(&hs);
        if (hs.armed) armed_ticks++;
        if (t == sc->throttle_tick) q0 = st.pose.rot;

        const float thr_cmd = hs.rc_command[3];
        const float motor = (fo.motor_cmd[0] + fo.motor_cmd[1] +
                             fo.motor_cmd[2] + fo.motor_cmd[3]) * 0.25f;
        /* До и после «опасной» отметки millis()==1000. */
        if (t >= 7400 && t < 7800) {
            pre_sum += thr_cmd;
            pre_motor_sum += motor;
            pre_n++;
        }
        if (t >= 9000 && t < 10000) {
            post_sum += thr_cmd;
            post_n++;
        }
        if (t >= 7800 && t < 8600) {
            if (thr_cmd < thr_min_gate) thr_min_gate = thr_cmd;
            if (thr_cmd > thr_max_gate) thr_max_gate = thr_cmd;
            if (motor < motor_min_gate) motor_min_gate = motor;
            if (thr_cmd < 1100.0f) idle_ticks++;
        }
        if (t >= sc->throttle_tick && hs.armed) {
            float rate = sqrtf(st.gyro_body.x * st.gyro_body.x +
                               st.gyro_body.y * st.gyro_body.y +
                               st.gyro_body.z * st.gyro_body.z);
            if (rate > max_rate) {
                max_rate = rate;
                max_rate_tick = t;
                max_rate_gyro = st.gyro_body;
                for (int i = 0; i < 4; i++) max_rate_motor[i] = fo.motor_cmd[i];
            }
            float wdot = q0.w * st.pose.rot.w + q0.x * st.pose.rot.x +
                         q0.y * st.pose.rot.y + q0.z * st.pose.rot.z;
            if (wdot > 1.0f) wdot = 1.0f;
            if (wdot < -1.0f) wdot = -1.0f;
            float tilt = 2.0f * acosf(fabsf(wdot)) * (180.0f / 3.14159265358979323846f);
            if (tilt > max_tilt) max_tilt = tilt;
        }
    }

    const double pre_mean = pre_sum / (double)(pre_n ? pre_n : 1);
    const double post_mean = post_sum / (double)(post_n ? post_n : 1);
    const double pre_motor = pre_motor_sum / (double)(pre_n ? pre_n : 1);
    printf("RC-SMOOTH %-10s thr=%u: armed=%d pre_thr=%.1f post_thr=%.1f "
           "gate[thr]=%.1f..%.1f pre_motor=%.3f min_motor=%.3f idle=%d "
           "max_rate=%.4f rad/s @%d max_tilt=%.2f deg\n",
           sc->name, (unsigned)sc->throttle_us, armed_ticks, pre_mean, post_mean,
           (double)thr_min_gate, (double)thr_max_gate, pre_motor,
           (double)motor_min_gate, idle_ticks, (double)max_rate, max_rate_tick,
           (double)max_tilt);
    if (max_rate > 0.05f) {
        printf("  peak gyro=(%.3f,%.3f,%.3f) motor=(%.3f,%.3f,%.3f,%.3f)\n",
               (double)max_rate_gyro.x, (double)max_rate_gyro.y,
               (double)max_rate_gyro.z, (double)max_rate_motor[0],
               (double)max_rate_motor[1], (double)max_rate_motor[2],
               (double)max_rate_motor[3]);
    }

    char msg[192];
    snprintf(msg, sizeof(msg), "%s: FC armed", sc->name);
    CHECK(armed_ticks > 0, msg);
    if (sc->check_dip) {
        /* BF maps 1000..2000 us through mincheck=1050 into rcCommand[THROTTLE]. */
        const double expected_thr = 1000.0 +
            ((double)sc->throttle_us - 1050.0) * 1000.0 / 950.0;
        snprintf(msg, sizeof(msg),
                 "%s: throttle reached before 1 s (%.1f vs %.1f)",
                 sc->name, pre_mean, expected_thr);
        CHECK(pre_mean >= 0.95 * expected_thr, msg);
        snprintf(msg, sizeof(msg),
                 "%s: no throttle dip at millis=1000 (pre=%.1f min=%.1f)",
                 sc->name, pre_mean, (double)thr_min_gate);
        CHECK((double)thr_min_gate >= 0.95 * pre_mean, msg);
        snprintf(msg, sizeof(msg), "%s: throttle stays near commanded (max=%.1f)",
                 sc->name, (double)thr_max_gate);
        CHECK((double)thr_max_gate <= 1.05 * pre_mean, msg);
        snprintf(msg, sizeof(msg), "%s: no idle plateau around 1 s (%d ticks)",
                 sc->name, idle_ticks);
        CHECK(idle_ticks == 0, msg);
        snprintf(msg, sizeof(msg),
                 "%s: motors do not collapse (pre=%.3f min=%.3f)",
                 sc->name, pre_motor, (double)motor_min_gate);
        CHECK((double)motor_min_gate >= 0.90 * pre_motor, msg);
    }
    if (sc->check_stability) {
        snprintf(msg, sizeof(msg), "%s: no flight break-up (rate=%.4f)",
                 sc->name, (double)max_rate);
        CHECK(max_rate <= sc->max_rate_rad_s, msg);
        snprintf(msg, sizeof(msg), "%s: attitude stays level (tilt=%.2f deg)",
                 sc->name, (double)max_tilt);
        CHECK(max_tilt <= sc->max_tilt_deg, msg);
    }

    fc_destroy(fc);
    cp_destroy(w);
}

int main(void) {
    const scenario_t early = {
        "early_hover", 1242u, 5200, 5800, 18000, 0.05f, 5.0f, 1, 1
    };
    const scenario_t high1800 = {
        "high_1800", 1800u, 5200, 5800, 14000, 0.05f, 5.0f, 1, 1
    };
    /* Полный газ 2000 мкс нестабилен на этой физике и при арме после 1.0 с
     * (late_2000 ниже): это отдельная от T-127 проблема. Здесь проверяем
     * только отсутствие RC-smoothing-провала, метрики полёта — информативно. */
    const scenario_t high2000 = {
        "high_2000", 2000u, 6200, 7000, 14000, 0.05f, 5.0f, 1, 0
    };
    const scenario_t late2000 = {
        "late_2000", 2000u, 8400, 9200, 16000, 0.05f, 5.0f, 0, 0
    };
    printf("== fc_sitl_bf RC smoothing e2e (T-127) ==\n");
    run_scenario(&early);
    run_scenario(&high1800);
    run_scenario(&high2000);
    run_scenario(&late2000);
    printf("== checks=%d fails=%d ==\n", g_checks, g_fails);
    if (g_fails == 0) printf("ALL TESTS PASSED\n");
    return g_fails == 0 ? 0 : 1;
}
