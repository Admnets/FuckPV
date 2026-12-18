/* test_camera_profiles.c — golden-тесты профилей камер P1-P5 (+16:9) T-069. */
#include "camera_profiles.h"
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

typedef struct {
    mt_cam_profile_id id;
    const char* code;
    const char* id_str;
    float f;
    float hfov_eff;
    float vfov_eff;
    float dfov_eff;
    float crop_factor;
    float equiv35;
    float sensor_w;
    float sensor_h;
    float k1;
    float k2;
    int aspect_mode;
} profile_golden;

static const profile_golden K_GOLDEN[] = {
    { MT_CAM_PROFILE_P1_RATEL2, "P1", "caddx_ratel2",
      2.09939f, 131.0f, 98.25f, 163.75f, 7.2117f, 15.1401f, 4.8f, 3.6f,
      -0.015f, 0.004f, MT_ASPECT_STRETCH },
    { MT_CAM_PROFILE_P2_PREDATOR5_M8, "P2", "foxeer_predator5_m8",
      2.20016f, 125.0f, 93.75f, 156.25f, 7.2117f, 15.8668f, 4.8f, 3.6f,
      -0.12f, 0.04f, MT_ASPECT_STRETCH },
    { MT_CAM_PROFILE_P3_PHOENIX2_SP_V3_43, "P3", "runcam_phoenix2_sp_v3",
      2.52195f, 122.0f, 91.7840f, 152.6706f, 6.4390f, 16.2388f, 5.37f, 4.04f,
      -0.04f, 0.01f, MT_ASPECT_STRETCH },
    { MT_CAM_PROFILE_P3_PHOENIX2_SP_V3_169, "P3", "runcam_phoenix2_sp_v3_169",
      2.52195f, 122.0f, 68.6250f, 139.9764f, 6.4390f, 16.2388f, 5.37f, 4.04f,
      -0.04f, 0.01f, MT_ASPECT_CROP },
    { MT_CAM_PROFILE_P4_TOOTHLESS2_43, "P4", "foxeer_toothless2_wide",
      1.89669f, 145.0f, 108.75f, 178.75f, 7.2117f, 13.6783f, 4.8f, 3.6f,
      -0.16f, 0.05f, MT_ASPECT_STRETCH },
    { MT_CAM_PROFILE_P4_TOOTHLESS2_169, "P4", "foxeer_toothless2_wide_169",
      1.89669f, 145.0f, 81.5625f, 166.3654f, 7.2117f, 13.6783f, 4.8f, 3.6f,
      -0.16f, 0.05f, MT_ASPECT_CROP },
    { MT_CAM_PROFILE_P5_ANT, "P5", "caddx_ant",
      1.83346f, 150.0f, 112.5f, 172.5f, 7.2117f, 13.2223f, 4.8f, 3.6f,
      -0.20f, 0.07f, MT_ASPECT_STRETCH }
};

static void test_profile_metadata(void) {
    CHECK(mt_cam_profile_count() == 7, "profile count 7");
    CHECK(mt_cam_profile_get_info((mt_cam_profile_id)-1) == NULL, "profile info bad id -1");
    CHECK(mt_cam_profile_get_info(MT_CAM_PROFILE_COUNT) == NULL, "profile info bad id COUNT");

    for (int i = 0; i < MT_CAM_PROFILE_COUNT; ++i) {
        const mt_cam_profile_info* info = mt_cam_profile_get_info((mt_cam_profile_id)i);
        CHECK(info != NULL, "profile info non-null");
        CHECK(info->id == (mt_cam_profile_id)i, "profile info id");
        CHECK(info->id_str != NULL && info->name != NULL && info->code != NULL &&
              info->variant != NULL, "profile info strings");
        CHECK(info->k_source != NULL && info->k_source[0] != '\0', "profile k_source set");
        CHECK(info->source_url != NULL && info->source_url[0] != '\0', "profile source_url set");
        CHECK(info->sensor_format != NULL && info->sensor_format[0] != '\0',
              "profile sensor_format set");
        CHECK(info->model == MT_LENS_EQUIDISTANT, "profile model equidistant");
        CHECK(info->p1 == 0.0f && info->p2 == 0.0f, "profile p1=p2=0");
        CHECK(info->focal_mm_phys > 0.0f, "profile passport focal metadata");
    }

    /* OQ-A гибрид и метаданные реальных сенсоров. */
    const mt_cam_profile_info* p1 = mt_cam_profile_get_info(MT_CAM_PROFILE_P1_RATEL2);
    CHECK(near_f(p1->sensor_real_w_mm, 7.18f, 1e-4f) &&
          near_f(p1->sensor_real_h_mm, 5.32f, 1e-4f), "P1 real sensor metadata 1/1.8");
    CHECK(near_f(p1->sensor_w_mm, 4.8f, 1e-5f) && near_f(p1->sensor_h_mm, 3.6f, 1e-5f),
          "P1 desc sensor ref 1/3");

    const mt_cam_profile_info* p3 = mt_cam_profile_get_info(MT_CAM_PROFILE_P3_PHOENIX2_SP_V3_43);
    CHECK(near_f(p3->sensor_real_w_mm, 5.37f, 1e-4f) &&
          near_f(p3->sensor_real_h_mm, 4.04f, 1e-4f), "P3 real sensor metadata 1/2.8");
    CHECK(near_f(p3->sensor_w_mm, 5.37f, 1e-5f) && near_f(p3->sensor_h_mm, 4.04f, 1e-5f),
          "P3 hybrid desc sensor 5.37x4.04");
    CHECK(p3->spec_hfov_deg == 122.0f && p3->spec_vfov_deg == 92.0f &&
          p3->spec_dfov_deg == 155.0f, "P3 4:3 passport FOV metadata");

    const mt_cam_profile_info* p4 = mt_cam_profile_get_info(MT_CAM_PROFILE_P4_TOOTHLESS2_43);
    CHECK(near_f(p4->sensor_real_w_mm, 6.4f, 1e-4f) &&
          near_f(p4->sensor_real_h_mm, 4.8f, 1e-4f), "P4 real sensor metadata 1/2");
    CHECK(near_f(p4->sensor_w_mm, 4.8f, 1e-5f) && near_f(p4->sensor_h_mm, 3.6f, 1e-5f),
          "P4 desc sensor ref 1/3");

    const mt_cam_profile_info* p3_169 = mt_cam_profile_get_info(MT_CAM_PROFILE_P3_PHOENIX2_SP_V3_169);
    CHECK(p3_169->aspect_mode == (int)MT_ASPECT_CROP &&
          p3_169->spec_vfov_deg == 68.0f && p3_169->spec_dfov_deg == 138.0f,
          "P3 16:9 metadata CROP D138/H122/V68");
    const mt_cam_profile_info* p4_169 = mt_cam_profile_get_info(MT_CAM_PROFILE_P4_TOOTHLESS2_169);
    CHECK(p4_169->aspect_mode == (int)MT_ASPECT_CROP &&
          p4_169->spec_hfov_deg == 145.0f && p4_169->spec_dfov_deg == 165.0f,
          "P4 16:9 metadata CROP H145/D165");
}

static void test_profile_golden(void) {
    int n = (int)(sizeof(K_GOLDEN) / sizeof(K_GOLDEN[0]));
    CHECK(n == MT_CAM_PROFILE_COUNT, "golden table covers all profiles");
    for (int i = 0; i < n; ++i) {
        const profile_golden* g = &K_GOLDEN[i];
        const mt_cam_profile_info* info = mt_cam_profile_get_info(g->id);
        CHECK(info != NULL, "golden profile info");
        CHECK(strcmp(info->code, g->code) == 0, "golden profile code");
        CHECK(strcmp(info->id_str, g->id_str) == 0, "golden profile id_str");

        mt_lens_desc d;
        mt_status st = mt_cam_profile_fill(g->id, &d);
        CHECK(st == MT_OK, "profile fill MT_OK");
        CHECK(d.valid == 1u, "profile lens valid");
        CHECK(d.model == MT_LENS_EQUIDISTANT, "profile lens equidistant");
        CHECK(d.aspect_mode == g->aspect_mode, "profile lens aspect");
        CHECK(near_f(d.sensor_w_mm, g->sensor_w, 1e-4f) &&
              near_f(d.sensor_h_mm, g->sensor_h, 1e-4f), "profile lens sensor");
        CHECK(near_f(d.focal_mm, g->f, 0.004f), "profile golden focal_mm");
        CHECK(near_f(d.hfov_eff_deg, g->hfov_eff, 0.06f), "profile golden hfov_eff");
        CHECK(near_f(d.vfov_eff_deg, g->vfov_eff, 0.1f), "profile golden vfov_eff");
        CHECK(near_f(d.dfov_eff_deg, g->dfov_eff, 0.15f), "profile golden dfov_eff");
        CHECK(near_f(d.crop_factor, g->crop_factor, 0.02f), "profile golden crop_factor");
        CHECK(near_f(d.equiv35_mm, g->equiv35, 0.06f), "profile golden equiv35");
        CHECK(near_f(d.k1, g->k1, 1e-6f) && near_f(d.k2, g->k2, 1e-6f),
              "profile golden k1/k2");
        CHECK(d.p1 == 0.0f && d.p2 == 0.0f, "profile p1/p2 zero");

        /* k1=0 fallback: фокус/геометрия те же, дисторсия отключена. */
        mt_lens_desc du;
        CHECK(mt_cam_profile_fill_undistorted(g->id, &du) == MT_OK, "profile undistorted OK");
        CHECK(du.valid == 1u, "profile undistorted valid");
        CHECK(du.k1 == 0.0f && du.k2 == 0.0f && du.p1 == 0.0f && du.p2 == 0.0f,
              "profile undistorted k=0");
        CHECK(near_f(du.focal_mm, d.focal_mm, 1e-5f), "profile undistorted same focal");
        CHECK(near_f(du.hfov_eff_deg, d.hfov_eff_deg, 1e-4f), "profile undistorted same hfov");
    }
    mt_lens_desc bad;
    CHECK(mt_cam_profile_fill((mt_cam_profile_id)-1, &bad) == MT_ERR_INVALID,
          "profile fill bad id invalid");
    CHECK(mt_cam_profile_fill((mt_cam_profile_id)99, &bad) == MT_ERR_INVALID,
          "profile fill id 99 invalid");
    CHECK(mt_cam_profile_fill(MT_CAM_PROFILE_P1_RATEL2, NULL) == MT_ERR_INVALID,
          "profile fill NULL out invalid");
    CHECK(mt_cam_profile_fill_undistorted(MT_CAM_PROFILE_COUNT, &bad) == MT_ERR_INVALID,
          "profile fill_undistorted bad id invalid");

    /* P3 гибрид: f выведен из 5.37 мм и hfov 122 (а не 1/3" 2.254). */
    mt_lens_desc p3;
    CHECK(mt_cam_profile_fill(MT_CAM_PROFILE_P3_PHOENIX2_SP_V3_43, &p3) == MT_OK,
          "P3 fill ok");
    CHECK(near_f(p3.focal_mm, 2.52195f, 0.005f), "P3 f from 5.37mm sensor");
    CHECK(absf_local(p3.focal_mm - 2.254f) > 0.1f, "P3 not 1/3-inch focal");
    CHECK(near_f(p3.vfov_eff_deg, 91.784f, 0.1f), "P3 vfov near passport 92");
}

static void test_profile_roundtrip(void) {
    const float angles[3] = { 0.0f, 30.0f, 60.0f };
    for (int i = 0; i < MT_CAM_PROFILE_COUNT; ++i) {
        mt_lens_desc d;
        CHECK(mt_cam_profile_fill((mt_cam_profile_id)i, &d) == MT_OK, "roundtrip fill");
        for (int ai = 0; ai < 3; ++ai) {
            float th = angles[ai] * MT_DEG_TO_RAD;
            float s = mt_sin(th);
            float c = mt_cos(th);
            mt_vec3 dir = { s, 0.0f, c };
            float nx, ny;
            mt_lens_dir_to_ndc(&d, dir, &nx, &ny);
            mt_vec3 back;
            int vis = mt_lens_ndc_to_dir(&d, nx, ny, &back);
            CHECK(vis == 1, "profile roundtrip visible");
            CHECK(near_f(back.x, dir.x, 1e-4f) && near_f(back.y, dir.y, 1e-4f) &&
                  near_f(back.z, dir.z, 1e-4f), "profile roundtrip dir <=1e-4");
            float nx2, ny2;
            mt_lens_dir_to_ndc(&d, back, &nx2, &ny2);
            CHECK(near_f(nx2, nx, 1e-4f) && near_f(ny2, ny, 1e-4f),
                  "profile roundtrip ndc <=1e-4");
        }
        /* Диагональ 30°. */
        float th = 30.0f * MT_DEG_TO_RAD;
        float sd = mt_sin(th) * 0.70710678f;
        mt_vec3 ddir = { sd, sd, mt_cos(th) };
        float nx, ny;
        mt_lens_dir_to_ndc(&d, ddir, &nx, &ny);
        mt_vec3 back;
        CHECK(mt_lens_ndc_to_dir(&d, nx, ny, &back) == 1, "profile diag visible");
        CHECK(near_f(back.x, ddir.x, 1e-4f) && near_f(back.y, ddir.y, 1e-4f) &&
              near_f(back.z, ddir.z, 1e-4f), "profile diag roundtrip <=1e-4");
        /* То же без дисторсии. */
        mt_lens_desc du;
        CHECK(mt_cam_profile_fill_undistorted((mt_cam_profile_id)i, &du) == MT_OK,
              "undist roundtrip fill");
        mt_lens_dir_to_ndc(&du, ddir, &nx, &ny);
        CHECK(mt_lens_ndc_to_dir(&du, nx, ny, &back) == 1, "undist diag visible");
        CHECK(near_f(back.x, ddir.x, 1e-4f) && near_f(back.y, ddir.y, 1e-4f) &&
              near_f(back.z, ddir.z, 1e-4f), "undist diag roundtrip <=1e-4");
    }
    /* P4 4:3: DFOV-разворот >144°. */
    mt_lens_desc p4;
    CHECK(mt_cam_profile_fill(MT_CAM_PROFILE_P4_TOOTHLESS2_43, &p4) == MT_OK, "P4 fill");
    CHECK(p4.dfov_eff_deg < 180.0f, "P4 DFOV reversal < 180");
    /* P5: самый широкий HFOV. */
    mt_lens_desc p5;
    CHECK(mt_cam_profile_fill(MT_CAM_PROFILE_P5_ANT, &p5) == MT_OK, "P5 fill");
    CHECK(p5.hfov_eff_deg > 149.9f && p5.hfov_eff_deg < 150.1f, "P5 HFOV 150");
}

int main(void) {
    test_profile_metadata();
    test_profile_golden();
    test_profile_roundtrip();
    if (fails != 0) {
        printf("test_camera_profiles: %d failure(s) / %d checks\n", fails, checks);
        return 1;
    }
    printf("test_camera_profiles: OK (%d checks)\n", checks);
    return 0;
}

