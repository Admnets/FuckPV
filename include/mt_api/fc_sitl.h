/*
 * mt_api/fc_sitl.h — public C ABI of the fc_sitl module (Betaflight 4.5.x SITL).
 *
 * Module owner: Agent 02. Status: candidate v2, extends INTERFACES_BASELINE §5.
 * License of the implementation: GPL-3.0-or-later (Betaflight is GPL-3.0).
 *
 * Design rules:
 *  - one FC instance per process (Betaflight uses process-wide globals; see report §8);
 *  - all time comes from the caller's tick; the module never reads a wall clock;
 *  - no allocation inside fc_step(); all buffers are owned by fc_ctx;
 *  - pointers returned in fc_outputs are valid until the next fc_step()/fc_reset();
 *  - every function is deterministic for a given (config, seed, input stream).
 *
 * Units: SI (m, s, rad, V, A). Sensor frames are Betaflight sensor frames, not
 * necessarily the FRD frame of core_physics; see fc_board_params.sensor_rot_*.
 */

#ifndef MT_API_FC_SITL_H
#define MT_API_FC_SITL_H

#include <stdint.h>
#include <stddef.h>

#include "mt_api/mt_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Opaque instance. One per process; see the singleton note in report §8. */
typedef struct fc_ctx fc_ctx;

#define FC_SITL_ABI_VERSION      3u   /* v3 (ADR-031): append-only fc_config.tune */
#define FC_SITL_API_MAJOR        1u
#define FC_SITL_API_MINOR        46u   /* mirrors Betaflight MSP API 1.46 (4.5.1) */

#define FC_OSD_COLS              30
#define FC_OSD_ROWS              16
#define FC_OSD_HD_COLS           53
#define FC_OSD_HD_ROWS           20
#define FC_OSD_GLYPH_COUNT       256
#define FC_OSD_GLYPH_BYTES       54    /* 12x18 pixels x 2 bit = 54 bytes */
#define FC_OSD_FONT_BYTES        (FC_OSD_GLYPH_COUNT * FC_OSD_GLYPH_BYTES)

#define FC_MSP_MAX_PAYLOAD       255
#define FC_MSP_RX_RING_DEFAULT   4096
#define FC_MSP_TX_RING_DEFAULT   8192
#define FC_BB_CHUNK_MAX          512
#define FC_DEFAULT_FLASH_MB      16

/* ------------------------------------------------------------------------- */
/* Enumerations                                                              */
/* ------------------------------------------------------------------------- */

typedef enum {
    FC_PROFILE_LOW    = 0,   /* 2k/2k, reduced feature set, WASM-safe      */
    FC_PROFILE_MEDIUM = 1,   /* 4k/4k                                      */
    FC_PROFILE_HIGH   = 2    /* 8k/8k, default on desktop                  */
} fc_profile;

typedef enum {
    FC_LOOP_2K = 2000,
    FC_LOOP_4K = 4000,
    FC_LOOP_8K = 8000
} fc_loop_rate;

typedef enum {
    FC_GYRO_IDEAL     = 0,   /* no noise / no vibration, for unit tests    */
    FC_GYRO_ICM42688P = 1,
    FC_GYRO_BMI270    = 2
} fc_gyro_model;

typedef enum {
    FC_IMU_EXTERNAL = 0,     /* caller supplies already-noisy raw values   */
    FC_IMU_INTERNAL = 1      /* fc_sitl synthesises noise/vibration        */
} fc_imu_mode;

typedef enum {
    FC_OSD_MODE_MAX7456 = 0,
    FC_OSD_MODE_MSP_DP  = 1,
    FC_OSD_MODE_NONE    = 2
} fc_osd_mode;

typedef enum {
    FC_RX_CRSF = 0,
    FC_RX_MSP  = 1,
    FC_RX_NONE = 2
} fc_rx_proto;

typedef enum {
    FC_BB_DEVICE_NONE   = 0,
    FC_BB_DEVICE_FLASH  = 1,
    FC_BB_DEVICE_SERIAL = 2
} fc_bb_device;

typedef enum {
    FC_VIDEO_PAL  = 0,
    FC_VIDEO_NTSC = 1
} fc_video_system;

typedef enum {
    FC_FLIGHT_MODE_DISARMED = 0,
    FC_FLIGHT_MODE_ARMED    = 1,
    FC_FLIGHT_MODE_FAILSAFE = 2
} fc_flight_mode;

/* fc_outputs.status_flags */
#define FC_STATUS_ARMED              (1u << 0)
#define FC_STATUS_FAILSAFE           (1u << 1)
#define FC_STATUS_BLACKBOX_ACTIVE    (1u << 2)
#define FC_STATUS_BLACKBOX_FULL      (1u << 3)
#define FC_STATUS_MSP_CONNECTED      (1u << 4)
#define FC_STATUS_REBOOT_REQUIRED    (1u << 5)
#define FC_STATUS_OSD_LOS           (1u << 6)
#define FC_STATUS_GYRO_OVERFLOW      (1u << 7)
#define FC_STATUS_CONFIG_DIRTY       (1u << 8)
#define FC_STATUS_MOTOR_TEST_ACTIVE  (1u << 9)

/* fc_sensors.valid_mask */
#define FC_SENSOR_VALID_GYRO        (1u << 0)
#define FC_SENSOR_VALID_ACCEL       (1u << 1)
#define FC_SENSOR_VALID_VBAT        (1u << 2)
#define FC_SENSOR_VALID_IBAT        (1u << 3)
#define FC_SENSOR_VALID_BARO        (1u << 4)
#define FC_SENSOR_VALID_MAG         (1u << 5)
#define FC_SENSOR_VALID_RPM         (1u << 6)
#define FC_SENSOR_VALID_TEMP        (1u << 7)
#define FC_SENSOR_TRUTH_IN_GYRO     (1u << 8)  /* gyro_rad_s is clean truth  */
#define FC_SENSOR_TRUTH_IN_ACCEL    (1u << 9)  /* accel_m_s2 is clean truth  */

/* fc_osd_frame.flags */
#define FC_OSD_FLAG_PAL             (1u << 0)
#define FC_OSD_FLAG_LOS             (1u << 1)
#define FC_OSD_FLAG_INVERT          (1u << 2)
#define FC_OSD_FLAG_HD              (1u << 3)

/* fc_osd_frame.attr — same bit layout as MSP DisplayPort attribute byte.
 * bit7 must stay 0 (protocol version), bit6 blink, bits1:0 font/severity bank. */
#define FC_OSD_ATTR_SEVERITY_MASK   0x03u
#define FC_OSD_ATTR_FONT_MASK       0x03u
#define FC_OSD_ATTR_BLINK           0x40u
#define FC_OSD_ATTR_VERSION         0x80u

/* ------------------------------------------------------------------------- */
/* Configuration                                                             */
/* ------------------------------------------------------------------------- */

typedef struct {
    /* Gyro noise model, datasheet-style values. See imu_model.md §2. */
    float gyro_arw_dps_sqrthz;          /* rate noise density, °/s/√Hz        */
    float gyro_bias_instability_dps;    /* 1/f plateau, °/s                   */
    float gyro_bias_tau_s;              /* Gauss-Markov correlation time, s   */
    float gyro_bias0_dps;               /* residual turn-on bias after cal    */
    float gyro_scale_error_ppm;
    float gyro_misalignment_mrad;       /* axis-to-axis, 1 sigma              */
    float gyro_fsr_dps;                 /* 2000 (ICM42688P/BMI270)            */

    /* Accelerometer */
    float accel_noise_density_mps2_sqrthz;
    float accel_bias_mps2;
    float accel_scale_error_ppm;
    float accel_fsr_g;                  /* 16                                 */

    /* Common */
    float temperature_c;
    float temp_coeff_dps_per_c;         /* gyro zero drift, °/s per °C        */
    uint16_t odr_hz;                    /* 8000 / 4000 / 2000 / 3200 (BMI270) */
    uint16_t aaf_cutoff_hz;             /* 258 / 536 / 997 / 1962             */
    uint8_t  ui_filter_bw;              /* ICM42688P UI_FILT_BW, 0..15        */
    uint8_t  quantize;                  /* 0/1                                */
    uint8_t  clamp_enable;              /* 0/1                                */
    uint8_t  reserved0[3];
} fc_imu_params;

typedef struct {
    /* Per-motor harmonic amplitudes at full throttle, °/s.
     * index 0 = 1x rotation, 1 = 2x rotation, 2 = blade-pass. */
    float motor_harmonic_dps[4][3];
    float blade_count[4];
    float imbalance[4];                 /* 0..1, scales 1x/2x amplitudes      */

    /* Frame modes: 80..250 Hz, Q 5..25. */
    float frame_resonance_hz[3];
    float frame_q[3];
    float frame_coupling_dps;           /* excitation gain, °/s per unit      */

    float broadband_dps;                /* white vibration floor, °/s RMS     */
    float accel_vibration_mps2;
    float rotor_min_hz;
    float rotor_max_hz;
} fc_vibration_params;

typedef struct {
    uint32_t gyro_spi_hz;               /* 24000000                            */
    uint32_t osd_spi_hz;                /* 10000000                            */
    uint32_t flash_spi_hz;              /* 24000000                            */
    float    latency_us;                /* nominal bus latency                 */
    float    jitter_us;                 /* +/- uniform jitter                  */
    uint32_t drop_ppm;                  /* artificial transfer errors          */
} fc_bus_params;

typedef struct {
    char     target[8];                 /* "SITL"                              */
    char     craft_name[16];
    uint8_t  cell_count;                /* 1..6                                */
    uint8_t  motor_pole_pairs;          /* eRPM = mechanical RPM * pole pairs, 7 */
    uint8_t  gyro_spi_bus;              /* 1..6                                */
    uint8_t  osd_spi_bus;
    uint8_t  flash_spi_bus;
    uint16_t flash_size_mb;             /* 16 for W25Q128                      */
    float    vbat_scale;                /* Betaflight vbat_scale, default 110  */
    float    amperage_scale;            /* mV/A                                */

    /* Row-major 3x3 mapping from core_physics FRD to the Betaflight sensor
     * frame. Default is calibrated by the AHRS integration test; do not
     * hard-code signs in mt_app. */
    float    sensor_rot_gyro[9];
    float    sensor_rot_acc[9];
    float    sensor_sign_gyro[3];       /* final per-axis sign, +1/-1          */
    float    sensor_sign_acc[3];
} fc_board_params;

typedef struct {
    uint8_t mode;                       /* fc_osd_mode                         */
    uint8_t cols;                       /* 30 (or 53 for HD)                   */
    uint8_t rows;                       /* 16 (or 20 for HD)                   */
    uint8_t video_system;               /* fc_video_system                     */
    uint8_t framerate_hz;               /* 1..60, default 12                   */
    uint8_t invert;
    uint8_t black_level;                /* 0..3                                */
    uint8_t white_level;                /* 0..3                                */
    uint8_t los;                        /* simulate loss-of-signal             */
    uint8_t font_bank;
} fc_osd_params;

typedef struct {
    uint8_t  enabled;
    uint8_t  device;                    /* fc_bb_device                        */
    uint8_t  sample_rate_div;           /* log every N FC loops, 1..16         */
    uint8_t  high_resolution;
    uint32_t flash_kb;
} fc_bb_params;

typedef struct {
    uint8_t  enabled;
    uint16_t rx_ring;
    uint16_t tx_ring;
    uint8_t  api_major;
    uint8_t  api_minor;
} fc_msp_params;

/* Optional control-loop tuning for the clean-room FC backend (ADR-031).
 * Zero field => default constant of the profile (current behaviour preserved).
 * The betaflight backend ignores this block: it uses Betaflight's own
 * pidProfile/filter configuration (ADR-026). Axes: 0 roll, 1 pitch, 2 yaw. */
typedef struct {
    float pid_kp[3];                    /* 0 => default (0.08/0.08/0.12)       */
    float pid_ki[3];                    /* 0 => default (0.20/0.20/0.30)       */
    float pid_kd[3];                    /* 0 => default (0.0008/0.0008/0.0005) */
    float pid_kff[3];                   /* 0 => default (0.03/0.03/0.02)       */
    float gyro_lpf_hz;                  /* 0 => default 200 Hz                 */
    float gyro_lpf_q;                   /* 0 => default 0.70710678             */
    float dterm_lpf_hz;                 /* 0 => default 100 Hz                 */
    float reserved;                     /* 0                                   */
} fc_tune_params;

typedef struct {
    uint8_t  proto;                     /* fc_rx_proto                         */
    uint16_t rate_hz;                   /* 250 CRSF, 500 ELRS                  */
    uint32_t baud;                      /* 420000                              */
    uint8_t  channel_count;             /* 16                                  */
} fc_rx_params;

typedef struct {
    uint32_t struct_size;               /* = sizeof(fc_config)                 */
    uint32_t abi_version;               /* = FC_SITL_ABI_VERSION               */
    uint64_t master_seed;               /* all RNG streams derive from it      */

    uint8_t  profile;                   /* fc_profile: 0 low, 1 medium, 2 high  */
    uint8_t  gyro_model;                /* fc_gyro_model                       */
    uint8_t  imu_mode;                  /* fc_imu_mode                         */
    uint8_t  enable_gps;
    uint8_t  enable_baro;
    uint8_t  enable_mag;
    uint8_t  enable_rpm_filter;
    uint8_t  enable_dshot_telemetry;
    uint8_t  enable_cms;
    uint8_t  enable_beeper;
    uint8_t  enable_led;
    uint8_t  factory_reset;
    uint8_t  reserved0[3];

    uint16_t loop_rate_hz;              /* Гц: 2000 / 4000 / 8000 (fc_loop_rate) */

    fc_imu_params       imu;
    fc_vibration_params vib;
    fc_bus_params       bus;
    fc_board_params     board;
    fc_osd_params       osd;
    fc_bb_params        bb;
    fc_msp_params       msp;
    fc_rx_params        rx;
    /* --- append-only (v3, ADR-031) --- */
    fc_tune_params      tune;
} fc_config;

/* ------------------------------------------------------------------------- */
/* Per-tick sensor input                                                     */
/* ------------------------------------------------------------------------- */

typedef struct {
    mt_tick_t tick;                     /* 8 kHz grid tick                     */

    /* Baseline fields (INTERFACES_BASELINE §5). In FC_IMU_INTERNAL mode these
     * are clean truth when the corresponding TRUTH_IN_* bit is set. */
    mt_vec3 gyro_rad_s;                 /* Betaflight gyro frame, rad/s        */
    mt_vec3 accel_m_s2;                 /* specific force, Betaflight acc frame;
                                         * at rest ≈ (0,0,+9.80665)            */
    float vbat_v;
    float ibat_a;
    float baro_alt_m;
    float baro_pressure_pa;
    float mag[3];                       /* uT, body frame; converted to magADC
                                         * by the virtual compass (board-specific) */
    float esc_erpm[4];                  /* electrical RPM (bidir DShot, ADR-04), 0 if unknown; FC divides by motor_pole_pairs */
    float esc_temp_c[4];
    mt_pose pose;                       /* optional, GPS/utilities only        */

    /* Additions (append-only). */
    uint32_t valid_mask;
    float motor_cmd[4];                 /* 0..1, for the vibration model       */
    float temperature_c;
    float airspeed_m_s;
    float reserved0;
} fc_sensors;

typedef struct {
    uint16_t rc_us[16];                 /* 1000..2000, Betaflight channel order*/
    uint8_t  switch_state[16];
    uint8_t  channel_count;
    uint8_t  reserved[3];
} fc_rc_input;

/* ------------------------------------------------------------------------- */
/* Per-tick output                                                           */
/* ------------------------------------------------------------------------- */

typedef struct {
    uint8_t  ch[FC_OSD_ROWS][FC_OSD_COLS];  /* MAX7456 character codes        */
    uint8_t  attr[FC_OSD_ROWS][FC_OSD_COLS];/* MSP DP attribute layout: bit6 blink,
                                             * bits1:0 font bank (MSP) / severity (MAX7456) */
    uint32_t seq;                           /* increments when visible change */
    uint8_t  mode;                          /* fc_osd_mode                    */
    uint8_t  cols;
    uint8_t  rows;
    uint8_t  blink_phase;                   /* 0/1, 2 Hz                      */
    uint8_t  flags;                         /* FC_OSD_FLAG_*                  */
    uint8_t  reserved0[3];
    uint32_t font_rev;                      /* bump on glyph upload           */
} fc_osd_frame;

typedef struct {
    /* Baseline fields, same order and meaning. */
    uint16_t dshot[4];                  /* 0..2047 DShot frame                 */
    float    motor_cmd[4];              /* 0..1 after mixer                    */
    const fc_osd_frame* osd;            /* valid until next fc_step            */
    const uint8_t* msp_out;             /* convenience view, may be NULL       */
    size_t   msp_len;
    const uint8_t* bb_chunk;            /* convenience view, may be NULL       */
    size_t   bb_len;

    /* Additions (append-only). */
    uint32_t status_flags;              /* FC_STATUS_*                         */
    uint32_t arming_flags;              /* Betaflight armingDisableFlags       */
    uint32_t osd_seq;
    uint32_t bb_bytes_written;
    uint32_t tick_us;                   /* virtual time at end of step         */
    uint16_t bb_log_number;
    uint8_t  loop_rate_hz;              /* кГц: 2 / 4 / 8 (ADR-031)            */
    uint8_t  flight_mode;               /* fc_flight_mode                      */
    float    vbat_v;
    float    ibat_a;
    float    motor_rpm[4];              /* mechanical RPM reported by FC        */
} fc_outputs;

/* ------------------------------------------------------------------------- */
/* Statistics (profiling, not part of the deterministic state)               */
/* ------------------------------------------------------------------------- */

typedef struct {
    uint32_t step_us_avg;
    uint32_t step_us_max;
    uint32_t ctrl_us_avg;
    uint32_t filter_us_avg;
    uint32_t osd_us_avg;
    uint32_t bb_us_avg;
    uint32_t msp_us_avg;
    uint32_t bb_bytes;
    uint32_t bb_dropped;
    uint32_t msp_rx_bytes;
    uint32_t msp_tx_bytes;
    uint32_t msp_dropped;
    uint16_t loop_rate_hz;              /* Гц (ADR-031)                       */
    uint8_t  cpu_load_pct;
    uint8_t  reserved0;
} fc_stats;

/* ------------------------------------------------------------------------- */
/* Lifecycle                                                                 */
/* ------------------------------------------------------------------------- */

/* thread: sim thread only.
 * owns: allocates one fc_ctx from alloc (NULL => libc malloc, allowed only
 *       outside the tick). Returns NULL on invalid config or OOM.
 * deterministic: yes for a given config. */
fc_ctx* fc_create(const fc_config* cfg, const mt_alloc* alloc);

/* thread: sim thread only, not while another call is in flight.
 * owns: frees fc_ctx and all internal buffers.
 * deterministic: n/a. */
void fc_destroy(fc_ctx* c);

/* Full re-initialisation from cfg (the "reboot" path used after CLI save).
 * thread: sim thread only. deterministic: yes. */
void fc_reset(fc_ctx* c, const fc_config* cfg);

/* Validates cfg and writes a human-readable reason on failure.
 * thread: any. deterministic: yes. Returns 0 on success, -1 on error. */
int fc_validate_config(const fc_config* cfg, char* err, size_t err_cap);

/* thread: sim thread only. deterministic: yes. */
void fc_set_rc(fc_ctx* c, const fc_rc_input* rc);

/* ------------------------------------------------------------------------- */
/* Simulation                                                                */
/* ------------------------------------------------------------------------- */

/* Advances the FC by exactly one 8 kHz grid tick (125 us). The internal loop
 * divider runs the control loop at cfg->loop_rate_hz. fc_sensors must describe
 * the same tick; s->tick is checked against the internal counter.
 * thread: sim thread only.
 * owns: writes *out; pointers inside *out alias fc_ctx and stay valid until
 *       the next fc_step/fc_reset.
 * deterministic: yes (same config, seed, input stream => same outputs).
 * cost: see report §7; 0 allocations. */
void fc_step(fc_ctx* c, const fc_sensors* s, fc_outputs* out);

/* ------------------------------------------------------------------------- */
/* MSP / CLI bridge                                                          */
/* ------------------------------------------------------------------------- */

/* Queues bytes received from the Configurator / TCP bridge.
 * Returns the number of bytes accepted (may be < len when the ring is full).
 * thread: sim thread only (host may copy under its own lock).
 * deterministic: yes, but MSP traffic is excluded from fc_state_hash. */
size_t fc_msp_rx(fc_ctx* c, const uint8_t* in, size_t len);

/* Drains up to cap bytes of MSP/CLI replies. Returns bytes written. A call may
 * return a partial MSP frame; the host must stream and concatenate.
 * thread: sim thread only. deterministic: yes. */
size_t fc_msp_poll(fc_ctx* c, uint8_t* out, size_t cap);

/* Number of bytes waiting in the MSP TX ring. */
size_t fc_msp_tx_pending(const fc_ctx* c);

/* Drops MSP parser state and the TX ring (Configurator disconnect). */
void fc_msp_disconnect(fc_ctx* c);

/* ------------------------------------------------------------------------- */
/* Blackbox                                                                  */
/* ------------------------------------------------------------------------- */

/* Copies raw .bbl bytes from the blackbox partition, starting at the current
 * seek position (seek 0 = first byte of the partition, not raw flash address 0).
 * Returns bytes copied; 0 when the end is reached.
 * thread: sim thread only. deterministic: yes. */
size_t fc_blackbox_read(fc_ctx* c, uint8_t* out, size_t cap);

/* Sets the read position relative to the blackbox partition. Returns 0 on success. */
int fc_blackbox_seek(fc_ctx* c, uint32_t addr);

uint32_t fc_blackbox_size(const fc_ctx* c);      /* used bytes              */
uint32_t fc_blackbox_capacity(const fc_ctx* c);  /* partition size          */
uint32_t fc_blackbox_flash_offset(const fc_ctx* c); /* raw flash address of byte 0 of the .bbl stream */
void     fc_blackbox_erase(fc_ctx* c);

/* ------------------------------------------------------------------------- */
/* OSD                                                                       */
/* ------------------------------------------------------------------------- */

/* Latest captured frame. NULL if OSD is disabled.
 * thread: any reader after fc_step returned (single-writer/single-reader).
 * owns: borrowed, valid until next fc_step/fc_reset. */
const fc_osd_frame* fc_osd_get(const fc_ctx* c);

/* 256 glyphs x 54 bytes, MAX7456 .mcm layout (12x18, 2 bit/pixel).
 * Returns NULL only when OSD is disabled; otherwise the built-in font plus any
 * glyphs uploaded through MSP_OSD_CHAR_WRITE. out_size receives 13824. */
const uint8_t* fc_osd_font(const fc_ctx* c, size_t* out_size);

/* Injects one glyph (Configurator MSP_OSD_CHAR_WRITE path).
 * Returns 0 on success. */
int fc_osd_upload_glyph(fc_ctx* c, uint8_t addr, const uint8_t glyph[FC_OSD_GLYPH_BYTES]);

/* ------------------------------------------------------------------------- */
/* Introspection                                                             */
/* ------------------------------------------------------------------------- */

/* xxHash64 over the canonical control state (tick, IMU model state, filter
 * states, PID integrators, mixer outputs, OSD/BB counters). MSP/CLI traffic is
 * excluded. thread: sim thread only. deterministic: yes. */
uint64_t fc_state_hash(const fc_ctx* c);

void fc_get_stats(const fc_ctx* c, fc_stats* out);

const char* fc_version_string(void);   /* "fc_sitl 2.0 / Betaflight 4.5.1"   */
uint32_t    fc_abi_version(void);      /* FC_SITL_ABI_VERSION                */

#ifdef __cplusplus
}
#endif

#endif /* MT_API_FC_SITL_H */
