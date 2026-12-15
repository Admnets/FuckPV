/* SPDX-License-Identifier: GPL-3.0-or-later */
/* bf_libm_shim.c — детерминированный pure-C шим lrintf для host-HAL
 * (ADR-025 / T-005).
 *
 * Ядро Betaflight 4.5.1 (imu.c, pid.c, mixer.c, sensors/gyro.c) ссылается на
 * libm-функцию lrintf. Чтобы библиотека fc_sitl_bf не тянула libm, здесь
 * определён эквивалент с округлением к ближайшему чётному (round-half-to-even,
 * как FE_TONEAREST по умолчанию). Только float32/int, без double, без libm.
 * На нечисловых/запредельных значениях возвращает 0 детерминированно.
 */
#include <stdint.h>

long lrintf(float x);

long lrintf(float x) {
    if (!(x >= -1.0e15f && x <= 1.0e15f)) {
        return 0L;
    }
    long t = (long)x; /* усечение к нулю, точно для |x| < 2^63 */
    float frac = x - (float)t;
    if (frac > 0.5f) {
        return t + 1L;
    }
    if (frac < -0.5f) {
        return t - 1L;
    }
    if (frac == 0.5f) {
        if ((t & 1L) != 0L) {
            return t + 1L;
        }
    } else if (frac == -0.5f) {
        if ((t & 1L) != 0L) {
            return t - 1L;
        }
    }
    return t;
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
