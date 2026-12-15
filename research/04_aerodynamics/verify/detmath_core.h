/* detmath_check.c — independent C implementation of det_math.md, checked against
 * test_vectors/det_math_*.json (hashes + per-element bits).
 * Build: gcc -O2 -std=c17 -ffp-contract=off -fno-fast-math detmath_check.c
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#define NANF bitsf(0x7FC00000u)
#include <math.h>
#include "vectors.h"

typedef union { float f; uint32_t u; } fu;
static float bitsf(uint32_t b) { fu v; v.u = b; return v.f; }
static uint32_t fbits(float x) { fu v; v.f = x; return v.u; }

/* hex float literals */
static const float PIO2_1 = 0x1.9200000000000p+0f, PIO2_2 = 0x1.fb40000000000p-12f, PIO2_3 = 0x1.4440000000000p-24f,
                   PIO2_4 = 0x1.68c0000000000p-39f, INV_PIO2 = 0x1.45f3060000000p-1f, PIO2 = 0x1.921fb60000000p+0f,
                   PI = 0x1.921fb60000000p+1f, PI_4 = 0x1.921fb60000000p-1f, TAN_PI_8 = 0x1.a8279a0000000p-2f,
                   LN2_HI = 0x1.62e3000000000p-1f, LN2_LO = 0x1.2fefa20000000p-17f, INV_LN2 = 0x1.7154760000000p+0f,
                   LN2 = 0x1.62e4300000000p-1f;
static const float S[5] = {-0x1.5555560000000p-3f, 0x1.1111120000000p-7f, -0x1.a019fe0000000p-13f, 0x1.71d9a40000000p-19f, -0x1.aa264e0000000p-26f};
static const float Qc[5] = {0x1.5555560000000p-5f, -0x1.6c16c20000000p-10f, 0x1.a019ee0000000p-16f, -0x1.27da2e0000000p-22f, 0x1.19d2240000000p-29f};
static const float A[6] = {0x1.0000000000000p+0f, -0x1.5555440000000p-2f, 0x1.9990120000000p-3f, -0x1.23a02a0000000p-3f,
                           0x1.b0f0b00000000p-4f, -0x1.edacc80000000p-5f};
static const float E[7] = {0x1.0000000000000p+0f, 0x1.0000000000000p+0f, 0x1.0000000000000p-1f, 0x1.5554040000000p-3f,
                           0x1.5554ac0000000p-5f, 0x1.126fa60000000p-7f, 0x1.6d75320000000p-10f};
static const float L[6] = {0x1.0000000000000p+0f, 0x1.55555a0000000p-2f, 0x1.9996380000000p-3f, 0x1.2512280000000p-3f,
                           0x1.b63e160000000p-4f, 0x1.f396560000000p-4f};

static float horner5(const float* c, float z) { float p = c[4]; p = p*z + c[3]; p = p*z + c[2]; p = p*z + c[1]; p = p*z + c[0]; return p; }
static float horner6(const float* c, float z) { float p = c[5]; p = p*z + c[4]; p = p*z + c[3]; p = p*z + c[2]; p = p*z + c[1]; p = p*z + c[0]; return p; }
static float horner7(const float* c, float z) { float p = c[6]; p = p*z + c[5]; p = p*z + c[4]; p = p*z + c[3]; p = p*z + c[2]; p = p*z + c[1]; p = p*z + c[0]; return p; }

static float mt_floorf(float x) {
    uint32_t b = fbits(x);
    int e = (int)((b >> 23) & 0xFFu) - 127;
    if (e >= 23) return x;
    if (e < 0) { if (x == 0.0f) return x; return (b >> 31) ? -1.0f : 0.0f; }
    uint32_t mask = 0x007FFFFFu >> e;
    if ((b & mask) == 0) return x;
    b &= ~mask;
    if (b >> 31) b += (0x00800000u >> e);
    return bitsf(b);
}
static float mt_ceilf(float x) {
    uint32_t b = fbits(x);
    int e = (int)((b >> 23) & 0xFFu) - 127;
    if (e >= 23) return x;
    if (e < 0) { if (x == 0.0f) return x; return (b >> 31) ? 0.0f : 1.0f; }
    uint32_t mask = 0x007FFFFFu >> e;
    if ((b & mask) == 0) return x;
    b &= ~mask;
    if (!(b >> 31)) b += (0x00800000u >> e);
    return bitsf(b);
}
static float mt_absf(float x) { fu v; v.f = x; v.u &= 0x7FFFFFFFu; return v.f; }
static float mt_copysignf(float m, float s) { fu v; v.f = m; v.u = (v.u & 0x7FFFFFFFu) | (fbits(s) & 0x80000000u); return v.f; }
static float mt_rintf(float x) {
    float t = mt_absf(x);
    if (!(t < 8388608.0f)) return x;
    float fl = mt_floorf(t);
    float d = t - fl;
    float r = fl;
    if (d > 0.5f) r = fl + 1.0f;
    else if (d == 0.5f) { if (fbits(fl) & 1u) r = fl + 1.0f; }
    return mt_copysignf(r, x);
}
static float mt_roundf(float x) {
    float t = mt_absf(x);
    if (!(t < 8388608.0f)) return x;
    return mt_copysignf(mt_floorf(t + 0.5f), x);
}
static int mt_irint(float x) { return (int)mt_rintf(x); }

static void mt_rr(float x, float* rr, int* jj) {
    float fn = mt_rintf(x * INV_PIO2);
    float n = fn;
    float r = x - n * PIO2_1;
    r = r - n * PIO2_2;
    r = r - n * PIO2_3;
    r = r - n * PIO2_4;
    *rr = r; *jj = ((int)fn) & 3;
}
static float sin_poly(float r) { float z = r*r; float rz = r*z; return r + rz * horner5(S, z); }
static float cos_poly(float r) { float z = r*r; float zz = z*z; return (1.0f - 0.5f*z) + zz * horner5(Qc, z); }
static float mt_sincos(float x, float* c) {
    if (!(mt_absf(x) <= 8192.0f)) { *c = NANF; return NANF; }
    float r; int j; mt_rr(x, &r, &j);
    float sr = sin_poly(r), cr = cos_poly(r);
    switch (j) {
      case 0: *c = cr; return sr;
      case 1: *c = -sr; return cr;
      case 2: *c = -cr; return -sr;
      default: *c = sr; return -cr;
    }
}
static float mt_sin(float x) { float c; return mt_sincos(x, &c); }
static float mt_cos(float x) { float c; mt_sincos(x, &c); return c; }
static float mt_tan(float x) { float c; float s = mt_sincos(x, &c); return s / c; }
static float atan_poly(float t) {
    if (t > TAN_PI_8) { float s = (t - 1.0f) / (t + 1.0f); float w = s*s; return PI_4 + s * horner6(A, w); }
    float w = t*t; return t * horner6(A, w);
}
static float mt_atan2(float y, float x) {
    if (x == 0.0f && y == 0.0f) return 0.0f;
    float ay = mt_absf(y), ax = mt_absf(x), a;
    if (ay > ax) a = PIO2 - atan_poly(ax / ay); else a = atan_poly(ay / ax);
    if (x < 0.0f) a = PI - a;
    if (y < 0.0f) a = -a;
    return a;
}
static float ldexp_f32(float x, int k) {
    while (k > 100) { x = x * 1.2676506002282294e30f; k -= 100; }   /* 2^100 */
    while (k < -100) { x = x * 7.888609052210118e-31f; k += 100; }
    x = x * bitsf((uint32_t)(k + 127) << 23);
    if (x != 0.0f && mt_absf(x) < 1.1754943508222875e-38f) return 0.0f;
    return x;
}
static float mt_exp(float x) {
    if (x != x) return x;
    if (x > 88.72284f) return INFINITY;
    if (x < -87.33655f) return 0.0f;
    float k = mt_rintf(x * INV_LN2);
    float r = x - k * LN2_HI;
    r = r - k * LN2_LO;
    return ldexp_f32(horner7(E, r), (int)k);
}
static float log2_parts(float x, int* e) {
    uint32_t b = fbits(x);
    int ex = (int)((b >> 23) & 0xFFu) - 127;
    if (ex == -127) { x = x * 16777216.0f; b = fbits(x); ex = (int)((b >> 23) & 0xFFu) - 127 - 24; }
    float m = bitsf((b & 0x007FFFFFu) | 0x3F800000u);
    if (m > 1.4142135f) { m = m * 0.5f; ex += 1; }
    float s = (m - 1.0f) / (m + 1.0f);
    float w = s * s;
    float lam = (2.0f * s) * horner6(L, w);
    *e = ex;
    return lam * INV_LN2;
}
static float mt_log(float x) {
    if (x != x) return x;
    if (x < 0.0f) return NANF;
    if (x == 0.0f) return -INFINITY;
    if (x == INFINITY) return x;
    int e; float lm = log2_parts(x, &e);
    float t1 = (float)e * LN2_HI, t2 = (float)e * LN2_LO;
    float r = lm * LN2;
    return (r + t1) + t2;
}
static float mt_log2(float x) {
    if (!(x > 0.0f) || x == INFINITY) { if (x == 0.0f) return -INFINITY; if (x == INFINITY) return INFINITY; return NANF; }
    int e; float lm = log2_parts(x, &e);
    return (float)e + lm;
}
static float mt_rsqrt(float x) {
    uint32_t i = 0x5F3759DFu - (fbits(x) >> 1);
    float y = bitsf(i);
    float yy = y*y; float hx = 0.5f*x;
    return y * (1.5f - hx*yy);
}
static float mt_pow(float x, float y) {
    if (y != y || x != x) return NANF;
    if (y == 0.0f || x == 1.0f) return 1.0f;
    if (x == 0.0f) return (y > 0.0f) ? 0.0f : INFINITY;
    if (y == INFINITY) return (x > 1.0f) ? INFINITY : 0.0f;
    if (y == -INFINITY) return (x > 1.0f) ? 0.0f : INFINITY;
    if (x < 0.0f) {
        if (y == mt_floorf(y)) { float s = mt_pow(-x, y); return ((int)y & 1) ? -s : s; }
        return NANF;
    }
    if (x == INFINITY) return (y > 0.0f) ? INFINITY : 0.0f;
    int e; float lm = log2_parts(x, &e);
    float f = y * lm;
    float k = mt_rintf(f);
    float fr = f - k;
    float ez = (float)e * y + k;
    if (ez > 200.0f) return INFINITY;
    if (ez < -200.0f) return 0.0f;
    int ei = (int)ez;
    fr = fr + (ez - (float)ei);
    return ldexp_f32(mt_exp(fr * LN2), ei);
}

/* ---------------- xxHash64 ---------------- */
#define P1 11400714785074694791ULL
#define P2 14029467366897019727ULL
#define P3 1609587929392839161ULL
#define P4 9650029242287828579ULL
#define P5 2870177450012600261ULL
static uint64_t rotl(uint64_t x, int r) { return (x << r) | (x >> (64 - r)); }
static uint64_t rd64(const uint8_t* p) { uint64_t v; memcpy(&v, p, 8); return v; }
static uint32_t rd32(const uint8_t* p) { uint32_t v; memcpy(&v, p, 4); return v; }
static uint64_t xxh64(const uint8_t* data, size_t n, uint64_t seed) {
    const uint8_t* p = data; const uint8_t* end = data + n;
    uint64_t h;
    if (n >= 32) {
        uint64_t v1 = seed + P1 + P2, v2 = seed + P2, v3 = seed, v4 = seed - P1;
        do {
            v1 = rotl(v1 + rd64(p) * P2, 31) * P1; p += 8;
            v2 = rotl(v2 + rd64(p) * P2, 31) * P1; p += 8;
            v3 = rotl(v3 + rd64(p) * P2, 31) * P1; p += 8;
            v4 = rotl(v4 + rd64(p) * P2, 31) * P1; p += 8;
        } while (p <= end - 32);
        h = rotl(v1, 1) + rotl(v2, 7) + rotl(v3, 12) + rotl(v4, 18);
        uint64_t vs[4] = {v1, v2, v3, v4};
        for (int i = 0; i < 4; i++) { uint64_t k = vs[i] * P2; k = rotl(k, 31) * P1; h ^= k; h = h * P1 + P4; }
    } else h = seed + P5;
    h += n;
    while (p <= end - 8) { uint64_t k = rd64(p) * P2; k = rotl(k, 31) * P1; h ^= k; h = rotl(h, 27) * P1 + P4; p += 8; }
    if (p <= end - 4) { h ^= (uint64_t)rd32(p) * P1; h = rotl(h, 23) * P2 + P3; p += 4; }
    while (p < end) { h ^= (uint64_t)(*p) * P5; h = rotl(h, 11) * P1; p++; }
    h ^= h >> 33; h *= P2; h ^= h >> 29; h *= P3; h ^= h >> 32;
    return h;
}

static float call(const char* name, float x, float y, int* two) {
    *two = 0;
    if (!strcmp(name, "sin")) return mt_sin(x);
    if (!strcmp(name, "cos")) return mt_cos(x);
    if (!strcmp(name, "tan")) return mt_tan(x);
    if (!strcmp(name, "exp")) return mt_exp(x);
    if (!strcmp(name, "log")) return mt_log(x);
    if (!strcmp(name, "log2")) return mt_log2(x);
    if (!strcmp(name, "rsqrt")) return mt_rsqrt(x);
    if (!strcmp(name, "floorf")) return mt_floorf(x);
    if (!strcmp(name, "ceilf")) return mt_ceilf(x);
    if (!strcmp(name, "roundf")) return mt_roundf(x);
    if (!strcmp(name, "rintf")) return mt_rintf(x);
    *two = 1;
    if (!strcmp(name, "atan2")) return mt_atan2(x, y);
    return mt_pow(x, y);
}

