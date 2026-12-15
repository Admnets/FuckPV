/* pt_internal.h — приватные помощники модуля core_powertrain.
 * Не входит в публичный include-граф (публичные заголовки не меняются).
 */
#ifndef PT_INTERNAL_H
#define PT_INTERNAL_H

#include "mt_api/core_powertrain.h"
#include "mt_api/core_math.h"
#include "mt_api/mt_constants.h"
#include <stdint.h>
#include <stddef.h>
#include <string.h>

/* Общие константы, не вынесенные в публичный заголовок. */
#define PT_PI_F              3.141592653589793f
#define PT_TWO_PI_F          6.283185307179586f
#define PT_AMB_C             25.0f   /* температура среды по умолчанию (тепловые модели) */
#define PT_RHO_DEFAULT       MT_RHO_AIR_KG_M3
#define PT_VEL_CLAMP         60.0f          /* м/с, кламп inflow (отчёт §4.1) */
#define PT_RATE_CLAMP        35.0f          /* рад/с, кламп body_rate */
#define PT_OMEGA_MAX         62831.853f     /* 2π·600000/60 рад/с (предел eRPM) */
#define PT_R_GAS             8.314f         /* Дж/(моль·К) */
#define PT_T_REF_K           298.15f        /* 25 °C */

/* 1 - exp(-x) с рядом при малых x (battery_model.md §4, U-NUM-02). */
static inline float pt_1mexp(float x) {
    if (!(x > 0.0f)) return 0.0f;
    if (x < 1.0e-3f) {
        float x2 = x * x;
        return x - x2 * 0.5f + x2 * x * (1.0f / 6.0f);
    }
    return 1.0f - mt_exp(-x);
}

/* Замена NaN -> 0 (R14). Возвращает 1, если был NaN. */
static inline int pt_sanitize_f(float* v) {
    if (mt_is_nan(*v)) { *v = 0.0f; return 1; }
    return 0;
}

/* Клампинг с обнулением денормалей (R7). */
static inline float pt_flush(float x) {
    return mt_flushf(x);
}

/* Обновление одного теплового узла: T -> T_eq + (t - t_eq)*exp(-dt/tau). */
static inline float pt_thermal_node(float t, float t_eq, float x) {
    return t_eq + (t - t_eq) * mt_exp(-x);
}

/* R0 сборки с поправкой T/SoC/деградацию (для алгебры шины). */
float pt_battery_r0_pack(const pt_battery* b, float soc, float temp_c);

#endif /* PT_INTERNAL_H */
