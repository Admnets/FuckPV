/* SPDX-License-Identifier: MIT */
/* test_fc_sitl_bf_vspi.c — тесты vSPI и регистровых моделей ICM42688P/BMI270
 * desktop-бэкенда Betaflight 4.5.1 (MT_FC_BACKEND=betaflight, T-011).
 *
 * Проверяется:
 *  - detect/WHO_AM_I (0x47 ICM, 0x24 BMI) реальными драйверами Betaflight,
 *    отказ при неверном ID;
 *  - выбор модели по cfg.gyro_model (IDEAL -> ICM42688P, ICM42688P, BMI270);
 *  - запись/чтение регистров и burst-обмен через vSPI;
 *  - соответствие сырых counts поданным физическим gyro/accel (масштаб по
 *    FSR 2000 dps / 16 g, квантование, насыщение);
 *  - ODR/sample&hold из cfg->imu.odr_hz;
 *  - FC_IMU_INTERNAL: детерминированный шум (2 прогона -> одинаковый хеш),
 *    FC_GYRO_IDEAL — без шума;
 *  - калибровка маппинга FRD->BF sensor frame: покой accel (0,0,+g),
 *    знаки gyro x/y/z и attitude roll/pitch (ADR-024/imu_model §1.1);
 *  - отклик контура Betaflight на BMI270 (ARM, газ, ось roll);
 *  - детерминизм 2×2000 тиков для выбранной модели.
 */
#include "mt_api/fc_sitl.h"
#include "mt_api/core_math.h"
#include "bf_host.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Значения upstream-перечислителей Betaflight 4.5.1 (accgyro_mpu.h/accgyro.h/
 * acceleration.h), зафиксированы для проверки выбранного драйвера. */
#define BF_DETECTED_ICM_42688P_SPI 13
#define BF_DETECTED_BMI_270_SPI    15
#define BF_GYRO_HW_ICM42688P       15
#define BF_GYRO_HW_BMI270          17
#define BF_ACC_HW_ICM42688P        16
#define BF_ACC_HW_BMI270           18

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

static float g_near(float a, float b, float eps) {
    float d = a - b;
    if (d < 0.0f) d = -d;
    return d <= eps;
}

static fc_config make_cfg(uint8_t model, uint8_t imu_mode) {
    fc_config c;
    memset(&c, 0, sizeof(c));
    c.struct_size = (uint32_t)sizeof(c);
    c.abi_version = FC_SITL_ABI_VERSION;
    c.master_seed = 12345u;
    c.profile = (uint8_t)FC_PROFILE_HIGH;
    c.gyro_model = model;
    c.imu_mode = imu_mode;
    c.loop_rate_hz = (uint16_t)FC_LOOP_8K;
    c.imu.odr_hz = 8000u;
    c.imu.gyro_fsr_dps = 2000.0f;
    c.imu.accel_fsr_g = 16.0f;
    c.imu.temperature_c = 25.0f;
    c.osd.mode = (uint8_t)FC_OSD_MODE_NONE;
    c.osd.cols = (uint8_t)FC_OSD_COLS;
    c.osd.rows = (uint8_t)FC_OSD_ROWS;
    c.osd.framerate_hz = 12u;
    c.rx.proto = (uint8_t)FC_RX_CRSF;
    c.rx.channel_count = 16u;
    c.board.cell_count = 6u;
    c.board.motor_pole_pairs = 7u;
    c.board.gyro_spi_bus = 1u;
    c.board.flash_size_mb = 16u;
    return c;
}

static void board_identity_signs(fc_config* c) {
    for (int i = 0; i < 3; i++) {
        c->board.sensor_sign_gyro[i] = 1.0f;
        c->board.sensor_sign_acc[i] = 1.0f;
    }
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

static fc_sensors make_sensors(uint64_t tick, float gx, float gy, float gz,
                               float ax, float ay, float az) {
    fc_sensors s;
    memset(&s, 0, sizeof(s));
    s.tick = tick;
    s.gyro_rad_s.x = gx;
    s.gyro_rad_s.y = gy;
    s.gyro_rad_s.z = gz;
    s.accel_m_s2.x = ax;
    s.accel_m_s2.y = ay;
    s.accel_m_s2.z = az;
    s.vbat_v = 22.2f;
    s.ibat_a = 5.0f;
    s.valid_mask = FC_SENSOR_VALID_GYRO | FC_SENSOR_VALID_ACCEL |
                   FC_SENSOR_VALID_VBAT | FC_SENSOR_VALID_IBAT;
    return s;
}

static int16_t bswap_i16(const uint8_t* p) {
    return (int16_t)(((uint16_t)p[0] << 8) | (uint16_t)p[1]);
}

static int16_t le_i16(const uint8_t* p) {
    return (int16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static float round_half_away(double counts) {
    if (counts >= 0.0) return (float)(long long)(counts + 0.5);
    return (float)(-(long long)(-counts + 0.5));
}

static float expect_gyro_counts(float rad_s, float fsr_dps) {
    double dps = (double)rad_s * (180.0 / 3.14159265358979323846);
    double counts = dps / ((double)fsr_dps / 32768.0);
    return round_half_away(counts);
}

static float expect_acc_counts(float m_s2, float fsr_g) {
    double counts = (double)m_s2 / ((double)fsr_g * 9.80665 / 32768.0);
    return round_half_away(counts);
}

static float moment_roll(const fc_outputs* o) {
    return (o->motor_cmd[1] + o->motor_cmd[2]) - (o->motor_cmd[0] + o->motor_cmd[3]);
}

/* --------------------------------------------------------------------- */

static void test_detect_models(void) {
    printf("-- detect/WHO_AM_I/выбор модели --\n");
    CHECK(bf_host_vspi_test_detect(1u, 0u) == 1, "ICM42688P WHO_AM_I=0x47 detected");
    CHECK(bf_host_vspi_test_detect(1u, 0x46u) == 0, "ICM42688P wrong WHO_AM_I rejected");
    CHECK(bf_host_vspi_test_detect(1u, 0x99u) == 0, "ICM42688P invalid id 0x99 rejected");
    CHECK(bf_host_vspi_test_detect(2u, 0u) == 1, "BMI270 CHIP_ID=0x24 detected");
    CHECK(bf_host_vspi_test_detect(2u, 0x25u) == 0, "BMI270 wrong CHIP_ID rejected");
    CHECK(bf_host_vspi_test_detect(2u, 0x47u) == 0, "BMI270 rejects 0x47");

    /* cfg->gyro_model: IDEAL -> ICM42688P, ICM -> ICM, BMI -> BMI */
    {
        static const uint8_t models[3] = {
            (uint8_t)FC_GYRO_IDEAL, (uint8_t)FC_GYRO_ICM42688P, (uint8_t)FC_GYRO_BMI270
        };
        static const uint8_t chip_expect[3] = { 1u, 1u, 2u };
        static const uint8_t detect_expect[3] = {
            BF_DETECTED_ICM_42688P_SPI, BF_DETECTED_ICM_42688P_SPI, BF_DETECTED_BMI_270_SPI
        };
        static const uint8_t gyro_hw_expect[3] = {
            BF_GYRO_HW_ICM42688P, BF_GYRO_HW_ICM42688P, BF_GYRO_HW_BMI270
        };
        static const uint8_t acc_hw_expect[3] = {
            BF_ACC_HW_ICM42688P, BF_ACC_HW_ICM42688P, BF_ACC_HW_BMI270
        };
        for (int m = 0; m < 3; m++) {
            fc_config cfg = make_cfg(models[m], (uint8_t)FC_IMU_EXTERNAL);
            fc_ctx* c = fc_create(&cfg, NULL);
            CHECK(c != NULL, "create ctx for gyro_model variant");
            if (!c) continue;
            bf_host_imu_info info;
            bf_host_imu_info_get(&info);
            CHECK(info.chip_model == chip_expect[m], "chip model matches cfg.gyro_model");
            CHECK(info.detected_gyro == detect_expect[m], "driver detect matches model");
            CHECK(info.gyro_hardware == gyro_hw_expect[m], "gyroHardware matches model");
            CHECK(info.acc_hardware == acc_hw_expect[m], "acc hardware matches model");
            CHECK(info.whoami == (m == 2 ? 0x24u : 0x47u), "observed WHO_AM_I/CHIP_ID");
            fc_destroy(c);
        }
    }
}

static void test_registers_icm(void) {
    printf("-- ICM42688P регистры/драйвер --\n");
    fc_config cfg = make_cfg((uint8_t)FC_GYRO_ICM42688P, (uint8_t)FC_IMU_EXTERNAL);
    fc_ctx* c = fc_create(&cfg, NULL);
    CHECK(c != NULL, "ICM ctx create");
    if (!c) return;
    uint8_t v = 0;
    CHECK(bf_host_vspi_read_reg(0x75u, &v) == 0 && v == 0x47u, "ICM WHO_AM_I read 0x47");
    /* регистры, записанные реальным драйвером icm426xxGyroInit */
    CHECK(bf_host_vspi_read_reg(0x4Eu, &v) == 0 && v == 0x0Fu, "ICM PWR_MGMT0 = 0x0F (LN)");
    CHECK(bf_host_vspi_read_reg(0x4Fu, &v) == 0 && v == 0x03u, "ICM GYRO_CONFIG0 8k/2000dps");
    CHECK(bf_host_vspi_read_reg(0x50u, &v) == 0 && v == 0x03u, "ICM ACCEL_CONFIG0 8k/16g");
    CHECK(bf_host_vspi_read_reg(0x52u, &v) == 0 && v == 0xFFu, "ICM UI filter low latency");
    CHECK(bf_host_vspi_read_reg(0x64u, &v) == 0 && v == 0x60u, "ICM INT_CONFIG1 updated");
    CHECK(bf_host_vspi_read_reg(0x4Du, &v) == 0 && v == 0x40u, "ICM INTF_CONFIG1 AFSR disabled");
    /* банк 1: AAF-регистры из aafLUT42688[258Hz] = {6, 36, 0xA0} */
    bf_host_vspi_set_bank(1u);
    CHECK(bf_host_vspi_read_reg(0x0Cu, &v) == 0 && v == 6u, "ICM bank1 AAF delt=6");
    CHECK(bf_host_vspi_read_reg(0x0Du, &v) == 0 && v == 36u, "ICM bank1 AAF deltSqr lo");
    CHECK(bf_host_vspi_read_reg(0x0Eu, &v) == 0 && v == 0xA0u, "ICM bank1 AAF bitshift");
    /* burst-запись/чтение банка 1 */
    uint8_t wr[3] = { 0x11u, 0x22u, 0x33u };
    uint8_t rd[3] = { 0, 0, 0 };
    CHECK(bf_host_vspi_write_burst(0x0Cu, wr, 3) == 0, "ICM burst write bank1");
    CHECK(bf_host_vspi_read_burst(0x0Cu, rd, 3) == 0, "ICM burst read bank1");
    CHECK(rd[0] == 0x11u && rd[1] == 0x22u && rd[2] == 0x33u, "ICM burst readback matches");
    bf_host_vspi_set_bank(0u);
    CHECK(bf_host_vspi_read_reg(0x4Fu, &v) == 0 && v == 0x03u, "ICM bank switch back to 0");
    /* одиночная запись/чтение в bank0 */
    CHECK(bf_host_vspi_write_reg(0x4Du, 0x44u) == 0, "ICM write reg 0x4D");
    CHECK(bf_host_vspi_read_reg(0x4Du, &v) == 0 && v == 0x44u, "ICM read reg 0x4D");
    bf_host_imu_info info;
    bf_host_imu_info_get(&info);
    CHECK(info.reg_writes > 10u && info.reg_reads > 0u && info.xfer_bytes > 0u,
          "vSPI transfer counters nonzero");
    CHECK(info.init_status == 1u, "ICM PWR_MGMT0 power-on tracked");
    fc_destroy(c);
}

static void test_registers_bmi(void) {
    printf("-- BMI270 регистры/драйвер --\n");
    fc_config cfg = make_cfg((uint8_t)FC_GYRO_BMI270, (uint8_t)FC_IMU_EXTERNAL);
    fc_ctx* c = fc_create(&cfg, NULL);
    CHECK(c != NULL, "BMI ctx create");
    if (!c) return;
    bf_host_imu_info info;
    bf_host_imu_info_get(&info);
    CHECK(info.init_bytes >= 328u, "BMI270 config upload 328 bytes received");
    uint8_t v = 0;
    CHECK(bf_host_vspi_read_reg(0x00u, &v) == 0 && v == 0x24u, "BMI CHIP_ID read 0x24");
    CHECK(bf_host_vspi_read_reg(0x42u, &v) == 0 && v == 0xCDu, "BMI GYRO_CONF 3200/OSR4/HP");
    CHECK(bf_host_vspi_read_reg(0x40u, &v) == 0 && v == 0x9Bu, "BMI ACC_CONF 800/OSR2/HP");
    CHECK(bf_host_vspi_read_reg(0x41u, &v) == 0 && v == 0x03u, "BMI ACC_RANGE 16g");
    CHECK(bf_host_vspi_read_reg(0x43u, &v) == 0 && v == 0x08u, "BMI GYRO_RANGE 2000dps");
    CHECK(bf_host_vspi_read_reg(0x7Cu, &v) == 0 && v == 0x02u, "BMI PWR_CONF = 0x02");
    CHECK(bf_host_vspi_read_reg(0x7Du, &v) == 0 && v == 0x0Eu, "BMI PWR_CTRL = 0x0E");
    CHECK(bf_host_vspi_write_reg(0x6Du, 0x5Au) == 0, "BMI write reg 0x6D");
    CHECK(bf_host_vspi_read_reg(0x6Du, &v) == 0 && v == 0x5Au, "BMI read reg 0x6D");
    uint8_t rd[6] = { 0 };
    CHECK(bf_host_vspi_read_burst(0x12u, rd, 6) == 0, "BMI burst read gyro data");
    CHECK(bf_host_vspi_read_burst(0x0Cu, rd, 6) == 0, "BMI burst read acc data");
    fc_destroy(c);
}

static void test_scale_and_quantization(uint8_t model, const char* name) {
    printf("-- масштаб/квантование/насыщение: %s --\n", name);
    const int is_bmi = (model == (uint8_t)FC_GYRO_BMI270);
    const uint8_t gyro_reg = is_bmi ? 0x12u : 0x25u;
    const uint8_t acc_reg = is_bmi ? 0x0Cu : 0x1Fu;
    const float gx = 0.5f, gy = -0.25f, gz = 1.0f;
    const float ax = 1.0f, ay = 2.0f, az = 9.80665f;

    fc_config cfg = make_cfg(model, (uint8_t)FC_IMU_EXTERNAL);
    board_identity_signs(&cfg);
    fc_ctx* c = fc_create(&cfg, NULL);
    CHECK(c != NULL, "scale ctx create");
    if (!c) return;
    fc_rc_input rc = make_rc(1000u, 1500u, 1500u, 1500u, 1000u);
    fc_set_rc(c, &rc);
    fc_outputs out;
    memset(&out, 0, sizeof(out));
    for (uint64_t t = 0; t < 100u; t++) {
        fc_sensors s = make_sensors(t, gx, gy, gz, ax, ay, az);
        fc_step(c, &s, &out);
    }
    uint8_t gyro_bytes[6] = { 0 }, acc_bytes[6] = { 0 };
    CHECK(bf_host_vspi_read_burst(gyro_reg, gyro_bytes, 6) == 0, "read gyro burst");
    CHECK(bf_host_vspi_read_burst(acc_reg, acc_bytes, 6) == 0, "read acc burst");
    float gcount[3], acount[3];
    for (int i = 0; i < 3; i++) {
        if (is_bmi) {
            gcount[i] = (float)le_i16(&gyro_bytes[i * 2]);
            acount[i] = (float)le_i16(&acc_bytes[i * 2]);
        } else {
            gcount[i] = (float)bswap_i16(&gyro_bytes[i * 2]);
            acount[i] = (float)bswap_i16(&acc_bytes[i * 2]);
        }
    }
    const float eg[3] = {
        expect_gyro_counts(gx, 2000.0f),
        expect_gyro_counts(gy, 2000.0f),
        expect_gyro_counts(gz, 2000.0f)
    };
    const float ea[3] = {
        expect_acc_counts(ax, 16.0f),
        expect_acc_counts(ay, 16.0f),
        expect_acc_counts(az, 16.0f)
    };
    for (int i = 0; i < 3; i++) {
        CHECK(g_near(gcount[i], eg[i], 1.5f), "gyro register counts match physical scale");
        CHECK(g_near(acount[i], ea[i], 1.5f), "acc register counts match physical scale");
    }
    CHECK(g_near(expect_gyro_counts(gz, 2000.0f), 938.7f, 1.0f),
          "gyro scale sanity ~938.7 LSB/(rad/s)");
    CHECK(g_near(expect_acc_counts(az, 16.0f), 2047.9f, 1.0f),
          "acc scale sanity ~2048 LSB/g");
    /* драйвер Betaflight прочитал те же counts из регистров */
    bf_host_state hs;
    bf_host_get_state(&hs);
    CHECK(g_near((float)hs.gyro_raw[0], eg[0], 1.5f), "BF gyroADCRaw[0] from vSPI regs");
    CHECK(g_near((float)hs.gyro_raw[1], eg[1], 1.5f), "BF gyroADCRaw[1] from vSPI regs");
    CHECK(g_near((float)hs.gyro_raw[2], eg[2], 1.5f), "BF gyroADCRaw[2] from vSPI regs");
    CHECK(hs.acc_updated != 0u, "BF accelerometer task read vSPI regs");
    CHECK(g_near((float)hs.acc_raw[2], ea[2], 2.0f), "BF acc ADCRaw[Z] ~2048 counts");
    CHECK(hs.acc_1g == 2048.0f, "BF acc_1G == 2048 (16g)");
    fc_destroy(c);

    /* насыщение по FSR и квантование */
    c = fc_create(&cfg, NULL);
    if (c) {
        fc_set_rc(c, &rc);
        fc_outputs o2;
        memset(&o2, 0, sizeof(o2));
        uint64_t t = 0;
        fc_sensors s = make_sensors(t++, 100.0f, -100.0f, 0.001f, 0.0f, 0.0f, 9.80665f);
        fc_step(c, &s, &o2);
        uint8_t gb[6] = { 0 };
        CHECK(bf_host_vspi_read_burst(gyro_reg, gb, 6) == 0, "read saturated gyro");
        float x = is_bmi ? (float)le_i16(&gb[0]) : (float)bswap_i16(&gb[0]);
        float y = is_bmi ? (float)le_i16(&gb[2]) : (float)bswap_i16(&gb[2]);
        float z = is_bmi ? (float)le_i16(&gb[4]) : (float)bswap_i16(&gb[4]);
        CHECK(x >= 32767.0f, "gyro +FSR saturates at +32767");
        CHECK(y <= -32767.0f, "gyro -FSR saturates at -32767");
        CHECK(z >= 0.0f && z <= 2.0f, "small gyro quantized near 0 (0.001 rad/s)");
        fc_destroy(c);
    }
}

static void test_odr_sample_hold(void) {
    printf("-- ODR/sample&hold (cfg->imu.odr_hz) --\n");
    fc_config cfg = make_cfg((uint8_t)FC_GYRO_ICM42688P, (uint8_t)FC_IMU_EXTERNAL);
    board_identity_signs(&cfg);
    cfg.imu.odr_hz = 4000u;
    fc_ctx* c = fc_create(&cfg, NULL);
    CHECK(c != NULL, "odr ctx create");
    if (!c) return;
    fc_rc_input rc = make_rc(1000u, 1500u, 1500u, 1500u, 1000u);
    fc_set_rc(c, &rc);
    fc_outputs out;
    memset(&out, 0, sizeof(out));
    uint8_t gb[6] = { 0 };

    fc_sensors s = make_sensors(0u, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 9.80665f);
    fc_step(c, &s, &out); /* tick0: odr_acc 4000 -> no sample */
    CHECK(bf_host_vspi_read_burst(0x25u, gb, 6) == 0 && bswap_i16(&gb[0]) == 0,
          "ODR 4k: no update on tick 0");
    s.tick = 1u;
    fc_step(c, &s, &out); /* tick1: odr_acc 8000 -> update */
    CHECK(bf_host_vspi_read_burst(0x25u, gb, 6) == 0 && bswap_i16(&gb[0]) > 900,
          "ODR 4k: update on tick 1");
    int16_t held = bswap_i16(&gb[0]);
    s.tick = 2u;
    s.gyro_rad_s.x = 0.0f;
    fc_step(c, &s, &out); /* tick2: hold previous */
    CHECK(bf_host_vspi_read_burst(0x25u, gb, 6) == 0 && bswap_i16(&gb[0]) == held,
          "ODR 4k: sample&hold holds value on tick 2");
    s.tick = 3u;
    fc_step(c, &s, &out); /* tick3: update zero */
    CHECK(bf_host_vspi_read_burst(0x25u, gb, 6) == 0 && bswap_i16(&gb[0]) == 0,
          "ODR 4k: zero update on tick 3");
    fc_destroy(c);
}

/* Прогон 200 тиков с нулевыми входами; возвращает хеш и признак ненулевых
 * сырых counts. */
static uint64_t run_noise_case(uint8_t model, uint8_t imu_mode, uint64_t seed,
                               int* nonzero_seen) {
    fc_config cfg = make_cfg(model, imu_mode);
    cfg.master_seed = seed;
    cfg.imu.gyro_arw_dps_sqrthz = 0.0028f;
    cfg.imu.gyro_bias0_dps = 0.05f;
    cfg.imu.temp_coeff_dps_per_c = 0.002f;
    cfg.imu.temperature_c = 25.0f;
    cfg.imu.accel_noise_density_mps2_sqrthz = 0.0007f;
    fc_ctx* c = fc_create(&cfg, NULL);
    if (!c) return 0u;
    fc_rc_input rc = make_rc(1000u, 1500u, 1500u, 1500u, 1000u);
    fc_set_rc(c, &rc);
    fc_outputs out;
    memset(&out, 0, sizeof(out));
    *nonzero_seen = 0;
    for (uint64_t t = 0; t < 200u; t++) {
        fc_sensors s = make_sensors(t, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f);
        fc_step(c, &s, &out);
        bf_host_state hs;
        bf_host_get_state(&hs);
        for (int i = 0; i < 3; i++) {
            if (hs.gyro_raw[i] != 0 || hs.acc_raw[i] != 0) *nonzero_seen = 1;
        }
    }
    uint64_t h = fc_state_hash(c);
    fc_destroy(c);
    return h;
}

static void test_internal_noise_determinism(void) {
    printf("-- FC_IMU_INTERNAL шум/детерминизм --\n");
    int nz1 = 0, nz2 = 0, nzi = 0, nza = 0, nzb = 0;
    uint64_t h1 = run_noise_case((uint8_t)FC_GYRO_ICM42688P, (uint8_t)FC_IMU_INTERNAL,
                                 12345u, &nz1);
    uint64_t h2 = run_noise_case((uint8_t)FC_GYRO_ICM42688P, (uint8_t)FC_IMU_INTERNAL,
                                 12345u, &nz2);
    CHECK(h1 != 0u && h1 == h2, "INTERNAL noise deterministic (2 runs same hash)");
    CHECK(nz1 && nz2, "INTERNAL noise produces nonzero counts");
    /* BMI270 INTERNAL также детерминирован */
    uint64_t hb1 = run_noise_case((uint8_t)FC_GYRO_BMI270, (uint8_t)FC_IMU_INTERNAL,
                                  12345u, &nza);
    uint64_t hb2 = run_noise_case((uint8_t)FC_GYRO_BMI270, (uint8_t)FC_IMU_INTERNAL,
                                  12345u, &nzb);
    CHECK(hb1 != 0u && hb1 == hb2, "BMI270 INTERNAL noise deterministic");
    CHECK(nza && nzb, "BMI270 INTERNAL noise nonzero");
    CHECK(h1 != hb1, "IMU model affects state hash (ICM vs BMI)");
    /* IDEAL: без шума даже при IMU_INTERNAL */
    uint64_t hi = run_noise_case((uint8_t)FC_GYRO_IDEAL, (uint8_t)FC_IMU_INTERNAL,
                                 12345u, &nzi);
    CHECK(hi != 0u, "IDEAL hash nonzero");
    CHECK(!nzi, "FC_GYRO_IDEAL has no noise in IMU_INTERNAL");
}

static void test_calibration_mapping(void) {
    printf("-- калибровка FRD->BF mapping / attitude --\n");
    const float g = 9.80665f;
    /* 1) покой: default board mapping (поля нулевые) -> BF acc (0,0,+g) */
    fc_config cfg = make_cfg((uint8_t)FC_GYRO_ICM42688P, (uint8_t)FC_IMU_EXTERNAL);
    fc_ctx* c = fc_create(&cfg, NULL);
    CHECK(c != NULL, "mapping rest ctx create");
    if (c) {
        fc_rc_input rc = make_rc(1000u, 1500u, 1500u, 1500u, 1000u);
        fc_set_rc(c, &rc);
        fc_outputs out;
        memset(&out, 0, sizeof(out));
        for (uint64_t t = 0; t < 3000u; t++) {
            fc_sensors s = make_sensors(t, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, g);
            fc_step(c, &s, &out);
        }
        uint8_t ab[6] = { 0 };
        CHECK(bf_host_vspi_read_burst(0x1Fu, ab, 6) == 0, "read acc burst at rest");
        CHECK(bswap_i16(&ab[0]) == 0 && bswap_i16(&ab[2]) == 0, "rest acc X/Y = 0 counts");
        CHECK(bswap_i16(&ab[4]) == 2048, "rest acc Z = +2048 counts (= +9.80665 m/s^2)");
        bf_host_state hs;
        bf_host_get_state(&hs);
        CHECK(hs.acc_1g == 2048.0f, "default mapping acc_1G=2048");
        CHECK(g_near(hs.acc_raw[2], 2048.0f, 2.0f), "BF acc raw Z ~ +2048 at rest");
        CHECK(g_near(hs.acc_adc[2], 2048.0f, 30.0f), "BF filtered accADC Z ~ +2048");
        CHECK(hs.attitude_roll >= -20 && hs.attitude_roll <= 20, "attitude roll ~0 at rest");
        CHECK(hs.attitude_pitch >= -20 && hs.attitude_pitch <= 20, "attitude pitch ~0 at rest");
        fc_destroy(c);
    }

    /* 2) default gyro знаки: FRD x -> chip +, FRD y/z -> chip - (BF frame) */
    c = fc_create(&cfg, NULL);
    if (c) {
        fc_rc_input rc = make_rc(1000u, 1500u, 1500u, 1500u, 1000u);
        fc_set_rc(c, &rc);
        fc_outputs out;
        memset(&out, 0, sizeof(out));
        fc_sensors s = make_sensors(0u, 1.0f, 1.0f, 1.0f, 0.0f, 0.0f, g);
        fc_step(c, &s, &out);
        uint8_t gb[6] = { 0 };
        CHECK(bf_host_vspi_read_burst(0x25u, gb, 6) == 0, "read gyro burst mapping");
        CHECK(bswap_i16(&gb[0]) > 900, "default gyro sign: FRD +x -> chip +x");
        CHECK(bswap_i16(&gb[2]) < -900, "default gyro sign: FRD +y -> chip -y");
        CHECK(bswap_i16(&gb[4]) < -900, "default gyro sign: FRD +z -> chip -z");
        fc_destroy(c);
    }

    /* 3) статический крен вправо на 30°: fc_sensors accel (0,-g sin, g cos)
     *    -> default acc mapping {+1,-1,+1} -> attitude roll +30° (ADR +roll). */
    c = fc_create(&cfg, NULL);
    if (c) {
        fc_rc_input rc = make_rc(1000u, 1500u, 1500u, 1500u, 1000u);
        fc_set_rc(c, &rc);
        fc_outputs out;
        memset(&out, 0, sizeof(out));
        const float th = 30.0f * 3.14159265358979323846f / 180.0f;
        const float ay = -g * mt_sin(th);
        const float az = g * mt_cos(th);
        for (uint64_t t = 0; t < 4000u; t++) {
            fc_sensors s = make_sensors(t, 0.0f, 0.0f, 0.0f, 0.0f, ay, az);
            fc_step(c, &s, &out);
        }
        bf_host_state hs;
        bf_host_get_state(&hs);
        CHECK(hs.attitude_roll > 200 && hs.attitude_roll < 400,
              "static roll right 30deg -> attitude roll ~+300 decidg");
        CHECK(hs.attitude_pitch > -80 && hs.attitude_pitch < 80,
              "static roll keeps pitch ~0");
        fc_destroy(c);
    }

    /* 4) статический тангаж нос вверх 30°: fc_sensors accel (g sin, 0, g cos)
     *    -> attitude pitch ~ -300 decidg (BF pitch положительный = нос вниз). */
    c = fc_create(&cfg, NULL);
    if (c) {
        fc_rc_input rc = make_rc(1000u, 1500u, 1500u, 1500u, 1000u);
        fc_set_rc(c, &rc);
        fc_outputs out;
        memset(&out, 0, sizeof(out));
        const float th = 30.0f * 3.14159265358979323846f / 180.0f;
        const float ax = g * mt_sin(th);
        const float az = g * mt_cos(th);
        for (uint64_t t = 0; t < 4000u; t++) {
            fc_sensors s = make_sensors(t, 0.0f, 0.0f, 0.0f, ax, 0.0f, az);
            fc_step(c, &s, &out);
        }
        bf_host_state hs;
        bf_host_get_state(&hs);
        CHECK(hs.attitude_pitch < -200 && hs.attitude_pitch > -400,
              "static nose-up 30deg -> attitude pitch ~-300 decidg");
        CHECK(hs.attitude_roll > -80 && hs.attitude_roll < 80,
              "static pitch keeps roll ~0");
        fc_destroy(c);
    }

    /* 5) кинематическая согласованность: gyro FRD x=+0.5 rad/s (крен вправо)
     *    и accel, согласованный с интегрированным углом; attitude следует. */
    c = fc_create(&cfg, NULL);
    if (c) {
        fc_rc_input rc = make_rc(1000u, 1500u, 1500u, 1500u, 1000u);
        fc_set_rc(c, &rc);
        fc_outputs out;
        memset(&out, 0, sizeof(out));
        const float rate = 0.5f;
        const float dt = 1.0f / 8000.0f;
        float theta = 0.0f;
        const uint64_t n = 1600u;
        for (uint64_t t = 0; t < n; t++) {
            theta += rate * dt;
            fc_sensors s = make_sensors(t, rate, 0.0f, 0.0f,
                                        0.0f, -g * mt_sin(theta), g * mt_cos(theta));
            fc_step(c, &s, &out);
        }
        bf_host_state hs;
        bf_host_get_state(&hs);
        float expected = theta * 180.0f / 3.14159265358979323846f * 10.0f;
        CHECK(hs.attitude_roll > expected * 0.5f && hs.attitude_roll < expected * 1.5f,
              "kinematic roll: attitude tracks gyro/acc consistently");
        CHECK(g_near(hs.acc_adc[2], 2048.0f * mt_cos(theta), 80.0f),
              "kinematic roll: acc Z ~ 2048*cos(theta)");
        fc_destroy(c);
    }
}

static int arm_and_throttle(fc_ctx* c, uint64_t* t, uint16_t thr, fc_outputs* out) {
    fc_outputs tmp;
    memset(&tmp, 0, sizeof(tmp));
    fc_rc_input rc = make_rc(1000u, 1500u, 1500u, 1500u, 1000u);
    for (uint64_t i = 0; i < 5000u; i++) {
        fc_sensors s = make_sensors((*t)++, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 9.80665f);
        fc_step(c, &s, &tmp);
    }
    rc = make_rc(1000u, 1500u, 1500u, 1500u, 2000u);
    fc_set_rc(c, &rc);
    for (uint64_t i = 0; i < 500u; i++) {
        fc_sensors s = make_sensors((*t)++, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 9.80665f);
        fc_step(c, &s, &tmp);
    }
    int armed = (tmp.flight_mode == (uint8_t)FC_FLIGHT_MODE_ARMED);
    rc = make_rc(thr, 1500u, 1500u, 1500u, 2000u);
    fc_set_rc(c, &rc);
    for (uint64_t i = 0; i < 500u; i++) {
        fc_sensors s = make_sensors((*t)++, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 9.80665f);
        fc_step(c, &s, &tmp);
    }
    if (out) *out = tmp;
    return armed && (tmp.flight_mode == (uint8_t)FC_FLIGHT_MODE_ARMED);
}

static void test_bmi_loop_response(void) {
    printf("-- BMI270 отклик контура (ARM/газ/roll) --\n");
    fc_config cfg = make_cfg((uint8_t)FC_GYRO_BMI270, (uint8_t)FC_IMU_EXTERNAL);
    fc_ctx* c = fc_create(&cfg, NULL);
    CHECK(c != NULL, "BMI loop ctx create");
    if (!c) return;
    uint64_t t = 0;
    fc_outputs out;
    memset(&out, 0, sizeof(out));
    CHECK(arm_and_throttle(c, &t, 1500u, &out), "BMI270 armed via AUX1");
    float avg = 0.25f * (out.motor_cmd[0] + out.motor_cmd[1] +
                         out.motor_cmd[2] + out.motor_cmd[3]);
    CHECK(avg > 0.3f && avg < 0.7f, "BMI270 throttle ~0.5 gives motors ~0.5");
    fc_rc_input rc = make_rc(1500u, 1700u, 1500u, 1500u, 2000u);
    fc_set_rc(c, &rc);
    for (uint64_t i = 0; i < 500u; i++) {
        fc_sensors s = make_sensors(t++, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 9.80665f);
        fc_step(c, &s, &out);
    }
    CHECK(moment_roll(&out) > 0.10f, "BMI270 roll stick right -> left motors higher");
    fc_destroy(c);
}

static uint64_t run_det_icm_bmi(uint8_t model) {
    fc_config cfg = make_cfg(model, (uint8_t)FC_IMU_EXTERNAL);
    fc_ctx* c = fc_create(&cfg, NULL);
    if (!c) return 0u;
    fc_rc_input rc = make_rc(1000u, 1500u, 1500u, 1500u, 1000u);
    fc_set_rc(c, &rc);
    fc_outputs out;
    memset(&out, 0, sizeof(out));
    uint64_t t = 0;
    for (int i = 0; i < 200; i++) {
        fc_sensors s = make_sensors(t++, 0.1f, -0.2f, 0.3f, 0.0f, 0.0f, 9.80665f);
        fc_step(c, &s, &out);
    }
    uint64_t h = fc_state_hash(c);
    fc_destroy(c);
    return h;
}

static void test_determinism_models(void) {
    printf("-- детерминизм 2x2000 (ICM/BMI) --\n");
    uint64_t a1 = run_det_icm_bmi((uint8_t)FC_GYRO_ICM42688P);
    uint64_t a2 = run_det_icm_bmi((uint8_t)FC_GYRO_ICM42688P);
    CHECK(a1 != 0u && a1 == a2, "ICM42688P deterministic hash");
    uint64_t b1 = run_det_icm_bmi((uint8_t)FC_GYRO_BMI270);
    uint64_t b2 = run_det_icm_bmi((uint8_t)FC_GYRO_BMI270);
    CHECK(b1 != 0u && b1 == b2, "BMI270 deterministic hash");
    CHECK(a1 != b1, "ICM vs BMI hashes differ");
}

int main(void) {
    printf("== fc_sitl_bf vSPI/IMU test (ICM42688P/BMI270, T-011) ==\n");
    test_detect_models();
    test_registers_icm();
    test_registers_bmi();
    test_scale_and_quantization((uint8_t)FC_GYRO_ICM42688P, "ICM42688P");
    test_scale_and_quantization((uint8_t)FC_GYRO_BMI270, "BMI270");
    test_odr_sample_hold();
    test_internal_noise_determinism();
    test_calibration_mapping();
    test_bmi_loop_response();
    test_determinism_models();
    printf("== checks=%d fails=%d ==\n", checks, fails);
    if (fails == 0) printf("ALL TESTS PASSED\n");
    return fails ? 1 : 0;
}
