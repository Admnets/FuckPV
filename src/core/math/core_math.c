/* core_math.c — детерминированная математика (core_math + core_units).
 * Реализация по research/04_aerodynamics/det_math.md; скалярные функции портированы
 * из проверенного эталона research/04_aerodynamics/verify/detmath_core.h.
 * Только float32, без libm (кроме sqrtf), без FMA-контракции (флаги mt_deterministic).
 */
#include "mt_api/core_math.h"

extern float sqrtf(float);   /* IEEE-exact, единственная разрешённая libm-функция (R3) */

#define MT_NANF   (mt_bits_f32(0x7FC00000u))
#define MT_INFF   (mt_bits_f32(0x7F800000u))

/* ---------- hex float literals (как в проверенном эталоне) ---------- */
static const float PIO2_1 = 0x1.9200000000000p+0f, PIO2_2 = 0x1.fb40000000000p-12f,
                   PIO2_3 = 0x1.4440000000000p-24f, PIO2_4 = 0x1.68c0000000000p-39f,
                   INV_PIO2 = 0x1.45f3060000000p-1f, PIO2 = 0x1.921fb60000000p+0f,
                   PI = 0x1.921fb60000000p+1f, PI_4 = 0x1.921fb60000000p-1f,
                   TAN_PI_8 = 0x1.a8279a0000000p-2f, LN2_HI = 0x1.62e3000000000p-1f,
                   LN2_LO = 0x1.2fefa20000000p-17f, INV_LN2 = 0x1.7154760000000p+0f,
                   LN2 = 0x1.62e4300000000p-1f;

static const float S[5] = {
    -0x1.5555560000000p-3f, 0x1.1111120000000p-7f, -0x1.a019fe0000000p-13f,
    0x1.71d9a40000000p-19f, -0x1.aa264e0000000p-26f };
static const float Qc[5] = {
    0x1.5555560000000p-5f, -0x1.6c16c20000000p-10f, 0x1.a019ee0000000p-16f,
    -0x1.27da2e0000000p-22f, 0x1.19d2240000000p-29f };
static const float A[6] = {
    0x1.0000000000000p+0f, -0x1.5555440000000p-2f, 0x1.9990120000000p-3f,
    -0x1.23a02a0000000p-3f, 0x1.b0f0b00000000p-4f, -0x1.edacc80000000p-5f };
static const float E[7] = {
    0x1.0000000000000p+0f, 0x1.0000000000000p+0f, 0x1.0000000000000p-1f,
    0x1.5554040000000p-3f, 0x1.5554ac0000000p-5f, 0x1.126fa60000000p-7f,
    0x1.6d75320000000p-10f };
static const float L[6] = {
    0x1.0000000000000p+0f, 0x1.55555a0000000p-2f, 0x1.9996380000000p-3f,
    0x1.2512280000000p-3f, 0x1.b63e160000000p-4f, 0x1.f396560000000p-4f };

static float horner5(const float* c, float z) {
    float p = c[4];
    p = p * z + c[3]; p = p * z + c[2]; p = p * z + c[1]; p = p * z + c[0];
    return p;
}
static float horner6(const float* c, float z) {
    float p = c[5];
    p = p * z + c[4]; p = p * z + c[3]; p = p * z + c[2]; p = p * z + c[1]; p = p * z + c[0];
    return p;
}
static float horner7(const float* c, float z) {
    float p = c[6];
    p = p * z + c[5]; p = p * z + c[4]; p = p * z + c[3]; p = p * z + c[2]; p = p * z + c[1];
    p = p * z + c[0];
    return p;
}

static float mt_absf(float x) { return mt_fabsf(x); }
static float mt_copysignf_local(float m, float s) { return mt_copysignf(m, s); }

static float mt_floorf_impl(float x) {
    uint32_t b = mt_f32_bits(x);
    int e = (int)((b >> 23) & 0xFFu) - 127;
    if (e >= 23) return x;
    if (e < 0) { if (x == 0.0f) return x; return (b >> 31) ? -1.0f : 0.0f; }
    uint32_t mask = 0x007FFFFFu >> e;
    if ((b & mask) == 0) return x;
    b &= ~mask;
    if (b >> 31) b += (0x00800000u >> e);
    return mt_bits_f32(b);
}
static float mt_ceilf_impl(float x) {
    uint32_t b = mt_f32_bits(x);
    int e = (int)((b >> 23) & 0xFFu) - 127;
    if (e >= 23) return x;
    if (e < 0) { if (x == 0.0f) return x; return (b >> 31) ? 0.0f : 1.0f; }
    uint32_t mask = 0x007FFFFFu >> e;
    if ((b & mask) == 0) return x;
    b &= ~mask;
    if (!(b >> 31)) b += (0x00800000u >> e);
    return mt_bits_f32(b);
}
static float mt_rintf_impl(float x) {
    float t = mt_absf(x);
    if (!(t < 8388608.0f)) return x;
    float fl = mt_floorf_impl(t);
    float d = t - fl;
    float r = fl;
    if (d > 0.5f) r = fl + 1.0f;
    else if (d == 0.5f) { if (mt_f32_bits(fl) & 1u) r = fl + 1.0f; }
    return mt_copysignf_local(r, x);
}
static float mt_roundf_impl(float x) {
    float t = mt_absf(x);
    if (!(t < 8388608.0f)) return x;
    return mt_copysignf_local(mt_floorf_impl(t + 0.5f), x);
}
static float mt_truncf_impl(float x) {
    if (mt_absf(x) < 8388608.0f) return mt_copysignf_local(mt_floorf_impl(mt_absf(x)), x);
    return x;
}

/* ---------- floating-point environment ---------- */
#if defined(_MSC_VER)
extern int __cdecl _controlfp_s(unsigned int* current, unsigned int newval, unsigned int mask);
#define MT_MCW_RC   0x00000300u
#define MT_RC_NEAR  0x00000000u
#define MT_MCW_DN   0x00030000u
#define MT_DN_SAVE  0x00000000u
#define MT_DN_FLUSH 0x00010000u
void mt_fp_env_init(void) {
    (void)_controlfp_s(0, MT_RC_NEAR, MT_MCW_RC);
    (void)_controlfp_s(0, MT_DN_SAVE, MT_MCW_DN);
}
int mt_fp_env_ok(void) {
    unsigned int cw = 0;
    (void)_controlfp_s(&cw, 0, 0);
    return ((cw & MT_MCW_RC) == MT_RC_NEAR && (cw & MT_MCW_DN) != MT_DN_FLUSH);
}
#elif (defined(__x86_64__) || defined(__i386__)) && !defined(__wasm__)
static unsigned int mt_mxcsr_read(void) {
    unsigned int x;
    __asm__ __volatile__("stmxcsr %0" : "=m"(x));
    return x;
}
static void mt_mxcsr_write(unsigned int x) {
    __asm__ __volatile__("ldmxcsr %0" : : "m"(x));
}
void mt_fp_env_init(void) {
    /* RN, все исключения замаскированы, FTZ/DAZ выключены (биты 15 и 6 = 0). */
    unsigned int x = mt_mxcsr_read();
    x &= ~0xE040u;      /* очистить FTZ(15), RC(14:13), DAZ(6) */
    x |= 0x1F80u;       /* замаскировать флаги исключений */
    mt_mxcsr_write(x);
}
int mt_fp_env_ok(void) {
    unsigned int x = mt_mxcsr_read();
    return ((x & 0xE040u) == 0u);
}
#else
void mt_fp_env_init(void) { /* ARM/WASM: FPCR/окружение задаёт платформа */ }
int mt_fp_env_ok(void) { return 1; }
#endif
/* ---------- range reduction & trig ---------- */
static void mt_rr(float x, float* rr, int* jj) {
    float fn = mt_rintf_impl(x * INV_PIO2);
    float n = fn;
    float r = x - n * PIO2_1;
    r = r - n * PIO2_2;
    r = r - n * PIO2_3;
    r = r - n * PIO2_4;
    *rr = r;
    *jj = ((int)fn) & 3;
}
static float sin_poly(float r) { float z = r * r; float rz = r * z; return r + rz * horner5(S, z); }
static float cos_poly(float r) { float z = r * r; float zz = z * z; return (1.0f - 0.5f * z) + zz * horner5(Qc, z); }

float mt_sincos(float x, float* out_cos) {
    if (!(mt_absf(x) <= 8192.0f)) { *out_cos = MT_NANF; return MT_NANF; }
    float r; int j;
    mt_rr(x, &r, &j);
    float sr = sin_poly(r), cr = cos_poly(r);
    switch (j) {
      case 0: *out_cos = cr; return sr;
      case 1: *out_cos = -sr; return cr;
      case 2: *out_cos = -cr; return -sr;
      default: *out_cos = sr; return -cr;
    }
}
float mt_sin(float x) { float c; return mt_sincos(x, &c); }
float mt_cos(float x) { float c; mt_sincos(x, &c); return c; }
float mt_tan(float x) { float c; float s = mt_sincos(x, &c); return s / c; }

static float atan_poly(float t) {
    if (t > TAN_PI_8) {
        float s = (t - 1.0f) / (t + 1.0f);
        float w = s * s;
        return PI_4 + s * horner6(A, w);
    }
    float w = t * t;
    return t * horner6(A, w);
}
float mt_atan2(float y, float x) {
    if (x == 0.0f && y == 0.0f) return 0.0f;
    float ay = mt_absf(y), ax = mt_absf(x), a;
    if (ay > ax) a = PIO2 - atan_poly(ax / ay); else a = atan_poly(ay / ax);
    if (x < 0.0f) a = PI - a;
    if (y < 0.0f) a = -a;
    return a;
}

static float ldexp_f32(float x, int k) {
    while (k > 100) { x = x * 1.2676506002282294e30f; k -= 100; }
    while (k < -100) { x = x * 7.888609052210118e-31f; k += 100; }
    x = x * mt_bits_f32((uint32_t)(k + 127) << 23);
    if (x != 0.0f && mt_absf(x) < 1.1754943508222875e-38f) return 0.0f;
    return x;
}

float mt_exp(float x) {
    if (x != x) return x;
    if (x > 88.72284f) return MT_INFF;
    if (x < -87.33655f) return 0.0f;
    float k = mt_rintf_impl(x * INV_LN2);
    float r = x - k * LN2_HI;
    r = r - k * LN2_LO;
    return ldexp_f32(horner7(E, r), (int)k);
}
float mt_exp2(float x) {
    if (x != x) return x;
    if (x > 128.0f) return MT_INFF;
    if (x < -126.0f) return 0.0f;
    return mt_exp(x * LN2);
}

static float log2_parts(float x, int* e) {
    uint32_t b = mt_f32_bits(x);
    int ex = (int)((b >> 23) & 0xFFu) - 127;
    if (ex == -127) {
        x = x * 16777216.0f;
        b = mt_f32_bits(x);
        ex = (int)((b >> 23) & 0xFFu) - 127 - 24;
    }
    float m = mt_bits_f32((b & 0x007FFFFFu) | 0x3F800000u);
    if (m > 1.4142135f) { m = m * 0.5f; ex += 1; }
    float s = (m - 1.0f) / (m + 1.0f);
    float w = s * s;
    float lam = (2.0f * s) * horner6(L, w);
    *e = ex;
    return lam * INV_LN2;
}
float mt_log(float x) {
    if (x != x) return x;
    if (x < 0.0f) return MT_NANF;
    if (x == 0.0f) return -MT_INFF;
    if (x == MT_INFF) return x;
    int e;
    float lm = log2_parts(x, &e);
    float t1 = (float)e * LN2_HI, t2 = (float)e * LN2_LO;
    float r = lm * LN2;
    return (r + t1) + t2;
}
float mt_log2(float x) {
    if (!(x > 0.0f) || x == MT_INFF) {
        if (x == 0.0f) return -MT_INFF;
        if (x == MT_INFF) return MT_INFF;
        return MT_NANF;
    }
    int e;
    float lm = log2_parts(x, &e);
    return (float)e + lm;
}
float mt_rsqrt(float x) {
    uint32_t i = 0x5F3759DFu - (mt_f32_bits(x) >> 1);
    float y = mt_bits_f32(i);
    float yy = y * y;
    float hx = 0.5f * x;
    return y * (1.5f - hx * yy);
}
float mt_sqrt(float x) { return sqrtf(x); }
float mt_pow(float x, float y) {
    if (y != y || x != x) return MT_NANF;
    if (y == 0.0f || x == 1.0f) return 1.0f;
    if (x == 0.0f) return (y > 0.0f) ? 0.0f : MT_INFF;
    if (y == MT_INFF) return (x > 1.0f) ? MT_INFF : 0.0f;
    if (y == -MT_INFF) return (x > 1.0f) ? 0.0f : MT_INFF;
    if (x < 0.0f) {
        if (y == mt_floorf_impl(y)) {
            float s = mt_pow(-x, y);
            return ((int)y & 1) ? -s : s;
        }
        return MT_NANF;
    }
    if (x == MT_INFF) return (y > 0.0f) ? MT_INFF : 0.0f;
    int e;
    float lm = log2_parts(x, &e);
    float f = y * lm;
    float k = mt_rintf_impl(f);
    float fr = f - k;
    float ez = (float)e * y + k;
    if (ez > 200.0f) return MT_INFF;
    if (ez < -200.0f) return 0.0f;
    int ei = (int)ez;
    fr = fr + (ez - (float)ei);
    return ldexp_f32(mt_exp(fr * LN2), ei);
}
float mt_floorf(float x) { return mt_floorf_impl(x); }
float mt_ceilf(float x) { return mt_ceilf_impl(x); }
float mt_roundf(float x) { return mt_roundf_impl(x); }
float mt_rintf(float x) { return mt_rintf_impl(x); }
float mt_truncf(float x) { return mt_truncf_impl(x); }

/* ---------- vec3 ---------- */
void mt_vec3_add(mt_vec3* o, mt_vec3 a, mt_vec3 b) { o->x = a.x + b.x; o->y = a.y + b.y; o->z = a.z + b.z; }
void mt_vec3_sub(mt_vec3* o, mt_vec3 a, mt_vec3 b) { o->x = a.x - b.x; o->y = a.y - b.y; o->z = a.z - b.z; }
void mt_vec3_scale(mt_vec3* o, mt_vec3 a, float s) { o->x = a.x * s; o->y = a.y * s; o->z = a.z * s; }
void mt_vec3_mul(mt_vec3* o, mt_vec3 a, mt_vec3 b) { o->x = a.x * b.x; o->y = a.y * b.y; o->z = a.z * b.z; }
void mt_vec3_neg(mt_vec3* o, mt_vec3 a) { o->x = -a.x; o->y = -a.y; o->z = -a.z; }
float mt_vec3_dot(mt_vec3 a, mt_vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
void mt_vec3_cross(mt_vec3* o, mt_vec3 a, mt_vec3 b) {
    float x = a.y * b.z - a.z * b.y;
    float y = a.z * b.x - a.x * b.z;
    float z = a.x * b.y - a.y * b.x;
    o->x = x; o->y = y; o->z = z;
}
float mt_vec3_len_sq(mt_vec3 a) { return mt_vec3_dot(a, a); }
float mt_vec3_len(mt_vec3 a) { return sqrtf(mt_vec3_dot(a, a)); }
float mt_vec3_dist(mt_vec3 a, mt_vec3 b) {
    mt_vec3 d;
    mt_vec3_sub(&d, a, b);
    return sqrtf(mt_vec3_dot(d, d));
}
float mt_vec3_normalize(mt_vec3* v) {
    float len = mt_vec3_len(*v);
    if (len > 0.0f) {
        float inv = 1.0f / len;
        v->x *= inv; v->y *= inv; v->z *= inv;
    } else {
        v->x = 0.0f; v->y = 0.0f; v->z = 0.0f;
    }
    return len;
}
void mt_vec3_lerp(mt_vec3* o, mt_vec3 a, mt_vec3 b, float t) {
    o->x = a.x + (b.x - a.x) * t;
    o->y = a.y + (b.y - a.y) * t;
    o->z = a.z + (b.z - a.z) * t;
}
void mt_vec3_clamp(mt_vec3* o, mt_vec3 v, float lo, float hi) {
    o->x = mt_clampf(v.x, lo, hi);
    o->y = mt_clampf(v.y, lo, hi);
    o->z = mt_clampf(v.z, lo, hi);
}

/* ---------- quaternions (w scalar) ---------- */
void mt_quat_identity(mt_quat* q) { q->x = 0.0f; q->y = 0.0f; q->z = 0.0f; q->w = 1.0f; }
void mt_quat_mul(mt_quat* o, mt_quat a, mt_quat b) {
    float w0 = a.w * b.w, w1 = a.x * b.x, w2 = a.y * b.y, w3 = a.z * b.z;
    float x0 = a.w * b.x, x1 = a.x * b.w, x2 = a.y * b.z, x3 = a.z * b.y;
    float y0 = a.w * b.y, y1 = a.x * b.z, y2 = a.y * b.w, y3 = a.z * b.x;
    float z0 = a.w * b.z, z1 = a.x * b.y, z2 = a.y * b.x, z3 = a.z * b.w;
    o->w = (w0 - w1) - (w2 + w3);
    o->x = ((x0 + x1) + x2) - x3;
    o->y = ((y0 - y1) + y2) + y3;
    o->z = ((z0 + z1) - z2) + z3;
}
void mt_quat_conj(mt_quat* o, mt_quat q) { o->x = -q.x; o->y = -q.y; o->z = -q.z; o->w = q.w; }
float mt_quat_dot(mt_quat a, mt_quat b) { return a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w; }
float mt_quat_norm(mt_quat q) { return sqrtf(mt_quat_dot(q, q)); }
void mt_quat_normalize(mt_quat* q) {
    float a = q->w * q->w, b = q->x * q->x, c = q->y * q->y, d = q->z * q->z;
    float s = (a + b) + (c + d);
    float n = sqrtf(s);
    if (n > 0.0f) {
        float inv = 1.0f / n;
        q->x *= inv; q->y *= inv; q->z *= inv; q->w *= inv;
    }
}
void mt_quat_rotate_vec3(mt_vec3* o, mt_quat q, mt_vec3 v) {
    mt_vec3 qv = { q.x, q.y, q.z };
    mt_vec3 t;
    mt_vec3_cross(&t, qv, v);
    t.x *= 2.0f; t.y *= 2.0f; t.z *= 2.0f;
    mt_vec3 u;
    mt_vec3_cross(&u, qv, t);
    o->x = v.x + q.w * t.x + u.x;
    o->y = v.y + q.w * t.y + u.y;
    o->z = v.z + q.w * t.z + u.z;
}
void mt_quat_unrotate_vec3(mt_vec3* o, mt_quat q, mt_vec3 v) {
    mt_quat c;
    mt_quat_conj(&c, q);
    mt_quat_rotate_vec3(o, c, v);
}
void mt_quat_integrate_gyro(mt_quat* q, mt_vec3 gyro_rad_s, float dt) {
    float wx = gyro_rad_s.x * dt, wy = gyro_rad_s.y * dt, wz = gyro_rad_s.z * dt;
    float ang2 = (wx * wx + wy * wy) + wz * wz;
    float ang = sqrtf(ang2);
    float c, s;
    if (ang < 1e-3f) {
        c = 1.0f - ang2 * 0.125f;
        s = 0.5f - (ang2 * ang2) * 0.020833334f;
    } else {
        float half = ang * 0.5f;
        c = mt_cos(half);
        s = mt_sin(half) / ang;
    }
    mt_quat dq;
    dq.x = s * wx; dq.y = s * wy; dq.z = s * wz; dq.w = c;
    mt_quat t;
    mt_quat_mul(&t, *q, dq);
    *q = t;
}
void mt_quat_from_axis_angle(mt_quat* q, mt_vec3 axis, float angle_rad) {
    float half = angle_rad * 0.5f;
    float s = mt_sin(half);
    q->x = axis.x * s; q->y = axis.y * s; q->z = axis.z * s; q->w = mt_cos(half);
}
void mt_quat_from_euler_frd(mt_quat* q, float roll, float pitch, float yaw) {
    mt_quat qx, qy, qz, t;
    mt_vec3 ax = { 1.0f, 0.0f, 0.0f }, ay = { 0.0f, 1.0f, 0.0f }, az = { 0.0f, 0.0f, 1.0f };
    mt_quat_from_axis_angle(&qx, ax, roll);
    mt_quat_from_axis_angle(&qy, ay, pitch);
    mt_quat_from_axis_angle(&qz, az, yaw);
    mt_quat_mul(&t, qy, qx);
    mt_quat_mul(q, qz, t);
}
void mt_quat_to_euler_frd(mt_quat q, float* roll, float* pitch, float* yaw) {
    float m[9];
    mt_mat3_from_quat(m, q);
    *pitch = mt_atan2(-m[6], sqrtf(m[7] * m[7] + m[8] * m[8]));
    *roll = mt_atan2(m[7], m[8]);
    *yaw = mt_atan2(m[3], m[0]);
}
void mt_mat3_from_quat(float m[9], mt_quat q) {
    float xx = q.x * q.x, yy = q.y * q.y, zz = q.z * q.z;
    float xy = q.x * q.y, xz = q.x * q.z, yz = q.y * q.z;
    float wx = q.w * q.x, wy = q.w * q.y, wz = q.w * q.z;
    m[0] = 1.0f - 2.0f * (yy + zz);
    m[1] = 2.0f * (xy - wz);
    m[2] = 2.0f * (xz + wy);
    m[3] = 2.0f * (xy + wz);
    m[4] = 1.0f - 2.0f * (xx + zz);
    m[5] = 2.0f * (yz - wx);
    m[6] = 2.0f * (xz - wy);
    m[7] = 2.0f * (yz + wx);
    m[8] = 1.0f - 2.0f * (xx + yy);
}
void mt_mat3_mul_vec3(mt_vec3* o, const float m[9], mt_vec3 v) {
    float x = m[0] * v.x + m[1] * v.y + m[2] * v.z;
    float y = m[3] * v.x + m[4] * v.y + m[5] * v.z;
    float z = m[6] * v.x + m[7] * v.y + m[8] * v.z;
    o->x = x; o->y = y; o->z = z;
}
void mt_mat3_transpose(float o[9], const float m[9]) {
    float t[9];
    t[0] = m[0]; t[1] = m[3]; t[2] = m[6];
    t[3] = m[1]; t[4] = m[4]; t[5] = m[7];
    t[6] = m[2]; t[7] = m[5]; t[8] = m[8];
    for (int i = 0; i < 9; i++) o[i] = t[i];
}

/* ---------- RNG: SplitMix64 + xoshiro256** ---------- */
static uint64_t splitmix64(uint64_t* state) {
    uint64_t z = (*state += 0x9E3779B97F4A7C15ULL);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
}
void mt_rng_seed(mt_rng* r, uint64_t seed, uint64_t stream) {
    uint64_t s = seed ^ (stream * 0x9E3779B97F4A7C15ULL);
    r->s[0] = splitmix64(&s);
    r->s[1] = splitmix64(&s);
    r->s[2] = splitmix64(&s);
    r->s[3] = splitmix64(&s);
}
static inline uint64_t rotl64(uint64_t x, int k) { return (x << k) | (x >> (64 - k)); }
uint64_t mt_rng_u64(mt_rng* r) {
    uint64_t result = rotl64(r->s[1] * 5ULL, 7) * 9ULL;
    uint64_t t = r->s[1] << 17;
    r->s[2] ^= r->s[0];
    r->s[3] ^= r->s[1];
    r->s[1] ^= r->s[2];
    r->s[0] ^= r->s[3];
    r->s[2] ^= t;
    r->s[3] = rotl64(r->s[3], 45);
    return result;
}
uint32_t mt_rng_u32(mt_rng* r) { return (uint32_t)(mt_rng_u64(r) >> 32); }
float mt_rng_f32(mt_rng* r) {
    uint32_t u = mt_rng_u32(r);
    return (float)(u >> 8) * (1.0f / 16777216.0f);
}
float mt_rng_gauss(mt_rng* r) {
    float u1 = mt_rng_f32(r);
    float u2 = mt_rng_f32(r);
    if (u1 < 1.0e-7f) u1 = 1.0e-7f;
    return sqrtf(-2.0f * mt_log(u1)) * mt_cos(6.283185307179586f * u2);
}
void mt_rng_split(const mt_rng* r, uint64_t stream, mt_rng* out) {
    mt_rng_seed(out, r->s[0] ^ r->s[3], stream);
}

/* ---------- units and frames ---------- */
mt_vec3 mt_frd_to_world(mt_quat q, mt_vec3 v_frd) {
    mt_vec3 o;
    mt_quat_rotate_vec3(&o, q, v_frd);
    return o;
}
mt_vec3 mt_world_to_frd(mt_quat q, mt_vec3 v_world) {
    mt_vec3 o;
    mt_quat_unrotate_vec3(&o, q, v_world);
    return o;
}
float mt_wrap_pi(float x) {
    if (!mt_is_finite(x)) return x;
    float n = mt_rintf(x / (2.0f * PI));
    return x - n * (2.0f * PI);
}
void mt_euler_rates_frd(float roll, float pitch, mt_vec3 w_frd, mt_vec3* euler_rates) {
    /* ZYX body-rate -> Euler-rate (для OSD/телеметрии, не для интеграции). */
    float cr = mt_cos(roll), sr = mt_sin(roll);
    float cp = mt_cos(pitch);
    float tp = (mt_absf(cp) > 1.0e-6f) ? (mt_sin(pitch) / cp) : 0.0f;
    float inv_cp = (mt_absf(cp) > 1.0e-6f) ? (1.0f / cp) : 0.0f;
    euler_rates->x = w_frd.x + (w_frd.y * sr + w_frd.z * cr) * tp;
    euler_rates->y = w_frd.y * cr - w_frd.z * sr;
    euler_rates->z = (w_frd.y * sr + w_frd.z * cr) * inv_cp;
}