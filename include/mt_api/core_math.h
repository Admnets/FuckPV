/* mt_api_math.h — deterministic math core (core_math + core_units)
 *
 * MultiTool FPV simulator, Agent 04, contract v0.2 (2026-12-14).
 *
 * Install path: include/mt_api/core_math.h  (this file is the canonical source;
 * include/mt_api/core_units.h is a 3-line shim that includes it).
 *
 * Rules enforced by this module (see det_math.md):
 *   - binary32 only, round-to-nearest-even, no FMA contraction, no libm;
 *   - every function is pure, stateless, allocation-free, bit-identical on
 *     win-x64 / linux-x64 / linux-arm64 / wasm32;
 *   - argument domains are documented per function; out-of-domain input yields
 *     NaN (caught by the R14 NaN policy), never a platform-dependent value.
 *
 * Determinism: all functions are bit-exact across platforms given the compile
 * flags in determinism_spec.md §2. Reference vectors: test_vectors/ JSON files.
 */
#ifndef MT_API_MATH_H
#define MT_API_MATH_H

#include <stdint.h>
#include <stddef.h>

#include "mt_api/mt_types.h"   /* mt_vec3, mt_quat, mt_tick_t, mt_alloc (include/mt_api/mt_types.h) */

#ifdef __cplusplus
extern "C" {
#endif

#define MT_MATH_VERSION 0x0200u

/* ------------------------------------------------------------------ */
/* 0. Raw bit access and special values                                */
/* ------------------------------------------------------------------ */

#define MT_F32_NAN_BITS 0x7FC00000u
#define MT_F32_INF_BITS 0x7F800000u
#define MT_NAN (mt_bits_f32(MT_F32_NAN_BITS))
#define MT_INF (mt_bits_f32(MT_F32_INF_BITS))
#define MT_FLT_MIN 1.1754943508222875e-38f   /* 0x00800000 */
#define MT_FLT_MAX 3.4028234663852886e38f    /* 0x7F7FFFFF */
#define MT_FLT_EPS 1.1920928955078125e-07f   /* 0x34000000 */

/* Reinterpret float <-> uint32 without type punning UB (union punning is defined
 * behaviour in C11 and implemented identically by MSVC/clang/gcc).
 * // thread: any   // owns: none   // deterministic: yes */
typedef union { float f; uint32_t u; } mt_f32u;

static inline uint32_t mt_f32_bits(float x) { mt_f32u v; v.f = x; return v.u; }
static inline float mt_bits_f32(uint32_t b) { mt_f32u v; v.u = b; return v.f; }

/* ------------------------------------------------------------------ */
/* 1. Floating-point environment                                       */
/* ------------------------------------------------------------------ */

/* Set RN, mask all exceptions, FTZ/DAZ/FZ off. Idempotent.
 * // thread: main (call once before any sim tick)   // owns: none   // deterministic: yes */
void mt_fp_env_init(void);

/* 1 if the current FP environment is the required one (RN, FTZ/DAZ/FZ off).
 * On wasm32 always 1 (no control available, denormals are mandatory).
 * // thread: any   // owns: none   // deterministic: yes (reads FPCR/MXCSR) */
int mt_fp_env_ok(void);

/* ------------------------------------------------------------------ */
/* 2. Scalar math (det_math.md §2-§9)                                  */
/* ------------------------------------------------------------------ */

/* Domain |x| <= 8192.0f; outside (incl. NaN/Inf) -> NaN.
 * Max error: sin 1.87 ULP, cos 1.85 ULP, tan 3.0 ULP.
 * // thread: any   // owns: none   // deterministic: yes */
float mt_sin(float x);
float mt_cos(float x);
float mt_tan(float x);
/* sin and cos from one range reduction; returns sin, writes cos to *out_cos.
 * out_cos must be non-NULL. */
float mt_sincos(float x, float* out_cos);

/* Four-quadrant arctangent, result in [-pi, pi]. atan2(0,0) == 0.
 * Max error 2.85 ULP. */
float mt_atan2(float y, float x);

/* exp: domain [-87.33655, 88.72284]; below -> +0.0f (never subnormal),
 * above -> +Inf. Max error 1.25 ULP. */
float mt_exp(float x);
/* 2^x, same domain policy; max error 1.30 ULP. */
float mt_exp2(float x);
/* natural log: x>0; x==0 -> -Inf; x<0 -> NaN; +Inf -> +Inf. Max error 3.6 ULP. */
float mt_log(float x);
/* log2: same special cases, max error 4 ULP. */
float mt_log2(float x);
/* x^y with C99 special cases (0^0=1, 1^y=1, negative base only for integral y).
 * Max error 12 ULP for |y|<=3, ~1e-5 relative for |y|>8. */
float mt_pow(float x, float y);

/* IEEE-exact sqrt (thin wrapper over the hardware instruction).
 * Max error 0.5 ULP (correctly rounded). */
float mt_sqrt(float x);
/* Fast reciprocal sqrt: bit hack + exactly one Newton step, fixed order.
 * Relative error <= 1.73e-3. NOT for physics/FC state; use mt_sqrt + div. */
float mt_rsqrt(float x);

/* Bit-exact rounding, no libm. Special values pass through unchanged
 * (except |x|<1 -> +-1/0). Sign of zero is preserved. */
float mt_floorf(float x);
float mt_ceilf(float x);
float mt_roundf(float x);   /* half away from zero */
float mt_rintf(float x);    /* half to even */
float mt_truncf(float x);

/* ------------------------------------------------------------------ */
/* 3. Scalar helpers                                                   */
/* ------------------------------------------------------------------ */

static inline float mt_fabsf(float x) { return x < 0.0f ? -x : x; }
static inline float mt_copysignf(float mag, float sgn) {
    return (mt_f32_bits(sgn) & 0x80000000u) ? -mt_fabsf(mag) : mt_fabsf(mag);
}
static inline int mt_signbit(float x) { return (int)(mt_f32_bits(x) >> 31); }
static inline int mt_is_nan(float x) {
    return (mt_f32_bits(x) & 0x7F800000u) == 0x7F800000u &&
           (mt_f32_bits(x) & 0x007FFFFFu) != 0u;
}
static inline int mt_is_finite(float x) {
    return (mt_f32_bits(x) & 0x7F800000u) != 0x7F800000u;
}
/* clamp to [lo, hi]; NaN -> lo. lo <= hi required. */
static inline float mt_clampf(float v, float lo, float hi) {
    if (!(v >= lo)) return lo;
    return v > hi ? hi : v;
}
/* clamp to [0,1]; NaN -> 0. */
static inline float mt_saturate(float x) { return mt_clampf(x, 0.0f, 1.0f); }
static inline float mt_lerp(float a, float b, float t) { return a + (b - a) * t; }
/* sign: -1 / 0 / +1 (NaN -> 0). */
static inline float mt_signf(float x) {
    if (mt_is_nan(x)) return 0.0f;
    return x > 0.0f ? 1.0f : (x < 0.0f ? -1.0f : 0.0f);
}
/* safe float->int: NaN/Inf -> 0, out of range -> clamp. */
static inline int32_t mt_sat_int(float x, int32_t lo, int32_t hi) {
    if (!(x == x)) return 0;
    if (x <= (float)lo) return lo;
    if (x >= (float)hi) return hi;
    return (int32_t)x;
}
/* round-to-nearest-even to int32 with saturation |x| < 2^23 domain. */
static inline int32_t mt_rinti(float x) {
    float r = mt_rintf(x);
    return mt_sat_int(r, -16777216, 16777215);
}
/* flush values below FLT_MIN to zero (R7 denormal policy). */
static inline float mt_flushf(float x) {
    return (mt_fabsf(x) < MT_FLT_MIN) ? mt_copysignf(0.0f, x) : x;
}

/* ------------------------------------------------------------------ */
/* 4. vec3                                                             */
/* ------------------------------------------------------------------ */

/* All ops: out may alias inputs. Order of operations is fixed by the .c file. */
void  mt_vec3_add(mt_vec3* o, mt_vec3 a, mt_vec3 b);
void  mt_vec3_sub(mt_vec3* o, mt_vec3 a, mt_vec3 b);
void  mt_vec3_scale(mt_vec3* o, mt_vec3 a, float s);
void  mt_vec3_mul(mt_vec3* o, mt_vec3 a, mt_vec3 b);   /* component-wise */
void  mt_vec3_neg(mt_vec3* o, mt_vec3 a);
float mt_vec3_dot(mt_vec3 a, mt_vec3 b);
void  mt_vec3_cross(mt_vec3* o, mt_vec3 a, mt_vec3 b);
float mt_vec3_len_sq(mt_vec3 a);
float mt_vec3_len(mt_vec3 a);          /* sqrtf(dot) */
float mt_vec3_dist(mt_vec3 a, mt_vec3 b);
/* normalise; zero-length -> (0,0,0), returns the original length. */
float mt_vec3_normalize(mt_vec3* v);
void  mt_vec3_lerp(mt_vec3* o, mt_vec3 a, mt_vec3 b, float t);
/* component-wise clamp. */
void  mt_vec3_clamp(mt_vec3* o, mt_vec3 v, float lo, float hi);

/* ------------------------------------------------------------------ */
/* 5. quaternions (w scalar, FRD->world convention)                    */
/* ------------------------------------------------------------------ */

#define MT_QUAT_RENORM_INTERVAL 64u  /* ticks between renormalisations at 8 kHz */

void  mt_quat_identity(mt_quat* q);
void  mt_quat_mul(mt_quat* o, mt_quat a, mt_quat b);       /* o = a (x) b */
void  mt_quat_conj(mt_quat* o, mt_quat q);
float mt_quat_dot(mt_quat a, mt_quat b);
float mt_quat_norm(mt_quat q);
/* q *= 1/sqrt(q.q) using IEEE-exact sqrt and division. */
void  mt_quat_normalize(mt_quat* q);
/* Rotate v by q (assumes unit q). Uses t = 2*(q.xyz x v); v' = v + w*t + q.xyz x t. */
void  mt_quat_rotate_vec3(mt_vec3* o, mt_quat q, mt_vec3 v);
/* Rotate by the conjugate (world -> body when q is body->world). */
void  mt_quat_unrotate_vec3(mt_vec3* o, mt_quat q, mt_vec3 v);
/* Exact exponential map: q <- q (x) exp(0.5*w*dt). Series below 1e-3 rad. */
void  mt_quat_integrate_gyro(mt_quat* q, mt_vec3 gyro_rad_s, float dt);
/* Axis-angle (axis must be unit). */
void  mt_quat_from_axis_angle(mt_quat* q, mt_vec3 axis, float angle_rad);
/* ZYX (yaw-pitch-roll) Euler -> quaternion, FRD. */
void  mt_quat_from_euler_frd(mt_quat* q, float roll, float pitch, float yaw);
void  mt_quat_to_euler_frd(mt_quat q, float* roll, float* pitch, float* yaw);
/* Rotation matrix (row-major 3x3, column vectors: v_world = M * v_frd). */
void  mt_mat3_from_quat(float m[9], mt_quat q);
void  mt_mat3_mul_vec3(mt_vec3* o, const float m[9], mt_vec3 v);
void  mt_mat3_transpose(float o[9], const float m[9]);

/* ------------------------------------------------------------------ */
/* 6. RNG: xoshiro256** seeded through SplitMix64                      */
/* ------------------------------------------------------------------ */

typedef struct { uint64_t s[4]; } mt_rng;

/* Deterministic seeding: master seed + stream id -> 4 SplitMix64 words.
 * // thread: sim   // owns: r   // deterministic: yes */
void     mt_rng_seed(mt_rng* r, uint64_t seed, uint64_t stream);
uint32_t mt_rng_u32(mt_rng* r);
uint64_t mt_rng_u64(mt_rng* r);
/* uniform [0,1) with 24-bit mantissa: (u32 >> 8) * 2^-24, exact in binary32. */
float    mt_rng_f32(mt_rng* r);
/* standard normal, Box-Muller with mt_log/mt_cos; two draws per call. */
float    mt_rng_gauss(mt_rng* r);
/* derive an independent stream (does not advance the parent). */
void     mt_rng_split(const mt_rng* r, uint64_t stream, mt_rng* out);

/* ------------------------------------------------------------------ */
/* 7. Units and frames (core_units)                                    */
/* ------------------------------------------------------------------ */

#define MT_GRAVITY_M_S2 9.80665f      /* 0x411CE80A */
#define MT_RAD_TO_DEG 57.29577951308232f
#define MT_DEG_TO_RAD 0.017453292519943295f
#define MT_TWO_PI 6.283185307179586f
#define MT_PI_F 3.141592653589793f

/* FRD -> world (Y up, -Z forward) and back. Single source of truth for the frame
 * conversion (CONSTRAINTS.md §3). No module may build its own matrix. */
mt_vec3 mt_frd_to_world(mt_quat q, mt_vec3 v_frd);
mt_vec3 mt_world_to_frd(mt_quat q, mt_vec3 v_world);
/* wrap to (-pi, pi] using mt_rintf-free exact reduction. */
float mt_wrap_pi(float x);
/* body rate -> Euler rate (ZYX), for OSD/telemetry only, never for integration. */
void  mt_euler_rates_frd(float roll, float pitch, mt_vec3 w_frd, mt_vec3* euler_rates);

#ifdef __cplusplus
}
#endif

#endif /* MT_API_MATH_H */
