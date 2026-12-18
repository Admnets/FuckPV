/* camera_profiles.c — профили камер P1-P5 (T-069, решения PO по OQ T-067). */
#include "camera_profiles.h"

#include <stddef.h>

static const mt_cam_profile_info K_PROFILES[MT_CAM_PROFILE_COUNT] = {
    /* P1: Caddx Ratel 2 (MN01-2000R), 1/1.8" 2.1 mm, FOV 165 (D).
     * OQ-A: эталон 1/3" 4.8x3.6 (реальный 1/1.8" 7.18x5.32 — метаданные). */
    {
        MT_CAM_PROFILE_P1_RATEL2,
        "P1", "4:3 STRETCH", "caddx_ratel2",
        "Caddx Ratel 2 (MN01-2000R), 1/1.8\" 2.1 mm",
        "https://www.caddxfpv.com/products/ratel-2-1-1-8inch-starlight-sensor-freestyle-fpv-camera",
        "1/1.8\"", 7.18f, 5.32f, 1200, "M12", 2.1f,
        0.0f, 0.0f, 165.0f,
        "FOV 165 (diag); HFOV 131 = camera.h default / 0.8*DFOV",
        "camera.h default (equidistant + residual BC)",
        MT_LENS_EQUIDISTANT, 131.0f, 4.8f, 3.6f, 1.0f,
        -0.015f, 0.004f, 0.0f, 0.0f, MT_ASPECT_STRETCH
    },
    /* P2: Foxeer Micro Predator 5 M8 (HS1249), 1/3" 1.7 mm, H125/D155. */
    {
        MT_CAM_PROFILE_P2_PREDATOR5_M8,
        "P2", "4:3 STRETCH", "foxeer_predator5_m8",
        "Foxeer Micro Predator 5 M8 (HS1249), 1/3\" 1.7 mm",
        "https://www.foxeer.com/foxeer-micro-predator-5-racing-fpv-camera-m8-lens-4ms-latency-super-wdr-g-304",
        "1/3\"", 4.8f, 3.6f, 1000, "M8", 1.7f,
        125.0f, 0.0f, 155.0f,
        "FOV-H 125 / FOV-D 155 official",
        "estimate: fisheye/wide M8 1.7mm",
        MT_LENS_EQUIDISTANT, 125.0f, 4.8f, 3.6f, 1.0f,
        -0.12f, 0.04f, 0.0f, 0.0f, MT_ASPECT_STRETCH
    },
    /* P3 (4:3): RunCam Phoenix 2 SP V3 (PHOENIX2-SPV3), 1/2.8" 2.1 mm.
     * OQ-A гибрид: sensor_w/h = реальные 5.37x4.04 мм; паспорт 4:3 D155 H122 V92. */
    {
        MT_CAM_PROFILE_P3_PHOENIX2_SP_V3_43,
        "P3", "4:3 STRETCH", "runcam_phoenix2_sp_v3",
        "RunCam Phoenix 2 SP V3 (PHOENIX2-SPV3), 1/2.8\" 2.1 mm, 4:3 STRETCH",
        "https://runcam.com/products/runcam-phoenix-2-sp",
        "1/2.8\"", 5.37f, 4.04f, 1500, "M8", 2.1f,
        122.0f, 92.0f, 155.0f,
        "4:3 D155 H122 V92; 16:9 D138 H122 V68; rolling shutter",
        "estimate: low-distortion 2.1mm",
        MT_LENS_EQUIDISTANT, 122.0f, 5.37f, 4.04f, 1.0f,
        -0.04f, 0.01f, 0.0f, 0.0f, MT_ASPECT_STRETCH
    },
    /* P3 (16:9): тот же сенсор 5.37x4.04, CROP, паспорт 16:9 D138 H122 V68. */
    {
        MT_CAM_PROFILE_P3_PHOENIX2_SP_V3_169,
        "P3", "16:9 CROP", "runcam_phoenix2_sp_v3_169",
        "RunCam Phoenix 2 SP V3 (PHOENIX2-SPV3), 1/2.8\" 2.1 mm, 16:9 CROP",
        "https://runcam.com/products/runcam-phoenix-2-sp",
        "1/2.8\"", 5.37f, 4.04f, 1500, "M8", 2.1f,
        122.0f, 68.0f, 138.0f,
        "16:9 D138 H122 V68 (PAL 16:9 crop)",
        "estimate: low-distortion 2.1mm",
        MT_LENS_EQUIDISTANT, 122.0f, 5.37f, 4.04f, 1.0f,
        -0.04f, 0.01f, 0.0f, 0.0f, MT_ASPECT_CROP
    },
    /* P4 (4:3): Foxeer Micro Toothless 2 (HS1246), 4:3 WIDE H145 D180.
     * OQ-A: эталон 1/3" 4.8x3.6 (реальный 1/2" 6.4x4.8 — метаданные). */
    {
        MT_CAM_PROFILE_P4_TOOTHLESS2_43,
        "P4", "4:3 STRETCH", "foxeer_toothless2_wide",
        "Foxeer Micro Toothless 2 (HS1246), 4:3 WIDE STRETCH",
        "https://www.foxeer.com/foxeer-micro-toothless-2-fov-switchable-fpv-starlight-camera-1-2-sensor-super-hdr-g-281",
        "1/2\"", 6.4f, 4.8f, 1200, "M12", 1.7f,
        145.0f, 0.0f, 180.0f,
        "4:3 WIDE H145 D180; 16:9 H145 D165 official",
        "estimate: wide 1.7mm 1/2\"",
        MT_LENS_EQUIDISTANT, 145.0f, 4.8f, 3.6f, 1.0f,
        -0.16f, 0.05f, 0.0f, 0.0f, MT_ASPECT_STRETCH
    },
    /* P4 (16:9): эталон 1/3" 4.8x3.6, CROP, паспорт 16:9 H145 D165. */
    {
        MT_CAM_PROFILE_P4_TOOTHLESS2_169,
        "P4", "16:9 CROP", "foxeer_toothless2_wide_169",
        "Foxeer Micro Toothless 2 (HS1246), 16:9 CROP",
        "https://www.foxeer.com/foxeer-micro-toothless-2-fov-switchable-fpv-starlight-camera-1-2-sensor-super-hdr-g-281",
        "1/2\"", 6.4f, 4.8f, 1200, "M12", 1.7f,
        145.0f, 0.0f, 165.0f,
        "16:9 H145 D165 official",
        "estimate: wide 1.7mm 1/2\"",
        MT_LENS_EQUIDISTANT, 145.0f, 4.8f, 3.6f, 1.0f,
        -0.16f, 0.05f, 0.0f, 0.0f, MT_ASPECT_CROP
    },
    /* P5: Caddx Ant (Nano/Micro), 1/3" 1.8 mm, FOV 165 (D), профиль HFOV 150. */
    {
        MT_CAM_PROFILE_P5_ANT,
        "P5", "4:3 STRETCH", "caddx_ant",
        "Caddx Ant (Nano/Micro), 1/3\" 1.8 mm",
        "https://mydrone.ru/caddx-ant",
        "1/3\"", 4.8f, 3.6f, 1200, "M8", 1.8f,
        0.0f, 0.0f, 165.0f,
        "FOV 165 (catalog); HFOV 150 estimate (1.8mm class)",
        "estimate: fisheye/wide 1.8mm",
        MT_LENS_EQUIDISTANT, 150.0f, 4.8f, 3.6f, 1.0f,
        -0.20f, 0.07f, 0.0f, 0.0f, MT_ASPECT_STRETCH
    }
};

int mt_cam_profile_count(void) {
    return (int)MT_CAM_PROFILE_COUNT;
}

const mt_cam_profile_info* mt_cam_profile_get_info(mt_cam_profile_id id) {
    int idx = (int)id;
    if (idx < 0 || idx >= (int)MT_CAM_PROFILE_COUNT) return NULL;
    return &K_PROFILES[idx];
}

static mt_status profile_fill(mt_cam_profile_id id, mt_lens_desc* out, int undistort) {
    int idx = (int)id;
    if (idx < 0 || idx >= (int)MT_CAM_PROFILE_COUNT || out == NULL) {
        return MT_ERR_INVALID;
    }
    const mt_cam_profile_info* p = &K_PROFILES[idx];
    mt_lens_desc d;
    d.model = p->model;
    d.hfov_deg = p->hfov_deg;
    d.sensor_w_mm = p->sensor_w_mm;
    d.sensor_h_mm = p->sensor_h_mm;
    d.zoom = p->zoom;
    d.k1 = undistort ? 0.0f : p->k1;
    d.k2 = undistort ? 0.0f : p->k2;
    d.p1 = undistort ? 0.0f : p->p1;
    d.p2 = undistort ? 0.0f : p->p2;
    d.aspect_mode = p->aspect_mode;
    d.focal_mm = 0.0f;
    d.half_w_mm = 0.0f;
    d.half_h_mm = 0.0f;
    d.half_diag_mm = 0.0f;
    d.hfov_eff_deg = 0.0f;
    d.vfov_eff_deg = 0.0f;
    d.dfov_eff_deg = 0.0f;
    d.crop_factor = 0.0f;
    d.equiv35_mm = 0.0f;
    d.ndc_per_mm_x = 0.0f;
    d.ndc_per_mm_y = 0.0f;
    d.valid = 0u;
    mt_status st = mt_lens_solve(&d, NULL, 0);
    *out = d;
    return st;
}

mt_status mt_cam_profile_fill(mt_cam_profile_id id, mt_lens_desc* out) {
    return profile_fill(id, out, 0);
}

mt_status mt_cam_profile_fill_undistorted(mt_cam_profile_id id, mt_lens_desc* out) {
    return profile_fill(id, out, 1);
}

