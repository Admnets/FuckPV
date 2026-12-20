/* test_fc_sitl.c — unit, контрактные и детерминизм-тесты модуля fc_sitl.
 *
 * В сборке MT_FC_BACKEND=stub прогоняются только общие ABI/lifecycle проверки
 * (заглушка не реализует управление). В сборке MT_FC_BACKEND=cleanroom
 * (макрос MT_FC_SITL_CLEANROOM) дополнительно проверяются валидация конфига,
 * ARM/DISARM, rate PID + feedforward, микшер, детерминизм 8 кГц, OSD/BB/MSP
 * заглушки и бюджет fc_step (<=60 мкс/тик).
 */
#include "mt_api/fc_sitl.h"
#include "mt_api/core_math.h"

#ifdef MT_FC_SITL_CLEANROOM
#include "imu_semantics.h"
#endif

#include <stdio.h>
#include <stdlib.h>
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
    c.vib.broadband_dps = 0.0f;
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

static fc_sensors make_sensors(uint64_t tick, float gx, float gy, float gz) {
    fc_sensors s;
    memset(&s, 0, sizeof(s));
    s.tick = tick;
    s.gyro_rad_s.x = gx;
    s.gyro_rad_s.y = gy;
    s.gyro_rad_s.z = gz;
    s.accel_m_s2.z = 9.80665f;
    s.vbat_v = 22.2f;
    s.ibat_a = 5.0f;
    s.valid_mask = FC_SENSOR_VALID_GYRO | FC_SENSOR_VALID_ACCEL |
                   FC_SENSOR_VALID_VBAT | FC_SENSOR_VALID_IBAT;
    return s;
}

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

/* Общие проверки: проходят на обоих бэкендах (stub и cleanroom). */
static void test_common(void) {
    fc_config cfg = make_cfg();
    CHECK(fc_abi_version() == FC_SITL_ABI_VERSION, "abi_version == FC_SITL_ABI_VERSION");
    const char* ver = fc_version_string();
    CHECK(ver != NULL && ver[0] != '\0', "version_string non-empty");

    fc_ctx* c = fc_create(&cfg, NULL);
    CHECK(c != NULL, "create valid cfg");
    if (c) {
        fc_rc_input rc = make_rc(1500u, 1500u, 1500u, 1500u, 1000u);
        fc_set_rc(c, &rc);
        fc_sensors s = make_sensors(0u, 0.0f, 0.0f, 0.0f);
        fc_outputs out;
        memset(&out, 0, sizeof(out));
        fc_step(c, &s, &out);
        uint64_t h = fc_state_hash(c);
        (void)h;
        fc_stats st;
        fc_get_stats(c, &st);
        CHECK(fc_blackbox_size(c) == 0u, "blackbox_size is 0");
        fc_destroy(c);
    }
}

#ifdef MT_FC_SITL_CLEANROOM

static void test_validate_config(void) {
    char err[128];
    fc_config cfg = make_cfg();
    CHECK(fc_validate_config(&cfg, err, sizeof(err)) == 0, "validate valid cfg");
    CHECK(err[0] == '\0', "validate valid cfg no error text");
    CHECK(fc_validate_config(NULL, err, sizeof(err)) == -1, "validate NULL cfg");

    fc_config bad = cfg;
    bad.struct_size = (uint32_t)sizeof(bad) - 4u;
    CHECK(fc_validate_config(&bad, err, sizeof(err)) == -1, "validate struct_size mismatch");
    CHECK(err[0] != '\0', "validate struct_size error text");

    bad = cfg;
    bad.abi_version = FC_SITL_ABI_VERSION + 1u;
    CHECK(fc_validate_config(&bad, err, sizeof(err)) == -1, "validate abi_version mismatch");

    bad = cfg;
    bad.profile = 7u;
    CHECK(fc_validate_config(&bad, err, sizeof(err)) == -1, "validate bad profile");

    bad = cfg;
    bad.loop_rate_hz = 3000u;
    CHECK(fc_validate_config(&bad, err, sizeof(err)) == -1, "validate bad loop_rate_hz");

    bad = cfg;
    bad.osd.mode = 9u;
    CHECK(fc_validate_config(&bad, err, sizeof(err)) == -1, "validate bad osd.mode");

    bad = cfg;
    bad.osd.framerate_hz = 0u;
    CHECK(fc_validate_config(&bad, err, sizeof(err)) == -1, "validate bad osd.framerate_hz");

    bad = cfg;
    bad.board.cell_count = 9u;
    CHECK(fc_validate_config(&bad, err, sizeof(err)) == -1, "validate bad cell_count");

    bad = cfg;
    bad.board.motor_pole_pairs = 0u;
    CHECK(fc_validate_config(&bad, err, sizeof(err)) == -1, "validate bad pole pairs");

    CHECK(fc_create(&bad, NULL) == NULL, "create rejects invalid cfg");
    CHECK(fc_create(NULL, NULL) == NULL, "create rejects NULL cfg");

    fc_config c2 = make_cfg();
    c2.loop_rate_hz = (uint16_t)FC_LOOP_4K;
    c2.profile = (uint8_t)FC_PROFILE_MEDIUM;
    CHECK(fc_validate_config(&c2, err, sizeof(err)) == 0, "validate 4k cfg");
    c2.loop_rate_hz = (uint16_t)FC_LOOP_2K;
    c2.profile = (uint8_t)FC_PROFILE_LOW;
    CHECK(fc_validate_config(&c2, err, sizeof(err)) == 0, "validate 2k cfg");

    /* T-062/ADR-031: валидация cfg.tune. Нулевой tune допустим (cfg выше). */
    fc_config tv = make_cfg();
    tv.tune.pid_kp[0] = 100.0f;
    tv.tune.pid_ki[1] = 100.0f;
    tv.tune.pid_kd[2] = 100.0f;
    tv.tune.pid_kff[0] = 100.0f;
    tv.tune.gyro_lpf_hz = 4000.0f;
    tv.tune.gyro_lpf_q = 10.0f;
    tv.tune.dterm_lpf_hz = 2000.0f;
    CHECK(fc_validate_config(&tv, err, sizeof(err)) == 0, "validate tune upper bounds");

    bad = cfg;
    bad.tune.gyro_lpf_q = 0.0f; /* 0 => default, допустимо */
    bad.tune.pid_kp[2] = 0.0f;
    CHECK(fc_validate_config(&bad, err, sizeof(err)) == 0, "validate tune zero fields ok");

    bad = cfg;
    bad.tune.reserved = 123.0f; /* reserved игнорируется (T-062) */
    CHECK(fc_validate_config(&bad, err, sizeof(err)) == 0, "validate ignores tune.reserved");

    bad = cfg;
    bad.tune.pid_kp[1] = -0.1f;
    CHECK(fc_validate_config(&bad, err, sizeof(err)) == -1 && err[0] != '\0',
          "validate tune negative kp rejected");
    bad = cfg;
    bad.tune.pid_ki[0] = MT_NAN;
    CHECK(fc_validate_config(&bad, err, sizeof(err)) == -1 && err[0] != '\0',
          "validate tune NaN ki rejected");
    bad = cfg;
    bad.tune.pid_kd[2] = -MT_INF;
    CHECK(fc_validate_config(&bad, err, sizeof(err)) == -1, "validate tune -Inf kd rejected");
    bad = cfg;
    bad.tune.pid_kff[0] = 100.1f;
    CHECK(fc_validate_config(&bad, err, sizeof(err)) == -1, "validate tune kff > 100 rejected");
    bad = cfg;
    bad.tune.pid_kp[0] = 100.1f;
    CHECK(fc_validate_config(&bad, err, sizeof(err)) == -1, "validate tune kp > 100 rejected");
    bad = cfg;
    bad.tune.pid_ki[2] = 101.0f;
    CHECK(fc_validate_config(&bad, err, sizeof(err)) == -1, "validate tune ki > 100 rejected");
    bad = cfg;
    bad.tune.pid_kd[1] = 100.1f;
    CHECK(fc_validate_config(&bad, err, sizeof(err)) == -1, "validate tune kd > 100 rejected");
    bad = cfg;
    bad.tune.gyro_lpf_hz = -1.0f;
    CHECK(fc_validate_config(&bad, err, sizeof(err)) == -1, "validate tune negative gyro_lpf_hz");
    bad = cfg;
    bad.tune.gyro_lpf_hz = 4000.1f;
    CHECK(fc_validate_config(&bad, err, sizeof(err)) == -1, "validate tune gyro_lpf_hz > 4000");
    bad = cfg;
    bad.tune.gyro_lpf_q = MT_NAN;
    CHECK(fc_validate_config(&bad, err, sizeof(err)) == -1, "validate tune NaN gyro_lpf_q");
    bad = cfg;
    bad.tune.gyro_lpf_q = 10.1f;
    CHECK(fc_validate_config(&bad, err, sizeof(err)) == -1, "validate tune gyro_lpf_q > 10");
    bad = cfg;
    bad.tune.dterm_lpf_hz = -5.0f;
    CHECK(fc_validate_config(&bad, err, sizeof(err)) == -1, "validate tune negative dterm_lpf_hz");
    bad = cfg;
    bad.tune.dterm_lpf_hz = MT_INF;
    CHECK(fc_validate_config(&bad, err, sizeof(err)) == -1, "validate tune Inf dterm_lpf_hz");
    bad = cfg;
    bad.tune.dterm_lpf_hz = 2000.1f;
    CHECK(fc_validate_config(&bad, err, sizeof(err)) == -1, "validate tune dterm_lpf_hz > 2000");
    bad = cfg;
    bad.tune.pid_kp[0] = 0.5f;
    {
        fc_ctx* cc = fc_create(&bad, NULL);
        CHECK(cc != NULL, "create with nonzero valid tune");
        if (cc) fc_destroy(cc);
    }
}

/* T-062/ADR-031: ненулевые поля tune меняют отклик относительно дефолта. */
static void tune_run(const fc_tune_params* tune, float* sig, fc_outputs* last) {
    fc_config cfg = make_cfg();
    if (tune) cfg.tune = *tune;
    fc_ctx* c = fc_create(&cfg, NULL);
    CHECK(c != NULL, "tune create");
    memset(last, 0, sizeof(*last));
    if (!c) {
        *sig = 0.0f;
        return;
    }
    /* T-130: BF feedforward работает на изменении стика, а не на постоянном
     * отклонении; переключаем roll каждые 256 тиков, чтобы kff был виден. */
    fc_rc_input rc = make_rc(1500u, 1600u, 1520u, 1530u, 2000u);
    float acc = 0.0f;
    for (uint64_t t = 0; t < 20000u; t++) { /* >1 c: RC smoothing и FF активны */
        rc.rc_us[0] = ((t % 256u) < 128u) ? 1600u : 1500u;
        fc_set_rc(c, &rc);
        float gx = ((t % 64u) < 32u) ? 0.15f : -0.15f;
        fc_sensors s = make_sensors(t, gx, -0.05f, 0.03f);
        fc_outputs out;
        memset(&out, 0, sizeof(out));
        fc_step(c, &s, &out);
        for (int i = 0; i < 4; i++) acc += out.motor_cmd[i];
        *last = out;
    }
    *sig = acc;
    fc_destroy(c);
}

static void test_tune_params(void) {
    fc_outputs base, cur;
    float base_sig = 0.0f, cur_sig = 0.0f;
    tune_run(NULL, &base_sig, &base);
    CHECK(mt_is_finite(base_sig), "tune default finite");

    fc_tune_params t;
#define RUN_TUNE_VARIANT(desc, setup)                                          \
    do {                                                                       \
        memset(&t, 0, sizeof(t));                                              \
        setup;                                                                 \
        tune_run(&t, &cur_sig, &cur);                                          \
        CHECK(mt_is_finite(cur_sig), "tune variant finite: " desc);            \
        CHECK(cur_sig != base_sig, "tune changes response: " desc);            \
    } while (0)

    RUN_TUNE_VARIANT("pid_kp", t.pid_kp[0] = 0.5f);
    RUN_TUNE_VARIANT("pid_ki", t.pid_ki[0] = 2.0f);
    RUN_TUNE_VARIANT("pid_kd", t.pid_kd[0] = 0.005f);
    RUN_TUNE_VARIANT("pid_kff", t.pid_kff[0] = 0.2f);
    RUN_TUNE_VARIANT("gyro_lpf_hz", t.gyro_lpf_hz = 50.0f);
    RUN_TUNE_VARIANT("gyro_lpf_q", t.gyro_lpf_q = 3.0f);
    RUN_TUNE_VARIANT("dterm_lpf_hz", t.dterm_lpf_hz = 20.0f);
    RUN_TUNE_VARIANT("pid_kp_yaw", t.pid_kp[2] = 0.6f);
#undef RUN_TUNE_VARIANT

    /* Явно ненулевые дефолты эмулируют нулевой tune (0 => default). */
    memset(&t, 0, sizeof(t));
    t.pid_kp[0] = 0.08f;
    t.pid_kp[1] = 0.08f;
    t.pid_kp[2] = 0.12f;
    t.pid_ki[0] = 0.20f;
    t.pid_ki[1] = 0.20f;
    t.pid_ki[2] = 0.30f;
    t.pid_kd[0] = 0.0008f;
    t.pid_kd[1] = 0.0008f;
    t.pid_kd[2] = 0.0005f;
    /* T-092: дефолт kff для roll/pitch = 0 (нулевое поле tune => дефолт). */
    t.pid_kff[0] = 0.0f;
    t.pid_kff[1] = 0.0f;
    t.pid_kff[2] = 0.02f;
    t.gyro_lpf_hz = 200.0f;
    t.gyro_lpf_q = 0.70710678f;
    t.dterm_lpf_hz = 100.0f;
    tune_run(&t, &cur_sig, &cur);
    CHECK(cur_sig == base_sig, "explicit default tune == zero tune");
}

static int g_alloc_calls = 0;
static int g_free_calls = 0;
static void* test_alloc(void* ctx, size_t size, size_t align) {
    (void)ctx;
    (void)align;
    g_alloc_calls++;
    return malloc(size);
}
static void test_free(void* ctx, void* ptr) {
    (void)ctx;
    g_free_calls++;
    free(ptr);
}

static void test_allocator(void) {
    g_alloc_calls = 0;
    g_free_calls = 0;
    fc_config cfg = make_cfg();
    mt_alloc a;
    a.alloc = test_alloc;
    a.free = test_free;
    a.ctx = NULL;
    fc_ctx* c = fc_create(&cfg, &a);
    CHECK(c != NULL, "create with custom alloc");
    CHECK(g_alloc_calls == 1, "custom alloc called once in create");
    fc_destroy(c);
    CHECK(g_free_calls == 1, "custom free called once in destroy");
}

static _Alignas(16) unsigned char g_static_buf[65536];
static void* static_alloc(void* ctx, size_t size, size_t align) {
    (void)ctx;
    (void)align;
    if (size > sizeof(g_static_buf)) return NULL;
    return g_static_buf;
}

static void test_alloc_missing_free(void) {
    fc_config cfg = make_cfg();
    mt_alloc a;
    a.alloc = static_alloc;
    a.free = NULL;
    a.ctx = NULL;
    fc_ctx* c = fc_create(&cfg, &a);
    CHECK(c != NULL, "create with alloc and free=NULL");
    if (c) {
        fc_destroy(c); /* не должен вызывать libc free для чужой памяти */
        CHECK(1, "destroy with alloc but free=NULL is safe");
    }
}

/* Прогон nticks тиков с заданным RC/гироскопом, начиная с тика start. */
static void run_fixed(fc_ctx* c, uint64_t start, uint16_t thr, uint16_t roll, uint16_t pitch,
                      uint16_t yaw, uint16_t aux, float gx, float gy, float gz, uint64_t nticks,
                      fc_outputs* final_out) {
    fc_rc_input rc = make_rc(thr, roll, pitch, yaw, aux);
    fc_set_rc(c, &rc);
    fc_outputs out;
    memset(&out, 0, sizeof(out));
    for (uint64_t t = 0; t < nticks; t++) {
        fc_sensors s = make_sensors(start + t, gx, gy, gz);
        fc_step(c, &s, &out);
    }
    if (final_out) *final_out = out;
}

static void test_arm_disarm(void) {
    fc_config cfg = make_cfg();
    fc_ctx* c = fc_create(&cfg, NULL);
    CHECK(c != NULL, "arm/disarm create");
    if (!c) return;

    fc_outputs out;
    /* Только throttle выше idle, AUX1=1000 (disarmed). */
    run_fixed(c, 0u, 1600u, 1500u, 1500u, 1500u, 1000u, 0.0f, 0.0f, 0.0f, 50u, &out);
    CHECK(out.flight_mode == (uint8_t)FC_FLIGHT_MODE_DISARMED, "disarmed mode initially");
    CHECK((out.status_flags & FC_STATUS_ARMED) == 0u, "status ARMED bit clear");
    for (int i = 0; i < 4; i++) {
        CHECK(out.motor_cmd[i] == 0.0f, "disarmed motor_cmd == 0");
        CHECK(out.dshot[i] == 0u, "disarmed dshot == 0");
    }

    /* AUX1=2000 -> ARM. */
    run_fixed(c, 50u, 1600u, 1500u, 1500u, 1500u, 2000u, 0.0f, 0.0f, 0.0f, 100u, &out);
    CHECK(out.flight_mode == (uint8_t)FC_FLIGHT_MODE_ARMED, "armed after AUX high");
    CHECK((out.status_flags & FC_STATUS_ARMED) != 0u, "status ARMED bit set");
    float avg = 0.0f;
    for (int i = 0; i < 4; i++) {
        avg += out.motor_cmd[i];
        CHECK(out.dshot[i] > 0u, "armed dshot > 0");
    }
    avg *= 0.25f;
    CHECK(avg > 0.5f && avg < 0.8f, "armed throttle ~0.6 at 1600 us");

    /* Гистерезис: AUX в мёртвой зоне (1500) не меняет состояние. */
    fc_rc_input rc = make_rc(1600u, 1500u, 1500u, 1500u, 1500u);
    fc_set_rc(c, &rc);
    fc_sensors s = make_sensors(150u, 0.0f, 0.0f, 0.0f);
    fc_step(c, &s, &out);
    CHECK(out.flight_mode == (uint8_t)FC_FLIGHT_MODE_ARMED, "hysteresis keeps armed in deadband");

    /* AUX1=1000 -> DISARM, моторы 0. */
    run_fixed(c, 151u, 1600u, 1500u, 1500u, 1500u, 1000u, 0.0f, 0.0f, 0.0f, 10u, &out);
    CHECK(out.flight_mode == (uint8_t)FC_FLIGHT_MODE_DISARMED, "disarmed after AUX low");
    for (int i = 0; i < 4; i++) {
        CHECK(out.motor_cmd[i] == 0.0f, "disarm motor_cmd == 0");
        CHECK(out.dshot[i] == 0u, "disarm dshot == 0");
    }

    /* Таймстемп/частота контура. */
    CHECK(out.loop_rate_hz == 8u, "loop_rate_hz reported in kHz (8)");
    fc_destroy(c);
}

/* Физические разности моментов (ADR-024 §6), порядок моторов FR,RL,FL,RR. */
static float moment_roll(const fc_outputs* o) {
    return (o->motor_cmd[1] + o->motor_cmd[2]) - (o->motor_cmd[0] + o->motor_cmd[3]);
}

static float moment_pitch(const fc_outputs* o) {
    return (o->motor_cmd[0] + o->motor_cmd[2]) - (o->motor_cmd[1] + o->motor_cmd[3]);
}

static float moment_yaw(const fc_outputs* o) {
    return (o->motor_cmd[0] + o->motor_cmd[1]) - (o->motor_cmd[2] + o->motor_cmd[3]);
}

static void test_rate_setpoint_sign(void) {
    fc_config cfg = make_cfg();
    /* Положительный setpoint крена, гироскоп 0 -> момент в сторону +roll. */
    fc_ctx* cpos = fc_create(&cfg, NULL);
    fc_ctx* cneg = fc_create(&cfg, NULL);
    CHECK(cpos != NULL && cneg != NULL, "rate test create");
    if (cpos && cneg) {
        fc_outputs opos, oneg;
        run_fixed(cpos, 0u, 1500u, 2000u, 1500u, 1500u, 2000u, 0.0f, 0.0f, 0.0f, 200u, &opos);
        run_fixed(cneg, 0u, 1500u, 1000u, 1500u, 1500u, 2000u, 0.0f, 0.0f, 0.0f, 200u, &oneg);
        float dpos = moment_roll(&opos);
        float dneg = moment_roll(&oneg);
        CHECK(dpos > 0.05f, "positive roll setpoint -> positive roll moment");
        CHECK(dneg < -0.05f, "negative roll setpoint -> negative roll moment");
        CHECK(dpos > 0.0f && dneg < 0.0f, "roll response signs opposite");
        /* Знак ошибки: при measurement == setpoint (ошибка 0) момент меньше. */
        fc_ctx* ctrack = fc_create(&cfg, NULL);
        CHECK(ctrack != NULL, "track create");
        if (ctrack) {
            fc_outputs otr;
            /* sp = +8 рад/с (стик 2000), гироскоп = +8 рад/с -> ошибка ~0 (только FF). */
            run_fixed(ctrack, 0u, 1500u, 2000u, 1500u, 1500u, 2000u, 8.0f, 0.0f, 0.0f, 400u,
                      &otr);
            float dtr = moment_roll(&otr);
            CHECK(dtr < dpos, "zero error yields smaller moment than max error");
            CHECK(dtr >= 0.0f, "zero error feedforward non-negative");
            fc_destroy(ctrack);
        }
    }
    if (cpos) fc_destroy(cpos);
    if (cneg) fc_destroy(cneg);

    /* Pitch и yaw знаки через физические моменты микшера. */
    fc_ctx* cp = fc_create(&cfg, NULL);
    if (cp) {
        fc_outputs op;
        run_fixed(cp, 0u, 1500u, 1500u, 2000u, 1500u, 2000u, 0.0f, 0.0f, 0.0f, 200u, &op);
        float dpitch = moment_pitch(&op);
        /* T-092/1b: высокий стик PITCH = нос вниз (-y FRD), момент -pitch. */
        CHECK(dpitch < -0.05f, "high pitch stick -> nose down (negative pitch moment)");
    }
    fc_ctx* cy = fc_create(&cfg, NULL);
    if (cy) {
        fc_outputs oy;
        run_fixed(cy, 0u, 1500u, 1500u, 1500u, 2000u, 2000u, 0.0f, 0.0f, 0.0f, 200u, &oy);
        float dyaw = moment_yaw(&oy);
        CHECK(dyaw > 0.02f, "positive yaw setpoint -> positive yaw moment");
    }
    if (cp) fc_destroy(cp);
    if (cy) fc_destroy(cy);
}

/* ADR-024 §6: линейная независимость строк микшера и чистые команды по осям.
 * Геометрия FRD: FR(+a,+a), RL(-a,-a), FL(+a,-a), RR(-a,+a) при a=1;
 * thrust_axis (0,0,-1) => Mx = -y_i*T_i, My = +x_i*T_i, Mz = spin_dir_i*T_i;
 * spin_dir {+1,+1,-1,-1} (FR+RL CCW сверху, FL+RR CW). */
static void test_mixer_independence(void) {
    /* Строки микшера FC (столбцы FR,RL,FL,RR), канон ADR-024 §4. */
    static const float rows[3][4] = {
        { -1.0f, 1.0f, 1.0f, -1.0f }, /* roll  */
        { 1.0f, -1.0f, 1.0f, -1.0f }, /* pitch */
        { 1.0f, 1.0f, -1.0f, -1.0f }, /* yaw   */
    };
    /* Коэффициенты физического момента по моторам из arm_pos/thrust/spin_dir. */
    static const float cx[4] = { -1.0f, 1.0f, 1.0f, -1.0f };  /* Mx = -y_i */
    static const float cy[4] = { 1.0f, -1.0f, 1.0f, -1.0f };  /* My = +x_i */
    static const float cz[4] = { 1.0f, 1.0f, -1.0f, -1.0f };  /* Mz = spin_dir_i */
    float map[3][3]; /* map[physical][axis] */
    for (int p = 0; p < 3; p++) {
        const float* c = (p == 0) ? cx : (p == 1 ? cy : cz);
        for (int a = 0; a < 3; a++) {
            float s = 0.0f;
            for (int m = 0; m < 4; m++) s += c[m] * rows[a][m];
            map[p][a] = s;
        }
    }
    /* Чистые команды по каждой оси: «свой» момент > 0, по остальным ~ 0. */
    for (int a = 0; a < 3; a++) {
        CHECK(map[a][a] > 0.0f, "mixer pure axis: own moment positive");
        for (int p = 0; p < 3; p++) {
            if (p == a) continue;
            float v = map[p][a];
            CHECK(v > -1e-6f && v < 1e-6f, "mixer pure axis: cross moment ~0");
        }
    }
    /* Детерминант матрицы (r,p,y) -> (Mx,My,Mz) ненулевой: rank 3, det = 64. */
    float det = map[0][0] * (map[1][1] * map[2][2] - map[1][2] * map[2][1]) -
                map[0][1] * (map[1][0] * map[2][2] - map[1][2] * map[2][0]) +
                map[0][2] * (map[1][0] * map[2][1] - map[1][1] * map[2][0]);
    CHECK(det > 60.0f && det < 68.0f, "mixer determinant ~64 (rank 3)");

    /* Проверка на реальном выходе FC: чистый стик по оси даёт «свой» момент
     * и почти нулевые моменты по двум другим осям. */
    fc_config cfg = make_cfg();
    fc_outputs o;
    fc_ctx* c = fc_create(&cfg, NULL);
    CHECK(c != NULL, "mixer independence create");
    if (c) {
        /* roll+ */
        run_fixed(c, 0u, 1500u, 2000u, 1500u, 1500u, 2000u, 0.0f, 0.0f, 0.0f, 200u, &o);
        float mx = moment_roll(&o), my = moment_pitch(&o), mz = moment_yaw(&o);
        CHECK(mx > 0.05f, "FC pure roll: Mx > 0");
        CHECK(my > -0.01f && my < 0.01f, "FC pure roll: My ~ 0");
        CHECK(mz > -0.01f && mz < 0.01f, "FC pure roll: Mz ~ 0");
        fc_destroy(c);
    }
    c = fc_create(&cfg, NULL);
    if (c) {
        /* pitch high stick -> nose down (T-092/1b): negative pitch moment */
        run_fixed(c, 0u, 1500u, 1500u, 2000u, 1500u, 2000u, 0.0f, 0.0f, 0.0f, 200u, &o);
        float mx = moment_roll(&o), my = moment_pitch(&o), mz = moment_yaw(&o);
        CHECK(my < -0.05f, "FC pure pitch stick high: My < 0");
        CHECK(mx > -0.01f && mx < 0.01f, "FC pure pitch: Mx ~ 0");
        CHECK(mz > -0.01f && mz < 0.01f, "FC pure pitch: Mz ~ 0");
        fc_destroy(c);
    }
    c = fc_create(&cfg, NULL);
    if (c) {
        /* yaw+ */
        run_fixed(c, 0u, 1500u, 1500u, 1500u, 2000u, 2000u, 0.0f, 0.0f, 0.0f, 200u, &o);
        float mx = moment_roll(&o), my = moment_pitch(&o), mz = moment_yaw(&o);
        CHECK(mz > 0.02f, "FC pure yaw: Mz > 0");
        CHECK(mx > -0.01f && mx < 0.01f, "FC pure yaw: Mx ~ 0");
        CHECK(my > -0.01f && my < 0.01f, "FC pure yaw: My ~ 0");
        fc_destroy(c);
    }
}

static void test_throttle_response(void) {
    fc_config cfg = make_cfg();
    fc_ctx* c1 = fc_create(&cfg, NULL);
    fc_ctx* c2 = fc_create(&cfg, NULL);
    CHECK(c1 && c2, "throttle test create");
    if (c1 && c2) {
        fc_outputs lo, hi;
        run_fixed(c1, 0u, 1200u, 1500u, 1500u, 1500u, 2000u, 0.0f, 0.0f, 0.0f, 100u, &lo);
        run_fixed(c2, 0u, 1800u, 1500u, 1500u, 1500u, 2000u, 0.0f, 0.0f, 0.0f, 100u, &hi);
        float alo = 0.0f, ahi = 0.0f;
        for (int i = 0; i < 4; i++) {
            alo += lo.motor_cmd[i];
            ahi += hi.motor_cmd[i];
        }
        CHECK(ahi > alo, "higher throttle -> higher motor_cmd");
        CHECK(ahi / 4.0f <= 1.0f && alo / 4.0f >= 0.0f, "motor_cmd in [0,1]");
    }
    if (c1) fc_destroy(c1);
    if (c2) fc_destroy(c2);
}

static void test_integrator_limit(void) {
    fc_config cfg = make_cfg();
    fc_ctx* c = fc_create(&cfg, NULL);
    CHECK(c != NULL, "integrator test create");
    if (!c) return;
    /* roll sp ~ +1 рад/с (rc=1562), ошибка постоянная, гироскоп 0. */
    fc_rc_input rc = make_rc(1500u, 1562u, 1500u, 1500u, 2000u);
    fc_set_rc(c, &rc);
    fc_outputs out;
    memset(&out, 0, sizeof(out));
    float d_mid = 0.0f, d_end = 0.0f;
    int bounded = 1, finite = 1;
    for (uint64_t t = 0; t < 30000u; t++) {
        fc_sensors s = make_sensors(t, 0.0f, 0.0f, 0.0f);
        fc_step(c, &s, &out);
        for (int i = 0; i < 4; i++) {
            if (!mt_is_finite(out.motor_cmd[i])) finite = 0;
            if (out.motor_cmd[i] < 0.0f || out.motor_cmd[i] > 1.0f) bounded = 0;
            if (out.dshot[i] > 2047u) bounded = 0;
        }
        if (t == 20000u) d_mid = moment_roll(&out);
        if (t == 29999u) d_end = moment_roll(&out);
    }
    CHECK(bounded, "integrator test motor_cmd/dshot bounded");
    CHECK(finite, "integrator test outputs finite");
    CHECK(d_mid > 0.2f, "integrator builds moment");
    CHECK(d_end - d_mid < 0.01f && d_mid - d_end < 0.01f,
          "integrator clamped (moment stops growing)");
    fc_destroy(c);
}

static int outputs_numeric_equal(const fc_outputs* a, const fc_outputs* b) {
    if (a->osd_seq != b->osd_seq) return 0;
    if (a->status_flags != b->status_flags) return 0;
    if (a->arming_flags != b->arming_flags) return 0;
    if (a->flight_mode != b->flight_mode) return 0;
    if (a->tick_us != b->tick_us) return 0;
    if (a->loop_rate_hz != b->loop_rate_hz) return 0;
    if (a->vbat_v != b->vbat_v || a->ibat_a != b->ibat_a) return 0;
    for (int i = 0; i < 4; i++) {
        if (a->dshot[i] != b->dshot[i]) return 0;
        if (a->motor_cmd[i] != b->motor_cmd[i]) return 0;
        if (a->motor_rpm[i] != b->motor_rpm[i]) return 0;
    }
    return 1;
}

static void test_determinism(void) {
    fc_config cfg = make_cfg();
    fc_ctx* a = fc_create(&cfg, NULL);
    fc_ctx* b = fc_create(&cfg, NULL);
    CHECK(a != NULL && b != NULL, "determinism create");
    if (!a || !b) {
        if (a) fc_destroy(a);
        if (b) fc_destroy(b);
        return;
    }
    fc_outputs oa, ob;
    memset(&oa, 0, sizeof(oa));
    memset(&ob, 0, sizeof(ob));
    fc_outputs last_a, last_b;
    memset(&last_a, 0, sizeof(last_a));
    memset(&last_b, 0, sizeof(last_b));

    uint32_t lcg = 0x12345678u;
    for (uint64_t t = 0; t < 8000u; t++) {
        lcg = lcg * 1664525u + 1013904223u;
        int sroll = 1500 + (int)((lcg >> 16) % 901u) - 450;
        uint16_t thr = (uint16_t)(1200u + (t % 400u));
        fc_rc_input rc = make_rc(thr, (uint16_t)sroll, 1500u, 1500u, 2000u);
        fc_set_rc(a, &rc);
        fc_set_rc(b, &rc);
        lcg = lcg * 1664525u + 1013904223u;
        float gx = ((float)(int)((lcg >> 16) % 201u) - 100.0f) * 0.01f;
        lcg = lcg * 1664525u + 1013904223u;
        float gy = ((float)(int)((lcg >> 16) % 201u) - 100.0f) * 0.01f;
        fc_sensors s = make_sensors(t, gx, gy, 0.0f);
        fc_step(a, &s, &oa);
        fc_step(b, &s, &ob);
        if (t % 100u == 0u) {
            /* MSP-трафик не должен влиять на состояние/хеш. */
            uint8_t msp[8] = { '$', 'M', '>', 0, 0x64, 0, 0, 0 };
            (void)fc_msp_rx(b, msp, sizeof(msp));
            uint8_t poll[16];
            CHECK(fc_msp_poll(b, poll, sizeof(poll)) == 0u, "msp_poll stub returns 0");
        }
        last_a = oa;
        last_b = ob;
    }
    uint64_t ha = fc_state_hash(a);
    uint64_t hb = fc_state_hash(b);
    CHECK(ha == hb && ha != 0u, "two runs 8000 steps -> same state hash");
    CHECK(outputs_numeric_equal(&last_a, &last_b), "two runs same outputs");
    CHECK(outputs_numeric_equal(&oa, &ob), "two runs same final outputs");

    /* Reset/repeat -> исходный хеш совпадает между контекстами. */
    fc_reset(a, &cfg);
    fc_reset(b, &cfg);
    uint64_t h0a = fc_state_hash(a);
    uint64_t h0b = fc_state_hash(b);
    CHECK(h0a == h0b, "reset determinism equal hashes");
    CHECK(h0a != ha, "reset hash differs from evolved state");

    /* Повторный прогон после reset даёт тот же хеш. */
    uint32_t lcg2 = 0x12345678u;
    for (uint64_t t = 0; t < 8000u; t++) {
        lcg2 = lcg2 * 1664525u + 1013904223u;
        int sroll = 1500 + (int)((lcg2 >> 16) % 901u) - 450;
        uint16_t thr = (uint16_t)(1200u + (t % 400u));
        fc_rc_input rc = make_rc(thr, (uint16_t)sroll, 1500u, 1500u, 2000u);
        fc_set_rc(a, &rc);
        lcg2 = lcg2 * 1664525u + 1013904223u;
        float gx = ((float)(int)((lcg2 >> 16) % 201u) - 100.0f) * 0.01f;
        lcg2 = lcg2 * 1664525u + 1013904223u;
        float gy = ((float)(int)((lcg2 >> 16) % 201u) - 100.0f) * 0.01f;
        fc_sensors s = make_sensors(t, gx, gy, 0.0f);
        fc_step(a, &s, &oa);
    }
    CHECK(fc_state_hash(a) == ha, "reset+repeat reproduces same hash");

    /* Изменение входа меняет хеш (одинаковая синхронизация тиков). */
    fc_ctx* cA = fc_create(&cfg, NULL);
    fc_ctx* cB = fc_create(&cfg, NULL);
    CHECK(cA && cB, "input-change create");
    if (cA && cB) {
        fc_outputs o;
        fc_rc_input rc_mid = make_rc(1300u, 1500u, 1500u, 1500u, 2000u);
        fc_rc_input rc_changed = make_rc(1300u, 1900u, 1500u, 1500u, 2000u);
        fc_sensors sz = make_sensors(0u, 0.0f, 0.0f, 0.0f);
        fc_set_rc(cA, &rc_mid);
        fc_set_rc(cB, &rc_mid);
        fc_step(cA, &sz, &o);
        fc_step(cB, &sz, &o);
        CHECK(fc_state_hash(cA) == fc_state_hash(cB), "identical input -> identical hash");
        fc_set_rc(cA, &rc_mid);
        fc_set_rc(cB, &rc_changed);
        fc_sensors s1 = make_sensors(1u, 0.0f, 0.0f, 0.0f);
        fc_step(cA, &s1, &o);
        fc_step(cB, &s1, &o);
        CHECK(fc_state_hash(cA) != fc_state_hash(cB), "different input -> different hash");
    }
    if (cA) fc_destroy(cA);
    if (cB) fc_destroy(cB);

    /* MSP-трафик не меняет хеш (проверка на одинаковом тике). */
    fc_ctx* c1 = fc_create(&cfg, NULL);
    fc_ctx* c2 = fc_create(&cfg, NULL);
    if (c1 && c2) {
        fc_rc_input rc0 = make_rc(1500u, 1500u, 1500u, 1500u, 1000u);
        fc_set_rc(c1, &rc0);
        fc_set_rc(c2, &rc0);
        fc_sensors sx = make_sensors(0u, 0.0f, 0.0f, 0.0f);
        fc_outputs ox;
        for (int k = 0; k < 50; k++) {
            uint8_t msp[16];
            memset(msp, k, sizeof(msp));
            (void)fc_msp_rx(c2, msp, sizeof(msp));
            fc_sensors sk = make_sensors((uint64_t)k, 0.0f, 0.0f, 0.0f);
            fc_step(c1, &sk, &ox);
            fc_step(c2, &sk, &ox);
        }
        (void)sx;
        CHECK(fc_state_hash(c1) == fc_state_hash(c2), "MSP traffic excluded from state hash");
        CHECK(fc_msp_tx_pending(c1) == 0u, "msp_tx_pending stub 0");
        fc_msp_disconnect(c2);
        CHECK(fc_state_hash(c1) == fc_state_hash(c2), "msp_disconnect does not affect hash");
    }
    if (c1) fc_destroy(c1);
    if (c2) fc_destroy(c2);

    fc_destroy(a);
    fc_destroy(b);
}

static void test_tick_resync(void) {
    fc_config cfg = make_cfg();
    fc_ctx* c = fc_create(&cfg, NULL);
    CHECK(c != NULL, "resync create");
    if (!c) return;
    fc_outputs out;
    run_fixed(c, 0u, 1600u, 1500u, 1500u, 1500u, 2000u, 0.0f, 0.0f, 0.0f, 100u, &out);
    CHECK(out.flight_mode == (uint8_t)FC_FLIGHT_MODE_ARMED, "resync test armed");
    /* Прыжок тика -> безопасный DISARM. */
    fc_sensors s = make_sensors(99999u, 0.0f, 0.0f, 0.0f);
    fc_step(c, &s, &out);
    CHECK(out.flight_mode == (uint8_t)FC_FLIGHT_MODE_DISARMED, "tick jump -> safe disarm");
    for (int i = 0; i < 4; i++) {
        CHECK(out.motor_cmd[i] == 0.0f, "tick jump motors 0");
    }
    fc_destroy(c);
}

static int osd_font_pixels_valid(const uint8_t* font, size_t len) {
    for (size_t i = 0; i < len; i++) {
        uint8_t b = font[i];
        for (int s = 0; s < 8; s += 2) {
            uint8_t code = (uint8_t)((b >> s) & 3u);
            if (code != 0u && code != 1u && code != 2u) return 0;
        }
    }
    return 1;
}

static int osd_glyph_has_code(const uint8_t* glyph, size_t len, uint8_t want) {
    for (size_t i = 0; i < len; i++) {
        uint8_t b = glyph[i];
        for (int s = 0; s < 8; s += 2) {
            if (((b >> s) & 3u) == want) return 1;
        }
    }
    return 0;
}

static int osd_glyph_all_code(const uint8_t* glyph, size_t len, uint8_t want) {
    for (size_t i = 0; i < len; i++) {
        uint8_t b = glyph[i];
        for (int s = 0; s < 8; s += 2) {
            if (((b >> s) & 3u) != want) return 0;
        }
    }
    return 1;
}

static void test_osd_bb_msp(void) {
    fc_config cfg = make_cfg();
    cfg.osd.mode = (uint8_t)FC_OSD_MODE_NONE;
    fc_ctx* cn = fc_create(&cfg, NULL);
    CHECK(cn != NULL, "osd none create");
    if (cn) {
        CHECK(fc_osd_get(cn) == NULL, "osd_get NULL when NONE");
        size_t fsz = 123u;
        CHECK(fc_osd_font(cn, &fsz) == NULL && fsz == 0u, "osd_font NULL when NONE");
        fc_outputs o;
        fc_rc_input rc = make_rc(1500u, 1500u, 1500u, 1500u, 1000u);
        fc_set_rc(cn, &rc);
        fc_sensors s = make_sensors(0u, 0.0f, 0.0f, 0.0f);
        fc_step(cn, &s, &o);
        CHECK(o.osd == NULL, "outputs.osd NULL when NONE");
        fc_destroy(cn);
    }

    cfg = make_cfg();
    cfg.osd.mode = (uint8_t)FC_OSD_MODE_MAX7456;
    fc_ctx* ce = fc_create(&cfg, NULL);
    CHECK(ce != NULL, "osd enabled create");
    if (ce) {
        const fc_osd_frame* fr = fc_osd_get(ce);
        CHECK(fr != NULL, "osd_get non-NULL when enabled");
        if (fr) {
            CHECK(fr->cols == FC_OSD_COLS && fr->rows == FC_OSD_ROWS, "osd cols/rows");
            CHECK((fr->flags & FC_OSD_FLAG_PAL) != 0u, "osd PAL flag");
        }
        size_t fsz = 0u;
        const uint8_t* font = fc_osd_font(ce, &fsz);
        CHECK(font != NULL && fsz == (size_t)FC_OSD_FONT_BYTES, "osd_font size 13824");
        CHECK(font != NULL && osd_glyph_has_code(font, fsz, 2u),
              "osd_font builtin has white strokes (code 2)");
        CHECK(font != NULL && osd_glyph_all_code(font + (size_t)' ' * FC_OSD_GLYPH_BYTES,
                                                 FC_OSD_GLYPH_BYTES, 1u),
              "osd_font space glyph fully transparent (code 1)");
        CHECK(font != NULL &&
              osd_glyph_has_code(font + (size_t)'0' * FC_OSD_GLYPH_BYTES, FC_OSD_GLYPH_BYTES, 2u) &&
              osd_glyph_has_code(font + (size_t)'9' * FC_OSD_GLYPH_BYTES, FC_OSD_GLYPH_BYTES, 2u) &&
              osd_glyph_has_code(font + (size_t)'A' * FC_OSD_GLYPH_BYTES, FC_OSD_GLYPH_BYTES, 2u) &&
              osd_glyph_has_code(font + (size_t)'z' * FC_OSD_GLYPH_BYTES, FC_OSD_GLYPH_BYTES, 2u) &&
              osd_glyph_has_code(font + 0x01u * FC_OSD_GLYPH_BYTES, FC_OSD_GLYPH_BYTES, 2u),
              "osd_font ASCII/digit/letter/OSD glyphs have white strokes (code 2)");
        CHECK(font != NULL && osd_font_pixels_valid(font, fsz),
              "osd_font MAX7456 pixel codes 0/1/2 only (no 3)");
        CHECK(font != NULL &&
              osd_glyph_has_code(font, fsz, 1u) &&
              osd_glyph_has_code(font, fsz, 0u) &&
              osd_glyph_has_code(font, fsz, 2u),
              "osd_font has transparent (1), outline (0) and white (2) pixels");
        CHECK(font != NULL &&
              osd_glyph_has_code(font + (size_t)'A' * FC_OSD_GLYPH_BYTES, FC_OSD_GLYPH_BYTES, 2u) &&
              osd_glyph_has_code(font + (size_t)'A' * FC_OSD_GLYPH_BYTES, FC_OSD_GLYPH_BYTES, 0u) &&
              osd_glyph_has_code(font + (size_t)'A' * FC_OSD_GLYPH_BYTES, FC_OSD_GLYPH_BYTES, 1u) &&
              osd_glyph_has_code(font + (size_t)'0' * FC_OSD_GLYPH_BYTES, FC_OSD_GLYPH_BYTES, 2u) &&
              osd_glyph_has_code(font + (size_t)'0' * FC_OSD_GLYPH_BYTES, FC_OSD_GLYPH_BYTES, 0u) &&
              osd_glyph_has_code(font + (size_t)'0' * FC_OSD_GLYPH_BYTES, FC_OSD_GLYPH_BYTES, 1u),
              "osd_font 'A'/'0' glyphs contain white 2, outline 0, transparent 1");
        CHECK(font != NULL &&
              memcmp(font + (size_t)'0' * FC_OSD_GLYPH_BYTES,
                     font + (size_t)'1' * FC_OSD_GLYPH_BYTES, FC_OSD_GLYPH_BYTES) != 0,
              "osd_font glyphs distinct");
        uint8_t glyph[FC_OSD_GLYPH_BYTES];
        uint8_t glyph4[FC_OSD_GLYPH_BYTES];
        if (font) memcpy(glyph4, font + 4 * FC_OSD_GLYPH_BYTES, sizeof(glyph4));
        for (int i = 0; i < FC_OSD_GLYPH_BYTES; i++) glyph[i] = (uint8_t)(i * 3);
        CHECK(fc_osd_upload_glyph(ce, 5u, glyph) == 0, "osd_upload_glyph ok");
        CHECK(font != NULL && memcmp(font + 5 * FC_OSD_GLYPH_BYTES, glyph, FC_OSD_GLYPH_BYTES) == 0,
              "uploaded glyph stored");
        CHECK(font != NULL && memcmp(font + 4 * FC_OSD_GLYPH_BYTES, glyph4, FC_OSD_GLYPH_BYTES) == 0,
              "other glyph untouched");
        /* T-078: font_rev инкрементится на каждый upload; все 256 глифов
         * загружаются подряд без переполнений/потери размера шрифта. */
        CHECK(fr != NULL && fr->font_rev == 1u, "cleanroom upload: font_rev 1");
        CHECK(fc_osd_upload_glyph(ce, 5u, glyph) == 0, "osd_upload_glyph repeat ok");
        CHECK(fr != NULL && fr->font_rev == 2u, "cleanroom upload: font_rev 2");
        int all256_ok = 1;
        for (int a = 0; a < FC_OSD_GLYPH_COUNT; a++) {
            uint8_t g[FC_OSD_GLYPH_BYTES];
            for (int i = 0; i < FC_OSD_GLYPH_BYTES; i++) {
                g[i] = (uint8_t)((a * 11 + i * 5 + 1) & 0xFF);
            }
            if (fc_osd_upload_glyph(ce, (uint8_t)a, g) != 0) all256_ok = 0;
        }
        CHECK(all256_ok, "cleanroom upload: 256 glyphs accepted");
        CHECK(fr != NULL && fr->font_rev == 2u + 256u,
              "cleanroom upload: font_rev incremented 256 times");
        uint8_t g_chk[FC_OSD_GLYPH_BYTES];
        for (int i = 0; i < FC_OSD_GLYPH_BYTES; i++) {
            g_chk[i] = (uint8_t)((255 * 11 + i * 5 + 1) & 0xFF);
        }
        CHECK(font != NULL &&
              memcmp(font + 255 * FC_OSD_GLYPH_BYTES, g_chk, FC_OSD_GLYPH_BYTES) == 0,
              "cleanroom upload: glyph 0xFF stored");
        size_t fsz_after = 0u;
        CHECK(fc_osd_font(ce, &fsz_after) == font &&
              fsz_after == (size_t)FC_OSD_FONT_BYTES,
              "cleanroom upload: font pointer/size unchanged");
        fc_destroy(ce);
    }

    /* MSP_DP в cleanroom: консистентная пустая канва 0x20/attr 0, флаги,
     * переключение MAX7456 <-> MSP_DP через fc_reset; шрифт сохраняется. */
    {
        fc_config cfg_dp = make_cfg();
        cfg_dp.osd.mode = (uint8_t)FC_OSD_MODE_MSP_DP;
        fc_ctx* cdp = fc_create(&cfg_dp, NULL);
        CHECK(cdp != NULL, "cleanroom msp dp create");
        if (cdp) {
            const fc_osd_frame* fr = fc_osd_get(cdp);
            CHECK(fr != NULL && fr->mode == (uint8_t)FC_OSD_MODE_MSP_DP &&
                  fr->cols == FC_OSD_COLS && fr->rows == FC_OSD_ROWS &&
                  (fr->flags & FC_OSD_FLAG_PAL) != 0u, "cleanroom msp dp frame metadata");
            int blank = (fr != NULL);
            if (fr) {
                for (int y = 0; y < FC_OSD_ROWS; y++)
                    for (int x = 0; x < FC_OSD_COLS; x++)
                        if (fr->ch[y][x] != 0x20u || fr->attr[y][x] != 0u) blank = 0;
            }
            CHECK(blank, "cleanroom msp dp blank canvas (0x20/attr 0)");
            size_t fsz = 0u;
            const uint8_t* font = fc_osd_font(cdp, &fsz);
            CHECK(font != NULL && fsz == FC_OSD_FONT_BYTES &&
                  osd_glyph_has_code(font, fsz, 2u) && osd_font_pixels_valid(font, fsz),
                  "cleanroom msp dp font valid");
            uint64_t t = 0u;
            fc_outputs o;
            memset(&o, 0, sizeof(o));
            fc_rc_input rc = make_rc(1500u, 1500u, 1500u, 1500u, 1000u);
            fc_set_rc(cdp, &rc);
            fc_sensors s = make_sensors(t++, 0.0f, 0.0f, 0.0f);
            fc_step(cdp, &s, &o);
            CHECK(o.osd != NULL && o.osd->mode == (uint8_t)FC_OSD_MODE_MSP_DP,
                  "cleanroom msp dp out.osd");
            const uint32_t seq0 = o.osd_seq;
            for (uint32_t i = 0; i < 4005u; i++) {
                s = make_sensors(t++, 0.0f, 0.0f, 0.0f);
                fc_step(cdp, &s, &o);
            }
            CHECK(o.osd_seq > seq0, "cleanroom msp dp blink seq");
            fc_config cfg_max = make_cfg();
            cfg_max.osd.mode = (uint8_t)FC_OSD_MODE_MAX7456;
            fc_reset(cdp, &cfg_max);
            fr = fc_osd_get(cdp);
            CHECK(fr != NULL && fr->mode == (uint8_t)FC_OSD_MODE_MAX7456 &&
                  fr->ch[0][0] == 0x20u, "cleanroom reset MSP_DP -> MAX7456");
            fc_reset(cdp, &cfg_dp);
            fr = fc_osd_get(cdp);
            CHECK(fr != NULL && fr->mode == (uint8_t)FC_OSD_MODE_MSP_DP &&
                  fr->ch[0][0] == 0x20u, "cleanroom reset MAX7456 -> MSP_DP");
            fc_destroy(cdp);
        }
    }

    /* Загрузка глифа (путь Configurator/MSP) не должна влиять на fc_state_hash. */
    {
        fc_config cfg_h = make_cfg();
        fc_ctx* h1 = fc_create(&cfg_h, NULL);
        fc_ctx* h2 = fc_create(&cfg_h, NULL);
        CHECK(h1 && h2, "glyph hash create");
        if (h1 && h2) {
            uint8_t g2[FC_OSD_GLYPH_BYTES];
            memset(g2, 0x5A, sizeof(g2));
            CHECK(fc_state_hash(h1) == fc_state_hash(h2), "glyph hash equal initially");
            CHECK(fc_osd_upload_glyph(h1, 3u, g2) == 0, "glyph hash upload ok");
            CHECK(fc_state_hash(h1) == fc_state_hash(h2),
                  "glyph upload (font_rev) excluded from fc_state_hash");
        }
        if (h1) fc_destroy(h1);
        if (h2) fc_destroy(h2);
    }

    /* Blackbox/MSP заглушки. */
    fc_config cfg_bb = make_cfg();
    fc_ctx* c = fc_create(&cfg_bb, NULL);
    CHECK(c != NULL, "bb/msp create");
    if (c) {
        uint8_t buf[16];
        CHECK(fc_blackbox_read(c, buf, sizeof(buf)) == 0u, "blackbox_read stub 0");
        CHECK(fc_blackbox_seek(c, 100u) == 0, "blackbox_seek ok");
        CHECK(fc_blackbox_size(c) == 0u, "blackbox_size 0");
        CHECK(fc_blackbox_capacity(c) == 16384u * 1024u, "blackbox_capacity from cfg");
        CHECK(fc_blackbox_flash_offset(c) == 0u, "blackbox_flash_offset 0");
        fc_blackbox_erase(c);
        CHECK(fc_msp_rx(c, buf, sizeof(buf)) == 0u, "msp_rx stub 0");
        CHECK(fc_msp_poll(c, buf, sizeof(buf)) == 0u, "msp_poll stub 0");
        fc_destroy(c);
    }
}

static int osd_row_has(const fc_osd_frame *f, int row, const char *needle) {
    char tmp[FC_OSD_COLS + 1];
    if (!f || row < 0 || row >= FC_OSD_ROWS)
        return 0;
    memcpy(tmp, f->ch[row], FC_OSD_COLS);
    tmp[FC_OSD_COLS] = '\0';
    return strstr(tmp, needle) != NULL;
}

static uint32_t osd_nonblank(const fc_osd_frame *f) {
    uint32_t n = 0u;
    if (!f)
        return 0u;
    for (int y = 0; y < FC_OSD_ROWS; y++)
        for (int x = 0; x < FC_OSD_COLS; x++)
            if (f->ch[y][x] != 0x20u && f->ch[y][x] != 0u)
                n++;
    return n;
}

static int osd_chars_valid(const fc_osd_frame *f) {
    if (!f)
        return 0;
    for (int y = 0; y < FC_OSD_ROWS; y++)
        for (int x = 0; x < FC_OSD_COLS; x++) {
            uint8_t ch = f->ch[y][x];
            if (ch != 0x20u && (ch < 0x21u || ch > 0x7Eu))
                return 0;
            if (f->attr[y][x] != 0u)
                return 0;
        }
    return 1;
}

/* Рендерер OSD draw'ит 80% safe area SD: cols 3..26, rows 2..13. */
static int osd_in_safe_area(const fc_osd_frame *f) {
    if (!f)
        return 0;
    for (int y = 0; y < FC_OSD_ROWS; y++)
        for (int x = 0; x < FC_OSD_COLS; x++)
            if (f->ch[y][x] != 0x20u && f->ch[y][x] != 0u) {
                if (y < 2 || y > 13 || x < 3 || x > 26)
                    return 0;
            }
    return 1;
}

/* T-086 (HR-001-03): clean-room OSD реально заполняет кадр читаемой
 * телеметрией (armed, газ, режим, время, батарея, темпы), детерминирован;
 * весь контент — внутри safe area рендерера (cols 3..26, rows 2..13). */
static void test_osd_content(void) {
    fc_config cfg = make_cfg();
    cfg.osd.mode = (uint8_t)FC_OSD_MODE_MAX7456;
    fc_ctx *c = fc_create(&cfg, NULL);
    CHECK(c != NULL, "osd content create");
    if (!c)
        return;
    const fc_osd_frame *fr = fc_osd_get(c);
    CHECK(fr != NULL, "osd content frame");
    CHECK(fr != NULL && osd_nonblank(fr) == 0u, "osd canvas blank before first step");

    fc_rc_input rc = make_rc(1000u, 1500u, 1500u, 1500u, 1000u);
    fc_set_rc(c, &rc);
    fc_sensors s = make_sensors(0u, 0.0f, 0.0f, 0.0f);
    fc_outputs o;
    memset(&o, 0, sizeof(o));
    fc_step(c, &s, &o);
    CHECK(o.osd == fr && fr != NULL, "osd content out->osd");
    CHECK(fr != NULL && osd_nonblank(fr) > 20u, "osd content drawn after first step");
    CHECK(fr != NULL && osd_row_has(fr, 2, "DISARMED"), "osd row2 DISARMED");
    CHECK(fr != NULL && osd_row_has(fr, 2, "ACRO"), "osd row2 mode ACRO");
    CHECK(fr != NULL && osd_row_has(fr, 3, "BAT 22.2V 5.0A"), "osd row3 BAT 22.2V 5.0A");
    CHECK(fr != NULL && osd_row_has(fr, 4, "THR 0%"), "osd row4 THR 0%");
    CHECK(fr != NULL && osd_row_has(fr, 5, "TIME 00:00"), "osd row5 TIME 00:00");
    CHECK(fr != NULL && osd_row_has(fr, 6, "R:0 P:0 Y:0"), "osd row6 rates 0");
    CHECK(fr != NULL && osd_chars_valid(fr), "osd chars printable ASCII, attr 0");
    CHECK(fr != NULL && osd_in_safe_area(fr), "osd content inside 80% safe area");
    CHECK(fr != NULL && o.osd_seq > 0u, "osd seq advances on first draw");

    uint32_t seq0 = o.osd_seq;
    uint64_t t = 1u;
    rc = make_rc(1500u, 1500u, 1500u, 1500u, 2000u);
    fc_set_rc(c, &rc);
    for (; t <= 666u; t++) {
        s = make_sensors(t, MT_DEG_TO_RAD * 100.0f, -MT_DEG_TO_RAD * 45.0f, 0.0f);
        fc_step(c, &s, &o);
    }
    CHECK(fr != NULL && osd_row_has(fr, 2, "ARMED"), "osd row2 ARMED after arm");
    CHECK(fr != NULL && osd_row_has(fr, 4, "THR 50%"), "osd row4 THR 50%");
    CHECK(fr != NULL && osd_row_has(fr, 6, "R:100 P:-45 Y:0"), "osd row6 rates deg/s");
    CHECK(fr != NULL && osd_in_safe_area(fr), "osd armed content in safe area");
    CHECK(o.osd_seq > seq0, "osd seq advances when content changes");

    for (; t <= 9000u; t++) {
        s = make_sensors(t, 0.0f, 0.0f, 0.0f);
        fc_step(c, &s, &o);
    }
    CHECK(fr != NULL && osd_row_has(fr, 5, "TIME 00:01"), "osd row5 TIME 00:01 at 1 s");
    uint32_t seq1 = o.osd_seq;

    /* Детерминизм: второй контекст с тем же потоком даёт тот же кадр/seq. */
    fc_ctx *c2 = fc_create(&cfg, NULL);
    CHECK(c2 != NULL, "osd content create 2");
    if (c2) {
        fc_outputs o2;
        memset(&o2, 0, sizeof(o2));
        rc = make_rc(1000u, 1500u, 1500u, 1500u, 1000u);
        fc_set_rc(c2, &rc);
        s = make_sensors(0u, 0.0f, 0.0f, 0.0f);
        fc_step(c2, &s, &o2);
        rc = make_rc(1500u, 1500u, 1500u, 1500u, 2000u);
        fc_set_rc(c2, &rc);
        for (t = 1u; t <= 9000u; t++) {
            if (t <= 666u)
                s = make_sensors(t, MT_DEG_TO_RAD * 100.0f, -MT_DEG_TO_RAD * 45.0f, 0.0f);
            else
                s = make_sensors(t, 0.0f, 0.0f, 0.0f);
            fc_step(c2, &s, &o2);
        }
        const fc_osd_frame *fr2 = fc_osd_get(c2);
        CHECK(fr2 != NULL && fr2->seq == fr->seq && o2.osd_seq == seq1, "osd deterministic seq");
        CHECK(fr2 != NULL && memcmp(fr2->ch, fr->ch, sizeof(fr2->ch)) == 0 &&
                  memcmp(fr2->attr, fr->attr, sizeof(fr2->attr)) == 0,
              "osd deterministic canvas");
        fc_destroy(c2);
    }

    /* MSP_DP в cleanroom также получает читаемую канву (та же телеметрия). */
    {
        fc_config cfg_dp = make_cfg();
        cfg_dp.osd.mode = (uint8_t)FC_OSD_MODE_MSP_DP;
        fc_ctx *cdp = fc_create(&cfg_dp, NULL);
        CHECK(cdp != NULL, "osd msp dp content create");
        if (cdp) {
            const fc_osd_frame *fdp = fc_osd_get(cdp);
            CHECK(fdp != NULL && osd_nonblank(fdp) == 0u, "osd msp dp blank before step");
            rc = make_rc(1000u, 1500u, 1500u, 1500u, 1000u);
            fc_set_rc(cdp, &rc);
            s = make_sensors(0u, 0.0f, 0.0f, 0.0f);
            fc_outputs od;
            memset(&od, 0, sizeof(od));
            fc_step(cdp, &s, &od);
            fdp = fc_osd_get(cdp);
            CHECK(fdp != NULL && osd_nonblank(fdp) > 20u && osd_row_has(fdp, 2, "DISARMED"),
                  "osd msp dp content after step");
            CHECK(fdp != NULL && osd_in_safe_area(fdp), "osd msp dp content in safe area");
            fc_destroy(cdp);
        }
    }
    fc_destroy(c);
}

static void test_loop_rates(void) {
    const uint16_t rates[3] = { 2000u, 4000u, 8000u };
    for (int r = 0; r < 3; r++) {
        fc_config cfg = make_cfg();
        cfg.loop_rate_hz = rates[r];
        cfg.profile = (r == 0) ? (uint8_t)FC_PROFILE_LOW
                               : (r == 1 ? (uint8_t)FC_PROFILE_MEDIUM
                                         : (uint8_t)FC_PROFILE_HIGH);
        cfg.imu.odr_hz = rates[r];
        fc_ctx* c = fc_create(&cfg, NULL);
        CHECK(c != NULL, "loop rate create");
        if (!c) continue;
        fc_outputs out;
        run_fixed(c, 0u, 1600u, 1800u, 1500u, 1500u, 2000u, 0.0f, 0.0f, 0.0f, 2000u, &out);
        CHECK(out.flight_mode == (uint8_t)FC_FLIGHT_MODE_ARMED, "loop rate armed");
        CHECK(out.loop_rate_hz == (uint8_t)(rates[r] / 1000u), "loop_rate_hz kHz");
        fc_stats stats;
        fc_get_stats(c, &stats);
        CHECK(stats.loop_rate_hz == rates[r], "stats.loop_rate_hz Hz");
        int finite = 1;
        for (int i = 0; i < 4; i++) if (!mt_is_finite(out.motor_cmd[i])) finite = 0;
        CHECK(finite, "loop rate finite");
        CHECK(out.tick_us == (uint32_t)(1999u * 125u), "tick_us = tick*125");
        fc_destroy(c);
    }
}

static void test_nan_inputs(void) {
    fc_config cfg = make_cfg();
    fc_ctx* a = fc_create(&cfg, NULL);
    fc_ctx* b = fc_create(&cfg, NULL);
    CHECK(a && b, "nan inputs create");
    if (!a || !b) {
        if (a) fc_destroy(a);
        if (b) fc_destroy(b);
        return;
    }
    fc_rc_input rc = make_rc(1600u, 1500u, 1500u, 1500u, 2000u);
    fc_set_rc(a, &rc);
    fc_set_rc(b, &rc);
    fc_outputs oa, ob;
    memset(&oa, 0, sizeof(oa));
    memset(&ob, 0, sizeof(ob));
    int finite = 1, armed_seen = 0;
    uint64_t tick = 0;
    /* 30 тиков с NaN/Inf в гироскопе, vbat, ibat. */
    for (int k = 0; k < 30; k++) {
        fc_sensors s = make_sensors(tick++, 0.0f, 0.0f, 0.0f);
        if (k % 3 == 0) {
            s.gyro_rad_s.x = MT_NAN;
            s.vbat_v = MT_NAN;
            s.ibat_a = MT_INF;
        } else if (k % 3 == 1) {
            s.gyro_rad_s.y = MT_INF;
            s.gyro_rad_s.z = -MT_INF;
            s.vbat_v = -MT_INF;
        } else {
            s.gyro_rad_s.x = MT_NAN;
            s.gyro_rad_s.y = MT_NAN;
            s.gyro_rad_s.z = MT_NAN;
            s.ibat_a = MT_NAN;
        }
        fc_step(a, &s, &oa);
        fc_step(b, &s, &ob);
        if (oa.flight_mode == (uint8_t)FC_FLIGHT_MODE_ARMED) armed_seen = 1;
        for (int i = 0; i < 4; i++) {
            if (!mt_is_finite(oa.motor_cmd[i]) || !mt_is_finite(oa.motor_rpm[i])) finite = 0;
        }
        if (!mt_is_finite(oa.vbat_v) || !mt_is_finite(oa.ibat_a)) finite = 0;
    }
    CHECK(finite, "NaN/Inf inputs -> finite outputs");
    CHECK(armed_seen, "NaN/Inf test armed");
    CHECK(outputs_numeric_equal(&oa, &ob), "NaN/Inf inputs deterministic outputs");
    uint64_t ha = fc_state_hash(a);
    uint64_t hb = fc_state_hash(b);
    CHECK(ha == hb && ha != 0u, "NaN/Inf inputs -> equal hashes (no NaN in state)");

    /* После нормальных датчиков выходы восстанавливаются и конечны. */
    for (int k = 0; k < 400; k++) {
        fc_sensors s = make_sensors(tick++, 0.0f, 0.0f, 0.0f);
        fc_step(a, &s, &oa);
        fc_step(b, &s, &ob);
        for (int i = 0; i < 4; i++) {
            if (!mt_is_finite(oa.motor_cmd[i])) finite = 0;
        }
    }
    CHECK(finite, "normal sensors after NaN inputs -> finite");
    CHECK(outputs_numeric_equal(&oa, &ob), "post-NaN outputs deterministic");
    float avg = 0.0f;
    for (int i = 0; i < 4; i++) avg += oa.motor_cmd[i];
    CHECK(avg > 0.1f, "motors recover after NaN inputs");
    CHECK(fc_state_hash(a) == fc_state_hash(b), "post-NaN equal hashes");
    fc_destroy(a);
    fc_destroy(b);
}

static void test_imu_semantics(void) {
    /* T-126: общий контракт-тест (IDEAL+INTERNAL — чистый сенсор; реалистичный
     * профиль — шум и калибровка на ARM). Тело в tests/unit/imu_semantics.h. */
    imu_semantics_run("cleanroom", &checks, &fails, 1);
}

static void test_imu_internal_determinism(void) {
    fc_config cfg = make_cfg();
    /* T-126: шум включается только для реалистичного профиля; IDEAL теперь
     * отключает модель (как в Betaflight), поэтому задаём модель явно. */
    cfg.gyro_model = (uint8_t)FC_GYRO_ICM42688P;
    cfg.imu_mode = (uint8_t)FC_IMU_INTERNAL;
    cfg.imu.gyro_arw_dps_sqrthz = 0.0028f;
    cfg.imu.gyro_bias_instability_dps = 0.01f;
    cfg.imu.gyro_bias_tau_s = 300.0f;
    cfg.imu.gyro_bias0_dps = 0.05f;
    cfg.vib.broadband_dps = 0.15f;
    fc_ctx* a = fc_create(&cfg, NULL);
    fc_ctx* b = fc_create(&cfg, NULL);
    CHECK(a && b, "imu internal create");
    if (a && b) {
        fc_outputs oa, ob;
        uint64_t ta = 0, tb = 0;
        int finite = 1;
        for (int k = 0; k < 2000; k++) {
            fc_rc_input rc = make_rc(1500u, 1500u, 1500u, 1500u, 2000u);
            fc_set_rc(a, &rc);
            fc_set_rc(b, &rc);
            fc_sensors s = make_sensors((uint64_t)k, 0.0f, 0.0f, 0.0f);
            fc_step(a, &s, &oa);
            fc_step(b, &s, &ob);
            for (int i = 0; i < 4; i++) if (!mt_is_finite(oa.motor_cmd[i])) finite = 0;
            ta = fc_state_hash(a);
            tb = fc_state_hash(b);
        }
        CHECK(finite, "imu internal finite");
        CHECK(ta == tb, "imu internal deterministic");
        CHECK(ta != 0u, "imu internal hash nonzero");
    }
    if (a) fc_destroy(a);
    if (b) fc_destroy(b);
}

static void test_benchmark(void) {
    const int N = 1000000;
    fc_config cfg = make_cfg();
    fc_ctx* c = fc_create(&cfg, NULL);
    CHECK(c != NULL, "bench create");
    if (!c) return;
    fc_rc_input rc = make_rc(1500u, 1600u, 1500u, 1500u, 2000u);
    fc_set_rc(c, &rc);
    fc_outputs out;
    memset(&out, 0, sizeof(out));
    fc_sensors s = make_sensors(0u, 0.0f, 0.0f, 0.0f);
    uint64_t tick = 0;
    for (int k = 0; k < 2000; k++) {
        s.tick = tick++;
        fc_step(c, &s, &out);
    }
    clock_t t0 = clock();
    for (int k = 0; k < N; k++) {
        s.tick = tick++;
        fc_step(c, &s, &out);
    }
    clock_t t1 = clock();
    double sec = (double)(t1 - t0) / (double)CLOCKS_PER_SEC;
    double us = sec * 1.0e6 / (double)N;
    printf("BENCH fc_step (8k, armed, pid): N=%d ticks in %.4f s -> %.3f us/tick\n", N, sec, us);
    {
        const char* emu = getenv("MT_EMULATED");
        if (emu && emu[0] != '\0' && emu[0] != '0') {
            printf("  fc_step budget check skipped under emulation (MT_EMULATED)\n");
        } else {
            CHECK(us <= 60.0, "fc_step budget <= 60 us/tick");
        }
    }
    int finite = 1;
    for (int i = 0; i < 4; i++) if (!mt_is_finite(out.motor_cmd[i])) finite = 0;
    CHECK(finite, "bench output finite");

    /* Профиль 4k/2k: тот же замер для полноты отчёта. */
    const uint16_t rates[2] = { 4000u, 2000u };
    for (int r = 0; r < 2; r++) {
        fc_config cf = make_cfg();
        cf.loop_rate_hz = rates[r];
        cf.profile = (r == 0) ? (uint8_t)FC_PROFILE_MEDIUM : (uint8_t)FC_PROFILE_LOW;
        fc_ctx* cc = fc_create(&cf, NULL);
        if (!cc) continue;
        fc_set_rc(cc, &rc);
        uint64_t tk = 0;
        for (int k = 0; k < 2000; k++) {
            s.tick = tk++;
            fc_step(cc, &s, &out);
        }
        clock_t a0 = clock();
        for (int k = 0; k < N; k++) {
            s.tick = tk++;
            fc_step(cc, &s, &out);
        }
        clock_t a1 = clock();
        double sec2 = (double)(a1 - a0) / (double)CLOCKS_PER_SEC;
        double us2 = sec2 * 1.0e6 / (double)N;
        printf("BENCH fc_step (%u Hz, armed, pid): N=%d ticks -> %.3f us/tick\n",
               (unsigned)rates[r], N, us2);
        {
            const char* emu = getenv("MT_EMULATED");
            if (emu && emu[0] != '\0' && emu[0] != '0') {
                printf("  fc_step budget check skipped under emulation (MT_EMULATED)\n");
            } else {
                CHECK(us2 <= 60.0, "fc_step budget <= 60 us/tick (lower rate)");
            }
        }
        fc_destroy(cc);
    }
    fc_destroy(c);
}

#endif /* MT_FC_SITL_CLEANROOM */

int main(void) {
    mt_fp_env_init();
    printf("== fc_sitl tests ==\n");
    test_common();
#ifdef MT_FC_SITL_CLEANROOM
    printf("-- cleanroom backend --\n");
    test_validate_config();
    test_tune_params();
    test_allocator();
    test_alloc_missing_free();
    test_arm_disarm();
    test_rate_setpoint_sign();
    test_mixer_independence();
    test_throttle_response();
    test_integrator_limit();
    test_determinism();
    test_tick_resync();
    test_osd_bb_msp();
    test_osd_content();
    test_loop_rates();
    test_nan_inputs();
    test_imu_internal_determinism();
    test_imu_semantics();
    test_benchmark();
#else
    printf("-- stub backend (contract/lifecycle only) --\n");
#endif
    printf("== checks=%d fails=%d ==\n", checks, fails);
    if (fails == 0) printf("ALL TESTS PASSED\n");
    return fails ? 1 : 0;
}
