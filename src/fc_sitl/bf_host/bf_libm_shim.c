/* SPDX-License-Identifier: GPL-3.0-or-later */
/* bf_libm_shim.c — детерминированный pure-C шим lrintf для host-HAL
 * (ADR-025 / T-005, A-006).
 *
 * Ядро Betaflight 4.5.1 (imu.c, pid.c, mixer.c, sensors/gyro.c) ссылается на
 * libm-функцию lrintf. Чтобы библиотека fc_sitl_bf не тянула libm, здесь
 * определён эквивалент с округлением к ближайшему чётному (round-half-to-even,
 * как FE_TONEAREST по умолчанию). Только float32/int, без double, без libm.
 * На нечисловых/запредельных значениях возвращает 0 детерминированно.
 *
 * Диапазон ограничен представимыми значениями 32-битного целого на всех
 * платформах (LLP64/long=32 и LP64/long=64): |x| <= 2147483520.0f — это
 * наибольшее float32 не больше INT32_MAX; приведение к int32_t определено,
 * без UB и без платформенной зависимости результата (A-006).
 */
#include <stdint.h>

#define BF_LRINTF_LIMIT 2147483520.0f

long lrintf(float x);

long lrintf(float x) {
    if (!(x >= -BF_LRINTF_LIMIT && x <= BF_LRINTF_LIMIT)) {
        return 0L;
    }
    int32_t t = (int32_t)x; /* усечение к нулю, определено для |x| <= limit */
    float frac = x - (float)t;
    if (frac > 0.5f) {
        return (long)t + 1L;
    }
    if (frac < -0.5f) {
        return (long)t - 1L;
    }
    if (frac == 0.5f) {
        if ((t & 1) != 0) {
            return (long)t + 1L;
        }
    } else if (frac == -0.5f) {
        if ((t & 1) != 0) {
            return (long)t - 1L;
        }
    }
    return (long)t;
}

/* Детерминированные fmaxf/fminf без libm (C99-семантика, NaN-безопасно). */
float fmaxf(float x, float y);
float fminf(float x, float y);

float fmaxf(float x, float y) {
    if (x != x) return y;
    if (y != y) return x;
    return x > y ? x : y;
}

float fminf(float x, float y) {
    if (x != x) return y;
    if (y != y) return x;
    return x < y ? x : y;
}

/* Детерминированный ceilf без libm (нужен rpm_filter.c/rpmFilterInit). */
float ceilf(float x);
float ceilf(float x) {
    if (!(x == x)) return x;
    if (x >= BF_LRINTF_LIMIT || x <= -BF_LRINTF_LIMIT) return x;
    int32_t t = (int32_t)x;
    if ((float)t < x) {
        return (float)(t + 1);
    }
    return (float)t;
}
