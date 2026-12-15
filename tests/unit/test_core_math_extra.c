/* test_core_math_extra.c — unit-тесты vec/quat/RNG/units и недостающие проверки core_math (AUDIT-001 A-005). */
#include "mt_api/core_math.h"
#include "mt_api/mt_constants.h"
#include <stdio.h>
#include <math.h>

static int fails = 0;
#define CHECK(cond, msg) do { if (!(cond)) { printf("FAIL: %s (%s:%d)\n", msg, __FILE__, __LINE__); fails++; } } while (0)
#define CHECK_NEAR(a, b, eps, msg) do { float _a = (float)(a), _b = (float)(b), _e = (float)(eps); \
    float _d = _a - _b; if (_d < 0.0f) _d = -_d; \
    if (!(_d <= _e)) { printf("FAIL: %s got=%g want=%g (tol %g)\n", msg, (double)_a, (double)_b, (double)_e); fails++; } } while (0)

int main(void) {
    mt_fp_env_init();
    CHECK(mt_fp_env_ok() == 1, "fp env ok after init");

    /* vec3 */
    mt_vec3 a = { 1.0f, 2.0f, 3.0f }, b = { 4.0f, 5.0f, 6.0f }, c;
    mt_vec3_cross(&c, a, b);
    CHECK_NEAR(c.x, -3.0f, 1e-6f, "cross.x");
    CHECK_NEAR(c.y, 6.0f, 1e-6f, "cross.y");
    CHECK_NEAR(c.z, -3.0f, 1e-6f, "cross.z");
    mt_vec3_add(&c, a, b);
    CHECK_NEAR(c.y, 7.0f, 1e-6f, "add.y");
    mt_vec3 d = { 3.0f, 4.0f, 0.0f };
    float len = mt_vec3_normalize(&d);
    CHECK_NEAR(len, 5.0f, 1e-6f, "normalize returns length");
    CHECK_NEAR(mt_vec3_len(d), 1.0f, 1e-6f, "normalize unit length");

    /* quat: identity rotate, roundtrip rotate/unrotate */
    mt_quat q;
    mt_quat_from_euler_frd(&q, 0.4f, -0.3f, 1.1f);
    mt_quat_normalize(&q);
    mt_vec3 v = { 0.2f, -1.3f, 2.4f }, r, back;
    mt_quat_rotate_vec3(&r, q, v);
    mt_quat_unrotate_vec3(&back, q, r);
    CHECK_NEAR(back.x, v.x, 2e-5f, "rotate/unrotate x");
    CHECK_NEAR(back.y, v.y, 2e-5f, "rotate/unrotate y");
    CHECK_NEAR(back.z, v.z, 2e-5f, "rotate/unrotate z");
    float roll, pitch, yaw;
    mt_quat_to_euler_frd(q, &roll, &pitch, &yaw);
    CHECK_NEAR(roll, 0.4f, 2e-5f, "euler roll");
    CHECK_NEAR(pitch, -0.3f, 2e-5f, "euler pitch");
    CHECK_NEAR(yaw, 1.1f, 2e-5f, "euler yaw");

    /* integrate gyro: zero rate keeps identity, normalizes after 64 ticks */
    mt_quat qi;
    mt_quat_identity(&qi);
    mt_vec3 zero = { 0.0f, 0.0f, 0.0f };
    mt_quat_integrate_gyro(&qi, zero, MT_DT_S);
    CHECK_NEAR(qi.w, 1.0f, 1e-7f, "zero gyro keeps identity w");
    mt_vec3 w = { 3.0f, -5.0f, 7.0f };
    for (int i = 0; i < 64; i++) mt_quat_integrate_gyro(&qi, w, MT_DT_S);
    mt_quat_normalize(&qi);
    CHECK_NEAR(mt_quat_norm(qi), 1.0f, 1e-6f, "quat norm after integration");
    mt_quat_mul(&qi, qi, qi); /* aliasing safety */
    CHECK_NEAR(mt_quat_norm(qi), 1.0f, 1e-3f, "quat mul aliasing keeps norm");

    /* frames */
    mt_quat id;
    mt_quat_identity(&id);
    mt_vec3 f = mt_frd_to_world(id, v);
    CHECK_NEAR(f.y, v.y, 1e-6f, "frd_to_world identity");
    mt_vec3 wv = mt_world_to_frd(id, f);
    CHECK_NEAR(wv.z, v.z, 1e-6f, "world_to_frd identity");

    /* scalar extras */
    CHECK_NEAR(mt_exp2(3.0f), 8.0f, 2e-5f, "exp2(3)");
    CHECK_NEAR(mt_exp2(-1.0f), 0.5f, 2e-5f, "exp2(-1)");
    CHECK_NEAR(mt_wrap_pi(3.5f * 3.14159265f), -1.5707963f, 2e-4f, "wrap_pi");
    CHECK_NEAR(mt_saturate(2.0f), 1.0f, 0.0f, "saturate>1");
    CHECK_NEAR(mt_saturate(MT_NAN), 0.0f, 0.0f, "saturate NaN->0");

    /* RNG determinism and split */
    mt_rng r1, r2, rs;
    mt_rng_seed(&r1, 42u, 7u);
    mt_rng_seed(&r2, 42u, 7u);
    for (int i = 0; i < 32; i++) CHECK(mt_rng_u32(&r1) == mt_rng_u32(&r2), "rng same seed same stream");
    mt_rng_seed(&r1, 42u, 7u);
    mt_rng_seed(&r2, 42u, 8u);
    CHECK(mt_rng_u32(&r1) != mt_rng_u32(&r2), "rng different stream differs");
    mt_rng_split(&r1, 1u, &rs);
    CHECK(mt_rng_u32(&rs) == mt_rng_u32(&r1) ? 0 : 1, "split seeding is independent");
    float g = mt_rng_gauss(&r1);
    CHECK(mt_is_finite(g), "gauss finite");
    float u = mt_rng_f32(&r1);
    CHECK(u >= 0.0f && u < 1.0f, "rng_f32 in [0,1)");

    printf("%s (%d failures)\n", fails ? "RESULT: FAIL" : "RESULT: ALL OK", fails);
    return fails ? 1 : 0;
}
