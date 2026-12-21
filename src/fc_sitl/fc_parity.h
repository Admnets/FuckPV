/* fc_parity.h — приватный профиль управления полётом Betaflight 4.5.1 (ADR-040).
 *
 * Заголовок НЕ входит в include/mt_api/: публичный ABI v3 заморожен. Профиль
 * и чистые функции живут в src/fc_sitl/ и используются cleanroom-бэкендом
 * (T-130) и, позже, Betaflight host-HAL (T-131). Только float32, C17,
 * без malloc/time/rand/getenv/libm в горячем тике.
 *
 * Единицы: угловые скорости в deg/s (как в Betaflight), throttle 0..1,
 * RC-каналы в микросекундах. Оси BF: 0 roll, 1 pitch, 2 yaw. Cleanroom
 * отображает FRD -> BF как {+1,-1,-1} (см. fc_cleanroom.c, ADR-024/039).
 *
 * // thread: any; // deterministic: yes; // owns: nothing
 */
#ifndef FC_SITL_FC_PARITY_H
#define FC_SITL_FC_PARITY_H

#include <stddef.h>
#include <stdint.h>

#include "mt_api/core_math.h"

#define FC_PARITY_PROFILE_VERSION 1u

/* T-132/ADR-040; обновлено решением PO 2026-12-21 (T-133): согласованный
 * общий предел yaw для паритета CR<->BF при air mode off.
 *
 * Ниже FC_PARITY_YAW_LIMIT_RPS требуется паритет Level A (знак, установившаяся
 * скорость, перерегулирование). Выше предела паритет НЕ требуется: обе сборки
 * упираются в физический предел момента yaw и сравниваются только по знаку,
 * устойчивости насыщения и отсутствию раскачки.
 *
 * Обоснование предела (T-133, Acro, air mode off, чистый сенсор, tune=0):
 *  - при air mode off оба FC (cleanroom и BF 4.5.1 host-HAL) на s=0.6
 *    (команда 4.503 рад/с) контролируемо держат плато 3.5953/3.5949 рад/с:
 *      * pidSumLimitYaw=400 => максимум 0.4 единицы yaw-микша;
 *      * itermLimit=400 и yaw I (x2.5) упираются в тот же потолок;
 *      * idle-пол моторов 0.070: при hover ~0.25 нижняя пара моторов
 *        уходит в idle, и реальный дифференциал меньше 0.4;
 *      * момент сопротивления винтов 8 1/с в core_body (T-092/ADR-039):
 *        в установившемся режиме M_yaw = 8*I_yaw*omega ограничивает скорость
 *        при конечном M_yaw.
 *  - прежний предел 2.8 рад/с (160.43 dps, T-132) был верхней границей
 *    насыщения при air mode on и занижен для air mode off; к тому же на
 *    s=0.8/1.0 BF штатно снимал arm защитой runaway_takeoff_prevention
 *    (anti-taz), и наблюдённые 2.441 рад/с были скоростью свободного
 *    вращения после disarm, а не потолком насыщения. В desktop/host-профиле
 *    BF anti-taz отключён (патч 0033-host-hal-desktop-anti-taz-off.patch).
 *  - 3.6 рад/с = 206.26481 dps — наблюдаемое плато 3.595 рад/с с небольшим
 *    запасом. s<=0.4 (2.164 рад/с) — полный паритет Level A; s=0.6/0.8/1.0
 *    выше предела — только знак/ограниченность/без раскачки. */
#define FC_PARITY_YAW_LIMIT_RPS 3.6f
#define FC_PARITY_YAW_LIMIT_DPS 206.26481f /* 3.6 * 180/pi */

/* Флаги с дефолтом "вкл" кодируются троицей: 0 = принять дефолт,
 * 1 = явно вкл, 2 = явно выкл. Для флагов с дефолтом "выкл" 0/1 = выкл/вкл. */
#define FC_PARITY_FLAG_DEFAULT 0u
#define FC_PARITY_FLAG_ON 1u
#define FC_PARITY_FLAG_OFF 2u

typedef struct {
    uint32_t struct_size; /* sizeof(fc_parity_profile) */
    uint32_t version;     /* FC_PARITY_PROFILE_VERSION */

    /* Рейты (BF controlRateProfile, RATES_TYPE_ACTUAL). */
    uint8_t rates_type;  /* 0 = ACTUAL */
    float rc_rate[3];    /* 7 (center sensitivity = *10 dps) */
    float rate[3];       /* 67 (max = *10 dps) */
    float expo[3];       /* 0 */
    float rate_limit[3]; /* 2000 dps */

    /* PID и D_MIN (значения до масштабирования PTERM_SCALE и т.д.). */
    float pid_p[3];  /* 45 / 47 / 45 */
    float pid_i[3];  /* 80 / 84 / 80 (yaw *2.5) */
    float pid_d[3];  /* 40 / 46 / 0 */
    float pid_ff[3]; /* 120 / 125 / 120 (*0.01) */
    float d_min[3];  /* 30 / 34 / 0 */

    /* Iterm relax / TPA / anti-gravity. */
    uint8_t iterm_relax;             /* 0 off, 1 RP, 2 RP_INC, 3 RPY */
    uint8_t iterm_relax_type;        /* 0 SETPOINT, 1 GYRO */
    float iterm_relax_cutoff_hz;     /* 15 */
    uint8_t tpa_mode;                /* 0 = D only (BF 4.5.1 default) */
    float tpa_rate_pct;              /* 65 */
    float tpa_breakpoint_us;         /* 1350 */
    float tpa_low_rate_pct;          /* 20 */
    float tpa_low_breakpoint_us;     /* 1050 */
    uint8_t tpa_low_always;          /* 0 = off */
    uint8_t anti_gravity;            /* flag, default on */
    float anti_gravity_gain;         /* 80 */
    float anti_gravity_cutoff_hz;    /* 5 */
    float anti_gravity_p_gain;       /* 100 */
    uint8_t airmode_off_mix_scaling; /* flag, default on */

    /* Фильтры гироскопа и D-терма (PT1, dynamic LPF по газу). */
    float gyro_lpf_min_hz;  /* 250 */
    float gyro_lpf_max_hz;  /* 500 */
    float gyro_lpf_expo;    /* 5 */
    float gyro_lpf2_hz;     /* 500 (downsample filter) */
    float dterm_lpf_min_hz; /* 75 */
    float dterm_lpf_max_hz; /* 150 */
    float dterm_lpf_expo;   /* 5 */
    float dterm_lpf2_hz;    /* 150 */
    float d_min_gain;       /* 37 */
    float d_min_advance;    /* 20 */
    uint8_t dyn_lpf;        /* flag, default on */
    uint8_t use_d_min;      /* flag, default on */

    /* RC smoothing и feedforward. */
    uint8_t rc_smoothing_mode;      /* flag, default on */
    float rc_smoothing_auto_factor; /* 30 */
    float rc_smoothing_setpoint_cutoff_hz;
    float rc_smoothing_throttle_cutoff_hz;
    float rc_smoothing_feedforward_cutoff_hz; /* 0 = auto */
    float feedforward_smooth_pct;             /* 25 */
    float feedforward_jitter;                 /* 7 */
    float feedforward_boost;                  /* 15 */
    float feedforward_max_rate_pct;           /* 90 */

    /* Лимиты, затухание и boost. */
    float yaw_lpf_hz;               /* 100 */
    float pid_sum_limit;            /* 500 */
    float pid_sum_limit_yaw;        /* 400 */
    float iterm_limit;              /* 400 */
    float iterm_windup_pct;         /* 85 */
    uint8_t throttle_boost;         /* flag, default on */
    float throttle_boost_pct;       /* 5 */
    float throttle_boost_cutoff_hz; /* 15 */

    /* RC/газ/моторы. Унифицированный профиль T-128: 1500 ±2 мкс,
     * 1000..2000 мкс, mincheck 1050, idle 0.070, range 0.930. */
    float mincheck_us;      /* 1050 */
    float minthrottle_us;   /* 1070 */
    float maxthrottle_us;   /* 2000 */
    float mincommand_us;    /* 1000 */
    float motor_idle;       /* 0.070 */
    float motor_range;      /* 0.930 */
    float sag_compensation; /* 0 */
    float rc_center_us;     /* 1500 */
    float rc_deadband_us;   /* 2 (T-128, BF default 0) */
    float rc_trim_us[3];    /* 0 */
    uint16_t rx_rate_hz;    /* 250 (CRSF) */
} fc_parity_profile;

/* Дефолты BF 4.5.1 (и общий RC-профиль T-128). */
fc_parity_profile fc_parity_default(void);

/* Копия src с подстановкой дефолтов вместо нулевых полей. Возвращает 0 при
 * успехе, -1 при NULL-указателе/неизвестной версии. */
int fc_parity_normalize(const fc_parity_profile *src, fc_parity_profile *dst);

/* Валидация: конечность, положительные частоты, диапазоны, порядок gas
 * endpoint'ов. Возвращает 0/-1; при err/err_cap пишет причину. */
int fc_parity_validate(const fc_parity_profile *p, char *err, size_t err_cap);

/* ============================ фильтры =================================== */

typedef struct {
    float state;
    float state1;
    float state2;
    float gain;
} fc_parity_pt3;

typedef struct {
    float state;
    float gain;
} fc_parity_pt1;

typedef struct {
    float state;
    float state1;
    float gain;
} fc_parity_pt2;

float fc_parity_pt1_gain(float cutoff_hz, float dT);
float fc_parity_pt2_gain(float cutoff_hz, float dT);
float fc_parity_pt3_gain(float cutoff_hz, float dT);
void fc_parity_pt1_init(fc_parity_pt1 *f, float cutoff_hz, float dT);
void fc_parity_pt2_init(fc_parity_pt2 *f, float cutoff_hz, float dT);
void fc_parity_pt3_init(fc_parity_pt3 *f, float cutoff_hz, float dT);
void fc_parity_pt1_update(fc_parity_pt1 *f, float cutoff_hz, float dT);
void fc_parity_pt2_update(fc_parity_pt2 *f, float cutoff_hz, float dT);
void fc_parity_pt3_update(fc_parity_pt3 *f, float cutoff_hz, float dT);
float fc_parity_pt1_apply(fc_parity_pt1 *f, float x);
float fc_parity_pt2_apply(fc_parity_pt2 *f, float x);
float fc_parity_pt3_apply(fc_parity_pt3 *f, float x);
void fc_parity_pt3_seed(fc_parity_pt3 *f, float x);

/* BF dynLpfCutoffFreq(throttle, min, max, expo), throttle 0..1. */
float fc_parity_dyn_lpf_cutoff(float throttle, float min_hz, float max_hz, float expo);

/* ============================ рейты и газ ================================ */

/* BF applyActualRates(): deg/s. */
float fc_parity_rates_actual_dps(int axis, float stick, const fc_parity_profile *p);
float fc_parity_max_rate_dps(int axis, const fc_parity_profile *p);

/* Газ -> нормализованный throttle 0..1 (до boost) по общему профилю T-128. */
float fc_parity_throttle_norm(uint16_t us, const fc_parity_profile *p);

/* ==================== состояние контура (приватное) ===================== */

typedef struct {
    fc_parity_pt1 gyro_lpf1[3];
    fc_parity_pt1 gyro_lpf2[3];
    float gyro_out[3];
    float prev_gyro_d[3];
    fc_parity_pt1 d_lpf1[3];
    fc_parity_pt1 d_lpf2[3];
    float d_out[3];

    float i_term[3];
    fc_parity_pt1 iterm_lpf_state[3];
    fc_parity_pt1 pterm_yaw_lpf;
    float prev_pid_setpoint[3];
    float pid_sum[3];
    float setpoint_rate[3];
    float throttle_cmd;

    fc_parity_pt2 dmin_range[3];
    fc_parity_pt2 dmin_lowpass[3];
    float d_min_percent[3];
    fc_parity_pt2 ag_lpf;
    float ag_throttle_d;
    float iterm_accelerator;
    float prev_throttle;
    float tpa_factor;
    uint8_t tpa_low_faded;

    /* RC smoothing / feedforward. */
    fc_parity_pt3 sm_setpoint[4];
    fc_parity_pt3 sm_ff[3];
    float rx_data[4];
    float rc_command[4];
    float raw_setpoint[3];
    float ff_raw[3];
    float ff_smoothed[3];
    float ff_prev_rc[3];
    float ff_prev_delta[3];
    float ff_prev_setpoint[3];
    float ff_prev_speed[3];
    float ff_prev_accel[3];
    uint8_t ff_prev_dup[3];
    float ff_prev_rx_interval;
    float smoothed_rx_rate_hz;
    float sm_cutoff_sp;
    float sm_cutoff_thr;
    float sm_cutoff_ff;
    float prev_rx_rate_hz;
    float prev_rx_interval_us;
    uint16_t rx_interval_us;
    uint16_t rx_rate_hz;
    uint8_t sm_initialized;
    uint8_t filter_initialized;
    uint8_t smoothing_seeded;
    uint8_t sample_count;

    /* Микшер / boost / TPA. */
    fc_parity_pt1 throttle_lpf;
    float throttle;
    float motor_mix_range;
    float motor_cmd[4];
    float gyro_lpf1_cutoff;
    float dterm_lpf1_cutoff;
    int16_t prev_q_throttle;
    uint32_t last_dyn_update_ms;
    uint8_t first_tick;
} fc_parity_ctrl;

/* Инициализация/сброс состояния. dT = 1/loop_rate_hz. */
void fc_parity_ctrl_init(fc_parity_ctrl *c, const fc_parity_profile *p, float dT);
void fc_parity_ctrl_reset_pid(fc_parity_ctrl *c);

/* Один PID-цикл BF: RC -> рейты/FF/smoothing -> фильтры -> PID -> микшер.
 * gyro_bf_dps — гироскоп в BF-рамке, time_ms — виртуальное время (тик*0.125).
 * Результат: motor_cmd в контрактном порядке моторов FR,RL,FL,RR. */
void fc_parity_ctrl_step(fc_parity_ctrl *c, const fc_parity_profile *p, const uint16_t rc_us[16],
                         uint8_t rx_new, const float gyro_bf_dps[3], uint32_t time_ms, float dT,
                         float motor_cmd[4], float pid_sum[3], float setpoint_rate[3]);

#endif /* FC_SITL_FC_PARITY_H */
