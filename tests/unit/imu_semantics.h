/* imu_semantics.h — T-126: единый контракт-тест семантики IMU для обеих сборок
 * fc_sitl (cleanroom и betaflight). Вызывается из тестового файла конкретного
 * бэкенда; использует только публичный C ABI (include/mt_api/fc_sitl.h).
 *
 * Проверки:
 *  - IDEAL + INTERNAL: чилый сенсор без шума и смещения, выход не зависит от
 *    master_seed (10 с на земле и в воздухе);
 *  - EXTERNAL: чистый сенсор, выход не зависит от master_seed;
 *  - ICM42688P + INTERNAL: реалистичный шум активен (выход зависит от seed) и
 *    калибровка нуля на ARM (~500 мс) убирает turn-on bias.
 *
 * Тест не меняет production-состояние: каждый прогон создаёт отдельный fc_ctx.
 */
#ifndef MT_TEST_IMU_SEMANTICS_H
#define MT_TEST_IMU_SEMANTICS_H

#include "mt_api/core_math.h"
#include "mt_api/fc_sitl.h"

#include <stdio.h>
#include <string.h>

#define IMU_SEM_TICKS        80000u /* 10 с на сетке 8 кГц */
#define IMU_SEM_BIAS_DPS    30.0f   /* заметный turn-on bias для проверки калибровки */

typedef struct {
    uint64_t fp;         /* FNV-1a от dshot[4] за весь прогон */
    uint64_t hash;       /* fc_state_hash в конце прогона */
    float spread_sum;    /* размах motor_cmd[4], усреднённый за последние 2 с */
    float jitter_sum;    /* |motor_cmd[0](k) - motor_cmd[0](k-1)| — след шума */
    uint32_t spread_n;
    int finite;
    int armed_last;
    uint32_t arming_flags_last;
} imu_sem_metrics;

static uint64_t imu_sem_fp(uint64_t fp, uint16_t v) {
    fp ^= (uint8_t)(v & 0xFFu);
    fp *= 1099511628211ULL;
    fp ^= (uint8_t)(v >> 8);
    fp *= 1099511628211ULL;
    return fp;
}

static fc_config imu_sem_cfg(uint8_t gyro_model, uint8_t imu_mode) {
    fc_config c;
    memset(&c, 0, sizeof(c));
    c.struct_size = (uint32_t)sizeof(c);
    c.abi_version = FC_SITL_ABI_VERSION;
    c.master_seed = 1u;
    c.profile = (uint8_t)FC_PROFILE_HIGH;
    c.gyro_model = gyro_model;
    c.imu_mode = imu_mode;
    c.loop_rate_hz = (uint16_t)FC_LOOP_8K;
    c.imu.odr_hz = 8000u;
    c.imu.gyro_fsr_dps = 2000.0f;
    c.imu.accel_fsr_g = 16.0f;
    c.imu.temperature_c = 25.0f;
    c.imu.gyro_bias0_dps = IMU_SEM_BIAS_DPS;
    c.imu.gyro_bias_instability_dps = 0.01f;
    c.imu.gyro_bias_tau_s = 300.0f;
    c.imu.gyro_arw_dps_sqrthz = 0.0028f;
    c.vib.broadband_dps = 0.15f;
    c.osd.mode = (uint8_t)FC_OSD_MODE_NONE;
    c.osd.cols = (uint8_t)FC_OSD_COLS;
    c.osd.rows = (uint8_t)FC_OSD_ROWS;
    c.osd.framerate_hz = 12u;
    c.msp.rx_ring = (uint16_t)FC_MSP_RX_RING_DEFAULT;
    c.msp.tx_ring = (uint16_t)FC_MSP_TX_RING_DEFAULT;
    c.rx.proto = (uint8_t)FC_RX_CRSF;
    c.rx.channel_count = 16u;
    c.board.cell_count = 6u;
    c.board.motor_pole_pairs = 7u;
    return c;
}

static void imu_sem_run(const fc_config* base, uint64_t seed, float gyro_z,
                        imu_sem_metrics* out) {
    fc_config cfg = *base;
    cfg.master_seed = seed;
    memset(out, 0, sizeof(*out));
    out->finite = 1;
    out->fp = 14695981039346656037ULL;

    fc_ctx* c = fc_create(&cfg, NULL);
    if (!c) {
        out->finite = 0;
        return;
    }

    fc_rc_input rc;
    memset(&rc, 0, sizeof(rc));
    for (int i = 0; i < 16; i++) rc.rc_us[i] = 1500u;
    rc.channel_count = 16u;

    fc_outputs o;
    memset(&o, 0, sizeof(o));
    float prev_m0 = 0.0f;
    for (uint32_t k = 0u; k < IMU_SEM_TICKS; k++) {
        /* Таймлайн как в mt_sim_fc_fill_rc_bf: boot/RX/калибровка BF до ARM;
         * ARM только при низком газе (иначе BF блокирует ARM проверкой THROTTLE). */
        rc.rc_us[2] = (k < 8600u) ? 1000u : 1200u;
        rc.rc_us[4] = (k < 8000u) ? 1000u : 2000u; /* 1.0 с: RX/калибровка BF завершены */
        fc_set_rc(c, &rc);

        fc_sensors s;
        memset(&s, 0, sizeof(s));
        s.tick = (mt_tick_t)k;
        s.gyro_rad_s.z = gyro_z;
        s.accel_m_s2.z = 9.80665f;
        s.vbat_v = 22.2f;
        s.ibat_a = 5.0f;
        s.valid_mask = FC_SENSOR_VALID_GYRO | FC_SENSOR_VALID_ACCEL |
                       FC_SENSOR_VALID_VBAT | FC_SENSOR_VALID_IBAT;
        fc_step(c, &s, &o);
        for (int i = 0; i < 4; i++) {
            out->fp = imu_sem_fp(out->fp, o.dshot[i]);
            if (!mt_is_finite(o.motor_cmd[i])) out->finite = 0;
        }
        if (k >= IMU_SEM_TICKS - 16000u) { /* последние 2 с: ARM+калибровка завершены */
            float mn = o.motor_cmd[0];
            float mx = o.motor_cmd[0];
            for (int i = 1; i < 4; i++) {
                if (o.motor_cmd[i] < mn) mn = o.motor_cmd[i];
                if (o.motor_cmd[i] > mx) mx = o.motor_cmd[i];
            }
            out->spread_sum += (mx - mn);
            out->jitter_sum += (o.motor_cmd[0] - prev_m0 >= 0.0f)
                                   ? (o.motor_cmd[0] - prev_m0)
                                   : (prev_m0 - o.motor_cmd[0]);
            out->spread_n++;
        }
        prev_m0 = o.motor_cmd[0];
        out->armed_last = (o.status_flags & FC_STATUS_ARMED) ? 1 : 0;
        out->arming_flags_last = o.arming_flags;
    }
    out->hash = fc_state_hash(c);
    fc_destroy(c);
}

/* Тело теста. `label` — имя сборки для диагностики; счётчики проверок/падений
 * увеличиваются на переданные указатели (интеграция в CHECK-систему файла).
 * `check_calib`=1 для cleanroom (здесь реализована новая калибровка и доступен
 * плотный float-выход); 0 для betaflight (выход квантуется в 1 мкс ШИМ и
 * синтетический 30 dps bias блокирует ARM проверкой small_angle). */
static void imu_semantics_run(const char* label, int* checks, int* fails, int check_calib) {
#define IMU_SEM_CHECK(cond, msg)                                                 \
    do {                                                                         \
        (*checks)++;                                                             \
        if (!(cond)) {                                                           \
            printf("FAIL: imu_semantics[%s]: %s\n", label, msg);                 \
            (*fails)++;                                                          \
        }                                                                        \
    } while (0)

    printf("-- imu_semantics[%s] --\n", label);
    float ideal_jitter = 0.0f;
    {
        const fc_config ideal = imu_sem_cfg((uint8_t)FC_GYRO_IDEAL, (uint8_t)FC_IMU_INTERNAL);
        imu_sem_metrics g1, g2, air1, air2;
        /* 10 с на земле (чистый нуль) и в воздухе (постоянный гиро-сигнал). */
        imu_sem_run(&ideal, 1u, 0.0f, &g1);
        imu_sem_run(&ideal, 2u, 0.0f, &g2);
        imu_sem_run(&ideal, 1u, 0.2f, &air1);
        imu_sem_run(&ideal, 2u, 0.2f, &air2);
        IMU_SEM_CHECK(g1.finite && g2.finite && air1.finite && air2.finite,
                      "IDEAL+INTERNAL: finite outputs");
        IMU_SEM_CHECK(g1.fp == g2.fp, "IDEAL+INTERNAL ground: no seed-dependent noise");
        IMU_SEM_CHECK(air1.fp == air2.fp, "IDEAL+INTERNAL air: no seed-dependent noise");
        IMU_SEM_CHECK(air1.fp != g1.fp, "IDEAL+INTERNAL: clean gyro input reaches control");
        ideal_jitter = g1.jitter_sum;
        IMU_SEM_CHECK(g1.armed_last && g2.armed_last && air1.armed_last,
                      "IDEAL+INTERNAL: FC armed");
        IMU_SEM_CHECK(g1.spread_n > 0u && (g1.spread_sum / (float)g1.spread_n) < 0.05f,
                      "IDEAL+INTERNAL: no injected turn-on bias");
    }
    {
        const fc_config ext = imu_sem_cfg((uint8_t)FC_GYRO_IDEAL, (uint8_t)FC_IMU_EXTERNAL);
        imu_sem_metrics e1, e2;
        imu_sem_run(&ext, 1u, 0.0f, &e1);
        imu_sem_run(&ext, 2u, 0.0f, &e2);
        IMU_SEM_CHECK(e1.fp == e2.fp, "EXTERNAL clean sensor: no seed-dependent noise");
    }
    {
        const fc_config real =
            imu_sem_cfg((uint8_t)FC_GYRO_ICM42688P, (uint8_t)FC_IMU_INTERNAL);
        imu_sem_metrics r1, r2;
        imu_sem_run(&real, 1u, 0.0f, &r1);
        imu_sem_run(&real, 2u, 0.0f, &r2);
        IMU_SEM_CHECK(r1.finite && r2.finite, "ICM+INTERNAL: finite outputs");
        if (check_calib) {
            IMU_SEM_CHECK(r1.fp != r2.fp, "ICM+INTERNAL: RNG noise affects outputs");
            IMU_SEM_CHECK(r1.armed_last && r2.armed_last, "ICM+INTERNAL: FC armed");
            IMU_SEM_CHECK(r1.jitter_sum > ideal_jitter,
                          "ICM+INTERNAL: gyro noise visible in motor output");
            IMU_SEM_CHECK(r1.spread_n > 0u && (r1.spread_sum / (float)r1.spread_n) < 0.05f,
                          "ICM+INTERNAL: ARM calibration removes turn-on bias");
        } else {
            /* BF квантует выход в 1 мкс ШИМ, поэтому сравниваем состояние
             * модели IMU (hash), а не только целочисленный DShot. */
            IMU_SEM_CHECK(r1.hash != r2.hash, "ICM+INTERNAL: RNG state seed-dependent");
        }
    }
#undef IMU_SEM_CHECK
}

#endif /* MT_TEST_IMU_SEMANTICS_H */
