/* mtb_math.c — deterministic scalar helpers (no libm except sqrtf). */
#include "mtbake.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

void mtb_err_clear(MtbErr* err) {
    if (!err) return;
    err->exit_code = 0;
    err->code[0] = '\0';
    err->message[0] = '\0';
}

void mtb_err_set(MtbErr* err, int exit_code, const char* code, const char* fmt, ...) {
    if (!err) return;
    err->exit_code = exit_code;
    if (code) {
        size_t n = strlen(code);
        if (n >= sizeof(err->code)) n = sizeof(err->code) - 1;
        memcpy(err->code, code, n);
        err->code[n] = '\0';
    } else {
        err->code[0] = '\0';
    }
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(err->message, sizeof(err->message), fmt, ap);
    va_end(ap);
}

float mtb_dot3(const float a[3], const float b[3]) {
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

void mtb_cross3(const float a[3], const float b[3], float out[3]) {
    out[0] = a[1] * b[2] - a[2] * b[1];
    out[1] = a[2] * b[0] - a[0] * b[2];
    out[2] = a[0] * b[1] - a[1] * b[0];
}

int mtb_f32_finite(float v) {
    uint32_t u;
    memcpy(&u, &v, sizeof(u));
    return (u & 0x7F800000u) != 0x7F800000u;
}

int mtb_vec3_finite(const float v[3]) {
    return mtb_f32_finite(v[0]) && mtb_f32_finite(v[1]) && mtb_f32_finite(v[2]);
}

float mtb_vec3_len(const float v[3]) {
    return sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
}

int mtb_vec3_normalize(float v[3]) {
    float len2 = v[0] * v[0] + v[1] * v[1] + v[2] * v[2];
    if (!(len2 > 1e-20f) || !mtb_f32_finite(len2)) return 0;
    float inv = 1.0f / sqrtf(len2);
    v[0] *= inv;
    v[1] *= inv;
    v[2] *= inv;
    return mtb_vec3_finite(v);
}

static double sin_poly(double x) {
    double x2 = x * x;
    return x * (1.0 - x2 * (1.0 / 6.0 - x2 * (1.0 / 120.0 - x2 * (1.0 / 5040.0 -
           x2 * (1.0 / 362880.0 - x2 * (1.0 / 39916800.0 - x2 / 6227020800.0))))));
}

static double cos_poly(double x) {
    double x2 = x * x;
    return 1.0 - x2 * (0.5 - x2 * (1.0 / 24.0 - x2 * (1.0 / 720.0 -
           x2 * (1.0 / 40320.0 - x2 * (1.0 / 3628800.0 - x2 / 479001600.0)))));
}

void mtb_sin_cos_d(double x, double* s, double* c) {
    const double half_pi = MTB_PI_D * 0.5;
    double kd = x / half_pi;
    long long k = (long long)(kd >= 0.0 ? kd + 0.5 : kd - 0.5);
    double y = x - (double)k * half_pi;
    double sy = sin_poly(y);
    double cy = cos_poly(y);
    int q = (int)(k & 3);
    switch (q) {
        case 0: *s = sy; *c = cy; break;
        case 1: *s = cy; *c = -sy; break;
        case 2: *s = -sy; *c = -cy; break;
        default: *s = -cy; *c = sy; break;
    }
}

double mtb_sin_d(double x) {
    double s, c;
    mtb_sin_cos_d(x, &s, &c);
    return s;
}

double mtb_cos_d(double x) {
    double s, c;
    mtb_sin_cos_d(x, &s, &c);
    return c;
}

static double ln_pos(double x) {
    if (!(x > 0.0)) return -1.0e300;
    uint64_t u;
    memcpy(&u, &x, sizeof(u));
    int e = (int)((u >> 52) & 0x7FFu) - 1023;
    u = (u & 0x000FFFFFFFFFFFFFULL) | (1023ULL << 52);
    double m;
    memcpy(&m, &u, sizeof(m));
    double z = (m - 1.0) / (m + 1.0);
    double z2 = z * z;
    double term = z;
    double sum = 0.0;
    for (int i = 1; i <= 21; i += 2) {
        sum += term / (double)i;
        term *= z2;
    }
    return 2.0 * sum + (double)e * 0.693147180559945309417232121458176568;
}

static double exp_d(double y) {
    if (y < -740.0) return 0.0;
    if (y > 700.0) return 1.0e300;
    const double ln2 = 0.693147180559945309417232121458176568;
    double kd = y / ln2;
    long long k = (long long)(kd >= 0.0 ? kd + 0.5 : kd - 0.5);
    double r = y - (double)k * ln2;
    double sum = 1.0;
    double term = 1.0;
    for (int i = 1; i <= 18; i++) {
        term *= r / (double)i;
        sum += term;
    }
    int ki = (int)k;
    if (ki < -1022) return 0.0;
    if (ki > 1023) return 1.0e300;
    uint64_t bits = (uint64_t)(ki + 1023) << 52;
    double scale;
    memcpy(&scale, &bits, sizeof(scale));
    return sum * scale;
}

double mtb_pow_d(double base, double exponent) {
    if (!(base > 0.0)) return 0.0;
    if (base >= 1.0) return 1.0;
    if (exponent == 0.5) return (double)sqrtf((float)base);
    return exp_d(exponent * ln_pos(base));
}

uint64_t mtb_splitmix64(uint64_t x) {
    x += 0x9E3779B97F4A7C15ULL;
    x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ULL;
    x = (x ^ (x >> 27)) * 0x94D049BB133111EBULL;
    return x ^ (x >> 31);
}

float mtb_radical_inverse_2(uint32_t k) {
    uint32_t x = k;
    x = ((x & 0x55555555u) << 1) | ((x >> 1) & 0x55555555u);
    x = ((x & 0x33333333u) << 2) | ((x >> 2) & 0x33333333u);
    x = ((x & 0x0F0F0F0Fu) << 4) | ((x >> 4) & 0x0F0F0F0Fu);
    x = ((x & 0x00FF00FFu) << 8) | ((x >> 8) & 0x00FF00FFu);
    x = (x << 16) | (x >> 16);
    return (float)((double)x * (1.0 / 4294967296.0));
}
