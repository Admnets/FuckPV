/* test_camera.c — unit-тесты модуля camera (T-069).
 * Покрывают линзу/проекцию (4 модели, Brown-Conrady, аспекты, DFOV-разворот),
 * view/vibration, радиолинк, аналоговые параметры и маску постобработки.
 */
#include "mt_api/camera.h"
#include "mt_api/core_math.h"

#include <stdio.h>
#include <string.h>

static int checks = 0;
static int fails = 0;

#define CHECK(cond, msg)                                                        \
    do {                                                                        \
        checks++;                                                               \
        if (!(cond)) {                                                          \
            printf("FAIL: %s (%s:%d)\n", msg, __FILE__, __LINE__);              \
            fails++;                                                            \
        }                                                                       \
    } while (0)

static float absf_local(float x) { return x < 0.0f ? -x : x; }
static int near_f(float a, float b, float tol) { return absf_local(a - b) <= tol; }

static mt_quat level_body_quat(void) {
    /* FRD -> world для нулевого тангажа/крена (как cp_world default spawn.rot). */
    mt_quat q;
    q.x = 0.5f;
    q.y = 0.5f;
    q.z = -0.5f;
    q.w = 0.5f;
    return q;
}

static mt_quat axis_angle(mt_vec3 axis, float angle) {
    mt_quat q;
    mt_vec3 n = axis;
    (void)mt_vec3_normalize(&n);
    mt_quat_from_axis_angle(&q, n, angle);
    return q;
}

/* ------------------------------------------------------------------- lens */

static void test_lens_default_and_conversions(void) {
    mt_lens_desc d;
    mt_lens_default(&d);
    CHECK(d.valid == 1u, "default lens valid");
    CHECK(d.model == MT_LENS_EQUIDISTANT, "default lens equidistant");
    CHECK(near_f(d.hfov_deg, 131.0f, 1e-4f), "default hfov=131");
    CHECK(near_f(d.focal_mm, 2.09939f, 0.002f), "default focal 2.099");
    CHECK(near_f(d.hfov_eff_deg, 131.0f, 0.03f), "default hfov_eff 131");
    CHECK(near_f(d.vfov_eff_deg, 98.25f, 0.06f), "default vfov 98.25 (errata)");
    CHECK(near_f(d.dfov_eff_deg, 163.75f, 0.08f), "default dfov 163.75 (errata)");
    CHECK(near_f(d.crop_factor, 7.2117f, 0.01f), "default crop factor 7.21");
    CHECK(near_f(d.equiv35_mm, 15.1401f, 0.05f), "default equiv35 15.14");
    CHECK(near_f(d.ndc_per_mm_x, 1.0f / 2.4f, 1e-5f), "default ndc_x 1/2.4");
    CHECK(near_f(d.ndc_per_mm_y, 1.0f / 1.8f, 1e-5f), "default ndc_y 1/1.8");
    CHECK(near_f(d.half_w_mm, 2.4f, 1e-5f), "default half_w 2.4");
    CHECK(near_f(d.half_h_mm, 1.8f, 1e-5f), "default half_h 1.8");
    CHECK(near_f(d.half_diag_mm, 3.0f, 1e-5f), "default half_diag 3.0");

    /* Модели: f(hfov=131, sensor 4.8) и обратно. */
    struct { mt_lens_model m; float f; } models[4] = {
        { MT_LENS_RECTILINEAR, 1.093743f },
        { MT_LENS_EQUIDISTANT, 2.099387f },
        { MT_LENS_EQUISOLID, 2.218219f },
        { MT_LENS_STEREOGRAPHIC, 1.865609f }
    };
    for (int i = 0; i < 4; ++i) {
        float f = mt_lens_focal_from_hfov(models[i].m, 131.0f, 4.8f);
        CHECK(near_f(f, models[i].f, 0.002f), "focal_from_hfov model golden");
        float back = mt_lens_hfov_from_focal(models[i].m, f, 4.8f);
        CHECK(near_f(back, 131.0f, 0.03f), "hfov_from_focal round-trip");

        mt_lens_desc dm;
        mt_lens_default(&dm);
        dm.model = models[i].m;
        CHECK(mt_lens_solve(&dm, NULL, 0) == MT_OK, "solve model ok");
        CHECK(dm.valid == 1u, "solve model valid");
        CHECK(near_f(dm.focal_mm, models[i].f, 0.003f), "solve model focal");
        CHECK(near_f(dm.hfov_eff_deg, 131.0f, 0.05f), "solve model hfov_eff");
    }

    CHECK(mt_lens_focal_from_hfov(MT_LENS_MODEL_COUNT, 130.0f, 4.8f) == 0.0f,
          "bad model focal=0");
    CHECK(mt_lens_hfov_from_focal(MT_LENS_EQUIDISTANT, 0.0f, 4.8f) == 0.0f,
          "zero focal hfov=0");
    float eq = mt_cam_equiv35_mm(2.1f, 6.0f);
    CHECK(near_f(eq, 15.1445f, 0.01f), "equiv35 2.1mm/6.0 -> 15.14");
    CHECK(mt_cam_equiv35_mm(-1.0f, 6.0f) == 0.0f, "equiv35 invalid 0");

    /* Решатель детерминирован (bitwise ×2). */
    mt_lens_desc da;
    mt_lens_desc db;
    mt_lens_default(&da);
    mt_lens_default(&db);
    da.hfov_deg = 147.0f;
    db.hfov_deg = 147.0f;
    da.aspect_mode = (int)MT_ASPECT_CROP;
    db.aspect_mode = (int)MT_ASPECT_CROP;
    (void)mt_lens_solve(&da, NULL, 0);
    (void)mt_lens_solve(&db, NULL, 0);
    CHECK(memcmp(&da, &db, sizeof(da)) == 0, "lens solve deterministic x2");
}

static void test_lens_solve_edges(void) {
    char err[64];
    CHECK(mt_lens_solve(NULL, err, sizeof(err)) == MT_ERR_INVALID, "solve NULL invalid");

    mt_lens_desc d;
    mt_lens_default(&d);
    d.hfov_deg = 100.0f;
    err[0] = '\0';
    CHECK(mt_lens_solve(&d, err, sizeof(err)) == MT_ERR_CONFIG, "hfov<120 -> CONFIG");
    CHECK(d.hfov_deg == 120.0f, "hfov clamped low");
    CHECK(near_f(d.hfov_eff_deg, 120.0f, 0.05f), "hfov_eff after clamp low");
    CHECK(err[0] != '\0', "err message set");
    CHECK(d.valid == 1u, "clamped solve valid");

    mt_lens_default(&d);
    d.hfov_deg = 170.0f;
    CHECK(mt_lens_solve(&d, NULL, 0) == MT_ERR_CONFIG, "hfov>160 -> CONFIG");
    CHECK(d.hfov_deg == 160.0f, "hfov clamped high");
    CHECK(near_f(d.hfov_eff_deg, 160.0f, 0.05f), "hfov_eff 160");
    /* HFOV 160 > 144: DFOV-разворот = 360 - 2*0.625*160 = 160. */
    CHECK(near_f(d.dfov_eff_deg, 160.0f, 0.1f), "dfov reversal at 160");
    CHECK(d.valid == 1u, "valid after clamp high");

    /* DFOV-разворот при HFOV > 144. */
    mt_lens_default(&d);
    d.hfov_deg = 145.0f;
    CHECK(mt_lens_solve(&d, NULL, 0) == MT_OK, "solve 145 ok");
    CHECK(near_f(d.dfov_eff_deg, 178.75f, 0.1f), "dfov reversal 145 -> 178.75");
    mt_lens_default(&d);
    d.hfov_deg = 150.0f;
    CHECK(mt_lens_solve(&d, NULL, 0) == MT_OK, "solve 150 ok");
    CHECK(near_f(d.dfov_eff_deg, 172.5f, 0.1f), "dfov reversal 150 -> 172.5");

    /* bad aspect / zoom / sensor sanitize. */
    mt_lens_default(&d);
    d.aspect_mode = 99;
    CHECK(mt_lens_solve(&d, NULL, 0) == MT_ERR_CONFIG, "bad aspect CONFIG");
    CHECK(d.aspect_mode == (int)MT_ASPECT_STRETCH, "bad aspect -> STRETCH");
    mt_lens_default(&d);
    d.zoom = 0.0f;
    CHECK(mt_lens_solve(&d, NULL, 0) == MT_ERR_CONFIG, "zero zoom CONFIG");
    CHECK(d.zoom == 1.0f, "zero zoom -> 1");
}

static void test_lens_aspect_modes(void) {
    mt_lens_desc d;
    mt_lens_default(&d);
    float nx, ny, x, y;

    /* STRETCH */
    mt_lens_mm_to_ndc(&d, 2.4f, 1.8f, &nx, &ny);
    CHECK(near_f(nx, 1.0f, 1e-5f) && near_f(ny, 1.0f, 1e-5f), "stretch edge -> ndc 1,1");
    CHECK(mt_lens_ndc_to_mm(&d, 1.0f, 1.0f, &x, &y) == 1, "stretch ndc->mm visible");
    CHECK(near_f(x, 2.4f, 1e-4f) && near_f(y, 1.8f, 1e-4f), "stretch ndc->mm golden");
    CHECK(mt_lens_ndc_to_mm(&d, 1.1f, 0.0f, &x, &y) == 0, "stretch outside raster");

    /* LETTERBOX */
    mt_lens_default(&d);
    d.aspect_mode = (int)MT_ASPECT_LETTERBOX;
    CHECK(mt_lens_solve(&d, NULL, 0) == MT_OK, "solve letterbox");
    CHECK(near_f(d.ndc_per_mm_x, 0.75f / 2.4f, 1e-5f), "letterbox ndc_x 0.75/2.4");
    mt_lens_mm_to_ndc(&d, 2.4f, 1.8f, &nx, &ny);
    CHECK(near_f(nx, 0.75f, 1e-5f) && near_f(ny, 1.0f, 1e-5f), "letterbox edge -> 0.75,1");
    CHECK(mt_lens_ndc_to_mm(&d, 0.75f, 1.0f, &x, &y) == 1, "letterbox ndc->mm visible");
    CHECK(near_f(x, 2.4f, 1e-4f) && near_f(y, 1.8f, 1e-4f), "letterbox ndc->mm golden");
    CHECK(mt_lens_ndc_to_mm(&d, 0.8f, 0.0f, &x, &y) == 0, "letterbox bar outside");

    /* CROP: HFOV 145 на 4.8x3.6 -> VFOV 0.5625*145=81.5625, DFOV 166.365. */
    mt_lens_default(&d);
    d.hfov_deg = 145.0f;
    d.aspect_mode = (int)MT_ASPECT_CROP;
    CHECK(mt_lens_solve(&d, NULL, 0) == MT_OK, "solve crop");
    CHECK(near_f(d.ndc_per_mm_x, 1.0f / 2.4f, 1e-5f), "crop ndc_x 1/2.4");
    CHECK(near_f(d.ndc_per_mm_y, 1.0f / 1.35f, 1e-5f), "crop ndc_y 1/1.35");
    CHECK(near_f(d.hfov_eff_deg, 145.0f, 0.05f), "crop hfov unchanged");
    CHECK(near_f(d.vfov_eff_deg, 81.5625f, 0.08f), "crop vfov 81.5625");
    CHECK(near_f(d.dfov_eff_deg, 166.365f, 0.15f), "crop dfov 166.365");
    mt_lens_mm_to_ndc(&d, 2.4f, 1.35f, &nx, &ny);
    CHECK(near_f(nx, 1.0f, 1e-5f) && near_f(ny, 1.0f, 1e-5f), "crop edge -> 1,1");
    CHECK(mt_lens_ndc_to_mm(&d, 1.0f, 1.0f, &x, &y) == 1, "crop ndc->mm visible");
    CHECK(near_f(x, 2.4f, 1e-4f) && near_f(y, 1.35f, 1e-4f), "crop ndc->mm golden");
    mt_lens_mm_to_ndc(&d, 0.0f, 1.8f, &nx, &ny);
    CHECK(near_f(ny, 1.333333f, 1e-4f), "crop full sensor y -> 4/3");
    CHECK(mt_lens_ndc_to_mm(&d, 0.0f, 1.03f, &x, &y) == 0, "crop outside visible");
}

static void test_lens_dir_roundtrip(void) {
    mt_lens_desc d;
    mt_lens_default(&d);
    const float angles[3] = { 0.0f, 30.0f, 60.0f };
    for (int ai = 0; ai < 3; ++ai) {
        float th = angles[ai] * MT_DEG_TO_RAD;
        float s = mt_sin(th);
        float c = mt_cos(th);
        mt_vec3 dir = { s, 0.0f, c };
        float nx, ny;
        mt_lens_dir_to_ndc(&d, dir, &nx, &ny);
        mt_vec3 back;
        int ok = mt_lens_ndc_to_dir(&d, nx, ny, &back);
        CHECK(ok == 1, "dir roundtrip visible");
        CHECK(near_f(back.x, dir.x, 1e-4f) && near_f(back.y, dir.y, 1e-4f) &&
              near_f(back.z, dir.z, 1e-4f), "dir roundtrip vector");
        float nx2, ny2;
        mt_lens_dir_to_ndc(&d, back, &nx2, &ny2);
        CHECK(near_f(nx2, nx, 1e-4f) && near_f(ny2, ny, 1e-4f), "ndc roundtrip");
    }
    /* Диагональный луч 30°. */
    float th = 30.0f * MT_DEG_TO_RAD;
    float s = mt_sin(th) * 0.70710678f;
    float c = mt_cos(th);
    mt_vec3 dir = { s, s, c };
    float nx, ny;
    mt_lens_dir_to_ndc(&d, dir, &nx, &ny);
    mt_vec3 back;
    CHECK(mt_lens_ndc_to_dir(&d, nx, ny, &back) == 1, "diag roundtrip visible");
    CHECK(near_f(back.x, dir.x, 1e-4f) && near_f(back.y, dir.y, 1e-4f) &&
          near_f(back.z, dir.z, 1e-4f), "diag roundtrip vector");
    /* Вне растра -> 0. */
    mt_vec3 outd;
    CHECK(mt_lens_ndc_to_dir(&d, 1.2f, 0.0f, &outd) == 0, "ndc_to_dir outside 0");
}

static void test_fov_string(void) {
    mt_lens_desc d;
    mt_lens_default(&d);
    char buf[64];
    mt_cam_fov_string(&d, buf, sizeof(buf), 0);
    CHECK(strstr(buf, "131") != NULL, "fov string EN has 131");
    CHECK(strstr(buf, "98") != NULL, "fov string EN has 98");
    CHECK(strstr(buf, "H") != NULL && strstr(buf, "V") != NULL, "fov string EN H/V");
    char ru[64];
    mt_cam_fov_string(&d, ru, sizeof(ru), 1);
    CHECK(strstr(ru, "131") != NULL && strstr(ru, "\xD0\xB3\xD0\xBE\xD1\x80.") != NULL,
          "fov string RU");
    char small[5];
    memset(small, 'X', sizeof(small));
    mt_cam_fov_string(&d, small, sizeof(small), 0);
    CHECK(small[4] == '\0', "fov string truncated NUL");
    mt_cam_fov_string(&d, NULL, 0, 0);
    mt_cam_fov_string(NULL, buf, sizeof(buf), 0);
    CHECK(buf[0] == '\0', "fov string NULL desc -> empty");
}

/* ----------------------------------------------------------------- camera */

static void test_view_matrix(void) {
    float m[16];
    mt_quat id = { 0.0f, 0.0f, 0.0f, 1.0f };
    mt_vec3 pos = { 1.0f, 2.0f, 3.0f };
    mt_cam_make_view_matrix(m, pos, id);
    CHECK(near_f(m[0], 1.0f, 1e-5f) && near_f(m[5], 1.0f, 1e-5f) &&
          near_f(m[10], 1.0f, 1e-5f) && near_f(m[15], 1.0f, 1e-5f), "view identity rot");
    CHECK(near_f(m[12], -1.0f, 1e-5f) && near_f(m[13], -2.0f, 1e-5f) &&
          near_f(m[14], -3.0f, 1e-5f), "view translation -pos");
    CHECK(near_f(m[4], 0.0f, 1e-6f) && near_f(m[1], 0.0f, 1e-6f), "view column-major offdiag");

    /* Произвольный поворот: V*p == R^T*(p-pos). */
    mt_vec3 axis = { 0.2f, 1.0f, -0.3f };
    mt_quat q = axis_angle(axis, 0.7f);
    mt_quat qc;
    mt_quat_conj(&qc, q);
    mt_vec3 p = { -4.0f, 6.5f, 2.0f };
    mt_cam_make_view_matrix(m, pos, q);
    mt_vec3 rel = { p.x - pos.x, p.y - pos.y, p.z - pos.z };
    mt_vec3 expv;
    mt_quat_rotate_vec3(&expv, qc, rel);
    float vx = m[0] * p.x + m[4] * p.y + m[8] * p.z + m[12];
    float vy = m[1] * p.x + m[5] * p.y + m[9] * p.z + m[13];
    float vz = m[2] * p.x + m[6] * p.y + m[10] * p.z + m[14];
    CHECK(near_f(vx, expv.x, 1e-4f) && near_f(vy, expv.y, 1e-4f) &&
          near_f(vz, expv.z, 1e-4f), "view matrix matches R^T(p-pos)");
}

static void test_build_view(void) {
    mt_lens_desc lens;
    mt_lens_default(&lens);
    mt_pose pose;
    pose.pos.x = 10.0f;
    pose.pos.y = 20.0f;
    pose.pos.z = 30.0f;
    pose.rot = level_body_quat();
    pose.vel.x = 0.0f; pose.vel.y = 0.0f; pose.vel.z = 0.0f;
    pose.ang_vel.x = 0.0f; pose.ang_vel.y = 0.0f; pose.ang_vel.z = 0.0f;

    mt_cam_rig rig;
    rig.tilt_deg = 0.0f;
    rig.roll_offset_deg = 0.0f;
    rig.mount_x_m = 0.0f; rig.mount_y_m = 0.0f; rig.mount_z_m = 0.0f;
    rig.shutter_s = 1.0f / 120.0f;
    rig.readout_s = 1.0f / 90.0f;
    rig.vib_gain = 0.5f;
    rig.flags = 0u;

    mt_vec3 wzero = { 0.0f, 0.0f, 0.0f };
    mt_cam_view v;
    mt_cam_build_view(&v, &lens, &rig, &pose, &wzero, NULL, 60.0f, 1280, 720);
    mt_cam_view v_det;
    mt_cam_build_view(&v_det, &lens, &rig, &pose, &wzero, NULL, 60.0f, 1280, 720);
    CHECK(memcmp(&v, &v_det, sizeof(v)) == 0, "build_view deterministic x2");

    CHECK(near_f(v.pos.x, 10.0f, 1e-4f) && near_f(v.pos.y, 20.0f, 1e-4f) &&
          near_f(v.pos.z, 30.0f, 1e-4f), "build_view pos");
    mt_vec3 fwd_cam = { 0.0f, 0.0f, -1.0f };
    mt_vec3 fwd_world;
    mt_quat_rotate_vec3(&fwd_world, v.rot, fwd_cam);
    CHECK(near_f(fwd_world.x, 0.0f, 1e-4f) && near_f(fwd_world.y, 0.0f, 1e-4f) &&
          near_f(fwd_world.z, -1.0f, 1e-4f), "level tilt0 camera forward -Z");
    /* View matrix: точка впереди на 10 м -> (0,0,-10). */
    mt_vec3 pw = { 10.0f, 20.0f, 20.0f };
    float vx = v.view[0] * pw.x + v.view[4] * pw.y + v.view[8] * pw.z + v.view[12];
    float vy = v.view[1] * pw.x + v.view[5] * pw.y + v.view[9] * pw.z + v.view[13];
    float vz = v.view[2] * pw.x + v.view[6] * pw.y + v.view[10] * pw.z + v.view[14];
    CHECK(near_f(vx, 0.0f, 1e-3f) && near_f(vy, 0.0f, 1e-3f) && near_f(vz, -10.0f, 1e-3f),
          "build_view view matrix forward point");

    CHECK(near_f(v.depth_a, -1.000125f, 1e-4f), "depth_a near/far");
    CHECK(near_f(v.depth_b, -0.100006f, 1e-4f), "depth_b near/far");
    CHECK(v.near_m == MT_CAM_NEAR_M && v.far_m == MT_CAM_FAR_M, "near/far constants");
    CHECK(near_f(v.focal_mm, lens.focal_mm, 1e-5f), "view focal copied");
    CHECK(near_f(v.hfov_deg, 131.0f, 0.05f), "view hfov");
    CHECK(v.lens_model == (int)MT_LENS_EQUIDISTANT, "view lens_model");
    CHECK(v.aspect_mode == (int)MT_ASPECT_STRETCH, "view aspect_mode");
    CHECK(near_f(v.f_px, 291.665f, 0.5f), "view f_px pinhole-equivalent");
    CHECK(near_f(v.cx, 640.0f, 1e-4f) && near_f(v.cy, 360.0f, 1e-4f), "view cx/cy");
    CHECK(near_f(v.exposure_frac, 0.5f, 1e-4f), "exposure_frac shutter*fps");
    CHECK(v.roll_shear == 0.0f && v.roll_shift_y == 0.0f, "zero rollshut at rest");
    CHECK(near_f(v.motion_x, 0.0f, 1e-6f) && near_f(v.motion_y, 0.0f, 1e-6f), "zero motion");

    /* Tilt 30° вверх. */
    rig.tilt_deg = 30.0f;
    mt_cam_build_view(&v, &lens, &rig, &pose, &wzero, NULL, 60.0f, 1280, 720);
    mt_quat_rotate_vec3(&fwd_world, v.rot, fwd_cam);
    CHECK(near_f(fwd_world.x, 0.0f, 1e-3f) && near_f(fwd_world.y, 0.5f, 2e-3f) &&
          near_f(fwd_world.z, -0.8660254f, 2e-3f), "tilt 30 camera forward");

    /* Mount offset FRD (forward=1) при level -> world -Z. */
    rig.tilt_deg = 0.0f;
    rig.mount_x_m = 1.0f;
    mt_cam_build_view(&v, &lens, &rig, &pose, &wzero, NULL, 60.0f, 1280, 720);
    CHECK(near_f(v.pos.z, 29.0f, 1e-4f), "mount_x FRD forward -> world -Z");
    rig.mount_x_m = 0.0f;

    /* Rolling shutter: yaw 2 рад/с, readout 1/90 -> shear 0.009719. */
    mt_vec3 wyaw = { 0.0f, 0.0f, 2.0f };
    mt_cam_build_view(&v, &lens, &rig, &pose, &wyaw, NULL, 60.0f, 1280, 720);
    CHECK(near_f(v.roll_shear, 0.009719f, 1e-4f), "roll_shear formula");
    CHECK(near_f(v.roll_shift_y, 0.0f, 1e-6f), "roll_shift_y zero for yaw");
    CHECK(near_f(v.motion_x, -0.014579f, 2e-4f), "motion_x yaw golden");
    CHECK(near_f(v.motion_y, 0.0f, 1e-6f), "motion_y zero for yaw");

    /* T-095 / HR-002-2d: below the canon 0.15 rad/s threshold the view is
     * static (no motion-blur vector); roll_shear is unaffected. */
    mt_vec3 wslow = { 0.0f, 0.0f, 0.1f };
    mt_cam_build_view(&v, &lens, &rig, &pose, &wslow, NULL, 60.0f, 1280, 720);
    CHECK(near_f(v.motion_x, 0.0f, 1e-7f) && near_f(v.motion_y, 0.0f, 1e-7f),
          "motion zero below 0.15 rad/s threshold");
    CHECK(v.roll_shear > 0.0f,
          "roll_shear still follows angular rate below blur threshold");

    mt_vec3 wpitch = { 0.0f, 2.0f, 0.0f };
    mt_cam_build_view(&v, &lens, &rig, &pose, &wpitch, NULL, 60.0f, 1280, 720);
    float vhalf = lens.vfov_eff_deg * 0.5f * MT_DEG_TO_RAD;
    CHECK(near_f(v.roll_shear, 0.0f, 1e-6f), "shear zero for pitch");
    CHECK(near_f(v.roll_shift_y, 2.0f * (1.0f / 90.0f) * 0.5f / vhalf, 1e-4f),
          "roll_shift_y pitch formula");
    CHECK(near_f(v.motion_x, 0.0f, 1e-6f), "motion_x zero for pitch");
    CHECK(near_f(v.motion_y, -2.0f * (1.0f / 120.0f) / vhalf, 2e-4f),
          "motion_y pitch golden");

    rig.flags = MT_CAMF_DISABLE_ROLLSHUT;
    mt_cam_build_view(&v, &lens, &rig, &pose, &wyaw, NULL, 60.0f, 1280, 720);
    CHECK(v.roll_shear == 0.0f && v.roll_shift_y == 0.0f, "DISABLE_ROLLSHUT zeros");
    CHECK(v.flags == MT_CAMF_DISABLE_ROLLSHUT, "view flags copied");
    rig.flags = 0u;

    /* Вибрация: влияние фаз/amp и отключение флагом. */
    mt_cam_vib_state vs;
    mt_cam_vib_init(&vs);
    vs.amp = 1.0f;
    vs.phase[0] = 1.0f; vs.phase[1] = 2.0f; vs.phase[2] = 3.0f; vs.phase[3] = 4.0f;
    vs.sway_x = 0.02f; vs.sway_y = -0.01f;
    mt_cam_view v_no;
    mt_cam_build_view(&v_no, &lens, &rig, &pose, &wzero, NULL, 60.0f, 1280, 720);
    mt_cam_view v_vib;
    mt_cam_build_view(&v_vib, &lens, &rig, &pose, &wzero, &vs, 60.0f, 1280, 720);
    CHECK(v_vib.pos.x != v_no.pos.x || v_vib.pos.y != v_no.pos.y ||
          v_vib.rot.x != v_no.rot.x, "vib changes view");
    rig.flags = MT_CAMF_DISABLE_VIBRATION;
    mt_cam_build_view(&v_vib, &lens, &rig, &pose, &wzero, &vs, 60.0f, 1280, 720);
    CHECK(v_vib.pos.x == v_no.pos.x && v_vib.pos.y == v_no.pos.y &&
          v_vib.pos.z == v_no.pos.z && v_vib.rot.x == v_no.rot.x &&
          v_vib.rot.w == v_no.rot.w, "DISABLE_VIBRATION ignores state");
    rig.flags = MT_CAMF_RESET_VIBRATION;
    mt_cam_build_view(&v_vib, &lens, &rig, &pose, &wzero, &vs, 60.0f, 1280, 720);
    CHECK(v_vib.pos.x == v_no.pos.x && v_vib.rot.x == v_no.rot.x, "RESET_VIBRATION ignores state");
    rig.flags = 0u;
}

static void test_vib_state(void) {
    mt_cam_vib_state a;
    mt_cam_vib_init(&a);
    CHECK(a.amp == 0.0f && a.sway_x == 0.0f && a.sway_vx == 0.0f, "vib_init zeros");
    CHECK(a.phase[0] == 0.0f && a.phase[3] == 0.0f, "vib_init phases zeros");

    mt_cam_vib_in in;
    for (int i = 0; i < 4; ++i) {
        in.rpm[i] = 20000.0f;
        in.motor_cmd[i] = 0.5f;
    }
    in.blades = 3;
    in.contact_flags = 0u;
    in.armed = 1u;

    mt_cam_vib_state b;
    mt_cam_vib_init(&b);
    mt_cam_vib_state c;
    mt_cam_vib_init(&c);
    for (int i = 0; i < 120; ++i) {
        mt_cam_vib_step(&b, &in, 1.0f / 60.0f);
        mt_cam_vib_step(&c, &in, 1.0f / 60.0f);
    }
    CHECK(memcmp(&b, &c, sizeof(b)) == 0, "vib deterministic x2");
    CHECK(b.amp > 0.0f && b.amp <= 1.0f, "vib amp in (0,1]");
    for (int i = 0; i < 4; ++i) {
        CHECK(b.phase[i] >= 0.0f && b.phase[i] < MT_TWO_PI, "vib phase wrapped");
    }
    float amp_hold = b.amp;
    in.armed = 0u;
    for (int i = 0; i < 120; ++i) mt_cam_vib_step(&b, &in, 1.0f / 60.0f);
    CHECK(b.amp < amp_hold * 0.2f, "vib amp decays when unarmed");

    /* Импульс от контакта и затухание подвеса. */
    mt_cam_vib_state s;
    mt_cam_vib_init(&s);
    mt_cam_vib_in hit = in;
    hit.armed = 1u;
    hit.contact_flags = 1u;
    mt_cam_vib_step(&s, &hit, 1.0f / 60.0f);
    float sway0 = absf_local(s.sway_x) + absf_local(s.sway_y);
    CHECK(sway0 > 0.0f, "contact flags inject sway");
    mt_cam_vib_in zero;
    for (int i = 0; i < 4; ++i) { zero.rpm[i] = 0.0f; zero.motor_cmd[i] = 0.0f; }
    zero.blades = 3;
    zero.contact_flags = 0u;
    zero.armed = 0u;
    for (int i = 0; i < 240; ++i) mt_cam_vib_step(&s, &zero, 1.0f / 60.0f);
    float sway1 = absf_local(s.sway_x) + absf_local(s.sway_y);
    CHECK(sway1 < sway0 * 0.1f, "sway decays");
    mt_cam_vib_step(NULL, &in, 0.016f);
    mt_cam_vib_step(&s, NULL, 0.016f);
    mt_cam_vib_init(NULL);
}

/* ------------------------------------------------------------------- link */

typedef struct {
    int calls;
    float value;
    int first_zero;
} occ_ctx_t;

static float occ_callback(void* ctx, mt_vec3 from, mt_vec3 to) {
    (void)from;
    (void)to;
    occ_ctx_t* c = (occ_ctx_t*)ctx;
    c->calls++;
    if (c->first_zero && c->calls == 1) return 0.0f;
    return c->value;
}

static mt_link_desc link_base_desc(void) {
    mt_link_desc d;
    d.freq_mhz = 5800.0f;
    d.tx_power_dbm = 27.0f;
    d.tx_gain_dbi = 2.0f;
    d.rx_gain_dbi = 2.0f;
    d.cable_loss_db = 0.5f;
    d.rx_noise_figure_db = 4.0f;
    d.rx_bandwidth_mhz = 8.0f;
    d.snr_usable_db = 6.0f;
    d.pol_loss_linear_db = 3.0f;
    d.multipath_gain = 0.0f;
    d.range_scale = 1.0f;
    d.fresnel_samples = 0;
    return d;
}

static void test_link_eval(void) {
    mt_link_desc d = link_base_desc();
    mt_quat idq = { 0.0f, 0.0f, 0.0f, 1.0f };
    mt_vec3 origin = { 0.0f, 0.0f, 0.0f };
    mt_vec3 far1k = { 0.0f, 0.0f, -1000.0f };
    mt_vec3 far100 = { 0.0f, 0.0f, -100.0f };
    mt_video_link l;

    CHECK(mt_link_eval(NULL, &d, origin, &idq, far100, &idq, NULL, NULL, 0.0f) == MT_ERR_INVALID,
          "link_eval NULL out");
    CHECK(mt_link_eval(&l, NULL, origin, &idq, far100, &idq, NULL, NULL, 0.0f) == MT_ERR_INVALID,
          "link_eval NULL desc");

    CHECK(mt_link_eval(&l, &d, origin, &idq, far100, &idq, NULL, NULL, 0.0f) == MT_OK,
          "link_eval 100m ok");
    CHECK(near_f(l.distance_m, 100.0f, 1e-3f), "link distance 100");
    CHECK(near_f(l.rx_power_dbm, -57.2086f, 0.15f), "link Pr 500mW 100m golden");
    CHECK(near_f(l.noise_dbm, -100.9691f, 0.1f), "link noise golden -100.97");
    CHECK(near_f(l.snr_db, 43.7605f, 0.15f), "link SNR 500mW 100m golden");
    CHECK((l.flags & MT_LINKF_LOS) != 0u, "link LOS flag clear");
    CHECK((l.flags & MT_LINKF_OVER_RANGE) == 0u, "link not over range at 100m");
    CHECK(near_f(l.pol_cos, 1.0f, 1e-4f) && near_f(l.pol_loss_db, 0.0f, 1e-4f),
          "link aligned polarization zero loss");
    CHECK((l.flags & MT_LINKF_POL_MISMATCH) == 0u, "link aligned no pol mismatch");
    CHECK(near_f(l.obstruction, 0.0f, 1e-6f) && near_f(l.fresnel_clearance, 1.0f, 1e-6f),
          "link no occ -> clear");

    CHECK(mt_link_eval(&l, &d, origin, &idq, far1k, &idq, NULL, NULL, 0.0f) == MT_OK,
          "link_eval 1km ok");
    CHECK(near_f(l.rx_power_dbm, -77.2086f, 0.15f), "link Pr 500mW 1km golden");
    CHECK(near_f(l.snr_db, 23.7605f, 0.15f), "link SNR 500mW 1km golden");

    d.tx_power_dbm = 14.0f;
    CHECK(mt_link_eval(&l, &d, origin, &idq, far100, &idq, NULL, NULL, 0.0f) == MT_OK,
          "link_eval 25mW ok");
    CHECK(near_f(l.rx_power_dbm, -70.2086f, 0.15f), "link Pr 25mW 100m golden");
    CHECK(near_f(l.snr_db, 30.7605f, 0.15f), "link SNR 25mW 100m golden");

    /* range_scale=0.35 укорачивает звено примерно на 9.12 дБ на 1 км. */
    d = link_base_desc();
    d.range_scale = 0.35f;
    CHECK(mt_link_eval(&l, &d, origin, &idq, far1k, &idq, NULL, NULL, 0.0f) == MT_OK,
          "link range_scale 0.35 ok");
    CHECK(near_f(l.snr_db, 14.64f, 0.2f), "link range_scale SNR 1km");

    /* Fresnel/occ: число вызовов <= 1 + fresnel_samples. */
    d = link_base_desc();
    d.fresnel_samples = 0;
    occ_ctx_t oc = { 0, 0.0f, 0 };
    CHECK(mt_link_eval(&l, &d, origin, &idq, far1k, &idq, occ_callback, &oc, 0.0f) == MT_OK,
          "link occ samples0 ok");
    CHECK(oc.calls == 1, "occ calls = 1+0");

    d.fresnel_samples = 1;
    oc.calls = 0; oc.value = 0.0f; oc.first_zero = 0;
    mt_video_link l_clear;
    CHECK(mt_link_eval(&l_clear, &d, origin, &idq, far1k, &idq, occ_callback, &oc, 0.0f) == MT_OK,
          "link occ clear ok");
    CHECK(oc.calls == 2, "occ calls = 1+1");
    CHECK(near_f(l_clear.fresnel_clearance, 1.0f, 1e-4f), "fresnel clear=1");
    CHECK(near_f(l_clear.rx_power_dbm, -77.2086f, 0.15f), "fresnel clear no loss");
    CHECK((l_clear.flags & MT_LINKF_FRESNEL_BLOCKED) == 0u, "fresnel clear no flag");

    /* c=0 -> L_F ~6.03 дБ (центральный луч чистый, лучи зоны перекрыты). */
    oc.calls = 0; oc.value = 1.0f; oc.first_zero = 1;
    mt_video_link l_f0;
    CHECK(mt_link_eval(&l_f0, &d, origin, &idq, far1k, &idq, occ_callback, &oc, 0.0f) == MT_OK,
          "link fresnel c=0 ok");
    CHECK(oc.calls == 2, "occ calls with first_zero=1");
    CHECK(near_f(l_f0.obstruction, 0.0f, 1e-5f), "center obstruction 0");
    CHECK(near_f(l_f0.fresnel_clearance, 0.0f, 1e-5f), "fresnel clearance 0");
    CHECK(near_f(l_clear.rx_power_dbm - l_f0.rx_power_dbm, 6.03285f, 0.15f),
          "Fresnel c=0 loss ~6.03 dB");
    CHECK((l_f0.flags & MT_LINKF_FRESNEL_BLOCKED) != 0u, "fresnel blocked flag");

    /* Полное перекрытие: 28 + L_F дБ, LOS/OVER_RANGE. */
    oc.calls = 0; oc.value = 1.0f; oc.first_zero = 0;
    mt_video_link l_block;
    CHECK(mt_link_eval(&l_block, &d, origin, &idq, far1k, &idq, occ_callback, &oc, 0.0f) == MT_OK,
          "link blocked ok");
    CHECK(near_f(l_block.obstruction, 1.0f, 1e-5f), "blocked obstruction 1");
    CHECK(near_f(l_clear.rx_power_dbm - l_block.rx_power_dbm, 34.03285f, 0.2f),
          "blocked loss 28 + 6.03 dB");
    CHECK((l_block.flags & MT_LINKF_LOS) == 0u, "blocked no LOS");
    CHECK((l_block.flags & MT_LINKF_OVER_RANGE) != 0u, "blocked over range");

    d.fresnel_samples = 4;
    oc.calls = 0; oc.value = 0.0f; oc.first_zero = 0;
    CHECK(mt_link_eval(&l, &d, origin, &idq, far1k, &idq, occ_callback, &oc, 0.0f) == MT_OK,
          "link samples4 ok");
    CHECK(oc.calls == 5, "occ calls = 1+4");

    /* Поляризация: 90° -> pol_cos=0, потеря 26.02+3 дБ, флаг. */
    d = link_base_desc();
    mt_quat q90 = axis_angle((mt_vec3){ 1.0f, 0.0f, 0.0f }, 1.57079633f);
    CHECK(mt_link_eval(&l, &d, origin, &idq, far100, &q90, NULL, NULL, 0.0f) == MT_OK,
          "link pol90 ok");
    CHECK(near_f(l.pol_cos, 0.0f, 0.02f), "pol_cos 90deg ~0");
    CHECK(near_f(l.pol_loss_db, 29.0206f, 0.1f), "pol loss 90deg 29.02 dB");
    CHECK((l.flags & MT_LINKF_POL_MISMATCH) != 0u, "pol mismatch flag");
    CHECK(near_f(l.snr_db, 43.7605f - 29.0206f, 0.25f), "pol loss reduces SNR");

    mt_quat q60 = axis_angle((mt_vec3){ 1.0f, 0.0f, 0.0f }, 1.04719755f);
    CHECK(mt_link_eval(&l, &d, origin, &idq, far100, &q60, NULL, NULL, 0.0f) == MT_OK,
          "link pol60 ok");
    CHECK(near_f(l.pol_cos, 0.5f, 0.02f), "pol_cos 60deg ~0.5");
    CHECK(near_f(l.pol_loss_db, 9.0206f, 0.15f), "pol loss 60deg 9.02 dB");

    /* Multipath: высоты дают Δd/λ≈0.5 -> fade ~ -9 дБ, флаг. */
    d = link_base_desc();
    d.multipath_gain = 1.0f;
    mt_vec3 drone_h = { 0.0f, 10.0f, -1000.0f };
    mt_vec3 home_h = { 0.0f, 1.3f, 0.0f };
    CHECK(mt_link_eval(&l, &d, drone_h, &idq, home_h, &idq, NULL, NULL, 0.0f) == MT_OK,
          "link multipath ok");
    CHECK(l.fade_db <= -8.5f && l.fade_db >= -9.0001f, "multipath fade ~ -9 dB");
    CHECK((l.flags & MT_LINKF_MULTIPATH) != 0u, "multipath flag");
    mt_video_link l2;
    CHECK(mt_link_eval(&l2, &d, drone_h, &idq, home_h, &idq, NULL, NULL, 0.0f) == MT_OK,
          "link multipath deterministic call");
    CHECK(memcmp(&l, &l2, sizeof(l)) == 0, "link deterministic bitwise");
    /* T-095 / HR-002-2d: phase depends on geometry, never on elapsed time. */
    mt_video_link lt;
    CHECK(mt_link_eval(&lt, &d, drone_h, &idq, home_h, &idq, NULL, NULL, 1.57079633f) == MT_OK,
          "link multipath t=pi/2 ok");
    CHECK(lt.fade_db == l.fade_db && lt.snr_db == l.snr_db,
          "multipath fade/SNR independent of sim_time (no periodic blur)");
    mt_vec3 drone_hi = { 0.0f, 20.0f, -1000.0f };
    mt_video_link lg;
    CHECK(mt_link_eval(&lg, &d, drone_hi, &idq, home_h, &idq, NULL, NULL, 0.0f) == MT_OK,
          "link multipath geometry change ok");
    CHECK(lg.fade_db > l.fade_db + 5.0f,
          "multipath fade follows real geometry change (height)");

    /* NO_ANTENNA / OVER_RANGE / config clamp. */
    d = link_base_desc();
    d.tx_gain_dbi = 0.0f;
    d.rx_gain_dbi = 0.0f;
    CHECK(mt_link_eval(&l, &d, origin, &idq, far100, &idq, NULL, NULL, 0.0f) == MT_OK,
          "link no antenna ok");
    CHECK((l.flags & MT_LINKF_NO_ANTENNA) != 0u, "NO_ANTENNA flag");

    d = link_base_desc();
    mt_vec3 far100k = { 0.0f, 0.0f, -100000.0f };
    CHECK(mt_link_eval(&l, &d, origin, &idq, far100k, &idq, NULL, NULL, 0.0f) == MT_OK,
          "link over range ok");
    CHECK((l.flags & MT_LINKF_OVER_RANGE) != 0u, "OVER_RANGE at 100km");
    CHECK(l.snr_db < MT_LINK_SNR_USABLE_DB, "snr below usable at 100km");

    d = link_base_desc();
    d.freq_mhz = 0.0f;
    CHECK(mt_link_eval(&l, &d, origin, &idq, far100, &idq, NULL, NULL, 0.0f) == MT_ERR_CONFIG,
          "link bad freq CONFIG");
    CHECK(mt_is_finite(l.rx_power_dbm), "link bad freq still finite");
}

/* ----------------------------------------------------------------- analog */

static mt_video_link analog_link_with_snr(float snr) {
    mt_video_link l;
    memset(&l, 0, sizeof(l));
    l.distance_m = 200.0f;
    l.rx_power_dbm = snr - 100.0f;
    l.noise_dbm = -100.0f;
    l.snr_db = snr;
    l.obstruction = 0.0f;
    l.fresnel_clearance = 1.0f;
    l.pol_cos = 1.0f;
    l.pol_loss_db = 0.0f;
    l.fade_db = 0.0f;
    l.flags = MT_LINKF_LOS;
    return l;
}

static void test_analog(void) {
    mt_analog_tuning t;
    mt_analog_defaults(&t);
    CHECK(t.noise_floor == 30.0f && t.snow_start_db == 15.0f &&
          t.sync_start_db == 22.0f && t.freeze_start_db == 18.0f &&
          t.chroma_loss_db == 26.0f, "analog defaults thresholds");
    CHECK(near_f(t.agc_attack_s, 0.25f, 1e-6f) && near_f(t.agc_release_s, 1.20f, 1e-6f) &&
          near_f(t.max_freeze_s, 0.30f, 1e-6f), "analog defaults timings");
    mt_analog_tuning t2;
    memset(&t2, 0, sizeof(t2));
    mt_analog_defaults(&t2);
    CHECK(memcmp(&t, &t2, sizeof(t)) == 0, "analog_defaults idempotent");

    mt_analog_params p;
    memset(&p, 0x5A, sizeof(p));
    mt_analog_clean(&p);
    CHECK(p.flags == 0u, "analog_clean flags 0");
    CHECK(p.noise == 0.0f && p.snow == 0.0f && p.chroma_bleed == 0.0f &&
          p.ringing == 0.0f && p.ghost == 0.0f && p.sync_jitter == 0.0f,
          "analog_clean zero effects");
    CHECK(p.saturation == 1.0f && p.agc_gain == 1.0f, "analog_clean sat/agc=1");
    CHECK(p.vignette == 0.0f && p.dirt == 0.0f && p.chroma_shift_px == 0.0f &&
          p.noise_seed == 0.0f && p.interlace == 0.0f && p.ghost_offset_px == 0.0f,
          "analog_clean full reset");

    /* snr = 40 дБ: чистое изображение. */
    float agc = 1.0f, frz = 0.0f;
    mt_video_link l = analog_link_with_snr(40.0f);
    mt_analog_from_link(&p, &l, &t, 1.0f / 60.0f, &agc, &frz);
    CHECK(p.noise == 0.0f && p.snow == 0.0f && p.chroma_bleed == 0.0f &&
          p.sync_jitter == 0.0f && p.ringing == 0.0f, "analog snr40 clean");
    CHECK(near_f(p.saturation, 1.0f, 1e-5f), "analog snr40 saturation 1");
    CHECK(near_f(p.vignette, 0.35f, 1e-5f), "analog snr40 vignette 0.35");
    CHECK((p.flags & (MT_POSTF_NOISE | MT_POSTF_SNOW | MT_POSTF_CHROMA |
                      MT_POSTF_RINGING | MT_POSTF_GHOST | MT_POSTF_SYNC |
                      MT_POSTF_FREEZE)) == 0u, "analog snr40 no degradation flags");
    CHECK((p.flags & MT_POSTF_AGC) != 0u && (p.flags & MT_POSTF_VIGNETTE) != 0u,
          "analog snr40 base flags");
    CHECK(near_f(p.agc_gain, 1.0f, 1e-4f), "analog snr40 agc 1");

    /* Границы SNR. */
    struct { float snr; float noise; float chroma; float sat; float sync; float snow; } cases[] = {
        { 30.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f },
        { 26.0f, 4.0f / 15.0f, 0.0f, 1.0f, 0.0f, 0.0f },
        { 22.0f, 8.0f / 15.0f, 0.5f, 0.575f, 0.0f, 0.0f },
        { 18.0f, 0.8f, 1.0f, 0.15f, 4.0f / 7.0f, 0.0f },
        { 15.0f, 1.0f, 1.0f, 0.15f, 1.0f, 0.0f },
        { 4.0f, 1.0f, 1.0f, 0.15f, 1.0f, 1.0f },
        { 0.0f, 1.0f, 1.0f, 0.15f, 1.0f, 1.0f }
    };
    for (int i = 0; i < 7; ++i) {
        agc = 1.0f; frz = 0.0f;
        l = analog_link_with_snr(cases[i].snr);
        mt_analog_from_link(&p, &l, &t, 1.0f / 60.0f, &agc, &frz);
        CHECK(near_f(p.noise, cases[i].noise, 1e-4f), "analog noise threshold");
        CHECK(near_f(p.chroma_bleed, cases[i].chroma, 1e-4f), "analog chroma threshold");
        CHECK(near_f(p.saturation, cases[i].sat, 1e-4f), "analog saturation threshold");
        CHECK(near_f(p.sync_jitter, cases[i].sync, 1e-4f), "analog sync threshold");
        CHECK(near_f(p.snow, cases[i].snow, 1e-4f), "analog snow threshold");
        CHECK(near_f(p.ringing, 0.55f * cases[i].noise + 0.35f * cases[i].chroma, 1e-4f),
              "analog ringing formula");
        CHECK(near_f(p.tear, 0.03f * cases[i].sync * cases[i].sync, 1e-4f),
              "analog tear formula");
        CHECK(near_f(p.roll_lines_s, 40.0f * cases[i].sync * cases[i].sync, 1e-3f),
              "analog roll formula");
        CHECK(near_f(p.vignette, 0.35f + 0.25f * cases[i].snow, 1e-4f),
              "analog vignette formula");
        CHECK(p.noise_seed >= 0.0f && p.noise_seed < 1.0f, "analog noise_seed [0,1)");
    }

    /* Монотонность деградации при падении SNR. */
    float n_hi, n_lo, s_hi, s_lo, c_hi, c_lo;
    agc = 1.0f; frz = 0.0f;
    l = analog_link_with_snr(26.0f);
    mt_analog_from_link(&p, &l, &t, 1.0f / 60.0f, &agc, &frz);
    n_hi = p.noise; s_hi = p.snow; c_hi = p.chroma_bleed;
    agc = 1.0f; frz = 0.0f;
    l = analog_link_with_snr(18.0f);
    mt_analog_from_link(&p, &l, &t, 1.0f / 60.0f, &agc, &frz);
    n_lo = p.noise; s_lo = p.snow; c_lo = p.chroma_bleed;
    CHECK(n_lo >= n_hi, "noise monotonic with snr");
    CHECK(c_lo >= c_hi, "chroma monotonic with snr");
    CHECK(s_lo >= s_hi, "snow monotonic with snr");

    /* AGC: атака 0.25 c на ступеньке snow=1 (target 1.40), отпускание 1.20 c. */
    agc = 1.0f; frz = 0.0f;
    l = analog_link_with_snr(4.0f);
    mt_analog_from_link(&p, &l, &t, 0.25f, &agc, &frz);
    float expected_attack = 1.0f + 0.4f * (1.0f - mt_exp(-1.0f));
    CHECK(near_f(p.agc_gain, expected_attack, 0.005f), "AGC attack 0.25s step");
    CHECK(near_f(agc, p.agc_gain, 1e-6f), "AGC state updated");
    float g_before = agc;
    l = analog_link_with_snr(40.0f);
    mt_analog_from_link(&p, &l, &t, 1.20f, &agc, &frz);
    float expected_release = 1.0f + (g_before - 1.0f) * mt_exp(-1.0f);
    CHECK(near_f(p.agc_gain, expected_release, 0.01f), "AGC release 1.20s step");
    CHECK(p.agc_gain >= 0.70f && p.agc_gain <= 1.40f, "AGC clamped range");
    agc = 0.0f;
    l = analog_link_with_snr(40.0f);
    mt_analog_from_link(&p, &l, &t, 1.0f / 60.0f, &agc, &frz);
    CHECK(near_f(p.agc_gain, 1.0f, 1e-4f), "AGC init 0 -> 1");

    /* Freeze: snr=16 -> strength 0.5, hold 0.15 c; <= max_freeze_s. */
    agc = 1.0f; frz = 0.0f;
    l = analog_link_with_snr(16.0f);
    for (int i = 0; i < 3; ++i) {
        mt_analog_from_link(&p, &l, &t, 0.05f, &agc, &frz);
        CHECK((p.flags & MT_POSTF_FREEZE) != 0u, "freeze active during hold");
        CHECK(frz <= 0.30f, "freeze_state <= max_freeze_s");
    }
    CHECK(near_f(frz, 0.15f, 1e-4f), "freeze_state reached hold 0.15");
    mt_analog_from_link(&p, &l, &t, 0.05f, &agc, &frz);
    CHECK((p.flags & MT_POSTF_FREEZE) == 0u, "freeze ends after hold");
    CHECK(frz <= 0.30f, "freeze_state clamped <= max");
    l = analog_link_with_snr(40.0f);
    mt_analog_from_link(&p, &l, &t, 0.05f, &agc, &frz);
    CHECK(frz == 0.0f && (p.flags & MT_POSTF_FREEZE) == 0u, "freeze reset on snr recovery");

    /* NULL state pointers и NULL link. */
    mt_analog_from_link(&p, &l, &t, 1.0f / 60.0f, NULL, NULL);
    CHECK(p.noise_seed >= 0.0f && p.noise_seed < 1.0f, "analog NULL states ok");
    mt_analog_from_link(&p, NULL, NULL, 0.016f, &agc, &frz);
    CHECK(p.flags == 0u && p.saturation == 1.0f, "analog NULL link -> clean");
    mt_analog_from_link(NULL, &l, &t, 0.016f, &agc, &frz);

    /* noise_seed детерминирован и различается при разном SNR. */
    agc = 1.0f; frz = 0.0f;
    l = analog_link_with_snr(25.0f);
    mt_analog_params p1;
    mt_analog_from_link(&p1, &l, &t, 1.0f / 60.0f, &agc, &frz);
    agc = 1.0f; frz = 0.0f;
    mt_analog_params p1b;
    mt_analog_from_link(&p1b, &l, &t, 1.0f / 60.0f, &agc, &frz);
    CHECK(memcmp(&p1, &p1b, sizeof(p1)) == 0, "analog deterministic same input");
    agc = 1.0f; frz = 0.0f;
    l = analog_link_with_snr(19.0f);
    mt_analog_params p2;
    mt_analog_from_link(&p2, &l, &t, 1.0f / 60.0f, &agc, &frz);
    CHECK(p1.noise_seed != p2.noise_seed, "noise_seed differs with snr");

    /* Детерминизм ×2 на последовательности 60 кадров. */
    float agc_a = 1.0f, frz_a = 0.0f, agc_b = 1.0f, frz_b = 0.0f;
    int det_ok = 1;
    for (int i = 0; i < 60; ++i) {
        float snr = 40.0f - (float)i * 0.6f;
        if (snr < 0.0f) snr = 0.0f;
        mt_video_link li = analog_link_with_snr(snr);
        li.fade_db = -0.05f * (float)i;
        li.distance_m = 100.0f + (float)i * 5.0f;
        mt_analog_params pa, pb;
        mt_analog_from_link(&pa, &li, &t, 1.0f / 60.0f, &agc_a, &frz_a);
        mt_analog_from_link(&pb, &li, &t, 1.0f / 60.0f, &agc_b, &frz_b);
        if (memcmp(&pa, &pb, sizeof(pa)) != 0) det_ok = 0;
    }
    CHECK(det_ok != 0, "analog determinism x2 sequence");
    CHECK(agc_a == agc_b && frz_a == frz_b, "analog state determinism x2");

    /* Маска фич профилей. */
    uint32_t low = (uint32_t)MT_POSTF_NOISE | (uint32_t)MT_POSTF_SNOW |
                   (uint32_t)MT_POSTF_VIGNETTE | (uint32_t)MT_POSTF_SCANLINES;
    uint32_t med = low | (uint32_t)MT_POSTF_CHROMA | (uint32_t)MT_POSTF_RINGING |
                   (uint32_t)MT_POSTF_GHOST | (uint32_t)MT_POSTF_AGC |
                   (uint32_t)MT_POSTF_INTERLACE | (uint32_t)MT_POSTF_SYNC;
    uint32_t high = med | (uint32_t)MT_POSTF_CA | (uint32_t)MT_POSTF_DIRT |
                    (uint32_t)MT_POSTF_MOTION_BLUR | (uint32_t)MT_POSTF_ROLLING_SHUT |
                    (uint32_t)MT_POSTF_FREEZE;
    CHECK(mt_post_feature_mask(MT_POST_LOW) == low, "post mask LOW exact");
    CHECK(mt_post_feature_mask(MT_POST_MEDIUM) == med, "post mask MEDIUM exact");
    CHECK(mt_post_feature_mask(MT_POST_HIGH) == high, "post mask HIGH exact");
    CHECK((med & low) == low && (high & med) == med, "post mask nesting");
    CHECK(mt_post_feature_mask((mt_post_profile)99) == low, "post mask invalid -> LOW");
}

int main(void) {
    test_lens_default_and_conversions();
    test_lens_solve_edges();
    test_lens_aspect_modes();
    test_lens_dir_roundtrip();
    test_fov_string();
    test_view_matrix();
    test_build_view();
    test_vib_state();
    test_link_eval();
    test_analog();

    if (fails != 0) {
        printf("test_camera: %d failure(s) / %d checks\n", fails, checks);
        return 1;
    }
    printf("test_camera: OK (%d checks)\n", checks);
    return 0;
}
