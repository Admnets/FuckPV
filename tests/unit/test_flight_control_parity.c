/* test_flight_control_parity.c — T-133: e2e-набор `flight_control_parity`.
 *
 * Детерминированный прогон cp_step + fc_step на одинаковых RC-последовательностях
 * для обоих бэкендов fc_sitl (cleanroom и Betaflight 4.5.1 host-HAL) при нулевом
 * cfg.tune (ADR-031/ADR-040). Тест НЕ сравнивает сборки сам (для этого есть
 * tests/tooling/compare_flight_parity.py): он гоняет общую матрицу сценариев,
 * считает одинаковым кодом метрики Level A/B (§5.3 research/08) и выдаёт их
 * машиночитаемым JSON (--json <path>), плюс локальные smoke-проверки
 * (знаки/конечность/ограниченность/отсутствие раскачки).
 *
 * Air mode (решение PO для T-133, ADR-040): паритетные проверки выполняются
 * в Acro при ОТКЛЮЧЁННОМ air mode в Betaflight (FEATURE_AIRMODE снят, активный
 * BOXAIRMODE отсутствует); cleanroom всегда работает в airmode-off семантике
 * профиля (fc_parity_profile.airmode_off_mix_scaling). Штатный дефолт BF
 * (air mode включён, golden hover_bf) не меняется: отключение выполняется
 * приватным тестовым хуком fc_parity_bf_set_airmode(0) только в этом тесте.
 *
 * Матрица: step (roll/pitch/yaw, +/-, s=0.1/0.2/0.4; длинный 1 с), высокий
 * yaw (s=0.6/0.8/1.0: T-146 — нормальные рейты ~670 dps, слежение/устойчивость
 * у обоих; выше порога FC_PARITY_YAW_LIMIT_RPS 3.6 рад/с паритет CR<->BF по
 * решению PO не требуется, порог — только Level A),
 * doublet, sine (0.5/2 Гц, s=0.25/0.5), центр/смещения, газ, контакт/земля.
 * Оси — ADR-024 (FRD). Hover-hold: детерминированный altitude-hold по газу
 * до старта манёвра, затем фиксированный throttle на манёвр.
 *
 * CLI:
 *   test_flight_control_parity [--json PATH] [--fast] [--filter SUBSTR]
 *   test_flight_control_parity --list
 */
#include "mt_api/mt_api.h"
#include "mt_api/core_math.h"
#include "mt_api/core_physics.h"
#include "mt_api/fc_sitl.h"
#include "fc_parity.h"
#include "mt_default_desc.h"
#include "mt_sim_fc.h"
#if defined(MT_FC_BACKEND_BETAFLIGHT)
#include "fc_parity_test_hooks.h"
#endif

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FP_PI 3.14159265358979323846f
#define FP_DEG 57.29577951308232f
#define FP_TICK_S (1.0f / 8000.0f)
/* T-146: верхняя граница yaw на полном стике (рад/с): рейты ACTUAL дают
 * 670 dps = 11.694 рад/с; запас на переходный процесс (факт ~11.8 рад/с). */
#define FCP_YAW_HIGH_MAX_RPS 13.0f

/* Таймлайн (8 кГц тиков): ARM 0.65 с, газ 0.725 с, hover-hold 7.5 с. */
#define FP_T_ARM 5200
#define FP_T_THR 5800
#define FP_HOVER_TICKS 80000
#define FP_T_EV (FP_T_THR + FP_HOVER_TICKS)
/* Высота hover-hold: 10 м (достаточно далеко от земли — ground effect < 0.1%,
 * и при этом float32-шаг позиции ~1e-6 м не «замораживает» медленную
 * вертикальную скорость, как это происходит на y=1000 м при dpos < 6e-5 м). */
#define FP_HOVER_Y0 10.0f
#define FP_HOVER_BASE_US 1233.0f
/* Газ взлёта с земли (общий для CR/BF; hover-hold в воздухе даёт ~1232-1234). */
#define FP_TAKEOFF_US 1320u

/* Altitude-hold тестового стенда (одинаковый для обоих бэкендов, до манёвра):
 * u = base + kp*ey - kd*vy + ki*integral(ey), шаг 5 мс; base ~ равновесный
 * газ висения, small trim integral с анти-виндапом. */
#define FP_ALT_KP 120.0f
#define FP_ALT_KI 10.0f
#define FP_ALT_KD 90.0f
#define FP_ALT_STEP_TICKS 40

static int g_checks = 0;
static int g_fails = 0;
static const char *g_json = NULL;
static int g_fast = 0;
static const char *g_filter = NULL;
static int g_airmode_state = 0;

#define CHECK(cond, msg)                                                                           \
    do {                                                                                           \
        g_checks++;                                                                                \
        if (!(cond)) {                                                                             \
            printf("FAIL: %s\n", msg);                                                             \
            g_fails++;                                                                             \
        }                                                                                          \
    } while (0)

#if defined(MT_FC_BACKEND_BETAFLIGHT)
#define BACKEND_NAME "betaflight"
#elif defined(MT_FC_BACKEND_CLEANROOM)
#define BACKEND_NAME "cleanroom"
#else
#define BACKEND_NAME "unknown"
#endif

typedef enum { K_STEP = 0, K_DOUBLET = 1, K_SINE = 2, K_CENTER = 3, K_THROTTLE = 4, K_GROUND = 5 } fp_kind;

typedef struct {
    const char *id;
    fp_kind kind;
    int axis;    /* 0 roll, 1 pitch, 2 yaw */
    int sign;    /* +1 / -1 */
    float mag;   /* отклонение стика 0..1 */
    float freq;  /* sine, Гц */
    int sat;     /* выше общего предела yaw */
    int fast;    /* входит в быстрый набор */
    int hold;    /* override длительности импульса, тиков (0 = авто) */
    uint16_t us; /* K_THROTTLE: значение газа, мкс */
    int off;     /* K_CENTER: смещение, мкс; K_GROUND: 0 rest, 1 takeoff */
} fp_case;

typedef struct {
    const char *id;
    int kind;
    int axis;
    int sat;
    int fast;
    int off;
    int finite;
    int sign_ok;
    float want;
    float mean;
    float mean2;
    float rms;
    float peak;
    float overshoot_pct;
    float rise_ms;
    float lag_ms;
    float post_max;
    float settle_ms; /* T-133/PO: время успокоения после release (step/doublet) */
    float cross_max;
    float angle_deg;
    float pos_delta_m;
    float pos_dh_m;
    float pos_dv_m;
    float pos5_dh_m;
    float pos5_dv_m;
    float roll_deg;
    float pitch_deg;
    float value;
    float hover_us;
    float hover_y_m;
    float hover_vy_mps;
    float checks;
    float fails;
} fp_metric;

static const fp_case g_cases[] = {
    /* step ниже/на общем пределе yaw: 2.164 рад/с при s=0.4 */
    {"step_roll_p_0.1", K_STEP, 0, +1, 0.10f, 0.0f, 0, 0, 0, 0u, 0},
    {"step_roll_n_0.1", K_STEP, 0, -1, 0.10f, 0.0f, 0, 0, 0, 0u, 0},
    {"step_roll_p_0.2", K_STEP, 0, +1, 0.20f, 0.0f, 0, 1, 0, 0u, 0},
    {"step_roll_n_0.2", K_STEP, 0, -1, 0.20f, 0.0f, 0, 0, 0, 0u, 0},
    {"step_roll_p_0.4", K_STEP, 0, +1, 0.40f, 0.0f, 0, 1, 0, 0u, 0},
    {"step_roll_n_0.4", K_STEP, 0, -1, 0.40f, 0.0f, 0, 0, 0, 0u, 0},
    {"step_pitch_p_0.1", K_STEP, 1, +1, 0.10f, 0.0f, 0, 0, 0, 0u, 0},
    {"step_pitch_n_0.1", K_STEP, 1, -1, 0.10f, 0.0f, 0, 0, 0, 0u, 0},
    {"step_pitch_p_0.2", K_STEP, 1, +1, 0.20f, 0.0f, 0, 1, 0, 0u, 0},
    {"step_pitch_n_0.2", K_STEP, 1, -1, 0.20f, 0.0f, 0, 0, 0, 0u, 0},
    {"step_pitch_p_0.4", K_STEP, 1, +1, 0.40f, 0.0f, 0, 0, 0, 0u, 0},
    {"step_pitch_n_0.4", K_STEP, 1, -1, 0.40f, 0.0f, 0, 0, 0, 0u, 0},
    {"step_yaw_p_0.1", K_STEP, 2, +1, 0.10f, 0.0f, 0, 0, 0, 0u, 0},
    {"step_yaw_n_0.1", K_STEP, 2, -1, 0.10f, 0.0f, 0, 0, 0, 0u, 0},
    {"step_yaw_p_0.2", K_STEP, 2, +1, 0.20f, 0.0f, 0, 1, 0, 0u, 0},
    {"step_yaw_n_0.2", K_STEP, 2, -1, 0.20f, 0.0f, 0, 0, 0, 0u, 0},
    {"step_yaw_p_0.4", K_STEP, 2, +1, 0.40f, 0.0f, 0, 0, 0, 0u, 0},
    {"step_yaw_n_0.4", K_STEP, 2, -1, 0.40f, 0.0f, 0, 0, 0, 0u, 0},
    /* длинный манёвр (1 с удержания): Level A steady/overshoot/rms/post +
     * Level B угол <=5 град на длинном манёвре */
    {"step_roll_long_0.4", K_STEP, 0, +1, 0.40f, 0.0f, 0, 0, 8000, 0u, 0},
    /* высокий yaw: выше порога паритета 3.6 рад/с (T-133/PO; уровень Level A,
     * не production-лимит). T-146: оба FC выходят на нормальные рейты
     * ~670 dps (11.694 рад/с) вместо старого плато 3.595 рад/с — проверяются
     * знак, нормальное слежение, ограниченность (FCP_YAW_HIGH_MAX_RPS),
     * устойчивость (rms) и затухание (settle); s=0.4 (2.164 рад/с) ниже
     * порога и идёт полным паритетом Level A */
    {"yaw_high_p_0.6", K_STEP, 2, +1, 0.60f, 0.0f, 1, 0, 8000, 0u, 0},
    {"yaw_high_n_0.6", K_STEP, 2, -1, 0.60f, 0.0f, 1, 0, 8000, 0u, 0},
    {"yaw_high_p_0.8", K_STEP, 2, +1, 0.80f, 0.0f, 1, 1, 8000, 0u, 0},
    {"yaw_high_n_0.8", K_STEP, 2, -1, 0.80f, 0.0f, 1, 0, 8000, 0u, 0},
    {"yaw_high_p_1.0", K_STEP, 2, +1, 1.00f, 0.0f, 1, 0, 8000, 0u, 0},
    {"yaw_high_n_1.0", K_STEP, 2, -1, 1.00f, 0.0f, 1, 0, 8000, 0u, 0},
    /* doublet: +s -> пауза 0.5 с -> -s, симметрия и остаточное вращение */
    {"doublet_roll", K_DOUBLET, 0, +1, 0.40f, 0.0f, 0, 1, 8000, 0u, 0},
    {"doublet_pitch", K_DOUBLET, 1, +1, 0.40f, 0.0f, 0, 0, 8000, 0u, 0},
    {"doublet_yaw", K_DOUBLET, 2, +1, 0.40f, 0.0f, 0, 0, 8000, 0u, 0},
    /* sine: усиление/лаг/перекрёстная связь */
    {"sine_roll_0.5_0.25", K_SINE, 0, +1, 0.25f, 0.5f, 0, 0, 0, 0u, 0},
    {"sine_roll_0.5_0.50", K_SINE, 0, +1, 0.50f, 0.5f, 0, 1, 0, 0u, 0},
    {"sine_pitch_0.5_0.25", K_SINE, 1, +1, 0.25f, 0.5f, 0, 0, 0, 0u, 0},
    {"sine_pitch_0.5_0.50", K_SINE, 1, +1, 0.50f, 0.5f, 0, 0, 0, 0u, 0},
    {"sine_yaw_0.5_0.25", K_SINE, 2, +1, 0.25f, 0.5f, 0, 0, 0, 0u, 0},
    {"sine_yaw_0.5_0.50", K_SINE, 2, +1, 0.50f, 0.5f, 0, 0, 0, 0u, 0},
    {"sine_roll_2.0_0.25", K_SINE, 0, +1, 0.25f, 2.0f, 0, 0, 0, 0u, 0},
    {"sine_roll_2.0_0.50", K_SINE, 0, +1, 0.50f, 2.0f, 0, 1, 0, 0u, 0},
    {"sine_pitch_2.0_0.25", K_SINE, 1, +1, 0.25f, 2.0f, 0, 0, 0, 0u, 0},
    {"sine_pitch_2.0_0.50", K_SINE, 1, +1, 0.50f, 2.0f, 0, 0, 0, 0u, 0},
    {"sine_yaw_2.0_0.25", K_SINE, 2, +1, 0.25f, 2.0f, 0, 0, 0, 0u, 0},
    {"sine_yaw_2.0_0.50", K_SINE, 2, +1, 0.50f, 2.0f, 0, 0, 0, 0u, 0},
    /* центр/дрейф: 10 с нейтрали и смещения центра +-2/+-5/+-10 мкс */
    {"center_neutral_air", K_CENTER, 0, 0, 0.0f, 0.0f, 0, 0, 0, 0u, 0},
    {"center_offset_p2", K_CENTER, 0, +1, 0.0f, 0.0f, 0, 1, 0, 0u, 2},
    {"center_offset_n2", K_CENTER, 0, -1, 0.0f, 0.0f, 0, 0, 0, 0u, -2},
    {"center_offset_p5", K_CENTER, 0, +1, 0.0f, 0.0f, 0, 1, 0, 0u, 5},
    {"center_offset_n5", K_CENTER, 0, -1, 0.0f, 0.0f, 0, 0, 0, 0u, -5},
    {"center_offset_p10", K_CENTER, 0, +1, 0.0f, 0.0f, 0, 0, 0, 0u, 10},
    {"center_offset_n10", K_CENTER, 0, -1, 0.0f, 0.0f, 0, 0, 0, 0u, -10},
    /* газ -> motor_cmd (общая карта T-128/T-131) */
    {"throttle_1000", K_THROTTLE, 0, 0, 0.0f, 0.0f, 0, 1, 0, 1000u, 0},
    {"throttle_1050", K_THROTTLE, 0, 0, 0.0f, 0.0f, 0, 1, 0, 1050u, 0},
    {"throttle_1100", K_THROTTLE, 0, 0, 0.0f, 0.0f, 0, 0, 0, 1100u, 0},
    {"throttle_1200", K_THROTTLE, 0, 0, 0.0f, 0.0f, 0, 0, 0, 1200u, 0},
    {"throttle_1239", K_THROTTLE, 0, 0, 0.0f, 0.0f, 0, 0, 0, 1239u, 0},
    {"throttle_1253", K_THROTTLE, 0, 0, 0.0f, 0.0f, 0, 1, 0, 1253u, 0},
    {"throttle_1500", K_THROTTLE, 0, 0, 0.0f, 0.0f, 0, 0, 0, 1500u, 0},
    {"throttle_1800", K_THROTTLE, 0, 0, 0.0f, 0.0f, 0, 0, 0, 1800u, 0},
    {"throttle_2000", K_THROTTLE, 0, 0, 0.0f, 0.0f, 0, 1, 0, 2000u, 0},
    /* контакт/земля: покой 10 с и hover-взлёт */
    {"ground_rest", K_GROUND, 0, 0, 0.0f, 0.0f, 0, 1, 0, 0u, 0},
    {"ground_takeoff", K_GROUND, 0, 0, 0.0f, 0.0f, 0, 1, 0, 0u, 1},
};

static int selected(const fp_case *c) {
    if (g_fast && !c->fast)
        return 0;
    if (g_filter && !strstr(c->id, g_filter))
        return 0;
    return 1;
}

/* BF rates ACTUAL (ADR-040): dps = s*70 + sign(s)*600*s^2, ось pitch -> FRD -y. */
static float rate_from_stick(int axis, float s) {
    float dps = s * 70.0f + ((s > 0.0f) ? 1.0f : -1.0f) * 600.0f * s * s;
    float r = dps / FP_DEG;
    if (axis == 1)
        r = -r;
    return r;
}

static float want_rate(const fp_case *c) {
    return rate_from_stick(c->axis, (float)c->sign * c->mag);
}

static fc_rc_input make_rc(uint16_t thr, uint16_t roll, uint16_t pitch, uint16_t yaw,
                           uint16_t aux) {
    fc_rc_input r;
    memset(&r, 0, sizeof(r));
    for (int i = 0; i < 16; i++)
        r.rc_us[i] = 1500u;
    r.rc_us[0] = roll;
    r.rc_us[1] = pitch;
    r.rc_us[2] = thr;
    r.rc_us[3] = yaw;
    r.rc_us[4] = aux;
    r.channel_count = 16u;
    return r;
}

static uint16_t stick_us_f(float signed_mag) {
    float v = 1500.0f + signed_mag * 500.0f;
    if (v < 1000.0f)
        v = 1000.0f;
    if (v > 2000.0f)
        v = 2000.0f;
    return (uint16_t)(v + 0.5f);
}

static float quat_angle_deg(mt_quat a, mt_quat b) {
    float d = a.w * b.w + a.x * b.x + a.y * b.y + a.z * b.z;
    if (d < 0.0f)
        d = -d;
    if (d > 1.0f)
        d = 1.0f;
    return 2.0f * atan2f(sqrtf(1.0f - d * d), d) * FP_DEG;
}

/* Углы roll/pitch относительно мировой вертикали (как test_ground_support). */
static void body_tilt_rp(mt_quat q, float *roll_deg, float *pitch_deg) {
    mt_vec3 up_in_body;
    mt_quat_unrotate_vec3(&up_in_body, q, (mt_vec3){0.0f, 1.0f, 0.0f});
    float px = up_in_body.x;
    if (px > 1.0f)
        px = 1.0f;
    if (px < -1.0f)
        px = -1.0f;
    *pitch_deg = atan2f(px, sqrtf(1.0f - px * px)) * FP_DEG;
    *roll_deg = atan2f(-up_in_body.y, -up_in_body.z) * FP_DEG;
}

static void set_cfg(const cp_desc *d, fc_config *cfg) {
    mt_sim_fc_default_config(d, 1u, cfg);
    cfg->gyro_model = (uint8_t)FC_GYRO_IDEAL;
    cfg->imu_mode = (uint8_t)FC_IMU_EXTERNAL; /* чистый общий сенсорный поток */
    cfg->osd.mode = (uint8_t)FC_OSD_MODE_NONE;
    cfg->bb.enabled = 0u;
    /* ADR-040/ADR-031: паритет сравнивается при нулевом cfg.tune. */
    memset(&cfg->tune, 0, sizeof(cfg->tune));
}

static void init_world(cp_desc *d, int ground) {
    mt_default_desc(d);
    d->spawn_pos.x = 0.0f;
    d->spawn_pos.z = 0.0f;
    /* Нулевой spawn_rot = каноническая уровневая ориентация ADR-020 §2
     * (FRD->world, вперёд=-Z, вправо=+X, вниз=-Y), как в cp_world/cp_reset. */
    d->spawn_rot.x = 0.0f;
    d->spawn_rot.y = 0.0f;
    d->spawn_rot.z = 0.0f;
    d->spawn_rot.w = 0.0f;
    d->master_seed = 1u;
    d->spawn_pos.y = ground ? d->body.body_radius_m : FP_HOVER_Y0;
    if (ground)
        d->body.ground_y_m = 0.0f;
}

static void check_airmode_config(void) {
#if defined(MT_FC_BACKEND_BETAFLIGHT)
    int am = fc_parity_bf_airmode_enabled();
    g_airmode_state = am;
    CHECK(am == 0, "BF air mode disabled (T-133 PO requirement)");
#else
    g_airmode_state = 0;
#endif
}

static int default_hold(const fp_case *c) {
    if (c->hold > 0)
        return c->hold;
    if (c->kind == K_DOUBLET)
        return 8000; /* 1 с на импульс: установившийся отклик и затухание */
    if (c->kind == K_SINE) {
        int periods = c->freq < 1.0f ? 2 : 4;
        return (int)((float)periods / c->freq / FP_TICK_S + 0.5f);
    }
    if (c->kind == K_CENTER) {
        if (c->off == 0)
            return 80000; /* 10 с нейтрали */
        return 4000;      /* 0.5 с смещения */
    }
    /* step: 1 с удержания (steady-окно [0.5T,T]); угол 13/38/124 град для
     * s=0.1/0.2/0.4 — Level A угол проверяется для <=60 град (0.1/0.2),
     * длинный step_roll_long_0.4 идёт в Level B (<=5 град на длинном манёвре). */
    return 8000;
}

/* Общий прогон step/doublet/sine/center. */
static void sim_dynamic(const fp_case *c, fp_metric *m) {
    const int is_neutral = (c->kind == K_CENTER && c->off == 0);
    const int hold = default_hold(c);
    int seq_len = hold;
    if (c->kind == K_DOUBLET)
        seq_len = 2 * hold + 4000;
    /* T-133/PO: для step/doublet хвост 3 с — достаточно, чтобы измерить
     * время успокоения после release (yaw 0.4 фактически ~1.27 с; post-окно
     * метрики post_max остаётся [T+0.1,T+1] с). */
    const int tail = is_neutral ? 0
                                : (((c->kind == K_STEP) || (c->kind == K_DOUBLET)) ? 24000 : 8000);
    int t_total = FP_T_EV + seq_len + tail;
    if (!is_neutral && t_total < FP_T_EV + 8001)
        t_total = FP_T_EV + 8001;

    cp_desc d;
    init_world(&d, 0);
    char err[256] = {0};
    if (cp_validate(&d, err, sizeof(err)) != MT_OK) {
        printf("FAIL: %s cp_validate: %s\n", c->id, err);
        m->fails += 1.0f;
        return;
    }
    cp_world *w = cp_create(&d, NULL);
    if (!w) {
        printf("FAIL: %s cp_create\n", c->id);
        m->fails += 1.0f;
        return;
    }
    cp_reset(w, &d, 1u);

    fc_config cfg;
    set_cfg(&d, &cfg);
    fc_ctx *fc = fc_create(&cfg, NULL);
    if (!fc) {
        printf("FAIL: %s fc_create\n", c->id);
        cp_destroy(w);
        m->fails += 1.0f;
        return;
    }
    check_airmode_config();

    cp_state st;
    cp_get_state(w, &st);
    fc_outputs fo;
    memset(&fo, 0, sizeof(fo));
    int have_out = 0;

    float thr_cmd = FP_HOVER_BASE_US;
    float alt_int = 0.0f;
    uint16_t frozen_thr = 0u;
    float hover_y = 0.0f, hover_vy = 0.0f;

    double sum[3] = {0.0, 0.0, 0.0};
    double sum2[3] = {0.0, 0.0, 0.0};
    double sum2axis = 0.0;
    double sum2_p2 = 0.0;
    int n = 0, n2 = 0;
    double peak_cmd = 0.0, peak_abs = 0.0;
    double cross_max = 0.0;
    double post_max = 0.0;
    int settle_last_tick = -1;
    double drift_max = 0.0, drift_max5 = 0.0;
    double tilt_max = 0.0, roll_max = 0.0, pitch_max = 0.0;
    /* sine LS */
    double sc = 0.0, ss = 0.0, scc = 0.0, scs = 0.0, sss = 0.0;
    double err2 = 0.0;
    int n_sine = 0;
    float hist[8200];
    int nhist = 0;

    mt_quat q0 = {0, 0, 0, 1}, q1 = {0, 0, 0, 1};
    mt_vec3 p0 = {0, 0, 0}, p1 = {0, 0, 0}, p5 = {0, 0, 0};
    const int rel1 = FP_T_EV + hold;
    const int rel2 = FP_T_EV + seq_len;
    const int ss0 = FP_T_EV + hold / 2;
    const int ss2_0 = FP_T_EV + hold + 4000 + hold / 2;
    const int ss2_1 = FP_T_EV + 2 * hold + 4000;
    const int sine_skip = (int)(0.25f / c->freq * 8000.0f + 0.5f);

    for (int t = 0; t < t_total; t++) {
        uint16_t thr = 1000u, aux = 1000u;
        uint16_t r = 1500u, p = 1500u, y = 1500u;
        if (t >= FP_T_ARM)
            aux = 2000u;
        if (t >= FP_T_THR) {
            if (t < FP_T_EV) {
                if (((t - FP_T_THR) % FP_ALT_STEP_TICKS) == 0) {
                    float ey = FP_HOVER_Y0 - st.pose.pos.y;
                    float vy = st.pose.vel.y;
                    if (ey > 3.0f)
                        ey = 3.0f;
                    if (ey < -3.0f)
                        ey = -3.0f;
                    alt_int += ey * (FP_ALT_STEP_TICKS * FP_TICK_S);
                    if (alt_int > 1.0f)
                        alt_int = 1.0f;
                    if (alt_int < -1.0f)
                        alt_int = -1.0f;
                    float u = FP_HOVER_BASE_US + FP_ALT_KP * ey - FP_ALT_KD * vy +
                              FP_ALT_KI * alt_int;
                    if (u < 1100.0f)
                        u = 1100.0f;
                    if (u > 1700.0f)
                        u = 1700.0f;
                    thr_cmd = u;
                }
                thr = (uint16_t)(thr_cmd + 0.5f);
            } else {
                if (frozen_thr == 0u) {
                    frozen_thr = (uint16_t)(thr_cmd + 0.5f);
                    hover_y = st.pose.pos.y;
                    hover_vy = st.pose.vel.y;
                }
                thr = frozen_thr;
            }
        }

        if (c->kind == K_STEP || c->kind == K_DOUBLET) {
            float s = 0.0f;
            if (t >= FP_T_EV && t < FP_T_EV + hold)
                s = (float)c->sign * c->mag;
            if (c->kind == K_DOUBLET && t >= rel1 + 4000 && t < rel2)
                s = -(float)c->sign * c->mag;
            uint16_t us = stick_us_f(s);
            if (c->axis == 0)
                r = us;
            else if (c->axis == 1)
                p = us;
            else
                y = us;
        } else if (c->kind == K_SINE) {
            float s = 0.0f;
            if (t >= FP_T_EV && t < rel1)
                s = c->mag * sinf(2.0f * FP_PI * c->freq * (float)(t - FP_T_EV) * FP_TICK_S);
            uint16_t us = stick_us_f(s);
            if (c->axis == 0)
                r = us;
            else if (c->axis == 1)
                p = us;
            else
                y = us;
        } else if (c->kind == K_CENTER && c->off != 0 && t >= FP_T_EV && t < rel1) {
            r = stick_us_f((float)c->off / 500.0f);
        }

        fc_rc_input rc = make_rc(thr, r, p, y, aux);
        fc_set_rc(fc, &rc);
        cp_esc_input in;
        memset(&in, 0, sizeof(in));
        if (have_out) {
            for (int i = 0; i < 4; i++)
                in.dshot[i] = fo.dshot[i];
            in.dshot_valid = 0x0Fu;
        }
        cp_step(w, &in, &st);
        fc_sensors fs;
        mt_sim_fc_fill_sensors(&st, (uint64_t)t, &fs);
        fc_step(fc, &fs, &fo);
        have_out = 1;

        const float gv[3] = {st.gyro_body.x, st.gyro_body.y, st.gyro_body.z};
        const int in_hold = (t >= FP_T_EV && t < rel1);
        const int in_steady = is_neutral ? in_hold : ((c->kind == K_DOUBLET)
                                                          ? (t >= ss0 && t < rel1)
                                                          : (t >= ss0 && t < rel1));
        const int in_steady2 = (c->kind == K_DOUBLET && t >= ss2_0 && t < ss2_1);
        const int in_post = (t >= rel2 + 800 && t < rel2 + 8000);

        if (t == FP_T_EV) {
            q0 = st.pose.rot;
            p0 = st.pose.pos;
        }
        if (c->kind == K_DOUBLET) {
            if (t == rel2 - 1)
                q1 = st.pose.rot;
        } else if (c->kind == K_STEP || c->kind == K_CENTER) {
            if (t == rel1 - 1)
                q1 = st.pose.rot;
        }
        if (t == FP_T_EV + 8000)
            p1 = st.pose.pos;
        if (t == FP_T_EV + 40000)
            p5 = st.pose.pos;

        if (c->kind == K_CENTER && is_neutral) {
            float roll = 0.0f, pitch = 0.0f;
            body_tilt_rp(st.pose.rot, &roll, &pitch);
            if (fabsf(roll) > roll_max)
                roll_max = fabsf(roll);
            if (fabsf(pitch) > pitch_max)
                pitch_max = fabsf(pitch);
            if (fabsf(roll) > tilt_max)
                tilt_max = fabsf(roll);
            if (fabsf(pitch) > tilt_max)
                tilt_max = fabsf(pitch);
            for (int k = 0; k < 3; k++) {
                double a = fabs((double)gv[k]);
                if (a > drift_max)
                    drift_max = a;
                if (t >= FP_T_EV + hold - 40000 && a > drift_max5)
                    drift_max5 = a;
            }
            sum[c->axis] += gv[c->axis];
            sum2[c->axis] += (double)gv[c->axis] * (double)gv[c->axis];
            n++;
            continue;
        }

        if (c->kind == K_SINE) {
            if (t >= FP_T_EV + sine_skip && t < rel1) {
                double ph = 2.0 * (double)FP_PI * (double)c->freq * (double)(t - FP_T_EV) *
                            (double)FP_TICK_S;
                double co = cos(ph), si = sin(ph);
                const double ysgn = (c->axis == 1) ? -1.0 : 1.0;
                double yv = (double)gv[c->axis] * ysgn;
                sc += yv * co;
                ss += yv * si;
                scc += co * co;
                scs += co * si;
                sss += si * si;
                float s_in = c->mag * sinf(2.0f * FP_PI * c->freq * (float)(t - FP_T_EV) * FP_TICK_S);
                double w_des = (double)rate_from_stick(c->axis, s_in);
                double e = (double)gv[c->axis] - w_des;
                err2 += e * e;
                n_sine++;
                double aa = fabs((double)gv[c->axis]);
                if (aa > peak_abs)
                    peak_abs = aa;
                for (int k = 0; k < 3; k++) {
                    if (k == c->axis)
                        continue;
                    double o = fabs((double)gv[k]);
                    if (o > cross_max)
                        cross_max = o;
                }
            }
        } else {
            if (in_steady) {
                for (int k = 0; k < 3; k++) {
                    sum[k] += gv[k];
                    sum2[k] += (double)gv[k] * (double)gv[k];
                }
                sum2axis += (double)gv[c->axis] * (double)gv[c->axis];
                n++;
            }
            if (in_steady2) {
                sum2_p2 += gv[c->axis];
                n2++;
            }
            if (in_hold) {
                double vice = (double)c->sign * (double)gv[c->axis];
                if (vice > peak_cmd)
                    peak_cmd = vice;
                double aa = fabs((double)gv[c->axis]);
                if (aa > peak_abs)
                    peak_abs = aa;
                if (nhist < (int)(sizeof(hist) / sizeof(hist[0])) &&
                    (c->kind == K_STEP || (c->kind == K_DOUBLET && t < rel1)))
                    hist[nhist++] = gv[c->axis];
            }
            if (in_steady) {
                for (int k = 0; k < 3; k++) {
                    if (k == c->axis)
                        continue;
                    double o = fabs((double)gv[k]);
                    if (o > cross_max)
                        cross_max = o;
                }
            }
        }
        if (in_post) {
            for (int k = 0; k < 3; k++) {
                double a = fabs((double)gv[k]);
                if (a > post_max)
                    post_max = a;
            }
        }
        /* T-133/PO: последний момент после release, когда |ω_основной оси| > 0.05. */
        if ((c->kind == K_STEP || c->kind == K_DOUBLET) && t >= rel2 &&
            fabs((double)gv[c->axis]) > 0.05)
            settle_last_tick = t;
    }

    if (c->kind == K_STEP || c->kind == K_DOUBLET) {
        if (settle_last_tick < 0)
            m->settle_ms = 0.0f;
        else if (settle_last_tick == t_total - 1)
            m->settle_ms = -1.0f; /* |ω| > 0.05 на конце хвоста: не успокоился */
        else
            m->settle_ms =
                (float)((double)(settle_last_tick - rel2) * (double)FP_TICK_S * 1000.0);
    }

    m->hover_us = (float)frozen_thr;
    m->hover_y_m = hover_y;
    m->hover_vy_mps = hover_vy;

    if (c->kind == K_CENTER && is_neutral) {
        const double nd = n > 0 ? (double)n : 1.0;
        m->mean = (float)(sum[0] / nd);
        double var = sum2[0] / nd - (double)m->mean * (double)m->mean;
        m->rms = (float)sqrt(var > 0.0 ? var : 0.0);
        m->value = (float)drift_max5;
        m->peak = (float)drift_max;
        m->post_max = (float)drift_max5;
        m->angle_deg = (float)tilt_max;
        m->roll_deg = (float)roll_max;
        m->pitch_deg = (float)pitch_max;
        float dx = p5.x - p0.x, dz = p5.z - p0.z;
        m->pos_dh_m = sqrtf(dx * dx + dz * dz);
        m->pos_dv_m = p5.y - p0.y;
        m->pos_delta_m = m->pos_dh_m;
        m->want = 0.0f;
        m->sign_ok = 1;
        m->finite = mt_is_finite(m->mean) && mt_is_finite(m->rms) && mt_is_finite(m->value) &&
                    mt_is_finite(m->angle_deg) && mt_is_finite(m->pos_dh_m);
        CHECK(m->finite, "center neutral finite metrics");
        fc_destroy(fc);
        cp_destroy(w);
        return;
    }

    const double nd = n > 0 ? (double)n : 1.0;
    double mn = sum[c->axis] / nd;
    if (c->kind == K_CENTER) {
        /* смещение центра: value = установившаяся скорость по roll */
        m->mean = (float)mn;
        double var = sum2axis / nd - mn * mn;
        m->rms = (float)sqrt(var > 0.0 ? var : 0.0);
        m->value = m->mean;
        m->want = 0.0f;
        m->sign_ok = (c->off > 0) ? (m->mean > 0.0f) : ((c->off < 0) ? (m->mean < 0.0f) : 1);
        if (c->off <= 2 && c->off >= -2)
            m->sign_ok = fabsf(m->mean) <= 0.02f;
        m->peak = (float)peak_abs;
        m->overshoot_pct = 0.0f;
        m->cross_max = (float)cross_max;
        m->post_max = (float)post_max;
        m->angle_deg = quat_angle_deg(q0, q1);
        m->rise_ms = -1.0f;
        m->lag_ms = 0.0f;
    } else if (c->kind == K_SINE) {
        double det = scc * sss - scs * scs;
        double a = 0.0, b = 0.0;
        if (fabs(det) > 1e-12) {
            a = (sc * sss - ss * scs) / det;
            b = (ss * scc - sc * scs) / det;
        }
        double amp = sqrt(a * a + b * b);
        double phi = atan2(-a, b);
        double lag_ms = fabs(phi) / (2.0 * (double)FP_PI * (double)c->freq) * 1000.0;
        m->mean = (float)amp;
        m->value = (float)amp;
        m->lag_ms = (float)lag_ms;
        m->rms = (float)sqrt(n_sine > 0 ? err2 / (double)n_sine : 0.0);
        m->peak = (float)peak_abs;
        m->cross_max = (float)cross_max;
        m->post_max = (float)post_max;
        m->angle_deg = quat_angle_deg(q0, q1);
        m->want = fabsf(want_rate(c));
        m->sign_ok = (amp > 0.0) ? 1 : 0;
        m->overshoot_pct = 0.0f;
        m->rise_ms = -1.0f;
    } else {
        /* step / doublet / long */
        m->mean = (float)mn;
        double var = sum2axis / nd - mn * mn;
        m->rms = (float)sqrt(var > 0.0 ? var : 0.0);
        double pk = fabs(peak_cmd);
        m->peak = (float)pk;
        double ov = (pk - fabs(mn)) / (fabs(mn) > 0.05 ? fabs(mn) : 0.05) * 100.0;
        m->overshoot_pct = (float)(ov > 0.0 ? ov : 0.0);
        m->cross_max = (float)cross_max;
        m->post_max = (float)post_max;
        m->angle_deg = quat_angle_deg(q0, q1);
        m->want = want_rate(c);
        if (c->kind == K_DOUBLET) {
            m->mean2 = n2 > 0 ? (float)(sum2_p2 / (double)n2) : 0.0f;
            m->sign_ok = (m->mean * m->want > 0.0f) && (m->mean2 * m->want < 0.0f);
        } else {
            m->sign_ok = (fabsf(m->want) > 0.05f) ? (m->mean * m->want > 0.0f) : 1;
        }
        /* 10-90% фронт по |ω| установившейся скорости */
        if (fabsf(m->mean) > 0.02f && nhist > 0) {
            double sign = mn >= 0.0 ? 1.0 : -1.0;
            double lo = 0.1 * fabs(mn), hi = 0.9 * fabs(mn);
            int t10 = -1, t90 = -1;
            for (int i = 0; i < nhist; i++) {
                double v = sign * (double)hist[i];
                if (t10 < 0 && v >= lo)
                    t10 = i;
                if (t90 < 0 && v >= hi) {
                    t90 = i;
                    break;
                }
            }
            m->rise_ms = (t10 >= 0 && t90 >= 0)
                             ? (float)((t90 - t10) * (double)FP_TICK_S * 1000.0)
                             : -1.0f;
        } else {
            m->rise_ms = -1.0f;
        }
        m->lag_ms = 0.0f;
    }

    float dx = p1.x - p0.x, dz = p1.z - p0.z;
    m->pos_dh_m = sqrtf(dx * dx + dz * dz);
    m->pos_dv_m = p1.y - p0.y;
    m->pos_delta_m = m->pos_dh_m;
    m->pos5_dh_m = sqrtf((p5.x - p0.x) * (p5.x - p0.x) + (p5.z - p0.z) * (p5.z - p0.z));
    m->pos5_dv_m = p5.y - p0.y;
    m->roll_deg = 0.0f;
    m->pitch_deg = 0.0f;
    m->mean2 = (c->kind == K_DOUBLET) ? m->mean2 : 0.0f;

    m->finite = mt_is_finite(m->mean) && mt_is_finite(m->rms) && mt_is_finite(m->peak) &&
                mt_is_finite(m->angle_deg) && mt_is_finite(m->post_max) &&
                mt_is_finite(m->overshoot_pct) && mt_is_finite(m->cross_max) &&
                mt_is_finite(m->pos_dh_m) && mt_is_finite(m->pos_dv_m) &&
                mt_is_finite(m->hover_y_m) && mt_is_finite(m->hover_vy_mps);

    CHECK(m->finite, "finite metrics");
    if (c->kind == K_STEP && fabsf(m->want) > 0.05f)
        CHECK(m->sign_ok, "rate sign follows stick");
    if (c->kind == K_DOUBLET)
        CHECK(m->sign_ok, "doublet pulse signs"); /* mean*want>0, mean2*want<0 */
    if (c->kind == K_CENTER && c->off != 0)
        CHECK(m->sign_ok, "center offset sign/snap");
    if (c->sat) {
        /* T-146: нормальные рейты yaw на высоком стике (регрессия старого
         * плато ~206 dps): слежение в пределах 15% команды, ограниченность,
         * отсутствие раскачки и успокоение после отпускания. */
        CHECK(fabsf(m->mean - m->want) <= 0.15f * fabsf(m->want) + 0.05f,
              "high yaw tracks normal rate");
        CHECK(fabsf(m->mean) <= FCP_YAW_HIGH_MAX_RPS, "high yaw bounded");
        CHECK(m->rms <= 0.15f * fabsf(m->mean) + 0.05f, "high yaw steady (rms)");
        CHECK(m->settle_ms >= 0.0f && m->settle_ms <= 1500.0f, "high yaw settles");
    }
    if ((c->kind == K_STEP || c->kind == K_DOUBLET) && !c->sat)
        CHECK(m->settle_ms >= 0.0f, "settle time measured within tail");

    fc_destroy(fc);
    cp_destroy(w);
}

/* Таблица газ->motor_cmd: только fc_ctx, нулевой гироскоп, 8 кГц. */
static void sim_throttle(const fp_case *c, fp_metric *m) {
    fc_config cfg;
    set_cfg(NULL, &cfg);
    fc_ctx *fc = fc_create(&cfg, NULL);
    if (!fc) {
        printf("FAIL: %s fc_create\n", c->id);
        m->fails += 1.0f;
        return;
    }
    check_airmode_config();
    uint64_t t = 0u;
    fc_outputs out;
    memset(&out, 0, sizeof(out));
    fc_sensors s;
    memset(&s, 0, sizeof(s));
    s.accel_m_s2.z = 9.80665f;
    s.vbat_v = 22.2f;
    s.ibat_a = 1.0f;
    s.valid_mask = FC_SENSOR_VALID_GYRO | FC_SENSOR_VALID_ACCEL | FC_SENSOR_VALID_VBAT |
                   FC_SENSOR_VALID_IBAT;
    const int phases[4] = {5200, 4000, 2000, 64};
    const uint16_t thr_ph[4] = {1000u, 1000u, c->us, c->us};
    const uint16_t aux_ph[4] = {1000u, 2000u, 2000u, 2000u};
    double acc = 0.0;
    int armed_ok = 1;
    for (int ph = 0; ph < 4; ph++) {
        for (int i = 0; i < phases[ph]; i++) {
            fc_rc_input rc = make_rc(thr_ph[ph], 1500u, 1500u, 1500u, aux_ph[ph]);
            fc_set_rc(fc, &rc);
            s.tick = t++;
            fc_step(fc, &s, &out);
            if (ph == 3) {
                acc += out.motor_cmd[0] + out.motor_cmd[1] + out.motor_cmd[2] + out.motor_cmd[3];
                if (out.flight_mode != (uint8_t)FC_FLIGHT_MODE_ARMED)
                    armed_ok = 0;
            }
        }
    }
    m->value = (float)(acc / (4.0 * 64.0));
    m->mean = m->value;
    m->want = 0.0f;
    m->sign_ok = 1;
    m->finite = mt_is_finite(m->value) && armed_ok;
    CHECK(m->finite, "throttle motor_cmd finite and armed");
    fc_destroy(fc);
}

static void sim_ground(const fp_case *c, fp_metric *m) {
    cp_desc d;
    init_world(&d, 1);
    char err[256] = {0};
    if (cp_validate(&d, err, sizeof(err)) != MT_OK) {
        printf("FAIL: %s cp_validate: %s\n", c->id, err);
        m->fails += 1.0f;
        return;
    }
    cp_world *w = cp_create(&d, NULL);
    if (!w) {
        printf("FAIL: %s cp_create\n", c->id);
        m->fails += 1.0f;
        return;
    }
    cp_reset(w, &d, 1u);
    fc_config cfg;
    set_cfg(&d, &cfg);
    fc_ctx *fc = fc_create(&cfg, NULL);
    if (!fc) {
        printf("FAIL: %s fc_create\n", c->id);
        cp_destroy(w);
        m->fails += 1.0f;
        return;
    }
    check_airmode_config();
    cp_state st;
    cp_get_state(w, &st);
    fc_outputs fo;
    memset(&fo, 0, sizeof(fo));
    int have_out = 0;

    const int is_takeoff = (c->off == 1);
    const int t_arm = 5200;
    const int t_idle_end = t_arm + 16000; /* 2 с idle после ARM */
    const int t_total = is_takeoff ? (t_idle_end + 40000) : (t_arm + 80000);
    float roll_max = 0.0f, pitch_max = 0.0f, tilt_max = 0.0f;
    double rate_max = 0.0;
    mt_vec3 p_arm = {0, 0, 0}, p_to = {0, 0, 0}, p_1s = {0, 0, 0}, p_end = {0, 0, 0};
    int armed = 0;

    for (int t = 0; t < t_total; t++) {
        uint16_t thr = 1000u, aux = 1000u;
        if (t >= t_arm)
            aux = 2000u;
        if (is_takeoff && t >= t_idle_end)
            thr = FP_TAKEOFF_US;
        fc_rc_input rc = make_rc(thr, 1500u, 1500u, 1500u, aux);
        fc_set_rc(fc, &rc);
        cp_esc_input in;
        memset(&in, 0, sizeof(in));
        if (have_out) {
            for (int i = 0; i < 4; i++)
                in.dshot[i] = fo.dshot[i];
            in.dshot_valid = 0x0Fu;
        }
        cp_step(w, &in, &st);
        fc_sensors fs;
        mt_sim_fc_fill_sensors(&st, (uint64_t)t, &fs);
        fc_step(fc, &fs, &fo);
        have_out = 1;
        if (t == t_arm - 1)
            p_arm = st.pose.pos;
        if (is_takeoff) {
            if (t == t_idle_end - 1)
                p_to = st.pose.pos;
            if (t == t_idle_end + 8000)
                p_1s = st.pose.pos;
            if (t == t_total - 1)
                p_end = st.pose.pos;
            if (t >= t_idle_end) {
                float roll = 0.0f, pitch = 0.0f;
                body_tilt_rp(st.pose.rot, &roll, &pitch);
                if (fabsf(roll) > roll_max)
                    roll_max = fabsf(roll);
                if (fabsf(pitch) > pitch_max)
                    pitch_max = fabsf(pitch);
                if (fabsf(roll) > tilt_max)
                    tilt_max = fabsf(roll);
                if (fabsf(pitch) > tilt_max)
                    tilt_max = fabsf(pitch);
                float gx = st.gyro_body.x, gy = st.gyro_body.y, gz = st.gyro_body.z;
                double gm = sqrt((double)gx * gx + (double)gy * gy + (double)gz * gz);
                if (gm > rate_max)
                    rate_max = gm;
                if (fo.flight_mode == (uint8_t)FC_FLIGHT_MODE_ARMED)
                    armed = 1;
            }
        } else {
            if (t >= t_arm) {
                float roll = 0.0f, pitch = 0.0f;
                body_tilt_rp(st.pose.rot, &roll, &pitch);
                if (fabsf(roll) > roll_max)
                    roll_max = fabsf(roll);
                if (fabsf(pitch) > pitch_max)
                    pitch_max = fabsf(pitch);
                if (fabsf(roll) > tilt_max)
                    tilt_max = fabsf(roll);
                if (fabsf(pitch) > tilt_max)
                    tilt_max = fabsf(pitch);
            }
            if (t == t_total - 1)
                p_end = st.pose.pos;
        }
    }

    m->roll_deg = roll_max;
    m->pitch_deg = pitch_max;
    m->value = tilt_max;
    m->angle_deg = tilt_max;
    if (is_takeoff) {
        m->pos_dh_m = sqrtf((p_1s.x - p_to.x) * (p_1s.x - p_to.x) +
                            (p_1s.z - p_to.z) * (p_1s.z - p_to.z));
        m->pos_dv_m = p_1s.y - p_to.y;
        m->pos5_dh_m = sqrtf((p_end.x - p_to.x) * (p_end.x - p_to.x) +
                             (p_end.z - p_to.z) * (p_end.z - p_to.z));
        m->pos5_dv_m = p_end.y - p_to.y;
        m->post_max = (float)rate_max;
        m->finite = mt_is_finite(m->value) && mt_is_finite(m->pos_dh_m) &&
                    mt_is_finite(m->pos_dv_m) && armed;
        CHECK(m->finite, "ground takeoff finite and armed");
        CHECK(tilt_max <= 5.0f, "ground takeoff no tip-over (tilt <= 5 deg)");
    } else {
        m->pos_dh_m = sqrtf((p_end.x - p_arm.x) * (p_end.x - p_arm.x) +
                            (p_end.z - p_arm.z) * (p_end.z - p_arm.z));
        m->pos_dv_m = p_end.y - p_arm.y;
        m->finite = mt_is_finite(roll_max) && mt_is_finite(pitch_max) &&
                    mt_is_finite(m->pos_dh_m);
        CHECK(m->finite, "ground rest finite");
        CHECK(roll_max <= 0.05f && pitch_max <= 0.05f,
              "ground rest |roll|,|pitch| <= 0.05 deg (10 s)");
    }
    m->pos_delta_m = m->pos_dh_m;
    m->want = 0.0f;
    m->sign_ok = 1;
    fc_destroy(fc);
    cp_destroy(w);
}

static double jf(float v) {
    return mt_is_finite(v) ? (double)v : 0.0;
}

static void json_case(FILE *out, const fp_metric *m, int last) {
    fprintf(out,
            "    {\"id\":\"%s\",\"kind\":%d,\"axis\":%d,\"sat\":%d,\"fast\":%d,\"off\":%d,"
            "\"finite\":%d,\"sign_ok\":%d,\"want\":%.6f,\"mean\":%.6f,\"mean2\":%.6f,"
            "\"rms\":%.6f,\"peak\":%.6f,\"overshoot_pct\":%.3f,\"rise_ms\":%.3f,"
            "\"lag_ms\":%.3f,\"post_max\":%.6f,\"settle_ms\":%.2f,\"cross_max\":%.6f,\"angle_deg\":%.4f,"
            "\"pos_delta_m\":%.4f,\"pos_dh_m\":%.4f,\"pos_dv_m\":%.4f,"
            "\"pos5_dh_m\":%.4f,\"pos5_dv_m\":%.4f,\"roll_deg\":%.5f,\"pitch_deg\":%.5f,"
            "\"value\":%.6f,\"hover_us\":%.1f,\"hover_y_m\":%.4f,\"hover_vy_mps\":%.4f}%s\n",
            m->id, m->kind, m->axis, m->sat, m->fast, m->off, m->finite, m->sign_ok, jf(m->want),
            jf(m->mean), jf(m->mean2), jf(m->rms), jf(m->peak), jf(m->overshoot_pct),
            jf(m->rise_ms), jf(m->lag_ms), jf(m->post_max), jf(m->settle_ms), jf(m->cross_max),
            jf(m->angle_deg),
            jf(m->pos_delta_m), jf(m->pos_dh_m), jf(m->pos_dv_m), jf(m->pos5_dh_m),
            jf(m->pos5_dv_m), jf(m->roll_deg), jf(m->pitch_deg), jf(m->value), jf(m->hover_us),
            jf(m->hover_y_m), jf(m->hover_vy_mps), last ? "" : ",");
}

int main(int argc, char **argv) {
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--json") == 0 && i + 1 < argc) {
            g_json = argv[++i];
        } else if (strcmp(argv[i], "--fast") == 0) {
            g_fast = 1;
        } else if (strcmp(argv[i], "--filter") == 0 && i + 1 < argc) {
            g_filter = argv[++i];
        } else if (strcmp(argv[i], "--list") == 0) {
            for (size_t k = 0; k < sizeof(g_cases) / sizeof(g_cases[0]); k++)
                printf("%s %s\n", g_cases[k].id, g_cases[k].fast ? "fast" : "slow");
            return 0;
        } else {
            fprintf(stderr,
                    "usage: test_flight_control_parity [--json PATH] [--fast] "
                    "[--filter SUBSTR] [--list]\n");
            return 2;
        }
    }

    printf("== flight_control_parity (%s, %s) ==\n", BACKEND_NAME, g_fast ? "fast" : "full");
#if defined(MT_FC_BACKEND_BETAFLIGHT)
    /* T-133/PO: паритетные проверки — при отключённом air mode в BF. */
    fc_parity_bf_set_airmode(0);
    g_airmode_state = fc_parity_bf_airmode_enabled();
#elif defined(MT_FC_BACKEND_CLEANROOM)
    {
        fc_parity_profile p = fc_parity_default();
        CHECK(p.airmode_off_mix_scaling != FC_PARITY_FLAG_OFF,
              "cleanroom profile uses airmode-off mix scaling");
        g_airmode_state = 0;
    }
#else
    g_airmode_state = 0;
#endif
    /* Согласованность констант общего предела yaw (T-132, обновлён T-133). */
    const float dps = FC_PARITY_YAW_LIMIT_RPS * FP_DEG;
    CHECK(fabsf(dps - FC_PARITY_YAW_LIMIT_DPS) <= 0.01f, "yaw limit RPS/DPS consistent");

    FILE *out = NULL;
    if (g_json) {
        out = fopen(g_json, "w");
        if (!out) {
            printf("FAIL: cannot open JSON output %s\n", g_json);
            return 2;
        }
        fprintf(out,
                "{\"backend\":\"%s\",\"airmode\":%d,\"yaw_limit_rps\":%.4f,\"tune_zero\":1,"
                "\"mode\":\"%s\",\"cases\":[\n",
                BACKEND_NAME, g_airmode_state, FC_PARITY_YAW_LIMIT_RPS, g_fast ? "fast" : "full");
    }

    int total = 0;
    for (size_t k = 0; k < sizeof(g_cases) / sizeof(g_cases[0]); k++)
        if (selected(&g_cases[k]))
            total++;
    int emitted = 0;
    for (size_t k = 0; k < sizeof(g_cases) / sizeof(g_cases[0]); k++) {
        const fp_case *c = &g_cases[k];
        if (!selected(c))
            continue;
        int before = g_fails;
        fp_metric m;
        memset(&m, 0, sizeof(m));
        m.id = c->id;
        m.kind = (int)c->kind;
        m.axis = c->axis;
        m.sat = c->sat;
        m.fast = c->fast;
        m.off = c->off;
        m.settle_ms = -1.0f;
        if (c->kind == K_THROTTLE)
            sim_throttle(c, &m);
        else if (c->kind == K_GROUND)
            sim_ground(c, &m);
        else
            sim_dynamic(c, &m);
        m.checks = (float)g_checks;
        m.fails = (float)g_fails;
        printf("PARITY %-22s kind=%d want=%+.4f mean=%+.4f mean2=%+.4f rms=%.4f ov=%.1f%% "
               "rise=%.2f lag=%.2f post=%.4f settle=%.1f cross=%.4f angle=%.3f dh=%.3f dv=%.3f "
               "roll=%.4f pitch=%.4f val=%.5f thr=%u %s\n",
               c->id, (int)c->kind, jf(m.want), jf(m.mean), jf(m.mean2), jf(m.rms),
               jf(m.overshoot_pct), jf(m.rise_ms), jf(m.lag_ms), jf(m.post_max), jf(m.settle_ms),
               jf(m.cross_max), jf(m.angle_deg), jf(m.pos_dh_m), jf(m.pos_dv_m), jf(m.roll_deg),
               jf(m.pitch_deg), jf(m.value), (unsigned)m.hover_us, g_fails == before ? "OK" : "FAIL");
        if (out)
            json_case(out, &m, emitted == total - 1);
        emitted++;
    }
    if (out) {
        fprintf(out, "],\"checks\":%d,\"fails\":%d}\n", g_checks, g_fails);
        fclose(out);
    }
    printf("== cases=%d checks=%d fails=%d airmode=%d ==\n", emitted, g_checks, g_fails,
           g_airmode_state);
    if (g_fails == 0)
        printf("ALL TESTS PASSED\n");
    return g_fails == 0 ? 0 : 1;
}
