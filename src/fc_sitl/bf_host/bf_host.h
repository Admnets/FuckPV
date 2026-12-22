/* SPDX-License-Identifier: GPL-3.0-or-later */
/* bf_host.h — внутренний интерфейс host-HAL библиотеки fc_sitl_bf
 * (Betaflight 4.5.1, desktop, ADR-025 / T-008).
 *
 * Заголовок не включает заголовков Betaflight (контракт check_deps для
 * модуля fc_sitl). Реализация BF-зависимой части — в bf-src (патч-сет,
 * src/main/target/SITL/fc_host.c), где доступны глобальные объекты BF.
 */
#ifndef FC_SITL_BF_HOST_H
#define FC_SITL_BF_HOST_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define BF_HOST_PARITY_VERSION 1u
/* Троица флагов ADR-040: 0 = дефолт (вкл), 1 = вкл, 2 = выкл. */
#define BF_PARITY_FLAG_DEFAULT 0u
#define BF_PARITY_FLAG_ON 1u
#define BF_PARITY_FLAG_OFF 2u

/* T-131/ADR-040: плоская POD-копия приватного fc_parity_profile без вложенных
 * фильтров. Определена здесь, чтобы bf-src (fc_host.c) не включал заголовки
 * более высокого уровня и не нарушал правила check_deps. Поля — в тех же
 * единицах и с теми же именами, что и в fc_parity.h v1. */
typedef struct {
    uint32_t struct_size;
    uint32_t version;
    uint8_t rates_type;
    float rc_rate[3];
    float rate[3];
    float expo[3];
    float rate_limit[3];
    float pid_p[3];
    float pid_i[3];
    float pid_d[3];
    float pid_ff[3];
    float d_min[3];
    uint8_t iterm_relax;
    uint8_t iterm_relax_type;
    float iterm_relax_cutoff_hz;
    uint8_t tpa_mode;
    float tpa_rate_pct;
    float tpa_breakpoint_us;
    float tpa_low_rate_pct;
    float tpa_low_breakpoint_us;
    uint8_t tpa_low_always;
    uint8_t anti_gravity;
    float anti_gravity_gain;
    float anti_gravity_cutoff_hz;
    float anti_gravity_p_gain;
    uint8_t airmode_off_mix_scaling;
    float gyro_lpf_min_hz;
    float gyro_lpf_max_hz;
    float gyro_lpf_expo;
    float gyro_lpf2_hz;
    float dterm_lpf_min_hz;
    float dterm_lpf_max_hz;
    float dterm_lpf_expo;
    float dterm_lpf2_hz;
    float d_min_gain;
    float d_min_advance;
    uint8_t dyn_lpf;
    uint8_t use_d_min;
    uint8_t rc_smoothing_mode;
    float rc_smoothing_auto_factor;
    float rc_smoothing_setpoint_cutoff_hz;
    float rc_smoothing_throttle_cutoff_hz;
    float rc_smoothing_feedforward_cutoff_hz;
    float feedforward_smooth_pct;
    float feedforward_jitter;
    float feedforward_boost;
    float feedforward_max_rate_pct;
    float yaw_lpf_hz;
    float pid_sum_limit;
    float pid_sum_limit_yaw;
    float iterm_limit;
    float iterm_windup_pct;
    uint8_t throttle_boost;
    float throttle_boost_pct;
    float throttle_boost_cutoff_hz;
    float mincheck_us;
    float minthrottle_us;
    float maxthrottle_us;
    float mincommand_us;
    float motor_idle;
    float motor_range;
    float sag_compensation;
    float rc_center_us;
    float rc_deadband_us;
    float rc_trim_us[3];
    uint16_t rx_rate_hz;
} bf_host_parity_cfg;

/* Виртуальные часы host-HAL: состояние задаётся фасадом перед каждым тиком. */
void bf_host_reset(void);
void bf_host_set_tick(uint64_t tick);
uint64_t bf_host_tick(void);
uint32_t bf_host_time_us(void);

/* Идентификатор сборки Betaflight (из build/version.o, доказывает линковку
 * реальных объектов upstream). Возвращает "SITL"/ревизию или безопасный
 * дефолт, если символ не слинкован. */
const char *bf_host_target_name(void);
const char *bf_host_build_revision(void);

/* Инициализация реального цикла Betaflight (pgResetAll + host-config +
 * sensors/gyro/acc + pid/mixer/rx/tasks). Возвращает 0 при успехе. */
typedef struct {
    uint32_t loop_rate_hz; /* 2000 / 4000 / 8000 (сетка fc_step 8 kHz) */
    uint8_t motor_count;   /* ожидается 4 (quad X)                 */
    uint8_t motor_pole_pairs;

    /* T-011: vSPI + регистровые модели ICM42688P/BMI270. */
    uint8_t gyro_model;   /* fc_gyro_model: 0 ideal(ICM), 1 ICM, 2 BMI */
    uint8_t imu_mode;     /* fc_imu_mode */
    uint8_t gyro_spi_bus; /* 1..6 (0 => 1)                       */
    uint8_t reserved0;
    uint32_t gyro_spi_hz; /* fc_bus_params.gyro_spi_hz           */
    float bus_latency_us;
    float bus_jitter_us;
    uint32_t bus_drop_ppm;
    uint64_t master_seed;
    float gyro_fsr_dps;
    float accel_fsr_g;
    uint32_t odr_hz;
    float gyro_arw_dps_sqrthz;
    float gyro_bias0_dps;
    float gyro_temp_coeff_dps_per_c;
    float temperature_c;
    float accel_noise_density_mps2_sqrthz;

    /* T-012: OSD (MAX7456 на vSPI). */
    uint8_t osd_enabled;      /* osd.mode == MAX7456 (реальный OSD-путь) */
    uint8_t osd_video_ntsc;   /* 1 = NTSC, 0 = PAL */
    uint8_t osd_los;          /* simulate loss-of-signal */
    uint8_t osd_invert;       /* инверсия пикселей */
    uint8_t osd_black_level;  /* 0..3 */
    uint8_t osd_white_level;  /* 0..3 */
    uint8_t osd_framerate_hz; /* 1..60 */
    uint8_t osd_spi_bus;      /* 1..6 */
    uint8_t reserved1[3];
    uint32_t osd_spi_hz;

    /* T-012: Blackbox / W25Q128 на vSPI. */
    uint8_t bb_enabled;         /* bb.enabled && device == FLASH */
    uint8_t bb_device;          /* fc_bb_device */
    uint8_t bb_sample_rate_div; /* 1..16 */
    uint8_t bb_high_resolution;
    uint8_t flash_spi_bus; /* 1..6 */
    uint8_t reserved2[3];
    uint32_t flash_spi_hz;
    uint32_t flash_kb;

    /* T-013: MSP/CLI VCP, CRSF RX, bidir DShot telemetry + RPM filter. */
    uint8_t rx_proto; /* fc_rx_proto: 0 CRSF, 1 MSP, 2 NONE */
    uint8_t enable_dshot_telemetry;
    uint8_t enable_rpm_filter;
    uint8_t reserved3;
    uint16_t rx_rate_hz; /* 250/500 */
    uint16_t rx_channel_count;
    uint16_t msp_rx_ring; /* 0 -> default */
    uint16_t msp_tx_ring; /* 0 -> default */

    /* T-015: полная модель IMU-шума/вибраций (fc_imu_params/fc_vibration_params). */
    float gyro_bias_instability_dps;
    float gyro_bias_tau_s;
    float gyro_scale_error_ppm;
    float gyro_misalignment_mrad;
    float accel_bias_mps2;
    float accel_scale_error_ppm;
    uint16_t aaf_cutoff_hz;
    uint8_t ui_filter_bw;
    uint8_t quantize;
    uint8_t clamp_enable;
    uint8_t reserved4;
    float motor_harmonic_dps[4][3];
    float blade_count[4];
    float imbalance[4];
    float frame_resonance_hz[3];
    float frame_q[3];
    float frame_coupling_dps;
    float broadband_dps;
    float accel_vibration_mps2;
    float rotor_min_hz;
    float rotor_max_hz;

    /* T-018: режим OSD (fc_osd_mode: 0 MAX7456, 1 MSP DisplayPort, 2 NONE). */
    uint8_t osd_mode;

    /* T-131/ADR-040: канонический приватный профиль (fc_parity_default()).
     * фасад заполняет его перед bf_host_init(); host-HAL пишет поля в реальные
     * PG Betaflight 4.5.1 (pidProfile/controlRateProfile/mixerConfig/
     * rxConfig/gyroConfig/motorConfig). Публичный fc_config не меняется. */
    bf_host_parity_cfg parity;

    /* T-133: явно выключить air mode (FEATURE_AIRMODE) при старте host-HAL.
     * 0 = штатный BF (air mode включён по умолчанию, golden hover_bf не
     * меняется); 1 = паритетный прогон T-133 (ADR-040: cleanroom применяет
     * airmode-off mix scaling). */
    uint8_t disable_airmode;
    uint8_t reserved5[3];
} bf_host_init_cfg;

int bf_host_init(const bf_host_init_cfg *cfg);

/* T-131: записать профиль в PG (используется в bf_host_init и в тестах
 * readback «профиль -> PG»). Требует struct_size/version v1. */
void bf_host_parity_apply(const bf_host_parity_cfg *p);
/* Прочитать фактические значения PG обратно в профиль (тесты/интроспекция). */
void bf_host_parity_readback(bf_host_parity_cfg *out);
/* Точное (до усечения до целых мкс) значение моторного выхода в порядке BF
 * RR,FR,RL,FL; host_motor_pwm остаётся целочисленным для совместимости. */
void bf_host_motor_float_get(float out[4]);

/* T-133: фактическое состояние air mode в BF (FEATURE_AIRMODE или активный
 * BOXAIRMODE); 1 = включён, 0 = выключен. Для паритетных тестов обязан быть 0. */
int bf_host_airmode_enabled(void);

/* vSPI/IMU host-модель (T-011). Реализация — в bf-src (fc_vspi.c). */
int bf_host_vspi_configure(const bf_host_init_cfg *cfg);
void bf_host_vspi_imu_update(const float gyro_rad_s[3], const float accel_m_s2[3]);

/* T-015: полная детерминированная модель шума/вибраций IMU
 * (реализация — src/fc_sitl/bf_host/bf_imu_model.c, линкуется в fc_sitl_bf).
 * Все параметры берутся из bf_host_init_cfg (cfg->imu / cfg->vib); потоки
 * RNG выводятся из master_seed (xoshiro256** / SplitMix64 core_math). */
void bf_host_imu_model_configure(const bf_host_init_cfg *cfg);
void bf_host_imu_set_drive(const float motor_cmd[4], const float esc_erpm[4], uint8_t pole_pairs,
                           float temperature_c, uint8_t temp_valid);
void bf_host_imu_model_step(float gyro_rad_s[3], float accel_m_s2[3]);
float bf_host_imu_bus_jitter(float jitter_us);
uint32_t bf_host_imu_status(void);
size_t bf_host_imu_model_state(uint8_t *out, size_t cap);

/* Принудительный DISARM (безопасный сброс при рассинхроне тика). */
void bf_host_force_disarm(void);

/* Один шаг контура (сетка 8 кГц): входы в рамке Betaflight (gyro/accel —
 * в системе координат датчика BF), RC-каналы в порядке Betaflight (AETR,
 * AUX1=индекс 4), напряжение/ток батареи в СИ. Вызывает scheduler() BF. */
void bf_host_step(const float gyro_rad_s[3], const float accel_m_s2[3], const uint16_t rc_us[16],
                  uint8_t rc_channels, float vbat_v, float ibat_a);

/* T-013: вход виртуальных ESC для bidir DShot (eRPM, °C) на ближайший тик. */
void bf_host_set_esc_telemetry(const float esc_erpm[4], const float esc_temp_c[4]);

/* Сырые выходы моторного слоя BF (PWM-значение минус idlePulse =
 * mincommand; для нашего host-HAL 0..1000). Индекс — порядок BF:
 * 0=RR, 1=FR, 2=RL, 3=FL. */
int16_t bf_host_motor_get_pwm(int index);
uint8_t bf_host_motor_count(void);

/* Канонический снимок состояния контура BF для fc_state_hash. */
typedef struct {
    uint8_t armed;
    uint8_t reserved0[3];
    uint32_t arming_flags;
    uint16_t flight_mode_flags;
    uint16_t reserved1;
    float gyro_dps[3];    /* filtered gyro (BF axes), deg/s      */
    float rc_command[4];  /* ROLL, PITCH, YAW, THROTTLE          */
    uint16_t rc_data[16]; /* ROLL, PITCH, YAW, THROTTLE          */
    int16_t motor_pwm[4]; /* порядок BF RR,FR,RL,FL (0..1000)    */
    float motor_mix[4];   /* значения до микшер-масштабирования? */
    float pid_p[3];
    float pid_i[3];
    float pid_d[3];
    float pid_sum[3];
    float mixer_throttle;
    uint16_t batt_voltage_cv;
    int32_t batt_current_ca;
    uint32_t motor_protocol_enabled;
    uint32_t motor_hw_enabled;

    /* T-011: IMU/vSPI состояние (для тестов и хеша). */
    uint8_t gyro_hw; /* gyroHardware_e                      */
    uint8_t acc_hw;  /* accelerationSensor_e                */
    uint8_t acc_updated;
    uint8_t reserved2;
    int16_t gyro_raw[3]; /* последние сырые counts (BF axes)    */
    int16_t acc_raw[3];
    float acc_adc[3]; /* фильтрованный accADC (counts)       */
    float acc_1g;
    int16_t attitude_roll; /* decidegrees                         */
    int16_t attitude_pitch;
    int16_t attitude_yaw;
    uint16_t reserved3;

    /* T-013: CRSF RX и bidir DShot telemetry/RPM filter. */
    uint8_t rx_provider;       /* Betaflight rxProvider_e               */
    uint8_t serialrx_provider; /* Betaflight rx_spi_protocol/serialrx  */
    uint8_t dshot_telemetry_active;
    uint8_t rpm_filter_enabled;
    uint8_t dshot_temp_c[4]; /* extended telemetry temp, deg C       */
    uint32_t host_rx_frames; /* CRSF frames emitted by virtual RX    */
    uint16_t dshot_erpm[4];  /* getDshotErpm(), units of 100 eRPM    */
    uint16_t reserved4;
    float dshot_rpm[4];     /* mechanical RPM (BF motor order)      */
    float motor_freq_hz[4]; /* RPM filter frequency, Hz             */
} bf_host_state;

void bf_host_get_state(bf_host_state *st);

/* T-011: интроспекция vSPI/IMU (модель чипа, WHO_AM_I, детект, метрики). */
typedef struct {
    uint8_t chip_model;    /* 1=ICM42688P, 2=BMI270               */
    uint8_t gyro_hardware; /* gyroHardware_e                      */
    uint8_t acc_hardware;  /* accelerationSensor_e                */
    uint8_t detected_gyro; /* mpuSensor_e                         */
    uint8_t whoami;
    uint8_t reg_bank;
    uint8_t init_status; /* pwr_on (1)                          */
    uint8_t reserved;
    uint32_t reg_writes;
    uint32_t reg_reads;
    uint32_t xfer_bytes;
    uint32_t init_bytes;
    int16_t last_gyro_counts[3];
    int16_t last_acc_counts[3];
} bf_host_imu_info;

void bf_host_imu_info_get(bf_host_imu_info *out);

/* T-012: снимок виртуального MAX7456 (VRAM 480 байт PAL, статус/флаги). */
typedef struct {
    uint8_t present;
    uint8_t detected;
    uint8_t video_pal;
    uint8_t video_ntsc;
    uint8_t los;
    uint8_t invert;
    uint8_t rows;        /* 16 (PAL) / 13 (NTSC) */
    uint8_t device_type; /* 0 = MAX7456, 1 = AT7456 */
    uint8_t vm0;
    uint8_t vm1;
    uint8_t dmm;
    uint8_t osdm;
    uint32_t reg_reads;
    uint32_t reg_writes;
    uint32_t xfer_bytes;
    /* T-078: поколение NVM MAX7456 (инкремент на WRITE_NVR/инициализацию
     * шрифта) — фасад синхронизирует fc_osd_font/font_rev после MSP-загрузки. */
    uint32_t nvm_generation;
    uint8_t vram[480]; /* PAL-раскладка 30x16 (для NTSC первые 390) */
    /* T-018: MSP DisplayPort — реконструированная канва из MSP_DP-кадров
     * (WRITE_STRING/CLEAR_SCREEN/DRAW_SCREEN) реального displayport_msp.c. */
    uint8_t dp_attr[480]; /* attr по раскладке MSP DP (bit6 blink, bits1:0 font) */
    uint8_t dp_active;
    uint32_t dp_frames;        /* MSP_DP_DRAW_SCREEN */
    uint32_t dp_write_strings; /* MSP_DP_WRITE_STRING */
    uint32_t dp_sys_writes;    /* MSP_DP_SYS */
    uint32_t dp_clear_screens; /* MSP_DP_CLEAR_SCREEN */
    uint32_t dp_bad_frames;    /* CRC/разбор ошибки */
} bf_host_osd_info;

void bf_host_osd_info_get(bf_host_osd_info *out);
/* T-018: заполняет out MSP DisplayPort-состоянием (если активен MSP_DP). */
int bf_host_osd_dp_info_fill(bf_host_osd_info *out);

/* T-012: тестовые хуки vSPI для MAX7456/W25Q128 (вне тика). */
int bf_host_vspi_osd_read_reg(uint8_t reg, uint8_t *out);
int bf_host_vspi_osd_write_reg(uint8_t reg, uint8_t value);
int bf_host_vspi_osd_read_burst(uint8_t reg, uint8_t *out, int len);
int bf_host_vspi_osd_read_nvm(uint8_t addr, uint8_t out[54]);
/* T-078: инициализация NVM виртуального MAX7456 встроенным шрифтом (13824 Б). */
int bf_host_osd_font_init(const uint8_t *font, size_t len);
int bf_host_flash_raw_cmd(const uint8_t *tx, uint8_t *rx, int len);
int bf_host_flash_raw_cmd2(const uint8_t *tx1, int len1, const uint8_t *tx2, uint8_t *rx2,
                           int len2);
uint32_t bf_host_flash_size_bytes(void);

/* T-012: Blackbox (flashfs/blackbox BF-слой) и OSD-font через драйвер. */
uint32_t bf_host_bb_offset(void);
uint32_t bf_host_bb_read_abs(uint32_t offset, uint8_t *out, uint32_t len);
void bf_host_bb_erase(void);
void bf_host_bb_reinit(void);
int bf_host_osd_upload_glyph(uint8_t addr, const uint8_t glyph[54]);
int bf_host_osd_is_detected(void);
void bf_host_osd_invert_cfg(uint8_t invert);
void bf_host_osd_brightness_cfg(uint8_t black, uint8_t white);

/* Тестовые хуки vSPI (только smoke/unit; вне тика). */
int bf_host_vspi_write_reg(uint8_t reg, uint8_t value);
int bf_host_vspi_read_reg(uint8_t reg, uint8_t *out);
int bf_host_vspi_read_burst(uint8_t reg, uint8_t *out, int len);
int bf_host_vspi_write_burst(uint8_t reg, const uint8_t *data, int len);
void bf_host_vspi_set_bank(uint8_t bank);
int bf_host_vspi_test_detect(uint8_t chip_model, uint8_t whoami_override);

/* Границы данных/метаданных BF (секции bf_data, bf_data_rl, bf_data_r,
 * bf_bss) для детерминированного soft-reset между прогонами: data-регионы
 * восстанавливаются из снимка, bss обнуляется. Возвращает 0 при успехе. */
#define BF_HOST_MAX_DATA_REGIONS 3
typedef struct {
    void *start;
    size_t size;
} bf_host_mem_region;

int bf_host_get_regions(bf_host_mem_region data[BF_HOST_MAX_DATA_REGIONS], int *data_count,
                        bf_host_mem_region bss[1], int *bss_count);

/* T-013: MSP/CLI VCP вход/выход (host-мост). */
size_t bf_host_msp_rx(const uint8_t *in, size_t len);
size_t bf_host_msp_tx_read(uint8_t *out, size_t cap);
size_t bf_host_msp_tx_pending(void);
void bf_host_msp_disconnect(void);
int bf_host_reboot_required(void);
int bf_host_msp_connected(void);
/* T-147: фоновая обработка VCP MSP/CLI (аналог TASK_SERIAL) без scheduler(). */
int bf_host_msp_service(void);

/* T-013: тестовые хуки (вне тика). */
int bf_host_uart2_rx_push(const uint8_t *data, size_t len);
int bf_host_dshot_codec_test(uint16_t value12, uint16_t *decoded_out);
const char *bf_host_rx_provider_name(void);

#ifdef __cplusplus
}
#endif

#endif /* FC_SITL_BF_HOST_H */
