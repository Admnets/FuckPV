/* SPDX-License-Identifier: GPL-3.0-or-later */
/* fc_betaflight.c — фасад модуля fc_sitl для desktop-бэкенда Betaflight 4.5.1
 * (ADR-025 / T-008) за замороженным контрактом include/mt_api/fc_sitl.h
 * (ABI v2).
 *
 * Срезы 2–5: в fc_step выполняется реальный цикл управления Betaflight 4.5.1
 * (host-HAL: pgResetAll/config, виртуальные gyro/accel на vSPI, CRSF/MSP RX,
 * scheduler c виртуальным квантом без busy-wait, gyro-фильтры, PID, микшер,
 * моторный слой, OSD/Blackbox, MSP/CLI, bidir DShot telemetry/RPM filter).
 * MSP DisplayPort и полная вибрационная модель IMU — отложены.
 *
 * Канон осей/моторов (ADR-024): fc_sensors.gyro_rad_s/accel_m_s2 — FRD;
 * fc_config.board.sensor_rot_* / sensor_sign_* переводят FRD→Betaflight sensor
 * frame (если все поля нулевые — откалиброванный default: rot=I,
 * sign_gyro={+1,-1,-1}, sign_acc={+1,-1,+1}, см. T-011/imu_model §1.1:
 * fc_sensors_accel в покое (0,0,+g); акс. Y инвертируется, чтобы соответствовать
 * осям гироскопа BF; в T-008 default acc был identity, x/y не калиброваны).
 * RC-каналы — AETR (0=roll,
 * 1=pitch, 2=throttle, 3=yaw, 4=AUX1 ARM); нативный Betaflight pitch-канал
 * инвертирован (высокий стик = нос вниз), поэтому фасад симметрично
 * инвертирует канал PITCH вокруг 1500 (семантика как ADR-024/cleanroom).
 * Выходы мотора: Betaflight order 0=RR,1=FR,2=RL,3=FL сопоставляется
 * контрактному порядку 0=FR,1=RL,2=FL,3=RR.
 *
 * // thread: sim thread only (владелец — mt_app).
 * // deterministic: yes для заданных (config, seed, поток входов).
 */
#include "mt_api/fc_sitl.h"
#include "mt_api/core_math.h"

#include "bf_host/bf_host.h"
#include "bf_host/fc_parity_bf_defaults.h"
#include "bf_host/fc_sitl_ext.h"
#include "fc_parity_test_hooks.h"
#include "fonts/fc_osd_font_data.h"

#include <stddef.h>
#include <stdint.h>
#include <string.h>

/* Разрешённые стандартные/math-символы объявлены явно (как в cleanroom):
 * check_deps запрещает <stdlib.h> в fc_sitl, mt_xxh64.h — приватный заголовок. */
extern void *malloc(size_t size);
extern void free(void *ptr);
extern uint64_t mt_xxh64(const void *data, size_t len, uint64_t seed);

/* Реальные объекты Betaflight 4.5.1 (build/version.o): ссылка в fc_create
 * гарантирует линковку upstream-ядра в исполняемый файл. */
extern const char *const targetName;
extern const char *const shortGitRevision;

#define FC_AUX_ARM_CH 4u     /* канал 5 (AUX1), 0-based            */
#define FC_AUX_ARM_LOW 1300u /* порог снятия arm_lock после resync */

/* Снимок data-регионов BF (soft-reset BF между прогонами в процессе). */
static unsigned char *g_bf_snap[BF_HOST_MAX_DATA_REGIONS];
static size_t g_bf_snap_size[BF_HOST_MAX_DATA_REGIONS];
static int g_bf_snap_ready;

/* T-133: тестовый переключатель air mode (0 = штатный BF, 1 = выключить).
 * Меняется только через fc_parity_bf_set_airmode() до fc_create/fc_reset. */
static uint8_t g_parity_disable_airmode;

/* T-147: NVM BF Configurator (снимок PG-реестра). Хранится в fc_betaflight.c
 * (секция модуля fc_sitl, не bf_data/bf_bss), поэтому переживает bf_mem_reset()
 * при fc_reset()/reboot; файловый backend переживает перезапуск приложения. */
#define FC_NVM_CACHE_MAX 32768u
static uint8_t g_nvm_cache[FC_NVM_CACHE_MAX];
static size_t g_nvm_cache_len;
static int g_nvm_cache_valid;
static fc_nvm_backend g_nvm_backend;

void fc_nvm_set_backend(const fc_nvm_backend *be) {
    if (be && be->load && be->store) {
        g_nvm_backend = *be;
    } else {
        memset(&g_nvm_backend, 0, sizeof(g_nvm_backend));
    }
    g_nvm_cache_len = 0u;
    g_nvm_cache_valid = 0;
}

int fc_nvm_load(uint8_t *out, size_t cap, size_t *out_len) {
    if (!out || !out_len || cap == 0u)
        return 0;
    *out_len = 0u;
    if (g_nvm_backend.load) {
        size_t n = 0u;
        const int rc = g_nvm_backend.load(g_nvm_backend.user, out, cap, &n);
        if (rc == 1 && n > 0u && n <= cap) {
            *out_len = n;
            return 1;
        }
        if (rc < 0)
            return -1;
    }
    if (g_nvm_cache_valid && g_nvm_cache_len > 0u && g_nvm_cache_len <= cap) {
        memcpy(out, g_nvm_cache, g_nvm_cache_len);
        *out_len = g_nvm_cache_len;
        return 1;
    }
    return 0;
}

int fc_nvm_store(const uint8_t *data, size_t len) {
    if (!data || len == 0u || len > sizeof(g_nvm_cache))
        return -1;
    memcpy(g_nvm_cache, data, len);
    g_nvm_cache_len = len;
    g_nvm_cache_valid = 1;
    if (g_nvm_backend.store)
        (void)g_nvm_backend.store(g_nvm_backend.user, data, len);
    return 0;
}

static void bf_nvm_cold_boot(void) {
    /* Холодный старт fc_create: без файла снимок из памяти прошлого
     * экземпляра не подхватываем (изоляция тестов/новых прогонов). */
    g_nvm_cache_len = 0u;
    g_nvm_cache_valid = 0;
}

typedef struct {
    fc_rc_input rc;

    uint64_t tick_cur;
    uint64_t next_tick;
    uint64_t total_ticks;

    uint8_t armed;
    uint8_t was_armed; /* armed предыдущего тика (аналог was_armed cleanroom, T-010) */
    uint8_t arm_lock;  /* после ресинхронизации тика: до AUX low */
    uint8_t flight_mode;
    uint32_t status_flags;
    uint32_t arming_flags;

    float vbat;
    float ibat;
    uint32_t nan_count;
    uint32_t osd_seq;
    uint32_t bb_bytes_written;
    uint32_t seq_seen;

    uint16_t dshot[4];
    float motor_cmd[4];
    uint32_t msp_rx_bytes;
    uint32_t msp_tx_bytes;
    uint32_t msp_dropped;
} bf_state;

struct fc_ctx {
    fc_config cfg;
    mt_alloc alloc;
    uint8_t has_alloc;
    bf_state st;
    bf_host_state hs;
    fc_osd_frame osd;
    uint8_t osd_font[FC_OSD_FONT_BYTES];
    uint32_t osd_nvm_gen; /* T-078: увиденное поколение NVM MAX7456 */
    /* T-012: Blackbox (чтение/порция) и MAX7456. */
    uint8_t bb_chunk[FC_BB_CHUNK_MAX];
    size_t bb_chunk_len;
    uint32_t bb_read_pos;
    uint16_t bb_log_number;
};

static float bf_sanitize(fc_ctx *c, float x) {
    if (!mt_is_finite(x)) {
        if (c)
            c->st.nan_count++;
        return 0.0f;
    }
    return mt_flushf(x);
}

static int bf_rot_is_zero(const float m[9]) {
    for (int i = 0; i < 9; i++) {
        if (m[i] != 0.0f)
            return 0;
    }
    return 1;
}

static int bf_sign_is_zero(const float s[3]) {
    return (s[0] == 0.0f && s[1] == 0.0f && s[2] == 0.0f) ? 1 : 0;
}

static void bf_map_frame(fc_ctx *c, const float in[3], float out[3], const float rot[9],
                         const float sign[3], const float def_sign[3]) {
    float s[3];
    if (bf_sign_is_zero(sign)) {
        s[0] = def_sign[0];
        s[1] = def_sign[1];
        s[2] = def_sign[2];
    } else {
        s[0] = sign[0];
        s[1] = sign[1];
        s[2] = sign[2];
    }
    if (bf_rot_is_zero(rot)) {
        out[0] = s[0] * in[0];
        out[1] = s[1] * in[1];
        out[2] = s[2] * in[2];
        return;
    }
    for (int i = 0; i < 3; i++) {
        const float v = rot[i * 3 + 0] * in[0] + rot[i * 3 + 1] * in[1] + rot[i * 3 + 2] * in[2];
        out[i] = s[i] * v;
    }
    (void)c;
}

static uint16_t bf_clamp_rc(uint16_t v) {
    if (v < 1000u)
        return 1000u;
    if (2000u < v)
        return 2000u;
    return v;
}

static uint16_t bf_cmd_to_dshot(float cmd) {
    if (!(cmd > 0.0f))
        return 0u;
    float scaled = cmd * 2047.0f + 0.5f;
    int v = (int)scaled;
    if (v < 0)
        v = 0;
    if (v > 2047)
        v = 2047;
    return (uint16_t)v;
}

/* T-018: нормализация ёмкости флеша (cfg.bb.flash_kb): поддерживаются
 * геометрии W25Q 1/2/4/8/16 МиБ (64 КБ сектор); значение округляется вниз
 * до ближайшей поддерживаемой степени двойки, 0 => 16 МиБ (умолчание). */
static uint32_t bf_flash_normalize_kb(uint32_t kb) {
    const uint32_t max_kb = (uint32_t)FC_DEFAULT_FLASH_MB * 1024u;
    if (kb == 0u)
        return max_kb;
    if (kb > max_kb)
        kb = max_kb;
    if (kb < 1024u)
        kb = 1024u;
    uint32_t p = 1024u;
    while ((p << 1) <= kb && p < max_kb)
        p <<= 1;
    return p;
}

/* Восстановление памяти BF: bf_data из снимка (первый вызов — снятие
 * снимка), bf_bss — в ноль. Эмулирует reboot перед инициализацией ядра. */
static int bf_mem_reset(void) {
    bf_host_mem_region data[BF_HOST_MAX_DATA_REGIONS];
    bf_host_mem_region bss[1];
    int data_count = 0;
    int bss_count = 0;
    if (bf_host_get_regions(data, &data_count, bss, &bss_count) != 0) {
        return g_bf_snap_ready ? 0 : 1;
    }
    if (!g_bf_snap_ready) {
        for (int i = 0; i < data_count; i++) {
            g_bf_snap[i] = (unsigned char *)malloc(data[i].size);
            if (!g_bf_snap[i])
                return -1;
            memcpy(g_bf_snap[i], data[i].start, data[i].size);
            g_bf_snap_size[i] = data[i].size;
        }
        g_bf_snap_ready = 1;
    } else {
        for (int i = 0; i < data_count && i < BF_HOST_MAX_DATA_REGIONS; i++) {
            if (g_bf_snap_size[i] == data[i].size) {
                memcpy(data[i].start, g_bf_snap[i], data[i].size);
            }
        }
    }
    for (int i = 0; i < bss_count; i++) {
        if (bss[i].start && bss[i].size)
            memset(bss[i].start, 0, bss[i].size);
    }
    return 0;
}

static void bf_init_state(fc_ctx *c) {
    memset(&c->st, 0, sizeof(c->st));
    memset(&c->hs, 0, sizeof(c->hs));
    memset(&c->osd, 0, sizeof(c->osd));
    /* T-018: встроенный оригинальный OSD-шрифт MAX7456 (MIT, R-12). */
    memcpy(c->osd_font, fc_osd_font_builtin, sizeof(c->osd_font));
    c->osd_nvm_gen = 0u;
    memset(c->bb_chunk, 0, sizeof(c->bb_chunk));
    c->bb_chunk_len = 0u;
    c->bb_read_pos = 0u;
    c->bb_log_number = 0u;

    bf_host_reset();

    for (int i = 0; i < 16; i++) {
        c->st.rc.rc_us[i] = 1500u;
        c->st.rc.switch_state[i] = 0u;
    }
    c->st.rc.rc_us[2] = 1000u;             /* throttle min */
    c->st.rc.rc_us[FC_AUX_ARM_CH] = 1000u; /* disarmed */
    c->st.rc.channel_count = 16u;

    c->st.armed = 0u;
    c->st.was_armed = 0u;
    c->st.arm_lock = 0u;
    c->st.flight_mode = (uint8_t)FC_FLIGHT_MODE_DISARMED;
    c->st.status_flags = 0u;
    c->st.arming_flags = 1u;

    c->osd.mode = c->cfg.osd.mode;
    c->osd.cols = (c->cfg.osd.cols >= 1u && c->cfg.osd.cols <= FC_OSD_COLS) ? c->cfg.osd.cols
                                                                            : (uint8_t)FC_OSD_COLS;
    c->osd.rows = (c->cfg.osd.rows >= 1u && c->cfg.osd.rows <= FC_OSD_ROWS) ? c->cfg.osd.rows
                                                                            : (uint8_t)FC_OSD_ROWS;
    c->osd.seq = 0u;
    c->osd.blink_phase = 0u;
    c->osd.font_rev = 0u;
    {
        uint8_t flags = 0u;
        if (c->cfg.osd.video_system == (uint8_t)FC_VIDEO_PAL)
            flags |= FC_OSD_FLAG_PAL;
        if (c->cfg.osd.los)
            flags |= FC_OSD_FLAG_LOS;
        if (c->cfg.osd.invert)
            flags |= FC_OSD_FLAG_INVERT;
        c->osd.flags = flags;
    }
}

static int bf_boot(fc_ctx *c) {
    int rc = bf_mem_reset();
    if (rc < 0)
        return -1;
    bf_host_init_cfg hc;
    memset(&hc, 0, sizeof(hc));
    hc.loop_rate_hz = c->cfg.loop_rate_hz;
    hc.motor_count = 4u;
    hc.motor_pole_pairs = c->cfg.board.motor_pole_pairs;
    hc.gyro_model = c->cfg.gyro_model;
    hc.imu_mode = c->cfg.imu_mode;
    hc.gyro_spi_bus = c->cfg.board.gyro_spi_bus;
    hc.gyro_spi_hz = c->cfg.bus.gyro_spi_hz ? c->cfg.bus.gyro_spi_hz : 24000000u;
    hc.bus_latency_us = c->cfg.bus.latency_us;
    hc.bus_jitter_us = c->cfg.bus.jitter_us;
    hc.bus_drop_ppm = c->cfg.bus.drop_ppm;
    hc.master_seed = c->cfg.master_seed;
    hc.gyro_fsr_dps = c->cfg.imu.gyro_fsr_dps;
    hc.accel_fsr_g = c->cfg.imu.accel_fsr_g;
    hc.odr_hz = c->cfg.imu.odr_hz;
    hc.gyro_arw_dps_sqrthz = c->cfg.imu.gyro_arw_dps_sqrthz;
    hc.gyro_bias0_dps = c->cfg.imu.gyro_bias0_dps;
    hc.gyro_temp_coeff_dps_per_c = c->cfg.imu.temp_coeff_dps_per_c;
    hc.temperature_c = c->cfg.imu.temperature_c;
    hc.accel_noise_density_mps2_sqrthz = c->cfg.imu.accel_noise_density_mps2_sqrthz;
    /* T-015: полная модель шума/вибраций из cfg->imu / cfg->vib. */
    hc.gyro_bias_instability_dps = c->cfg.imu.gyro_bias_instability_dps;
    hc.gyro_bias_tau_s = c->cfg.imu.gyro_bias_tau_s;
    hc.gyro_scale_error_ppm = c->cfg.imu.gyro_scale_error_ppm;
    hc.gyro_misalignment_mrad = c->cfg.imu.gyro_misalignment_mrad;
    hc.accel_bias_mps2 = c->cfg.imu.accel_bias_mps2;
    hc.accel_scale_error_ppm = c->cfg.imu.accel_scale_error_ppm;
    hc.aaf_cutoff_hz = c->cfg.imu.aaf_cutoff_hz;
    hc.ui_filter_bw = c->cfg.imu.ui_filter_bw;
    hc.quantize = c->cfg.imu.quantize;
    hc.clamp_enable = c->cfg.imu.clamp_enable;
    for (int m = 0; m < 4; m++) {
        for (int k = 0; k < 3; k++) {
            hc.motor_harmonic_dps[m][k] = c->cfg.vib.motor_harmonic_dps[m][k];
        }
        hc.blade_count[m] = c->cfg.vib.blade_count[m];
        hc.imbalance[m] = c->cfg.vib.imbalance[m];
    }
    for (int k = 0; k < 3; k++) {
        hc.frame_resonance_hz[k] = c->cfg.vib.frame_resonance_hz[k];
        hc.frame_q[k] = c->cfg.vib.frame_q[k];
    }
    hc.frame_coupling_dps = c->cfg.vib.frame_coupling_dps;
    hc.broadband_dps = c->cfg.vib.broadband_dps;
    hc.accel_vibration_mps2 = c->cfg.vib.accel_vibration_mps2;
    hc.rotor_min_hz = c->cfg.vib.rotor_min_hz;
    hc.rotor_max_hz = c->cfg.vib.rotor_max_hz;
    /* T-012/T-018: OSD (MAX7456 / MSP DisplayPort) и Blackbox/flash. */
    hc.osd_mode = c->cfg.osd.mode;
    hc.osd_enabled = (c->cfg.osd.mode == (uint8_t)FC_OSD_MODE_MAX7456) ? 1u : 0u;
    hc.osd_video_ntsc = (c->cfg.osd.video_system == (uint8_t)FC_VIDEO_NTSC) ? 1u : 0u;
    hc.osd_los = c->cfg.osd.los ? 1u : 0u;
    hc.osd_invert = c->cfg.osd.invert ? 1u : 0u;
    hc.osd_black_level = c->cfg.osd.black_level;
    hc.osd_white_level = c->cfg.osd.white_level;
    hc.osd_framerate_hz = c->cfg.osd.framerate_hz;
    hc.osd_spi_bus = c->cfg.board.osd_spi_bus ? c->cfg.board.osd_spi_bus : 2u;
    hc.osd_spi_hz = c->cfg.bus.osd_spi_hz ? c->cfg.bus.osd_spi_hz : 10000000u;
    hc.bb_enabled =
        (c->cfg.bb.enabled && c->cfg.bb.device == (uint8_t)FC_BB_DEVICE_FLASH) ? 1u : 0u;
    hc.bb_device = c->cfg.bb.device;
    hc.bb_sample_rate_div = c->cfg.bb.sample_rate_div ? c->cfg.bb.sample_rate_div : 1u;
    hc.bb_high_resolution = c->cfg.bb.high_resolution ? 1u : 0u;
    hc.flash_spi_bus = c->cfg.board.flash_spi_bus ? c->cfg.board.flash_spi_bus : 3u;
    hc.flash_spi_hz = c->cfg.bus.flash_spi_hz ? c->cfg.bus.flash_spi_hz : 24000000u;
    hc.flash_kb = bf_flash_normalize_kb(c->cfg.bb.flash_kb);
    /* T-013: MSP/CLI VCP, CRSF RX, bidir DShot telemetry + RPM filter. */
    hc.rx_proto = c->cfg.rx.proto;
    hc.enable_dshot_telemetry = c->cfg.enable_dshot_telemetry ? 1u : 0u;
    hc.enable_rpm_filter = c->cfg.enable_rpm_filter ? 1u : 0u;
    hc.rx_rate_hz = c->cfg.rx.rate_hz ? c->cfg.rx.rate_hz : 250u;
    hc.rx_channel_count = c->cfg.rx.channel_count ? c->cfg.rx.channel_count : 16u;
    hc.msp_rx_ring = c->cfg.msp.rx_ring;
    hc.msp_tx_ring = c->cfg.msp.tx_ring;
    /* T-131/ADR-040: bf-бэкенд использует тот же приватный профиль v1, что и
     * cleanroom. Публичный fc_config/tune заморожен и не расширяется: общий
     * профиль остаётся приватным, дефолты совпадают с BF 4.5.1. */
    hc.parity = bf_host_parity_default();
    hc.disable_airmode = g_parity_disable_airmode;
    if (bf_host_init(&hc) != 0)
        return -1;
    /* T-078: виртуальная NVM MAX7456 стартует со встроенного шрифта (частичная
     * загрузка через Configurator сохраняет остальные глифы). */
    (void)bf_host_osd_font_init(fc_osd_font_builtin, FC_OSD_FONT_BYTES);
    return 0;
}

static void bf_set_err(char *err, size_t err_cap, const char *msg) {
    if (!err || err_cap == 0u)
        return;
    size_t n = strlen(msg);
    if (n >= err_cap)
        n = err_cap - 1u;
    memcpy(err, msg, n);
    err[n] = '\0';
}

/* T-062/ADR-031: betaflight-бэкенд cfg->tune игнорирует (PID/фильтры задаются
 * реальной конфигурацией Betaflight 4.5.1, host-HAL/ADR-026). Проверяются
 * только существующие поля; tune намеренно не валидируется и не применяется. */
int fc_validate_config(const fc_config *cfg, char *err, size_t err_cap) {
    if (err && err_cap)
        err[0] = '\0';
    if (!cfg) {
        bf_set_err(err, err_cap, "cfg is NULL");
        return -1;
    }
    if (cfg->struct_size != (uint32_t)sizeof(fc_config)) {
        bf_set_err(err, err_cap, "struct_size mismatch");
        return -1;
    }
    if (cfg->abi_version != FC_SITL_ABI_VERSION) {
        bf_set_err(err, err_cap, "abi_version mismatch");
        return -1;
    }
    if (cfg->profile > (uint8_t)FC_PROFILE_HIGH) {
        bf_set_err(err, err_cap, "profile out of range");
        return -1;
    }
    if (cfg->loop_rate_hz != 2000u && cfg->loop_rate_hz != 4000u && cfg->loop_rate_hz != 8000u) {
        bf_set_err(err, err_cap, "loop_rate_hz must be 2000/4000/8000");
        return -1;
    }
    if (cfg->gyro_model > (uint8_t)FC_GYRO_BMI270) {
        bf_set_err(err, err_cap, "gyro_model out of range");
        return -1;
    }
    if (cfg->imu_mode > (uint8_t)FC_IMU_INTERNAL) {
        bf_set_err(err, err_cap, "imu_mode out of range");
        return -1;
    }
    if (cfg->osd.mode > (uint8_t)FC_OSD_MODE_NONE) {
        bf_set_err(err, err_cap, "osd.mode out of range");
        return -1;
    }
    if (cfg->osd.framerate_hz < 1u || cfg->osd.framerate_hz > 60u) {
        bf_set_err(err, err_cap, "osd.framerate_hz must be 1..60");
        return -1;
    }
    if (cfg->osd.cols > FC_OSD_HD_COLS || cfg->osd.rows > FC_OSD_HD_ROWS) {
        bf_set_err(err, err_cap, "osd cols/rows out of range");
        return -1;
    }
    if (cfg->bb.device > (uint8_t)FC_BB_DEVICE_SERIAL) {
        bf_set_err(err, err_cap, "bb.device out of range");
        return -1;
    }
    if (cfg->rx.proto > (uint8_t)FC_RX_NONE) {
        bf_set_err(err, err_cap, "rx.proto out of range");
        return -1;
    }
    if (cfg->board.cell_count > 6u) {
        bf_set_err(err, err_cap, "board.cell_count must be 1..6");
        return -1;
    }
    if (cfg->board.motor_pole_pairs == 0u) {
        bf_set_err(err, err_cap, "board.motor_pole_pairs must be > 0");
        return -1;
    }
    return 0;
}

fc_ctx *fc_create(const fc_config *cfg, const mt_alloc *alloc) {
    if (fc_validate_config(cfg, NULL, 0u) != 0)
        return NULL;
    if (!targetName || !shortGitRevision)
        return NULL;
    fc_ctx *c;
    uint8_t use_alloc = 0u;
    if (alloc && alloc->alloc) {
        c = (fc_ctx *)alloc->alloc(alloc->ctx, sizeof(fc_ctx), 8u);
        use_alloc = 1u;
    } else {
        c = (fc_ctx *)malloc(sizeof(fc_ctx));
    }
    if (!c)
        return NULL;
    memset(c, 0, sizeof(*c));
    c->cfg = *cfg;
    if (use_alloc) {
        c->alloc = *alloc;
        c->has_alloc = 1u;
    }
    bf_nvm_cold_boot();
    if (bf_boot(c) != 0) {
        if (c->has_alloc) {
            if (c->alloc.free)
                c->alloc.free(c->alloc.ctx, c);
        } else {
            free(c);
        }
        return NULL;
    }
    bf_init_state(c);
    return c;
}

void fc_destroy(fc_ctx *c) {
    if (!c)
        return;
    if (c->has_alloc) {
        if (c->alloc.free)
            c->alloc.free(c->alloc.ctx, c);
        return;
    }
    free(c);
}

void fc_reset(fc_ctx *c, const fc_config *cfg) {
    if (!c)
        return;
    if (cfg) {
        if (fc_validate_config(cfg, NULL, 0u) != 0)
            return;
        c->cfg = *cfg;
    }
    bf_init_state(c);
    bf_boot(c);
}

void fc_set_rc(fc_ctx *c, const fc_rc_input *rc) {
    if (!c || !rc)
        return;
    c->st.rc = *rc;
}

/* T-133: приватные тестовые хуки паритетного набора (fc_parity_test_hooks.h). */
void fc_parity_bf_set_airmode(int enabled) {
    g_parity_disable_airmode = enabled ? 0u : 1u;
}

int fc_parity_bf_airmode_enabled(void) {
    return bf_host_airmode_enabled();
}

static int bf_bb_is_enabled(const fc_ctx *c) {
    return (c->cfg.bb.enabled && c->cfg.bb.device == (uint8_t)FC_BB_DEVICE_FLASH) ? 1 : 0;
}

/* T-078: синхронизация буфера шрифта с NVM виртуального MAX7456. Загрузка
 * глифов через Configurator (MSP_OSD_CHAR_WRITE -> displayWriteFontCharacter ->
 * max7456WriteNvm) пишет напрямую в NVM и увеличивает её поколение; здесь
 * изменившиеся глифы копируются в c->osd_font и увеличивается font_rev (вне
 * fc_state_hash). Вызывается из fc_step при изменении поколения. */
static void bf_osd_sync_font(fc_ctx *c, uint32_t nvm_gen) {
    if (nvm_gen == c->osd_nvm_gen)
        return;
    uint8_t glyph[FC_OSD_GLYPH_BYTES];
    int changed = 0;
    for (unsigned addr = 0u; addr < FC_OSD_GLYPH_COUNT; addr++) {
        if (bf_host_vspi_osd_read_nvm((uint8_t)addr, glyph) != 0)
            break;
        uint8_t *dst = &c->osd_font[(size_t)addr * FC_OSD_GLYPH_BYTES];
        if (memcmp(dst, glyph, FC_OSD_GLYPH_BYTES) != 0) {
            memcpy(dst, glyph, FC_OSD_GLYPH_BYTES);
            changed = 1;
        }
    }
    c->osd_nvm_gen = nvm_gen;
    if (changed)
        c->osd.font_rev++;
}

/* T-012/T-018/T-078: кадр OSD. MAX7456 — реальный VRAM Betaflight-драйвера через
 * vSPI; MSP DisplayPort — реальный displayport_msp.c (захват MSP_DP-команд). */
static void bf_osd_update(fc_ctx *c, uint64_t cur) {
    const uint8_t mode = c->cfg.osd.mode;
    fc_osd_frame *f = &c->osd;
    if (mode == (uint8_t)FC_OSD_MODE_NONE) {
        return;
    }
    const uint8_t blink_phase = (uint8_t)((cur / 4000u) & 1u);
    uint8_t cand[FC_OSD_ROWS][FC_OSD_COLS];
    uint8_t cand_attr[FC_OSD_ROWS][FC_OSD_COLS];
    memset(cand, 0, sizeof(cand));
    memset(cand_attr, 0, sizeof(cand_attr));

    uint8_t cols = (uint8_t)FC_OSD_COLS;
    uint8_t rows = (uint8_t)FC_OSD_ROWS;
    uint8_t flags = 0u;
    if (c->cfg.osd.video_system != (uint8_t)FC_VIDEO_NTSC)
        flags |= FC_OSD_FLAG_PAL;
    if (c->cfg.osd.los)
        flags |= FC_OSD_FLAG_LOS;
    if (c->cfg.osd.invert)
        flags |= FC_OSD_FLAG_INVERT;

    if (mode == (uint8_t)FC_OSD_MODE_MAX7456) {
        bf_host_osd_info info;
        bf_host_osd_info_get(&info);
        bf_osd_sync_font(c, info.nvm_generation);
        if (info.video_ntsc) {
            flags &= (uint8_t)(~FC_OSD_FLAG_PAL & 0xFFu);
        } else {
            flags |= FC_OSD_FLAG_PAL;
        }
        if (info.los)
            flags |= FC_OSD_FLAG_LOS;
        if (info.invert)
            flags |= FC_OSD_FLAG_INVERT;
        rows = info.rows ? info.rows : (uint8_t)FC_OSD_ROWS;
        if (rows > FC_OSD_ROWS)
            rows = (uint8_t)FC_OSD_ROWS;
        for (int y = 0; y < FC_OSD_ROWS; y++) {
            for (int x = 0; x < FC_OSD_COLS; x++) {
                cand[y][x] = (y < (int)rows) ? info.vram[y * FC_OSD_COLS + x] : 0x20u;
            }
        }
    } else {
        /* T-018: FC_OSD_MODE_MSP_DP — канва из реальных MSP_DISPLAYPORT-команд
         * Betaflight (displayport_msp.c -> mspSerialPush -> host-захват). */
        bf_host_osd_info info;
        bf_host_osd_info_get(&info);
        rows = info.rows ? info.rows : (uint8_t)FC_OSD_ROWS;
        if (rows > FC_OSD_ROWS)
            rows = (uint8_t)FC_OSD_ROWS;
        cols = (uint8_t)FC_OSD_COLS;
        if (info.video_ntsc) {
            flags &= (uint8_t)(~FC_OSD_FLAG_PAL & 0xFFu);
        } else {
            flags |= FC_OSD_FLAG_PAL;
        }
        if (info.los)
            flags |= FC_OSD_FLAG_LOS;
        if (info.invert)
            flags |= FC_OSD_FLAG_INVERT;
        for (int y = 0; y < FC_OSD_ROWS; y++) {
            for (int x = 0; x < FC_OSD_COLS; x++) {
                if (y < (int)rows) {
                    cand[y][x] = info.vram[y * FC_OSD_COLS + x];
                    cand_attr[y][x] = info.dp_attr[y * FC_OSD_COLS + x];
                } else {
                    cand[y][x] = 0x20u;
                }
            }
        }
    }

    f->mode = mode;
    f->cols = cols;
    f->rows = rows;
    if (f->blink_phase != blink_phase) {
        f->blink_phase = blink_phase;
        f->seq++;
    }
    if (memcmp(f->ch, cand, sizeof(cand)) != 0 || f->flags != flags) {
        memcpy(f->ch, cand, sizeof(cand));
        memcpy(f->attr, cand_attr, sizeof(cand_attr));
        f->flags = flags;
        f->seq++;
    }
}

void fc_step(fc_ctx *c, const fc_sensors *s, fc_outputs *out) {
    if (!c)
        return;
    fc_sensors zero;
    if (!s) {
        memset(&zero, 0, sizeof(zero));
        s = &zero;
    }
    bf_state *st = &c->st;

    uint64_t cur = s->tick;
    int resync = (cur != st->next_tick);
    if (resync) {
        st->arm_lock = 1u;
        bf_host_force_disarm();
    }
    st->tick_cur = cur;
    st->next_tick = cur + 1u;
    st->total_ticks++;
    bf_host_set_tick(cur);

    /* Санитизация и FRD -> Betaflight sensor frame (float32). */
    float gin[3], ain[3], gbf[3], abf[3];
    gin[0] = bf_sanitize(c, s->gyro_rad_s.x);
    gin[1] = bf_sanitize(c, s->gyro_rad_s.y);
    gin[2] = bf_sanitize(c, s->gyro_rad_s.z);
    ain[0] = bf_sanitize(c, s->accel_m_s2.x);
    ain[1] = bf_sanitize(c, s->accel_m_s2.y);
    ain[2] = bf_sanitize(c, s->accel_m_s2.z);
    static const float gyro_def_sign[3] = {1.0f, -1.0f, -1.0f};
    static const float acc_def_sign[3] = {1.0f, -1.0f, 1.0f};
    bf_map_frame(c, gin, gbf, c->cfg.board.sensor_rot_gyro, c->cfg.board.sensor_sign_gyro,
                 gyro_def_sign);
    bf_map_frame(c, ain, abf, c->cfg.board.sensor_rot_acc, c->cfg.board.sensor_sign_acc,
                 acc_def_sign);
    st->vbat = bf_sanitize(c, s->vbat_v);
    st->ibat = bf_sanitize(c, s->ibat_a);

    /* RC: AETR в порядке Betaflight. T-092/1b: канал PITCH передаётся без
     * инверсии — нативный Betaflight и реальный пульт используют одно и то же
     * соглашение: высокий стик (вперёд) = нос вниз. arm_lock удерживает AUX1
     * в низком положении до явного low после рассинхрона тика. */
    uint16_t rc_bf[16];
    for (int i = 0; i < 16; i++)
        rc_bf[i] = bf_clamp_rc(st->rc.rc_us[i]);
    {
        uint16_t aux = bf_clamp_rc(st->rc.rc_us[FC_AUX_ARM_CH]);
        if (st->arm_lock) {
            if (aux <= FC_AUX_ARM_LOW)
                st->arm_lock = 0u;
            rc_bf[FC_AUX_ARM_CH] = 1000u;
        }
    }

    static const uint8_t bf_to_contract[4] = {1u, 2u, 3u, 0u};
    float esc_erpm_bf[4];
    float esc_temp_bf[4];
    for (int i = 0; i < 4; i++) {
        esc_erpm_bf[bf_to_contract[i]] = mt_flushf(s->esc_erpm[i]);
        esc_temp_bf[bf_to_contract[i]] = mt_flushf(s->esc_temp_c[i]);
    }

    /* T-015: входы вибрационной модели — motor_cmd/erpm в контрактном порядке
     * моторов (FR,RL,FL,RR), температура (sensor при VALID_TEMP, иначе cfg). */
    {
        float mcmd[4], erpm_c[4];
        for (int i = 0; i < 4; i++) {
            mcmd[i] = mt_is_finite(s->motor_cmd[i]) ? mt_flushf(s->motor_cmd[i]) : 0.0f;
            erpm_c[i] = mt_is_finite(s->esc_erpm[i]) ? mt_flushf(s->esc_erpm[i]) : 0.0f;
        }
        const int temp_valid =
            ((s->valid_mask & FC_SENSOR_VALID_TEMP) != 0u) && mt_is_finite(s->temperature_c);
        const float temp_c = temp_valid ? s->temperature_c : c->cfg.imu.temperature_c;
        bf_host_imu_set_drive(mcmd, erpm_c, c->cfg.board.motor_pole_pairs, temp_c,
                              temp_valid ? 1u : 0u);
    }

    const int bb_on = bf_bb_is_enabled(c);
    const uint32_t bb_before = bb_on ? bf_host_bb_offset() : 0u;
    bf_host_set_esc_telemetry(esc_erpm_bf, esc_temp_bf);
    bf_host_step(gbf, abf, rc_bf, st->rc.channel_count, st->vbat, st->ibat);
    bf_host_get_state(&c->hs);

    uint32_t bb_after = bb_on ? bf_host_bb_offset() : 0u;
    c->bb_chunk_len = 0u;
    if (bb_on && bb_after > bb_before) {
        const uint32_t delta = bb_after - bb_before;
        const size_t n =
            delta > (uint32_t)FC_BB_CHUNK_MAX ? (size_t)FC_BB_CHUNK_MAX : (size_t)delta;
        const uint32_t got = bf_host_bb_read_abs(bb_before, c->bb_chunk, (uint32_t)n);
        if (got > 0u)
            c->bb_chunk_len = (size_t)got;
    }
    st->bb_bytes_written = bb_after;

    st->was_armed = st->armed;
    st->armed = c->hs.armed;
    st->arming_flags = c->hs.arming_flags;
    st->flight_mode = st->armed ? (uint8_t)FC_FLIGHT_MODE_ARMED : (uint8_t)FC_FLIGHT_MODE_DISARMED;
    if (bb_on && st->armed && !st->was_armed) {
        c->bb_log_number++;
    }

    /* Выходы моторов: BF order RR,FR,RL,FL -> контракт FR,RL,FL,RR. */
    for (int i = 0; i < 4; i++) {
        float cmd = 0.0f;
        if (st->armed) {
            int16_t pwm = c->hs.motor_pwm[bf_to_contract[i]];
            cmd = (float)pwm * 0.001f; /* 0..1000 -> 0..1 */
            if (cmd < 0.0f)
                cmd = 0.0f;
            if (cmd > 1.0f)
                cmd = 1.0f;
        }
        st->motor_cmd[i] = mt_flushf(cmd);
        st->dshot[i] = st->armed ? bf_cmd_to_dshot(st->motor_cmd[i]) : 0u;
    }

    /* T-012: OSD-кадр (MAX7456 VRAM / пустой MSP_DP) и seq. */
    bf_osd_update(c, cur);
    if (c->osd.seq != st->seq_seen) {
        st->seq_seen = c->osd.seq;
        st->osd_seq = c->osd.seq;
    }
    if (c->cfg.osd.mode == (uint8_t)FC_OSD_MODE_NONE) {
        st->osd_seq = 0u;
    }

    st->status_flags = 0u;
    if (st->armed)
        st->status_flags |= FC_STATUS_ARMED;
    if (c->cfg.msp.enabled && bf_host_msp_connected())
        st->status_flags |= FC_STATUS_MSP_CONNECTED;
    if (bf_host_reboot_required())
        st->status_flags |= FC_STATUS_REBOOT_REQUIRED;
    if (c->cfg.osd.mode != (uint8_t)FC_OSD_MODE_NONE && c->cfg.osd.los)
        st->status_flags |= FC_STATUS_OSD_LOS;
    /* T-015: флаг переполнения гироскопа по 0.98*FSR модели IMU. */
    if (bf_host_imu_status() & 1u)
        st->status_flags |= FC_STATUS_GYRO_OVERFLOW;
    if (bb_on) {
        if (st->armed)
            st->status_flags |= FC_STATUS_BLACKBOX_ACTIVE;
        const uint32_t cap = bf_flash_normalize_kb(c->cfg.bb.flash_kb) * 1024u;
        if (cap > 0u && st->bb_bytes_written >= cap)
            st->status_flags |= FC_STATUS_BLACKBOX_FULL;
    }

    if (!out)
        return;
    for (int i = 0; i < 4; i++) {
        out->dshot[i] = st->dshot[i];
        out->motor_cmd[i] = st->motor_cmd[i];
        out->motor_rpm[i] = mt_flushf(c->hs.dshot_rpm[bf_to_contract[i]]);
    }
    out->osd = (c->cfg.osd.mode != (uint8_t)FC_OSD_MODE_NONE) ? &c->osd : NULL;
    out->msp_out = NULL;
    out->msp_len = 0u;
    out->bb_chunk = c->bb_chunk_len ? c->bb_chunk : NULL;
    out->bb_len = c->bb_chunk_len;
    out->status_flags = st->status_flags;
    out->arming_flags = st->arming_flags;
    out->osd_seq = st->osd_seq;
    out->bb_bytes_written = st->bb_bytes_written;
    out->tick_us = (uint32_t)(cur * 125u);
    out->bb_log_number = c->bb_log_number;
    out->loop_rate_hz = (uint8_t)(c->cfg.loop_rate_hz / 1000u);
    out->flight_mode = st->flight_mode;
    out->vbat_v = st->vbat;
    out->ibat_a = st->ibat;
}

/* MSP / CLI: реальный MSP-мост Betaflight (VCP/RX, CLI через `#`), T-013. */
size_t fc_msp_rx(fc_ctx *c, const uint8_t *in, size_t len) {
    if (!c || !in || len == 0u || !c->cfg.msp.enabled)
        return 0u;
    const size_t accepted = bf_host_msp_rx(in, len);
    c->st.msp_rx_bytes += (uint32_t)accepted;
    c->st.msp_dropped += (uint32_t)(len - accepted);
    return accepted;
}

size_t fc_msp_poll(fc_ctx *c, uint8_t *out, size_t cap) {
    if (!c || !out || cap == 0u || !c->cfg.msp.enabled)
        return 0u;
    const size_t got = bf_host_msp_tx_read(out, cap);
    c->st.msp_tx_bytes += (uint32_t)got;
    return got;
}

size_t fc_msp_tx_pending(const fc_ctx *c) {
    if (!c || !c->cfg.msp.enabled)
        return 0u;
    return bf_host_msp_tx_pending();
}

void fc_msp_disconnect(fc_ctx *c) {
    if (!c)
        return;
    bf_host_msp_disconnect();
}

int fc_msp_service(fc_ctx *c) {
    if (!c || !c->cfg.msp.enabled)
        return 0;
    (void)bf_host_msp_service();
    if (bf_host_reboot_required()) {
        c->st.status_flags |= FC_STATUS_REBOOT_REQUIRED;
        return 1;
    }
    return 0;
}

size_t fc_blackbox_read(fc_ctx *c, uint8_t *out, size_t cap) {
    if (!c || !out || cap == 0u)
        return 0u;
    if (!bf_bb_is_enabled(c))
        return 0u;
    const uint32_t size = fc_blackbox_size(c);
    if (c->bb_read_pos >= size)
        return 0u;
    uint32_t n = size - c->bb_read_pos;
    if ((uint64_t)n > (uint64_t)cap)
        n = (uint32_t)cap;
    const uint32_t got = bf_host_bb_read_abs(c->bb_read_pos, out, n);
    if (got == 0u)
        return 0u;
    c->bb_read_pos += got;
    return (size_t)got;
}

int fc_blackbox_seek(fc_ctx *c, uint32_t addr) {
    if (!c)
        return -1;
    if (!bf_bb_is_enabled(c))
        return -1;
    if (addr > fc_blackbox_capacity(c))
        return -1;
    c->bb_read_pos = addr;
    return 0;
}

uint32_t fc_blackbox_size(const fc_ctx *c) {
    if (!c)
        return 0u;
    if (!bf_bb_is_enabled(c))
        return 0u;
    return bf_host_bb_offset();
}

uint32_t fc_blackbox_capacity(const fc_ctx *c) {
    if (!c)
        return 0u;
    if (!c->cfg.bb.enabled)
        return 0u;
    return bf_flash_normalize_kb(c->cfg.bb.flash_kb) * 1024u;
}

uint32_t fc_blackbox_flash_offset(const fc_ctx *c) {
    if (!c)
        return 0u;
    if (!bf_bb_is_enabled(c))
        return 0u;
    /* FLASHFS-партиция начинается с сектора 0 (raw flash address 0). */
    return 0u;
}

void fc_blackbox_erase(fc_ctx *c) {
    if (!c)
        return;
    if (!bf_bb_is_enabled(c))
        return;
    bf_host_bb_erase();
    c->bb_read_pos = 0u;
    c->bb_chunk_len = 0u;
    c->bb_log_number = 0u;
    c->st.bb_bytes_written = 0u;
}

/* OSD: кадр из MAX7456 VRAM (T-012) + встроенный шрифт-заглушка 13824 Б. */
const fc_osd_frame *fc_osd_get(const fc_ctx *c) {
    if (!c)
        return NULL;
    if (c->cfg.osd.mode == (uint8_t)FC_OSD_MODE_NONE)
        return NULL;
    return &c->osd;
}

const uint8_t *fc_osd_font(const fc_ctx *c, size_t *out_size) {
    if (out_size)
        *out_size = 0u;
    if (!c)
        return NULL;
    if (c->cfg.osd.mode == (uint8_t)FC_OSD_MODE_NONE)
        return NULL;
    if (out_size)
        *out_size = FC_OSD_FONT_BYTES;
    return c->osd_font;
}

int fc_osd_upload_glyph(fc_ctx *c, uint8_t addr, const uint8_t glyph[FC_OSD_GLYPH_BYTES]) {
    if (!c || !glyph)
        return -1;
    memcpy(&c->osd_font[(size_t)addr * FC_OSD_GLYPH_BYTES], glyph, FC_OSD_GLYPH_BYTES);
    if (c->cfg.osd.mode == (uint8_t)FC_OSD_MODE_MAX7456) {
        (void)bf_host_osd_upload_glyph(addr, glyph);
    }
    c->osd.font_rev++;
    return 0;
}

/* Интроспекция. */
typedef struct {
    uint8_t *p;
    size_t n;
} bf_hbuf;

static void hb_u8(bf_hbuf *b, uint8_t v) {
    b->p[b->n++] = v;
}

static void hb_u16(bf_hbuf *b, uint16_t v) {
    b->p[b->n++] = (uint8_t)(v & 0xFFu);
    b->p[b->n++] = (uint8_t)((v >> 8) & 0xFFu);
}

static void hb_i16(bf_hbuf *b, int16_t v) {
    hb_u16(b, (uint16_t)v);
}

static void hb_u32(bf_hbuf *b, uint32_t v) {
    b->p[b->n++] = (uint8_t)(v & 0xFFu);
    b->p[b->n++] = (uint8_t)((v >> 8) & 0xFFu);
    b->p[b->n++] = (uint8_t)((v >> 16) & 0xFFu);
    b->p[b->n++] = (uint8_t)((v >> 24) & 0xFFu);
}

static void hb_i32(bf_hbuf *b, int32_t v) {
    hb_u32(b, (uint32_t)v);
}

static void hb_u64(bf_hbuf *b, uint64_t v) {
    for (int i = 0; i < 8; i++) {
        b->p[b->n++] = (uint8_t)((v >> (8 * i)) & 0xFFu);
    }
}

static void hb_f32(bf_hbuf *b, float v) {
    hb_u32(b, mt_f32_bits(v));
}

uint64_t fc_state_hash(const fc_ctx *c) {
    if (!c)
        return 0u;
    uint8_t buf[1536];
    bf_hbuf b;
    b.p = buf;
    b.n = 0u;

    /* Общий канонический префикс с cleanroom-бэкендом (T-010, A-003):
     * tick/total_ticks, armed/was_armed/arm_lock/flight_mode, флаги, vbat/ibat,
     * motor_cmd/dshot, счётчики OSD/BB/NaN. Остаточные поля ниже — RC-каналы и
     * реальное состояние контура Betaflight. */
    hb_u64(&b, c->st.tick_cur);
    hb_u64(&b, c->st.total_ticks);
    hb_u8(&b, c->st.armed);
    hb_u8(&b, c->st.was_armed);
    hb_u8(&b, c->st.arm_lock);
    hb_u8(&b, c->st.flight_mode);
    hb_u32(&b, c->st.status_flags & ~(FC_STATUS_MSP_CONNECTED | FC_STATUS_REBOOT_REQUIRED));
    hb_u32(&b, c->st.arming_flags & ~(uint32_t)(1u << 13)); /* MSP/CLI flags excluded */
    hb_f32(&b, c->st.vbat);
    hb_f32(&b, c->st.ibat);
    for (int i = 0; i < 4; i++)
        hb_f32(&b, c->st.motor_cmd[i]);
    for (int i = 0; i < 4; i++)
        hb_u16(&b, c->st.dshot[i]);
    hb_u32(&b, c->st.nan_count);
    hb_u32(&b, c->st.osd_seq);
    hb_u32(&b, c->st.bb_bytes_written);

    /* Остаточное состояние Betaflight. */
    hb_u8(&b, c->st.rc.channel_count);
    for (int i = 0; i < 16; i++)
        hb_u32(&b, (uint32_t)c->st.rc.rc_us[i]);
    for (int i = 0; i < 16; i++)
        hb_u8(&b, c->st.rc.switch_state[i]);

    /* Реальное состояние контура Betaflight. */
    const bf_host_state *hs = &c->hs;
    hb_u8(&b, hs->armed);
    hb_u32(&b, hs->arming_flags & ~(uint32_t)(1u << 13));
    hb_u16(&b, hs->flight_mode_flags);
    for (int i = 0; i < 3; i++)
        hb_f32(&b, hs->gyro_dps[i]);
    for (int i = 0; i < 4; i++)
        hb_f32(&b, hs->rc_command[i]);
    for (int i = 0; i < 4; i++)
        hb_u16(&b, hs->rc_data[i]);
    for (int i = 0; i < 4; i++)
        hb_i16(&b, hs->motor_pwm[i]);
    for (int i = 0; i < 4; i++)
        hb_f32(&b, hs->motor_mix[i]);
    for (int i = 0; i < 3; i++) {
        hb_f32(&b, hs->pid_p[i]);
        hb_f32(&b, hs->pid_i[i]);
        hb_f32(&b, hs->pid_d[i]);
        hb_f32(&b, hs->pid_sum[i]);
    }
    hb_f32(&b, hs->mixer_throttle);
    hb_u16(&b, hs->batt_voltage_cv);
    hb_i32(&b, hs->batt_current_ca);
    hb_u32(&b, hs->motor_protocol_enabled);
    hb_u32(&b, hs->motor_hw_enabled);

    /* T-013: RX-провайдер и bidir DShot telemetry / RPM filter. */
    hb_u8(&b, hs->rx_provider);
    hb_u8(&b, hs->serialrx_provider);
    hb_u8(&b, hs->dshot_telemetry_active);
    hb_u8(&b, hs->rpm_filter_enabled);
    for (int i = 0; i < 4; i++) {
        hb_u16(&b, hs->dshot_erpm[i]);
        hb_u8(&b, hs->dshot_temp_c[i]);
        hb_f32(&b, hs->dshot_rpm[i]);
        hb_f32(&b, hs->motor_freq_hz[i]);
    }

    /* T-011: состояние IMU/vSPI (детект, сырые counts, accADC, attitude, регистры). */
    hb_u8(&b, hs->gyro_hw);
    hb_u8(&b, hs->acc_hw);
    hb_u8(&b, hs->acc_updated);
    for (int i = 0; i < 3; i++)
        hb_i16(&b, hs->gyro_raw[i]);
    for (int i = 0; i < 3; i++)
        hb_i16(&b, hs->acc_raw[i]);
    for (int i = 0; i < 3; i++)
        hb_f32(&b, hs->acc_adc[i]);
    hb_f32(&b, hs->acc_1g);
    hb_i16(&b, hs->attitude_roll);
    hb_i16(&b, hs->attitude_pitch);
    hb_i16(&b, hs->attitude_yaw);
    {
        bf_host_imu_info info;
        bf_host_imu_info_get(&info);
        hb_u8(&b, info.chip_model);
        hb_u8(&b, info.whoami);
        hb_u8(&b, info.reg_bank);
        hb_u8(&b, info.init_status);
        hb_u32(&b, info.reg_writes);
        hb_u32(&b, info.reg_reads);
        hb_u32(&b, info.xfer_bytes);
        hb_u32(&b, info.init_bytes);
    }

    /* T-015: состояние полной модели IMU-шума/вибраций (RNG-потоки, OU bias,
     * фазы моторов, фильтры AAF/UI/резонансы, misalignment, статус). */
    {
        uint8_t ms[512];
        const size_t mn = bf_host_imu_model_state(ms, sizeof(ms));
        hb_u32(&b, (uint32_t)mn);
        if (mn > 0u && b.n + mn <= sizeof(buf)) {
            memcpy(&b.p[b.n], ms, mn);
            b.n += mn;
        }
    }

    return mt_xxh64(buf, b.n, 0u);
}

void fc_get_stats(const fc_ctx *c, fc_stats *out) {
    if (!out)
        return;
    memset(out, 0, sizeof(*out));
    if (!c)
        return;
    out->loop_rate_hz = c->cfg.loop_rate_hz;
    out->bb_bytes = c->st.bb_bytes_written;
    out->msp_rx_bytes = c->st.msp_rx_bytes;
    out->msp_tx_bytes = c->st.msp_tx_bytes;
    out->msp_dropped = c->st.msp_dropped;
}

const char *fc_version_string(void) {
    return "fc_sitl 2.0 / Betaflight 4.5.1 (desktop host-HAL)";
}

uint32_t fc_abi_version(void) {
    return FC_SITL_ABI_VERSION;
}
