/* test_flight_control_e2e.c — T-092 / HR-002-PP4: e2e-проверка управления
 * полётом (стики -> желаемые/фактические угловые скорости и наклон).
 *
 * Детерминированно (cp_step + fc_step, идеальный IMU без шума) для обеих
 * сборок (cleanroom и betaflight) проверяется:
 *   - знак и масштаб установившейся угловой скорости по roll/pitch/yaw
 *     относительно желаемой по рейтам (T-130/ADR-040: обе сборки используют
 *     кривую ACTUAL rates 70 dps center + 600 dps^2 movement, max 670 dps);
 *   - направление стика PITCH: высокий стик (вперёд) = нос вниз (-y FRD);
 *   - фактический наклон (угол поворота между q_start и q_end) против
 *     интеграла желаемой угловой скорости;
 *   - отсутствие автоколебаний на удержании (rms/размах) и затухание после
 *     отпускания стика; отсутствие значимого перекрёстного влияния осей.
 *
 * Оси/порядок каналов — ADR-024 (FRD, +roll правый борт вниз, +pitch нос
 * вверх, +yaw по часовой сверху); стик PITCH — соглашение Betaflight/FPV.
 */
#include "mt_api/mt_api.h"
#include "mt_api/core_math.h"
#include "mt_api/core_physics.h"
#include "mt_api/fc_sitl.h"
#include "fc_parity.h"
#include "mt_default_desc.h"
#include "mt_sim_fc.h"

#include <stdio.h>
#include <string.h>
#include <math.h>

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
    int axis;       /* 0 roll, 1 pitch, 2 yaw */
    int sign;       /* +1 / -1 стик */
    float mag;      /* отклонение 0..1 */
} case_t;

static fc_rc_input make_rc(uint16_t thr, uint16_t roll, uint16_t pitch, uint16_t yaw,
                           uint16_t aux) {
    fc_rc_input r;
    memset(&r, 0, sizeof(r));
    for (int i = 0; i < 16; i++) r.rc_us[i] = 1500u;
    r.rc_us[0] = roll;
    r.rc_us[1] = pitch;
    r.rc_us[2] = thr;
    r.rc_us[3] = yaw;
    r.rc_us[4] = aux;
    r.channel_count = 16u;
    return r;
}

/* Желаемая угловая скорость в FRD (рад/с) по стику (signed, -1..+1). */
static float desired_rate(const case_t* c) {
    float s = (float)c->sign * c->mag;
    /* Betaflight 4.5.1 / ADR-040: ACTUAL, rcRate=7 (70 dps center),
     * rates=67 (670 dps max), expo=0: rate = s*70 + sign(s)*600*s^2 dps.
     * Cleanroom повторяет ту же кривую с T-130. */
    float a = fabsf(s);
    float dps = s * 70.0f + ((s > 0.0f) ? 1.0f : -1.0f) * 600.0f * a * a;
    float rate = dps * (3.14159265358979323846f / 180.0f);
    if (c->axis == 1) rate = -rate; /* pitch: высокий стик = нос вниз */
    return rate;
}

/* T-146: верхняя граница наблюдаемого yaw на полном стике (рад/с) для обоих
 * FC. Рейты ACTUAL дают 670 dps = 11.694 рад/с; запас на переходный процесс
 * и небольшое превышение командной скорости (факт ~11.7–12.0 рад/с в e2e,
 * ~11.8 в parity-стенде). Используется только для проверки ограниченности
 * выше общего предела паритета FC_PARITY_YAW_LIMIT_RPS; само слежение за
 * нормальным рейтом проверяется допуском 15% (T-146). */
#define FC_YAW_HIGH_MAX_RPS 13.0f

static void quat_dot_abs(const mt_quat* a, const mt_quat* b, float* w) {
    *w = a->w * b->w + a->x * b->x + a->y * b->y + a->z * b->z;
    if (*w < 0.0f) *w = -*w;
}

/* mode 0 — паритет Level A (слежение за командой),
 * mode 1 — высокий yaw (T-132): паритет только до FC_PARITY_YAW_LIMIT_RPS. */
static int run_case_ex(const case_t* c, uint16_t hover_override, int hold_override,
                       int check_angle, int mode);

static int run_case(const case_t* c) { return run_case_ex(c, 0u, 8000, 1, 0); }

static int run_case_ex(const case_t* c, uint16_t hover_override, int hold_override,
                       int check_angle, int mode) {
    cp_desc d;
    mt_default_desc(&d);
    d.spawn_pos.x = 0.0f;
    d.spawn_pos.y = 1000.0f;
    d.spawn_pos.z = 0.0f;
    d.spawn_rot.x = 0.0f;
    d.spawn_rot.y = 0.0f;
    d.spawn_rot.z = 0.0f;
    d.spawn_rot.w = 0.0f;
    d.master_seed = 1u;

    char err[256] = {0};
    if (cp_validate(&d, err, sizeof(err)) != MT_OK) {
        printf("FAIL: cp_validate: %s\n", err);
        return 0;
    }
    cp_world* w = cp_create(&d, NULL);
    if (!w) {
        printf("FAIL: cp_create\n");
        return 0;
    }
    cp_reset(w, &d, 1u);

    fc_config cfg;
    mt_sim_fc_default_config(&d, 1u, &cfg);
    cfg.gyro_model = (uint8_t)FC_GYRO_IDEAL;
    cfg.imu_mode = (uint8_t)FC_IMU_EXTERNAL; /* чистый детерминированный сигнал */
    cfg.osd.mode = (uint8_t)FC_OSD_MODE_NONE;
    cfg.bb.enabled = 0u;
    if (fc_validate_config(&cfg, err, sizeof(err)) != 0) {
        printf("FAIL: fc_validate_config: %s\n", err);
        cp_destroy(w);
        return 0;
    }
    fc_ctx* fc = fc_create(&cfg, NULL);
    if (!fc) {
        printf("FAIL: fc_create\n");
        cp_destroy(w);
        return 0;
    }

    /* T-134: единый hover 5" пресета для обоих бэкендов (ADR-040; 1242 мкс). */
    const uint16_t hover_us = hover_override ? hover_override
                                             : (uint16_t)MT_SIM_FC_HOVER_THROTTLE_US;
    const int t_arm = 6200;
    const int t_thr = 7000;
    const int t_stick = 12000;
    const int t_len = hold_override ? hold_override : 8000; /* 1.0 c удержания */
    const int t_total = t_stick + t_len + 8000;

    cp_state st;
    cp_get_state(w, &st);
    fc_outputs fo;
    memset(&fo, 0, sizeof(fo));
    int have_out = 0;

    double sum_ss[3] = {0.0, 0.0, 0.0};
    double sum2_ss[3] = {0.0, 0.0, 0.0};
    double sum_pre[3] = {0.0, 0.0, 0.0};
    double sum_post[3] = {0.0, 0.0, 0.0};
    double sum2_post[3] = {0.0, 0.0, 0.0};
    double sum_early[3] = {0.0, 0.0, 0.0};
    int n_pre = 0, n_post = 0, n_early = 0, n_ss = 0;
    int armed_seen = 0;
    int disarmed_during = 0;
    int disarm_tick = -1;
    mt_quat q_start = {0, 0, 0, 1};
    mt_quat q_end = {0, 0, 0, 1};
    int got_q = 0;

    for (int t = 0; t < t_total; t++) {
        uint16_t thr = 1000u, aux = 1000u;
        uint16_t r = 1500u, p = 1500u, y = 1500u;
        if (t >= t_arm) aux = 2000u;
        if (t >= t_thr) thr = hover_us;
        if (t >= t_stick && t < t_stick + t_len) {
            uint16_t us = (uint16_t)(1500.0f + c->sign * c->mag * 500.0f + 0.5f);
            if (c->axis == 0) r = us;
            else if (c->axis == 1) p = us;
            else y = us;
        }
        fc_rc_input rc = make_rc(thr, r, p, y, aux);
        fc_set_rc(fc, &rc);

        cp_esc_input in;
        memset(&in, 0, sizeof(in));
        if (have_out) {
            for (int i = 0; i < 4; i++) in.dshot[i] = fo.dshot[i];
            in.dshot_valid = 0x0Fu;
        }
        cp_step(w, &in, &st);
        fc_sensors fs;
        mt_sim_fc_fill_sensors(&st, (uint64_t)t, &fs);
        fc_step(fc, &fs, &fo);
        have_out = 1;

        float g[3] = { st.gyro_body.x, st.gyro_body.y, st.gyro_body.z };
        if (t >= t_stick - 2000 && t < t_stick) {
            for (int k = 0; k < 3; k++) {
                sum_pre[k] += g[k];
            }
            n_pre++;
        }
        if (t >= t_stick + t_len - 4000 && t < t_stick + t_len) {
            for (int k = 0; k < 3; k++) {
                sum_ss[k] += g[k];
                sum2_ss[k] += g[k] * (double)g[k];
            }
            n_ss++;
        }
        if (t == t_stick) {
            q_start = st.pose.rot;
            got_q = 1;
        }
        if (t >= t_stick && t < t_stick + 2000) {
            for (int k = 0; k < 3; k++) sum_early[k] += g[k];
            n_early++;
        }
        if (t == t_stick + t_len) {
            q_end = st.pose.rot;
        }
        if (t >= t_stick + t_len + 4000 && t < t_total) {
            for (int k = 0; k < 3; k++) {
                sum_post[k] += g[k];
                sum2_post[k] += g[k] * (double)g[k];
            }
            n_post++;
        }
        /* T-133 (решение PO): anti-taz (runaway_takeoff_prevention) в
         * desktop/host-профиле BF отключён, поэтому снятие arm в полёте —
         * ошибка, а не ожидаемое поведение (раньше BF дизармился в high-yaw
         * при pidSum yaw >= 600). Фиксируем любой disarm после взвода. */
        if (fo.flight_mode == (uint8_t)FC_FLIGHT_MODE_ARMED) {
            armed_seen = 1;
        } else if (armed_seen && t >= t_arm && !disarmed_during) {
            disarmed_during = 1;
            disarm_tick = t;
        }
    }

    const float t_hold = (float)t_len / 8000.0f;
    const float want = desired_rate(c);
    const float mean = (float)(sum_ss[c->axis] / (double)(n_ss ? n_ss : 1));
    const float early =
        (float)(sum_early[c->axis] / (double)(n_early ? n_early : 1));
    const float ss_mean = (float)(sum_ss[c->axis] / (double)(n_ss ? n_ss : 1));
    const float var = (float)(sum2_ss[c->axis] / (double)(n_ss ? n_ss : 1) -
                              (double)ss_mean * (double)ss_mean);
    const float rms = sqrtf(var > 0.0f ? var : 0.0f);

    float max_cross = 0.0f;
    for (int k = 0; k < 3; k++) {
        if (k == c->axis) continue;
        float m = (float)(sum_ss[k] / (double)(n_ss ? n_ss : 1));
        if (fabsf(m) > max_cross) max_cross = fabsf(m);
    }
    float pre_max = 0.0f, post_max = 0.0f;
    for (int k = 0; k < 3; k++) {
        float pm = (float)(sum_pre[k] / (double)(n_pre ? n_pre : 1));
        float qm = (float)(sum_post[k] / (double)(n_post ? n_post : 1));
        if (fabsf(pm) > pre_max) pre_max = fabsf(pm);
        if (fabsf(qm) > post_max) post_max = fabsf(qm);
    }

    float angle = 0.0f;
    if (got_q) {
        float wdot;
        quat_dot_abs(&q_start, &q_end, &wdot);
        if (wdot > 1.0f) wdot = 1.0f;
        angle = 2.0f * acosf(wdot);
    }
    const float want_angle = fabsf(want) * t_hold;
    const float post_axis_mean =
        (float)(sum_post[c->axis] / (double)(n_post ? n_post : 1));
    const float post_axis_var =
        (float)(sum2_post[c->axis] / (double)(n_post ? n_post : 1) -
                (double)post_axis_mean * (double)post_axis_mean);
    const float post_axis_rms = sqrtf(post_axis_var > 0.0f ? post_axis_var : 0.0f);

    const char* axn = (c->axis == 0) ? "roll" : ((c->axis == 1) ? "pitch" : "yaw");
    printf("E2E %-5s s=%+.2f: want=%+.3f early=%+.3f mean=%+.3f rms=%.4f angle=%.3f "
           "(want %.3f) cross=%.3f pre=%.4f post=%.4f post_mean=%.4f post_rms=%.4f\n",
           axn, (double)(c->sign * c->mag), (double)want, (double)early,
           (double)mean, (double)rms, (double)angle, (double)want_angle,
           (double)max_cross, (double)pre_max, (double)post_max, (double)post_axis_mean,
           (double)post_axis_rms);

    char msg[160];
    snprintf(msg, sizeof(msg), "%s %+.2f: sign of rate", axn, (double)(c->sign * c->mag));
    CHECK(mean * want > 0.0f, msg);
    snprintf(msg, sizeof(msg), "%s %+.2f: cross-axis coupling (%.3f)", axn,
             (double)(c->sign * c->mag), (double)max_cross);
    CHECK(max_cross <= 0.25f * fabsf(want) + 0.05f, msg);
    snprintf(msg, sizeof(msg), "%s %+.2f: quiet before stick (%.4f)", axn,
             (double)(c->sign * c->mag), (double)pre_max);
    CHECK(pre_max < 0.05f, msg);
    if (disarmed_during) {
        printf("E2E %-5s s=%+.2f: disarmed at tick %d after arm (flight_mode != ARMED)\n",
               axn, (double)(c->sign * c->mag), disarm_tick);
    }
    snprintf(msg, sizeof(msg), "%s %+.2f: stays armed (disarm at tick %d)", axn,
             (double)(c->sign * c->mag), disarm_tick);
    CHECK(!disarmed_during, msg);
    /* Пост-окно T+0.5..1.0 с. Для всех сценариев, включая high-yaw с
     * отключённым anti-taz, фактическое затухание укладывается в 0.25 рад/с
     * (CR <=0.105, BF <=0.135), поэтому абсолютная проверка сохраняется. */
    snprintf(msg, sizeof(msg), "%s %+.2f: settles after release (%.4f)", axn,
             (double)(c->sign * c->mag), (double)post_max);
    CHECK(post_max < 0.25f, msg);

    if (mode == 1 && fabsf(want) > FC_PARITY_YAW_LIMIT_RPS) {
        /* T-132/T-133 (PO): выше общего предела паритета (3.6 рад/с) паритет
         * CR<->BF по слежению не требуется. T-146: это порог Level A, а не
         * production-лимит — после исправления демпфирования yaw (2 1/с) и
         * yaw I=20 оба FC выходят на нормальные рейты ~670 dps (11.694 рад/с)
         * на s=0.6/0.8/1.0 вместо старого плато ~206 dps. Проверяются:
         * нормальное слежение за желаемой скоростью (регрессия T-146), знак,
         * ограниченность (FC_YAW_HIGH_MAX_RPS), отсутствие раскачки и
         * затухание после отпускания. */
        snprintf(msg, sizeof(msg), "%s %+.2f: tracks normal yaw rate (mean=%.3f want=%.3f)", axn,
                 (double)(c->sign * c->mag), (double)mean, (double)want);
        CHECK(fabsf(mean - want) <= 0.15f * fabsf(want) + 0.05f, msg);
        snprintf(msg, sizeof(msg), "%s %+.2f: bounded saturation (mean=%.3f max=%.2f)", axn,
                 (double)(c->sign * c->mag), (double)mean, (double)FC_YAW_HIGH_MAX_RPS);
        CHECK(fabsf(mean) <= FC_YAW_HIGH_MAX_RPS, msg);
        snprintf(msg, sizeof(msg), "%s %+.2f: steady high yaw (rms=%.4f mean=%.3f)", axn,
                 (double)(c->sign * c->mag), (double)rms, (double)mean);
        CHECK(rms <= 0.15f * fabsf(mean) + 0.05f, msg);
        snprintf(msg, sizeof(msg), "%s %+.2f: no overshoot chaos (early=%.3f)", axn,
                 (double)(c->sign * c->mag), (double)early);
        CHECK(fabsf(early) <= FC_YAW_HIGH_MAX_RPS + 0.5f, msg);
        snprintf(msg, sizeof(msg),
                 "%s %+.2f: decays after release (post_mean=%.4f hold_mean=%.3f)", axn,
                 (double)(c->sign * c->mag), (double)post_axis_mean, (double)mean);
        CHECK(fabsf(post_axis_mean) <= 0.25f * fabsf(mean) + 0.05f, msg);
        snprintf(msg, sizeof(msg),
                 "%s %+.2f: no residual oscillation after release (post_rms=%.4f)", axn,
                 (double)(c->sign * c->mag), (double)post_axis_rms);
        CHECK(post_axis_rms <= 0.25f * fabsf(mean) + 0.05f, msg);
    } else {
        /* T-130: большие стики упираются в физический предел по тяге, поэтому
         * для них проверяем знак/устойчивость, а не точное слежение. */
        const float track_tol = fabsf(want) > 5.0f ? 0.50f : 0.20f;
        snprintf(msg, sizeof(msg), "%s %+.2f: rate tracks desired (mean=%.3f want=%.3f)", axn,
                 (double)(c->sign * c->mag), (double)mean, (double)want);
        CHECK(fabsf(mean - want) <= track_tol * fabsf(want), msg);
        snprintf(msg, sizeof(msg), "%s %+.2f: pitch stick high -> nose down", axn,
                 (double)(c->sign * c->mag));
        if (c->axis == 1) CHECK(mean * (float)c->sign < 0.0f, msg);
        snprintf(msg, sizeof(msg), "%s %+.2f: steady rate (no oscillation, rms=%.4f)", axn,
                 (double)(c->sign * c->mag), (double)rms);
        CHECK(rms <= 0.15f * fabsf(want) + 0.02f, msg);
        if (check_angle) {
            snprintf(msg, sizeof(msg),
                     "%s %+.2f: attitude change matches integral (angle=%.3f want=%.3f)", axn,
                     (double)(c->sign * c->mag), (double)angle, (double)want_angle);
            CHECK(fabsf(angle - want_angle) <= 0.25f * want_angle + 0.05f, msg);
        }
        /* ранняя скорость не должна «улетать» далеко за желаемую (раскачка):
         * для ступеньки с демпфированием пик ограничен, среднее за первые 0.25 с
         * не больше 2.5x цели. */
        snprintf(msg, sizeof(msg), "%s %+.2f: no overshoot chaos (early=%.3f want=%.3f)", axn,
                 (double)(c->sign * c->mag), (double)early, (double)want);
        CHECK(fabsf(early) <= 2.5f * fabsf(want) + 0.1f, msg);
    }

    fc_destroy(fc);
    cp_destroy(w);
    return 1;
}

int main(void) {
    const case_t cases[] = {
        { 0, +1, 0.40f }, { 0, -1, 0.40f },
        { 1, +1, 0.40f }, { 1, -1, 0.40f },
        { 2, +1, 0.40f }, { 2, -1, 0.40f },
        { 0, +1, 0.20f }, { 1, +1, 0.20f }, { 2, +1, 0.20f },
    };
    printf("== flight_control_e2e (%s) ==\n",
#if defined(MT_FC_BACKEND_BETAFLIGHT)
           "betaflight"
#else
           "cleanroom"
#endif
    );
    /* T-132: согласованность общего предела yaw (рад/с <-> dps). */
    const float yaw_limit_dps = FC_PARITY_YAW_LIMIT_RPS * (180.0f / 3.14159265358979323846f);
    g_checks++;
    if (fabsf(yaw_limit_dps - FC_PARITY_YAW_LIMIT_DPS) > 0.01f) {
        printf("FAIL: FC_PARITY_YAW_LIMIT_DPS mismatch (%.5f)\n", (double)yaw_limit_dps);
        g_fails++;
    }
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        if (!run_case(&cases[i])) g_fails++;
    }

    /* T-130/ADR-040: запас устойчивости на расширенных точках газа вокруг
     * висения (канонический hover — MT_SIM_FC_HOVER_THROTTLE_US). Импульс
     * 1.0 с; угол не проверяется (для s>=0.8 он превышает 60°). */
    const float mags[4] = { 0.2f, 0.4f, 0.8f, 1.0f };
    const uint16_t hovers[2] = { 1253u, 1285u };
    for (size_t h = 0; h < 2; h++) {
        for (size_t m = 0; m < 4; m++) {
            case_t sc = { 0, 1, mags[m] };
            if (!run_case_ex(&sc, hovers[h], 8000, 0, 0)) g_fails++;
        }
    }

    /* T-132/T-133/T-146: высокий yaw. Паритет Level A по слежению требуется
     * только до порога FC_PARITY_YAW_LIMIT_RPS (3.6 рад/с; его покрывает
     * s=0.4 → 2.164 рад/с); s=0.6/0.8/1.0 (команда 4.503..11.694 рад/с) выше
     * порога, там проверяются нормальное слежение за рейтом (~670 dps),
     * знак, ограниченность, отсутствие раскачки и затухание после отпускания
     * для обеих сборок. Угол не проверяется: за 1 с поворот >60°. */
    const case_t yaw_high[] = {
        { 2, +1, 0.60f }, { 2, -1, 0.60f }, { 2, +1, 0.80f },
        { 2, -1, 0.80f }, { 2, +1, 1.00f }, { 2, -1, 1.00f },
    };
    for (size_t i = 0; i < sizeof(yaw_high) / sizeof(yaw_high[0]); i++) {
        if (!run_case_ex(&yaw_high[i], 0u, 8000, 0, 1)) g_fails++;
    }
    printf("== checks=%d fails=%d ==\n", g_checks, g_fails);
    if (g_fails == 0) printf("ALL TESTS PASSED\n");
    return g_fails == 0 ? 0 : 1;
}
