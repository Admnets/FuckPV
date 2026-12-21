/* test_ground_support.c — T-125: устойчивая контактная опора на земле.
 *
 * Проверяет:
 *   - покой на земле для пресетов 3"/5"/7" при yaw 0/30/60/90:
 *     |roll|, |pitch| <= 0.05 deg, равные тяги моторов (thrust_eff_n);
 *   - полный фасад cp_world с OBB-полом: плоскость ground_y_m дедуплицируется,
 *     покой и равенство тяг при равном DShot;
 *   - посадку с высоты (без крена, без краша при малой энергии);
 *   - наклонную поверхность (12 deg) — тело удерживается параллельно склону;
 *   - край платформы: все 4 точки на платформе — устойчиво; 2 точки за краем —
 *     опрокидывание и падение.
 *
 * Оси/кватернионы: FRD->world, уровень — q_level=(0.5,0.5,-0.5,0.5).
 */
#include "mt_api/core_physics.h"
#include "mt_api/core_body.h"
#include "mt_api/core_math.h"
#include "mt_api/mt_constants.h"
#include "cb_internal.h"
#include "cp_world_geom.h"
#include "mt_preset.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static int fails = 0;
static int checks = 0;

#define CHECK(cond, msg)                                                                           \
    do {                                                                                           \
        checks++;                                                                                  \
        if (!(cond)) {                                                                             \
            printf("FAIL: %s (%s:%d)\n", msg, __FILE__, __LINE__);                                 \
            fails++;                                                                               \
        }                                                                                          \
    } while (0)

static const float DEG = 57.29577951308232f;
static const float RAD = 0.017453292519943295f;

static mt_quat q_level(void) {
    mt_quat q;
    q.x = 0.5f;
    q.y = 0.5f;
    q.z = -0.5f;
    q.w = 0.5f;
    return q;
}

static mt_quat q_world_axis(mt_vec3 axis, float angle) {
    mt_quat q;
    mt_quat_from_axis_angle(&q, axis, angle);
    return q;
}

static mt_quat q_level_yaw(float yaw_rad) {
    mt_quat qy = q_world_axis((mt_vec3){0.0f, 1.0f, 0.0f}, yaw_rad);
    mt_quat q;
    mt_quat_mul(&q, qy, q_level());
    return q;
}

static mt_quat q_level_tilt_z(float phi_rad) {
    mt_quat qt = q_world_axis((mt_vec3){0.0f, 0.0f, 1.0f}, phi_rad);
    mt_quat q;
    mt_quat_mul(&q, qt, q_level());
    return q;
}

/* Угол между осью "вверх" тела (FRD -Z) и мировым +Y, а также отдельные
 * roll/pitch малыми углами по вектору мировой вертикали в связанных осях. */
static void body_tilt_deg(mt_quat q, float *roll_deg, float *pitch_deg, float *up_dot) {
    mt_vec3 up_world;
    mt_quat_rotate_vec3(&up_world, q, (mt_vec3){0.0f, 0.0f, -1.0f});
    mt_vec3 up_in_body;
    mt_quat_unrotate_vec3(&up_in_body, q, (mt_vec3){0.0f, 1.0f, 0.0f});
    float px = up_in_body.x;
    if (px > 1.0f)
        px = 1.0f;
    if (px < -1.0f)
        px = -1.0f;
    *pitch_deg = mt_atan2(px, mt_sqrt(1.0f - px * px)) * DEG;
    *roll_deg = mt_atan2(-up_in_body.y, -up_in_body.z) * DEG;
    *up_dot = up_world.y;
}

static float angle_between_deg(mt_vec3 a, mt_vec3 b) {
    float d = a.x * b.x + a.y * b.y + a.z * b.z;
    if (d > 1.0f)
        d = 1.0f;
    if (d < -1.0f)
        d = -1.0f;
    return mt_atan2(mt_sqrt(1.0f - d * d), d) * DEG;
}

static int load_preset(const char *path, cp_desc *d) {
    char err[256];
    memset(d, 0, sizeof(*d));
    mt_status st = mt_preset_load_file(path, d, err, sizeof(err));
    if (st != MT_OK) {
        printf("FAIL: load preset %s: %s\n", path, err);
        fails++;
    }
    checks++;
    return st == MT_OK;
}

static float thrust_spread_rel(const float t[CB_MAX_MOTORS]) {
    float mn = t[0], mx = t[0];
    for (uint32_t i = 1; i < CB_MAX_MOTORS; i++) {
        if (t[i] < mn)
            mn = t[i];
        if (t[i] > mx)
            mx = t[i];
    }
    float avg = 0.0f;
    for (uint32_t i = 0; i < CB_MAX_MOTORS; i++)
        avg += t[i];
    avg *= 0.25f;
    if (!(avg > 1.0e-9f))
        return 1.0f;
    return (mx - mn) / avg;
}

/* ---------------- 3"/5"/7" x yaw 0/30/60/90: покой и равенство тяг ---------------- */

static void test_preset_ground_rest(const cp_desc *preset, const char *label) {
    cb_desc b = preset->body;
    b.ground_y_m = 0.0f;
    float rb = b.body_radius_m;
    float mass = b.dry_mass_kg + b.battery_mass_kg;
    float mg = mass * b.gravity_m_s2;
    const float yaws[4] = {0.0f, 30.0f * RAD, 60.0f * RAD, 90.0f * RAD};
    const float dt = 1.0f / 8000.0f;

    for (int yi = 0; yi < 4; yi++) {
        mt_pose spawn;
        memset(&spawn, 0, sizeof(spawn));
        spawn.pos = (mt_vec3){0.0f, rb, 0.0f};
        spawn.rot = q_level_yaw(yaws[yi]);
        cb_world *w = cb_create(&b, NULL);
        CHECK(w != NULL, "rest: cb_create");
        if (!w)
            return;
        cb_reset(w, &b, &spawn, 5u);

        cb_actuation act;
        memset(&act, 0, sizeof(act));
        for (uint32_t i = 0; i < CB_MAX_MOTORS; i++)
            act.thrust_n[i] = 0.5f * mg * 0.25f;

        int finite_ok = 1;
        for (int t = 0; t < 8000; t++) {
            cb_step(w, &act, dt);
        }
        cb_state st;
        cb_get_state(w, &st);
        finite_ok = mt_is_finite(st.pose.pos.y) && mt_is_finite(st.pose.rot.w) &&
                    mt_is_finite(st.thrust_eff_n[0]) && st.nan_count == 0;
        float roll = 0.0f, pitch = 0.0f, up_dot = 0.0f;
        body_tilt_deg(st.pose.rot, &roll, &pitch, &up_dot);
        float spread = thrust_spread_rel(st.thrust_eff_n);
        printf("rest[%s] yaw=%3.0f: roll=%+.4f pitch=%+.4f y=%.5f (rb=%.3f) "
               "Teff_scatter=%.2e\n",
               label, (double)(yaws[yi] * DEG), (double)roll, (double)pitch, (double)st.pose.pos.y,
               (double)rb, (double)spread);
        CHECK(finite_ok, "rest: finite/nan=0");
        CHECK(mt_fabsf(roll) <= 0.05f, "rest: |roll| <= 0.05 deg");
        CHECK(mt_fabsf(pitch) <= 0.05f, "rest: |pitch| <= 0.05 deg");
        CHECK(mt_fabsf(st.pose.pos.y - rb) <= 0.005f, "rest: y at body_radius");
        CHECK(mt_vec3_len(st.pose.vel) < 1.0e-4f, "rest: velocity ~0");
        CHECK((st.contact_flags & CB_CONTACT_BODY) != 0u, "rest: BODY contact");
        CHECK((st.contact_flags & CB_CONTACT_GROUND) != 0u, "rest: GROUND flag");
        CHECK(spread <= 2.0e-3f, "rest: equal motor thrust_eff");
        cb_destroy(w);
    }
}

/* ---------------- cp_world + OBB-пол (дедупликация ground_y_m) ---------------- */

static void test_cp_obb_floor_rest(const cp_desc *preset, const char *label) {
    cp_desc d = *preset;
    float rb = d.body.body_radius_m;
    d.body.ground_y_m = 0.0f;
    d.spawn_pos = (mt_vec3){0.0f, rb, 0.0f};
    d.spawn_rot = q_level_yaw(30.0f * RAD);
    char err[256];
    CHECK(cp_validate(&d, err, sizeof(err)) == MT_OK, "cp rest: validate");

    cp_world *w = cp_create(&d, NULL);
    CHECK(w != NULL, "cp rest: create");
    if (!w)
        return;
    cb_obb_desc od;
    memset(&od, 0, sizeof(od));
    od.center = (mt_vec3){0.0f, -0.5f, 0.0f};
    mt_quat_identity(&od.rot);
    od.half_extents = (mt_vec3){30.0f, 0.5f, 30.0f};
    od.material_id = 0u;
    od.flags = CB_OBB_STATIC;
    od.mass_kg = 0.0f;
    CHECK(cp_world_add_obb(w, &od, NULL) == MT_OK, "cp rest: add floor OBB");
    CHECK(cp_world_finalize_geometry(w) == MT_OK, "cp rest: finalize geometry");
    cp_reset(w, &d, d.master_seed);

    cp_esc_input in;
    memset(&in, 0, sizeof(in));
    in.dshot_valid = 0x0Fu;
    cp_state st;
    cp_get_state(w, &st);
    for (int k = 0; k < 2600; k++)
        cp_step(w, &in, &st);
    for (int i = 0; i < 4; i++)
        in.dshot[i] = 300u;
    int finite_ok = 1;
    for (int k = 0; k < 6000; k++) {
        cp_step(w, &in, &st);
        if (!mt_is_finite(st.pose.pos.y) || st.nan_count != 0)
            finite_ok = 0;
    }
    float roll = 0.0f, pitch = 0.0f, up_dot = 0.0f;
    body_tilt_deg(st.pose.rot, &roll, &pitch, &up_dot);
    float spread = thrust_spread_rel(st.thrust_eff_n);
    printf("cp-rest[%s]: roll=%+.4f pitch=%+.4f y=%.5f Teff_scatter=%.2e "
           "contacts=0x%x flags=0x%x\n",
           label, (double)roll, (double)pitch, (double)st.pose.pos.y, (double)spread,
           (unsigned)st.contact_flags, (unsigned)st.flags);
    CHECK(finite_ok, "cp rest: finite/nan=0");
    CHECK(mt_fabsf(roll) <= 0.05f, "cp rest: |roll| <= 0.05 deg");
    CHECK(mt_fabsf(pitch) <= 0.05f, "cp rest: |pitch| <= 0.05 deg");
    CHECK(mt_fabsf(st.pose.pos.y - rb) <= 0.01f, "cp rest: y at body_radius");
    CHECK((st.contact_flags & CB_CONTACT_BODY) != 0u, "cp rest: BODY contact");
    CHECK((st.contact_flags & CB_CONTACT_OBB) != 0u, "cp rest: OBB contact (dedup)");
    CHECK((st.flags & CP_STATE_FLAG_CRASHED) == 0u, "cp rest: not crashed");
    CHECK(st.thrust_eff_n[0] > 0.0f, "cp rest: motors thrusting");
    CHECK(spread <= 2.0e-3f, "cp rest: equal motor thrust_eff");
    cp_destroy(w);
}

/* ---------------- посадка (свободное падение на ровную землю) ---------------- */

static void test_landing(const cp_desc *preset) {
    cb_desc b = preset->body;
    b.ground_y_m = 0.0f;
    b.auto_respawn = 0u;
    float rb = b.body_radius_m;
    mt_pose spawn;
    memset(&spawn, 0, sizeof(spawn));
    spawn.pos = (mt_vec3){0.0f, rb + 0.20f, 0.0f};
    spawn.rot = q_level_yaw(30.0f * RAD);
    cb_world *w = cb_create(&b, NULL);
    CHECK(w != NULL, "landing: create");
    if (!w)
        return;
    cb_reset(w, &b, &spawn, 9u);
    cb_actuation act;
    memset(&act, 0, sizeof(act));
    const float dt = 1.0f / 8000.0f;
    for (int t = 0; t < 8000; t++)
        cb_step(w, &act, dt);
    cb_state st;
    cb_get_state(w, &st);
    float roll = 0.0f, pitch = 0.0f, up_dot = 0.0f;
    body_tilt_deg(st.pose.rot, &roll, &pitch, &up_dot);
    printf("landing: roll=%+.4f pitch=%+.4f y=%.5f (rb=%.3f) crashed=%d\n", (double)roll,
           (double)pitch, (double)st.pose.pos.y, (double)rb, (int)cb_is_crashed(w));
    CHECK(mt_is_finite(st.pose.pos.y) && st.nan_count == 0, "landing: finite");
    CHECK(cb_is_crashed(w) == 0, "landing: no crash at 0.2 m drop");
    CHECK(mt_fabsf(roll) <= 0.05f, "landing: |roll| <= 0.05 deg");
    CHECK(mt_fabsf(pitch) <= 0.05f, "landing: |pitch| <= 0.05 deg");
    CHECK(mt_fabsf(st.pose.pos.y - rb) <= 0.005f, "landing: rests at body_radius");
    CHECK((st.contact_flags & CB_CONTACT_BODY) != 0u, "landing: BODY contact");
    CHECK((st.contact_flags & CB_CONTACT_GROUND) != 0u, "landing: GROUND flag");
    cb_destroy(w);
}

/* ---------------- наклонная поверхность 12 deg ---------------- */

static void test_inclined_surface(const cp_desc *preset) {
    cb_desc b = preset->body;
    b.ground_y_m = -1000.0f;
    b.auto_respawn = 0u;
    float rb = b.body_radius_m;
    float phi = 12.0f * RAD;
    mt_quat rot = q_world_axis((mt_vec3){0.0f, 0.0f, 1.0f}, phi);
    mt_vec3 n, nc;
    mt_quat_rotate_vec3(&n, rot, (mt_vec3){0.0f, 1.0f, 0.0f});
    nc = (mt_vec3){-n.x * 0.5f, -n.y * 0.5f, -n.z * 0.5f};
    cb_world *w = cb_create(&b, NULL);
    CHECK(w != NULL, "incline: create");
    if (!w)
        return;
    cb_material mats[1];
    memset(mats, 0, sizeof(mats));
    mats[0].friction = 1.0f;
    mats[0].restitution = 0.0f;
    mats[0].crash_scale = 1.0f;
    CHECK(cb_world_set_materials(w, mats, 1u) == MT_OK, "incline: materials");
    cb_obb_desc od;
    memset(&od, 0, sizeof(od));
    od.center = nc;
    od.rot = rot;
    od.half_extents = (mt_vec3){10.0f, 0.5f, 10.0f};
    od.material_id = 0u;
    od.flags = CB_OBB_STATIC;
    od.mass_kg = 0.0f;
    CHECK(cb_world_add_obb(w, &od, NULL) == MT_OK, "incline: add OBB");
    CHECK(cb_world_finalize(w) == MT_OK, "incline: finalize");

    mt_pose spawn;
    memset(&spawn, 0, sizeof(spawn));
    spawn.pos = (mt_vec3){n.x * (rb + 0.02f), n.y * (rb + 0.02f), n.z * (rb + 0.02f)};
    spawn.rot = q_level_tilt_z(phi);
    cb_reset(w, &b, &spawn, 13u);

    cb_actuation act;
    memset(&act, 0, sizeof(act));
    const float dt = 1.0f / 8000.0f;
    for (int t = 0; t < 8000; t++)
        cb_step(w, &act, dt);
    cb_state st;
    cb_get_state(w, &st);
    mt_vec3 up_world;
    mt_quat_rotate_vec3(&up_world, st.pose.rot, (mt_vec3){0.0f, 0.0f, -1.0f});
    float tilt_err = angle_between_deg(up_world, n);
    float drift = mt_vec3_len((mt_vec3){st.pose.pos.x - spawn.pos.x, st.pose.pos.y - spawn.pos.y,
                                        st.pose.pos.z - spawn.pos.z});
    printf("incline: tilt_err=%.4f deg drift=%.5f m contacts=0x%x\n", (double)tilt_err,
           (double)drift, (unsigned)st.contact_flags);
    CHECK(mt_is_finite(st.pose.pos.y) && st.nan_count == 0, "incline: finite");
    CHECK(tilt_err <= 0.05f, "incline: body aligned to slope (<=0.05 deg)");
    CHECK(drift <= 0.05f, "incline: holds position on slope (friction)");
    CHECK((st.contact_flags & CB_CONTACT_BODY) != 0u, "incline: BODY contact");
    CHECK((st.contact_flags & CB_CONTACT_OBB) != 0u, "incline: OBB contact");
    cb_destroy(w);
}

/* ---------------- край платформы ---------------- */

static void test_edge_platform(const cp_desc *preset) {
    cb_desc b = preset->body;
    b.ground_y_m = -5.0f;
    b.auto_respawn = 0u;
    float rb = b.body_radius_m;
    const float top_y = 0.5f;
    mt_pose spawn;
    memset(&spawn, 0, sizeof(spawn));
    spawn.rot = q_level();
    spawn.pos = (mt_vec3){-0.15f, top_y + rb, 0.0f};

    cb_world *w = cb_create(&b, NULL);
    CHECK(w != NULL, "edge-near: create");
    if (!w)
        return;
    cb_obb_desc od;
    memset(&od, 0, sizeof(od));
    od.center = (mt_vec3){-0.5f, 0.0f, 0.0f}; /* x in [-1, 0], top y = 0.5 */
    mt_quat_identity(&od.rot);
    od.half_extents = (mt_vec3){0.5f, 0.5f, 1.0f};
    od.material_id = 0u;
    od.flags = CB_OBB_STATIC;
    od.mass_kg = 0.0f;
    CHECK(cb_world_add_obb(w, &od, NULL) == MT_OK, "edge: add platform");
    CHECK(cb_world_finalize(w) == MT_OK, "edge: finalize");
    cb_reset(w, &b, &spawn, 17u);
    cb_actuation act;
    memset(&act, 0, sizeof(act));
    const float dt = 1.0f / 8000.0f;
    for (int t = 0; t < 4000; t++)
        cb_step(w, &act, dt);
    cb_state st;
    cb_get_state(w, &st);
    float roll = 0.0f, pitch = 0.0f, up_dot = 0.0f;
    body_tilt_deg(st.pose.rot, &roll, &pitch, &up_dot);
    printf("edge-near: roll=%+.4f pitch=%+.4f y=%.5f (top+rb=%.3f) contacts=0x%x\n", (double)roll,
           (double)pitch, (double)st.pose.pos.y, (double)(top_y + rb), (unsigned)st.contact_flags);
    CHECK(mt_is_finite(st.pose.pos.y) && st.nan_count == 0, "edge-near: finite");
    CHECK(mt_fabsf(roll) <= 0.05f && mt_fabsf(pitch) <= 0.05f, "edge-near: stable on platform");
    CHECK(mt_fabsf(st.pose.pos.y - (top_y + rb)) <= 0.01f, "edge-near: rests at platform top + r");
    CHECK((st.contact_flags & CB_CONTACT_BODY) != 0u && (st.contact_flags & CB_CONTACT_OBB) != 0u,
          "edge-near: body contact on platform");
    cb_destroy(w);

    /* Центр за краем: 2 сферы на платформе, 2 свисают -> опрокидывание. */
    cb_world *w2 = cb_create(&b, NULL);
    CHECK(w2 != NULL, "edge-over: create");
    if (!w2)
        return;
    CHECK(cb_world_add_obb(w2, &od, NULL) == MT_OK, "edge-over: add platform");
    CHECK(cb_world_finalize(w2) == MT_OK, "edge-over: finalize");
    spawn.pos = (mt_vec3){0.02f, top_y + rb, 0.0f};
    cb_reset(w2, &b, &spawn, 19u);
    for (int t = 0; t < 4000; t++)
        cb_step(w2, &act, dt);
    cb_get_state(w2, &st);
    float tilt = 0.0f, pitch2 = 0.0f, upd = 0.0f;
    body_tilt_deg(st.pose.rot, &tilt, &pitch2, &upd);
    if (tilt < 0.0f)
        tilt = -tilt;
    if (pitch2 < 0.0f)
        pitch2 = -pitch2;
    printf("edge-over: roll=%+.3f pitch=%+.3f y=%.4f (top+rb=%.3f)\n", (double)tilt, (double)pitch2,
           (double)st.pose.pos.y, (double)(top_y + rb));
    CHECK(mt_is_finite(st.pose.pos.y) && st.nan_count == 0, "edge-over: finite");
    CHECK(st.pose.pos.y < top_y + rb - 0.1f, "edge-over: falls off platform");
    CHECK(tilt > 5.0f || pitch2 > 5.0f, "edge-over: tipped over edge");
    cb_destroy(w2);
}

/* ---------------- производительность контактного шага (T-125) ---------------- */

/* Best-of-N: несколько одинаковых окон по N тиков, в сравнение идёт минимум.
 * clock() считает процессорное время процесса: вытеснение планировщиком или
 * смена частоты на general-purpose CI раздувает один замер, но не все подряд.
 * Минимум по N прогонам — наименее возмущённое значение; все прогоны печатаются
 * в лог. Каждый прогон — тот же полный контактный шаг, бюджет 25 мкс/тик не
 * меняется: устойчивый регресс поднимет все прогоны и будет пойман. */
#define PERF_RUNS 3

typedef void (*perf_step_fn)(void *ctx, int n);

static double perf_best_of_n(const char *label, perf_step_fn step, void *ctx, int n, int runs) {
    double best = -1.0;
    for (int run = 0; run < runs; ++run) {
        clock_t t0 = clock();
        step(ctx, n);
        clock_t t1 = clock();
        double us = (double)(t1 - t0) / (double)CLOCKS_PER_SEC * 1.0e6 / (double)n;
        printf("  PERF %s run %d/%d: %d ticks -> %.3f us/tick\n", label, run + 1, runs, n, us);
        if (best < 0.0 || us < best)
            best = us;
    }
    return best;
}

typedef struct {
    cb_world *w;
    const cb_actuation *act;
    float dt;
} perf_cb_ctx;

static void perf_cb_run(void *ctx, int n) {
    perf_cb_ctx *c = (perf_cb_ctx *)ctx;
    for (int t = 0; t < n; ++t)
        cb_step(c->w, c->act, c->dt);
}

typedef struct {
    cp_world *w;
    cp_esc_input *in;
    cp_state *st;
} perf_cp_ctx;

static void perf_cp_run(void *ctx, int n) {
    perf_cp_ctx *c = (perf_cp_ctx *)ctx;
    for (int k = 0; k < n; ++k)
        cp_step(c->w, c->in, c->st);
}

static void test_contact_perf(const cp_desc *preset) {
    const int N = 100000;
    const float dt = 1.0f / 8000.0f;
    cb_desc b = preset->body;
    b.ground_y_m = 0.0f;
    float rb = b.body_radius_m;
    float mg = (b.dry_mass_kg + b.battery_mass_kg) * b.gravity_m_s2;
    mt_pose spawn;
    memset(&spawn, 0, sizeof(spawn));
    spawn.pos = (mt_vec3){0.0f, rb, 0.0f};
    spawn.rot = q_level_yaw(30.0f * RAD);

    cb_world *bw = cb_create(&b, NULL);
    CHECK(bw != NULL, "perf: cb_create");
    if (!bw)
        return;
    cb_reset(bw, &b, &spawn, 23u);
    cb_actuation act;
    memset(&act, 0, sizeof(act));
    for (uint32_t i = 0; i < CB_MAX_MOTORS; i++)
        act.thrust_n[i] = 0.5f * mg * 0.25f;
    for (int t = 0; t < 2000; t++)
        cb_step(bw, &act, dt);
    perf_cb_ctx cbc = {bw, &act, dt};
    double us_cb = perf_best_of_n("cb_step", perf_cb_run, &cbc, N, PERF_RUNS);
    printf("PERF cb_step contact (4+4 spheres, 5in): best of %d x %d ticks -> %.3f us/tick\n",
           PERF_RUNS, N, us_cb);
    cb_destroy(bw);

    cp_desc d = *preset;
    d.body.ground_y_m = 0.0f;
    d.spawn_pos = (mt_vec3){0.0f, rb, 0.0f};
    d.spawn_rot = q_level_yaw(30.0f * RAD);
    cp_world *w = cp_create(&d, NULL);
    CHECK(w != NULL, "perf: cp_create");
    if (!w)
        return;
    cp_esc_input in;
    memset(&in, 0, sizeof(in));
    in.dshot_valid = 0x0Fu;
    cp_state st;
    cp_get_state(w, &st);
    for (int k = 0; k < 2600; k++)
        cp_step(w, &in, &st);
    for (int i = 0; i < 4; i++)
        in.dshot[i] = 300u;
    for (int k = 0; k < 2000; k++)
        cp_step(w, &in, &st);
    perf_cp_ctx cpc = {w, &in, &st};
    double us_cp = perf_best_of_n("cp_step", perf_cp_run, &cpc, N, PERF_RUNS);
    printf("PERF cp_step contact (powertrain, 5in): best of %d x %d ticks -> %.3f us/tick\n",
           PERF_RUNS, N, us_cp);
    {
        const char *emu = getenv("MT_EMULATED");
        if (emu && emu[0] != '\0' && emu[0] != '0') {
            printf("  ground_support perf budget check skipped under emulation\n");
        } else {
            CHECK(us_cb > 0.0 && us_cb <= 25.0, "perf: cb_step contact <= 25 us/tick (best of 3)");
            CHECK(us_cp > 0.0 && us_cp <= 25.0, "perf: cp_step contact <= 25 us/tick (best of 3)");
        }
    }
    cp_destroy(w);
}

int main(int argc, char **argv) {
    const char *labels[3] = {"3in", "5in", "7in"};
    const char *defs[3] = {MT_PRESETS_DIR "/drone_3_cinewhoop.json",
                           MT_PRESETS_DIR "/drone_5_freestyle.json",
                           MT_PRESETS_DIR "/drone_7_longrange.json"};
    cp_desc presets[3];
    mt_fp_env_init();
    printf("== ground_support tests (T-125) ==\n");
    for (int i = 0; i < 3; i++) {
        const char *path = (argc > 1 + i) ? argv[1 + i] : defs[i];
        if (!load_preset(path, &presets[i]))
            return 1;
        CHECK(cp_validate(&presets[i], NULL, 0u) == MT_OK, "preset validates");
    }
    for (int i = 0; i < 3; i++)
        test_preset_ground_rest(&presets[i], labels[i]);
    for (int i = 0; i < 3; i++)
        test_cp_obb_floor_rest(&presets[i], labels[i]);
    test_landing(&presets[1]);
    test_inclined_surface(&presets[1]);
    test_edge_platform(&presets[1]);
    test_contact_perf(&presets[1]);
    printf("== checks=%d fails=%d ==\n", checks, fails);
    if (fails == 0)
        printf("ALL TESTS PASSED\n");
    return fails ? 1 : 0;
}
