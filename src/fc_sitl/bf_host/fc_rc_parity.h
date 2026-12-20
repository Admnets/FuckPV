/* SPDX-License-Identifier: GPL-3.0-or-later */
/* fc_rc_parity.h — общий профиль RC-центра/газа T-128 для обеих сборок FC.
 *
 * Заголовок — приватный (`src/fc_sitl/bf_host/`), НЕ часть замороженного
 * `include/mt_api/fc_sitl.h`: new-поля/contract требуют ADR-040 (T-129).
 * Все функции — чистые static inline, float32, без libm/аллокаций/состояния;
 * пригодны и для горячего тика (R2/R11), и для патч-сета host-HAL.
 *
 * Профиль (дефолты Betaflight 4.5.1, решение PO 2026-12-20):
 *   midrc = 1500 мкс, центровой deadband ±2 мкс (гасит 11-бит CRSF-ошибку
 *   1500 -> 1500.148 мкс), стик = (us-1500)/500, газ = 0.070 + 0.930 *
 *   clamp((us-1050)/950, 0, 1) — тот же моторный выход, что у BF host-HAL
 *   (mincheck=1050, minthrottle=1070, maxthrottle=2000, mincommand=1000).
 */
#ifndef FC_SITL_FC_RC_PARITY_H
#define FC_SITL_FC_RC_PARITY_H

#include <stdint.h>

#define FC_PARITY_RC_MIN_US 1000u
#define FC_PARITY_RC_CENTER_US 1500u
#define FC_PARITY_RC_MAX_US 2000u
#define FC_PARITY_RC_MINCHECK_US 1050u
#define FC_PARITY_RC_DEADBAND_US 2u /* +/-2 мкс: > CRSF-кванта 0.148 мкс */
#define FC_PARITY_RC_HALF_SPAN_US 500.0f
#define FC_PARITY_THROTTLE_SPAN_US 950.0f /* maxthrottle - mincheck */

#define FC_PARITY_MOTOR_IDLE 0.070f  /* minthrottle-mincommand = 70 мкс */
#define FC_PARITY_MOTOR_RANGE 0.930f /* maxthrottle-mincommand = 930 мкс */

/* // deterministic: yes; // thread: any; // owns: nothing */
static inline float fc_parity_clampf(float v, float lo, float hi) {
    if (!(v >= lo))
        return lo;
    return v > hi ? hi : v;
}

/* Абсолютное отклонение канала от центра, мкс. */
static inline uint16_t fc_parity_center_offset_us(uint16_t us) {
    return us >= FC_PARITY_RC_CENTER_US ? (uint16_t)(us - FC_PARITY_RC_CENTER_US)
                                        : (uint16_t)(FC_PARITY_RC_CENTER_US - us);
}

/* 1, если центр канала вышел за общий deadband (для индикации/предупреждения). */
static inline int fc_parity_center_nonzero(uint16_t us) {
    return fc_parity_center_offset_us(us) > FC_PARITY_RC_DEADBAND_US;
}

/* Нормализованный стик [-1,1] с общим мёртвым центром. */
static inline float fc_parity_stick_unit(uint16_t us) {
    const int32_t d = (int32_t)us - (int32_t)FC_PARITY_RC_CENTER_US;
    if (d >= -(int32_t)FC_PARITY_RC_DEADBAND_US && d <= (int32_t)FC_PARITY_RC_DEADBAND_US) {
        return 0.0f;
    }
    return fc_parity_clampf((float)d / FC_PARITY_RC_HALF_SPAN_US, -1.0f, 1.0f);
}

/* Газ -> motor_cmd (0.070..1.000), та же карта, что у Betaflight host-HAL. */
static inline float fc_parity_throttle_unit(uint16_t us) {
    const int32_t d = (int32_t)us - (int32_t)FC_PARITY_RC_MINCHECK_US;
    float t;
    if (d <= 0) {
        t = 0.0f;
    } else if (d >= (int32_t)FC_PARITY_THROTTLE_SPAN_US) {
        t = 1.0f;
    } else {
        t = (float)d / FC_PARITY_THROTTLE_SPAN_US;
    }
    return FC_PARITY_MOTOR_IDLE + FC_PARITY_MOTOR_RANGE * t;
}

/* Компенсация CRSF 11 бит: декодированный PWM в пределах deadband от midrc
 * заменяется ровно на midrc, чтобы rcCommand был нулевым (без дрейфа). */
static inline float fc_parity_snap_center(float pwm, uint16_t midrc) {
    const float d = pwm - (float)midrc;
    if (d >= -(float)FC_PARITY_RC_DEADBAND_US && d <= (float)FC_PARITY_RC_DEADBAND_US) {
        return (float)midrc;
    }
    return pwm;
}

#endif /* FC_SITL_FC_RC_PARITY_H */
