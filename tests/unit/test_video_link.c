/* test_video_link.c — unit-тесты радиотракта/VTX (T-082).
 * Покрывают: video_link в пресетах и загрузчик mt_preset, дом пилота = спавн
 * уровня (.mtlvl SPWN и cp_desc), FSPL/range_scale/мощность VTX, поляризацию,
 * multipath, окклюзию/Френель по реальному .mtlvl, analog-параметры на разных
 * SNR, AGC/freeze, детерминизм и неизменность физики.
 */
#include "video_link.h"

#include "mt_api/camera.h"
#include "mt_api/core_math.h"
#include "mt_api/core_physics.h"
#include "mt_api/render_retro.h"
#include "mt_preset.h"

#include <stdio.h>
#include <stdlib.h>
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

#define CHECK_NEAR(a, b, eps, msg)                                              \
    do {                                                                        \
        checks++;                                                               \
        double _a = (double)(a), _b = (double)(b), _e = (double)(eps);          \
        double _d = _a - _b;                                                    \
        if (_d < 0) _d = -_d;                                                   \
        if (!(_d <= _e)) {                                                      \
            printf("FAIL: %s got=%g want=%g tol=%g (%s:%d)\n", msg, _a, _b, _e, \
                   __FILE__, __LINE__);                                         \
            fails++;                                                            \
        }                                                                       \
    } while (0)

static float absf_l(float x) { return x < 0.0f ? -x : x; }
static int near_f(float a, float b, float tol) { return absf_l(a - b) <= tol; }

static char* slurp(const char* path, size_t* out_len) {
    FILE* f = fopen(path, "rb");
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return NULL; }
    long sz = ftell(f);
    if (sz < 0) { fclose(f); return NULL; }
    if (fseek(f, 0, SEEK_SET) != 0) { fclose(f); return NULL; }
    size_t n = (size_t)sz;
    char* buf = (char*)malloc(n + 1u);
    if (!buf) { fclose(f); return NULL; }
    size_t rd = fread(buf, 1u, n, f);
    fclose(f);
    if (rd != n) { free(buf); return NULL; }
    buf[n] = '\0';
    if (out_len) *out_len = n;
    return buf;
}

static mt_quat canon_q(void) {
    mt_quat q;
    q.x = 0.5f;
    q.y = 0.5f;
    q.z = -0.5f;
    q.w = 0.5f;
    return q;
}

static mt_quat axis_angle_q(mt_vec3 axis, float angle) {
    mt_quat q;
    mt_vec3 n = axis;
    (void)mt_vec3_normalize(&n);
    mt_quat_from_axis_angle(&q, n, angle);
    return q;
}

static void set_pose(cp_state* st, mt_vec3 pos, mt_quat rot) {
    memset(st, 0, sizeof(*st));
    st->pose.pos = pos;
    st->pose.rot = rot;
    st->pose.vel.x = 1.0f;
    st->pose.vel.y = 2.0f;
    st->pose.vel.z = 3.0f;
    st->pose.ang_vel.x = 0.1f;
    st->pose.ang_vel.y = 0.2f;
    st->pose.ang_vel.z = 0.3f;
}

static mt_vl_config fspl_cfg(void) {
    mt_vl_config c;
    mt_vl_config_default(&c);
    /* T-096: физические тесты явно отключают вариант C (постоянный SNR). */
    c.snr_fixed = 0;
    c.link.range_scale = 1.0f;
    c.link.multipath_gain = 0.0f;
    c.link.pol_loss_linear_db = 0.0f;
    c.link.fresnel_samples = 0;
    return c;
}

static int frame_finite(const mt_vl_frame* f) {
    int ok = 1;
    ok &= mt_is_finite(f->link.distance_m) && mt_is_finite(f->link.rx_power_dbm) &&
          mt_is_finite(f->link.noise_dbm) && mt_is_finite(f->link.snr_db) &&
          mt_is_finite(f->link.obstruction) && mt_is_finite(f->link.fresnel_clearance) &&
          mt_is_finite(f->link.pol_cos) && mt_is_finite(f->link.pol_loss_db) &&
          mt_is_finite(f->link.fade_db);
    ok &= mt_is_finite(f->analog.noise) && mt_is_finite(f->analog.snow) &&
          mt_is_finite(f->analog.chroma_bleed) && mt_is_finite(f->analog.ringing) &&
          mt_is_finite(f->analog.ghost) && mt_is_finite(f->analog.sync_jitter) &&
          mt_is_finite(f->analog.tear) && mt_is_finite(f->analog.roll_lines_s) &&
          mt_is_finite(f->analog.saturation) && mt_is_finite(f->analog.vignette) &&
          mt_is_finite(f->analog.agc_gain) && mt_is_finite(f->analog.interlace) &&
          mt_is_finite(f->analog.noise_seed) && mt_is_finite(f->dt_s);
    return ok;
}

/* ---------------------------------------------------------- presets */

static void test_presets(const char* p3, const char* p5, const char* p7) {
    const char* paths[3] = { p3, p5, p7 };
    const double want_dbm[3] = { 23.0, 27.0, 30.0 };
    for (int i = 0; i < 3; ++i) {
        mt_preset_video_link vl;
        char err[256];
        err[0] = '\0';
        mt_status st = mt_preset_load_video_link_file(paths[i], &vl, err, sizeof(err));
        if (st != MT_OK) printf("video_link load %s: %s\n", paths[i], err);
        CHECK(st == MT_OK, "preset video_link load_file OK");
        CHECK_NEAR(vl.freq_mhz, 5800.0, 1e-3, "preset freq 5800");
        CHECK_NEAR(vl.tx_power_dbm, want_dbm[i], 0.01, "preset tx power class");
        CHECK_NEAR(vl.tx_gain_dbi, 2.0, 1e-4, "preset tx gain");
        CHECK_NEAR(vl.rx_gain_dbi, 2.0, 1e-4, "preset rx gain");
        CHECK_NEAR(vl.cable_loss_db, 0.5, 1e-4, "preset cable loss");
        CHECK_NEAR(vl.rx_noise_figure_db, 4.0, 1e-4, "preset NF");
        CHECK_NEAR(vl.rx_bandwidth_mhz, 8.0, 1e-4, "preset bw");
        CHECK_NEAR(vl.snr_usable_db, 6.0, 1e-4, "preset usable");
        CHECK_NEAR(vl.pol_loss_linear_db, 3.0, 1e-4, "preset pol loss");
        CHECK_NEAR(vl.multipath_gain, 0.35, 1e-4, "preset multipath");
        CHECK_NEAR(vl.range_scale, 0.35, 1e-4, "preset range_scale");
        CHECK(vl.fresnel_samples == 4, "preset fresnel=4");

        cp_desc cp;
        err[0] = '\0';
        st = mt_preset_load_file(paths[i], &cp, err, sizeof(err));
        if (st != MT_OK) printf("preset load %s: %s\n", paths[i], err);
        CHECK(st == MT_OK, "full preset load_file still OK with video_link");

        size_t len = 0;
        char* text = slurp(paths[i], &len);
        CHECK(text != NULL, "preset text readable");
        if (text) {
            mt_preset_video_link vl2;
            st = mt_preset_load_video_link_text(text, len, &vl2, err, sizeof(err));
            CHECK(st == MT_OK, "video_link load_text OK");
            CHECK(memcmp(&vl, &vl2, sizeof(vl)) == 0, "video_link file==text");
            free(text);
        }
    }
    mt_preset_video_link def;
    mt_preset_video_link_default(&def);
    CHECK_NEAR(def.tx_power_dbm, 27.0, 1e-4, "preset default 27 dBm");
    mt_preset_video_link legacy;
    char err[256];
    const char* legacy_json = "{\"format_version\":2}";
    CHECK(mt_preset_load_video_link_text(legacy_json, strlen(legacy_json), &legacy, err,
                                         sizeof(err)) == MT_OK,
          "legacy preset without video_link -> defaults OK");
    CHECK(memcmp(&legacy, &def, sizeof(def)) == 0, "legacy equals defaults");

    const char* bad_missing = "{\"video_link\":{\"freq_mhz\":5800.0}}";
    CHECK(mt_preset_load_video_link_text(bad_missing, strlen(bad_missing), &legacy, err,
                                         sizeof(err)) == MT_ERR_INVALID && err[0] != '\0',
          "video_link missing field rejected");
    const char* bad_range =
        "{\"video_link\":{\"freq_mhz\":0.0,\"tx_power_dbm\":27.0,\"tx_gain_dbi\":2.0,"
        "\"rx_gain_dbi\":2.0,\"cable_loss_db\":0.5,\"rx_noise_figure_db\":4.0,"
        "\"rx_bandwidth_mhz\":8.0,\"snr_usable_db\":6.0,\"pol_loss_linear_db\":3.0,"
        "\"multipath_gain\":0.35,\"range_scale\":0.35,\"fresnel_samples\":4}}";
    CHECK(mt_preset_load_video_link_text(bad_range, strlen(bad_range), &legacy, err,
                                         sizeof(err)) == MT_ERR_INVALID &&
              strstr(err, "out of range") != NULL,
          "video_link range rejected");
    const char* bad_unknown =
        "{\"video_link\":{\"freq_mhz\":5800.0,\"tx_power_dbm\":27.0,\"tx_gain_dbi\":2.0,"
        "\"rx_gain_dbi\":2.0,\"cable_loss_db\":0.5,\"rx_noise_figure_db\":4.0,"
        "\"rx_bandwidth_mhz\":8.0,\"snr_usable_db\":6.0,\"pol_loss_linear_db\":3.0,"
        "\"multipath_gain\":0.35,\"range_scale\":0.35,\"fresnel_samples\":4,"
        "\"bogus\":1}}";
    CHECK(mt_preset_load_video_link_text(bad_unknown, strlen(bad_unknown), &legacy, err,
                                         sizeof(err)) == MT_ERR_INVALID &&
              strstr(err, "unknown field") != NULL,
          "video_link unknown field rejected");
    const char* bad_type =
        "{\"video_link\":{\"freq_mhz\":\"5800\"}}";
    CHECK(mt_preset_load_video_link_text(bad_type, strlen(bad_type), &legacy, err,
                                         sizeof(err)) == MT_ERR_INVALID,
          "video_link wrong type rejected");
    CHECK(mt_preset_load_video_link_text("{bad", 4u, &legacy, err, sizeof(err)) ==
              MT_ERR_INVALID,
          "video_link bad JSON rejected");
    CHECK(mt_preset_load_video_link_text(NULL, 0u, &legacy, err, sizeof(err)) ==
              MT_ERR_INVALID,
          "video_link NULL JSON rejected");
}

/* ---------------------------------------------------------- home (OQ-1) */

static void test_home(const char* race_path, const char* bando_path) {
    mt_vl_home def;
    mt_vl_home_default(&def);
    CHECK(def.source == MT_VL_HOME_SRC_NONE, "home default source");
    CHECK(def.rot.w == 0.5f && def.rot.x == 0.5f, "home default canon");
    mt_vec3 p = { 1.0f, 2.0f, 3.0f };
    CHECK(mt_vl_home_set_pose(&def, p, NULL) == 1, "home set_pose null rot");
    CHECK(def.source == MT_VL_HOME_SRC_POSE && def.pos.y == 2.0f, "home set_pose copied");
    mt_quat q = axis_angle_q((mt_vec3){ 0.0f, 1.0f, 2.0f }, 0.7f);
    q.x *= 2.0f;
    q.y *= 2.0f;
    q.z *= 2.0f;
    q.w *= 2.0f;
    CHECK(mt_vl_home_set_pose(&def, p, &q) == 1, "home set_pose normalizes");
    float qn = mt_sqrt(def.rot.x * def.rot.x + def.rot.y * def.rot.y +
                       def.rot.z * def.rot.z + def.rot.w * def.rot.w);
    CHECK_NEAR(qn, 1.0, 1e-5, "home set_pose unit quat");
    p.x = mt_bits_f32(0x7FC00000u);
    CHECK(mt_vl_home_set_pose(&def, p, NULL) == 0, "home set_pose NaN rejected");

    cp_desc cp;
    memset(&cp, 0, sizeof(cp));
    cp.spawn_pos.x = 4.0f;
    cp.spawn_pos.y = 1.5f;
    cp.spawn_pos.z = -2.0f;
    mt_vl_home h;
    CHECK(mt_vl_home_from_cp_desc(&cp, &h) == MT_OK, "home from cp_desc OK");
    CHECK(h.pos.x == 4.0f && h.pos.y == 1.5f && h.pos.z == -2.0f, "home cp_desc pos");
    CHECK(h.rot.x == 0.5f && h.rot.y == 0.5f && h.rot.z == -0.5f && h.rot.w == 0.5f,
          "home cp_desc zero rot -> canon");
    CHECK(h.source == MT_VL_HOME_SRC_CP_DESC, "home cp_desc source");
    cp.spawn_rot = axis_angle_q((mt_vec3){ 0.0f, 1.0f, 0.0f }, 0.6f);
    CHECK(mt_vl_home_from_cp_desc(&cp, &h) == MT_OK, "home cp_desc rot OK");
    CHECK(near_f(mt_sqrt(h.rot.x * h.rot.x + h.rot.y * h.rot.y +
                         h.rot.z * h.rot.z + h.rot.w * h.rot.w),
                 1.0f, 1e-5f),
          "home cp_desc rot normalized");
    cp.spawn_pos.y = mt_bits_f32(0x7FC00000u);
    CHECK(mt_vl_home_from_cp_desc(&cp, &h) == MT_ERR_CONFIG, "home cp_desc NaN -> CONFIG");
    CHECK(mt_vl_home_from_cp_desc(NULL, &h) == MT_ERR_INVALID, "home cp_desc NULL");

    size_t len = 0;
    char* data = slurp(race_path, &len);
    CHECK(data != NULL, "race_ring.mtlvl readable");
    if (data) {
        CHECK(mt_vl_home_from_mtlvl(data, len, MT_VL_SPAWN_ANY, &h) == MT_OK,
              "home mtlvl race_ring ANY OK");
        CHECK_NEAR(h.pos.x, 10.331, 1e-3, "race_ring home x");
        CHECK_NEAR(h.pos.y, 1.2, 1e-3, "race_ring home y (freestyle)");
        CHECK_NEAR(h.pos.z, 54.105, 1e-3, "race_ring home z");
        CHECK(h.kind == MT_VL_SPAWN_FREESTYLE, "race_ring home kind freestyle");
        CHECK(h.source == MT_VL_HOME_SRC_MTLVL, "race_ring home source mtlvl");
        mt_vec3 zaxis = { 0.0f, 0.0f, 1.0f };
        mt_vec3 wz;
        mt_quat_rotate_vec3(&wz, h.rot, zaxis);
        CHECK(absf_l(wz.x) < 0.01f && absf_l(wz.z) < 0.01f &&
                  near_f(absf_l(wz.y), 1.0f, 0.01f),
              "mtlvl spawn yaw keeps antenna axis vertical");
        CHECK(mt_vl_home_from_mtlvl(data, len, MT_VL_SPAWN_RESPAWN, &h) == MT_OK,
              "home mtlvl prefer respawn OK");
        CHECK_NEAR(h.pos.y, 2.5, 1e-3, "race_ring respawn y");
        CHECK(h.kind == MT_VL_SPAWN_RESPAWN, "race_ring respawn kind");
        CHECK(mt_vl_home_from_mtlvl(data, len, MT_VL_SPAWN_RACE, &h) == MT_ERR_INVALID,
              "race_ring has no race spawn -> INVALID");
        CHECK(mt_vl_home_from_mtlvl(data, len, 7u, &h) == MT_ERR_INVALID,
              "mtlvl invalid prefer_kind -> INVALID");
        char bad[160];
        memset(bad, 0, sizeof(bad));
        CHECK(mt_vl_home_from_mtlvl(bad, sizeof(bad), MT_VL_SPAWN_ANY, &h) ==
                  MT_ERR_INVALID,
              "mtlvl bad magic -> INVALID");
        CHECK(mt_vl_home_from_mtlvl(data, 100u, MT_VL_SPAWN_ANY, &h) == MT_ERR_INVALID,
              "mtlvl short buffer -> INVALID");
        CHECK(mt_vl_home_from_mtlvl(NULL, len, MT_VL_SPAWN_ANY, &h) == MT_ERR_INVALID,
              "mtlvl NULL -> INVALID");
        free(data);
    }
    size_t blen = 0;
    char* bdata = slurp(bando_path, &blen);
    CHECK(bdata != NULL, "bando.mtlvl readable");
    if (bdata) {
        CHECK(mt_vl_home_from_mtlvl(bdata, blen, MT_VL_SPAWN_ANY, &h) == MT_OK,
              "home mtlvl bando ANY OK");
        CHECK_NEAR(h.pos.x, 14.0, 1e-3, "bando home x");
        CHECK_NEAR(h.pos.y, 1.6, 1e-3, "bando home y");
        CHECK_NEAR(h.pos.z, 34.0, 1e-3, "bando home z");
        free(bdata);
    }
}

/* ---------------------------------------------------------- link physics */

static void test_link_fspl(void) {
    mt_vl_config cfg = fspl_cfg();
    mt_vl_home home;
    mt_vl_home_set_pose(&home, (mt_vec3){ 0.0f, 0.0f, 0.0f }, NULL);
    mt_pose pose;
    memset(&pose, 0, sizeof(pose));
    pose.rot = canon_q();

    mt_video_link l100, l200, l400, l0;
    pose.pos = (mt_vec3){ 0.0f, 0.0f, -100.0f };
    uint32_t rays = 99u;
    CHECK(mt_vl_eval_link(&l100, &cfg, &home, &pose, NULL, 0.0f, &rays) == MT_OK,
          "eval 100m OK");
    CHECK(rays == 0u, "no level -> 0 rays");
    CHECK_NEAR(l100.distance_m, 100.0, 1e-3, "distance 100");
    CHECK_NEAR(l100.rx_power_dbm, -57.2086, 0.2, "Pr 500mW 100m golden");
    CHECK_NEAR(l100.snr_db, 43.7605, 0.2, "SNR 500mW 100m golden");
    CHECK((l100.flags & MT_LINKF_LOS) != 0u, "LOS clear");
    CHECK((l100.flags & MT_LINKF_OVER_RANGE) == 0u, "not over range 100m");

    pose.pos = (mt_vec3){ 0.0f, 0.0f, -200.0f };
    CHECK(mt_vl_eval_link(&l200, &cfg, &home, &pose, NULL, 0.0f, NULL) == MT_OK,
          "eval 200m OK");
    pose.pos = (mt_vec3){ 0.0f, 0.0f, -400.0f };
    CHECK(mt_vl_eval_link(&l400, &cfg, &home, &pose, NULL, 0.0f, NULL) == MT_OK,
          "eval 400m OK");
    CHECK(l200.snr_db < l100.snr_db && l400.snr_db < l200.snr_db,
          "SNR decreases with distance");
    CHECK_NEAR(l100.snr_db - l200.snr_db, 6.0206, 0.05, "FSPL 100->200 +6.02 dB");
    CHECK_NEAR(l200.snr_db - l400.snr_db, 6.0206, 0.05, "FSPL 200->400 +6.02 dB");

    pose.pos = (mt_vec3){ 0.0f, 0.0f, 0.0f };
    CHECK(mt_vl_eval_link(&l0, &cfg, &home, &pose, NULL, 0.0f, NULL) == MT_OK,
          "eval distance=0 OK");
    CHECK(l0.distance_m == 0.0f, "distance=0");
    CHECK(mt_is_finite(l0.snr_db) && l0.snr_db > l100.snr_db + 60.0f,
          "distance=0 -> max finite SNR");

    mt_vl_config rcfg = cfg;
    rcfg.link.range_scale = 0.35f;
    pose.pos = (mt_vec3){ 0.0f, 0.0f, -100.0f };
    mt_video_link lr;
    CHECK(mt_vl_eval_link(&lr, &rcfg, &home, &pose, NULL, 0.0f, NULL) == MT_OK,
          "eval range_scale 0.35 OK");
    CHECK_NEAR(l100.snr_db - lr.snr_db, 9.1195, 0.05,
               "range_scale 0.35 shortens link ~9.12 dB");

    /* Мощность VTX: 25 мВт (14 dBm), 500 (27), 1000 (30). */
    mt_vl_config pcfg = cfg;
    pcfg.link.tx_power_dbm = 14.0f;
    mt_video_link l25;
    CHECK(mt_vl_eval_link(&l25, &pcfg, &home, &pose, NULL, 0.0f, NULL) == MT_OK,
          "eval 25mW OK");
    CHECK_NEAR(l100.snr_db - l25.snr_db, 13.0, 0.02, "SNR 25->500mW +13 dB");
    pcfg.link.tx_power_dbm = 30.0f;
    mt_video_link l1000;
    CHECK(mt_vl_eval_link(&l1000, &pcfg, &home, &pose, NULL, 0.0f, NULL) == MT_OK,
          "eval 1000mW OK");
    CHECK_NEAR(l1000.snr_db - l100.snr_db, 3.0, 0.02, "SNR 500->1000mW +3 dB");
}

static void test_preset_power_delta(const char* p3, const char* p5, const char* p7) {
    const char* paths[3] = { p3, p5, p7 };
    mt_vl_config cfgs[3];
    for (int i = 0; i < 3; ++i) {
        mt_preset_video_link vl;
        char err[256];
        CHECK(mt_preset_load_video_link_file(paths[i], &vl, err, sizeof(err)) == MT_OK,
              "load preset vl for power delta");
        cfgs[i] = fspl_cfg();
        mt_vl_config_apply_preset(&cfgs[i], &vl);
        cfgs[i].link.range_scale = 1.0f;
        cfgs[i].link.multipath_gain = 0.0f;
        cfgs[i].link.pol_loss_linear_db = 0.0f;
        cfgs[i].link.fresnel_samples = 0;
    }
    mt_vl_home home;
    mt_vl_home_set_pose(&home, (mt_vec3){ 0.0f, 0.0f, 0.0f }, NULL);
    mt_pose pose;
    memset(&pose, 0, sizeof(pose));
    pose.pos = (mt_vec3){ 0.0f, 0.0f, -100.0f };
    pose.rot = canon_q();
    mt_video_link l[3];
    for (int i = 0; i < 3; ++i) {
        CHECK(mt_vl_eval_link(&l[i], &cfgs[i], &home, &pose, NULL, 0.0f, NULL) == MT_OK,
              "eval preset power");
    }
    CHECK_NEAR(l[1].snr_db - l[0].snr_db, 4.0, 0.02, "preset 3->5in +4 dB");
    CHECK_NEAR(l[2].snr_db - l[1].snr_db, 3.0, 0.02, "preset 5->7in +3 dB");
}

static void test_polarization(const char* p5) {
    (void)p5;
    mt_vl_config cfg = fspl_cfg();
    cfg.link.pol_loss_linear_db = 3.0f;
    mt_vl_home home;
    mt_vl_home_set_pose(&home, (mt_vec3){ 0.0f, 0.0f, 0.0f }, NULL);
    mt_pose pose;
    memset(&pose, 0, sizeof(pose));
    pose.pos = (mt_vec3){ 0.0f, 0.0f, -100.0f };
    pose.rot = canon_q();
    mt_video_link base;
    CHECK(mt_vl_eval_link(&base, &cfg, &home, &pose, NULL, 0.0f, NULL) == MT_OK,
          "eval pol base OK");
    CHECK_NEAR(base.pol_cos, 1.0, 1e-4, "pol aligned cos=1");

    mt_quat qx = axis_angle_q((mt_vec3){ 1.0f, 0.0f, 0.0f }, 1.57079633f);
    mt_quat qdrone;
    mt_quat_mul(&qdrone, qx, canon_q());
    pose.rot = qdrone;
    mt_video_link l90;
    CHECK(mt_vl_eval_link(&l90, &cfg, &home, &pose, NULL, 0.0f, NULL) == MT_OK,
          "eval pol 90 OK");
    CHECK_NEAR(l90.pol_cos, 0.0, 0.02, "pol 90 cos ~0");
    CHECK((l90.flags & MT_LINKF_POL_MISMATCH) != 0u, "pol mismatch flag");
    CHECK_NEAR(base.snr_db - l90.snr_db, 29.0206, 0.25, "pol 90 SNR drop ~29 dB");
}

static void test_multipath(void) {
    mt_vl_config cfg;
    mt_vl_config_default(&cfg);
    cfg.snr_fixed = 0; /* T-096: физика multipath проверяется без варианта C */
    cfg.link.range_scale = 1.0f;
    cfg.link.multipath_gain = 1.0f;
    cfg.link.fresnel_samples = 0;
    mt_vl_home home;
    mt_vl_home_set_pose(&home, (mt_vec3){ 0.0f, 1.3f, 0.0f }, NULL);
    mt_pose pose;
    memset(&pose, 0, sizeof(pose));
    pose.pos = (mt_vec3){ 0.0f, 10.0f, -1000.0f };
    pose.rot = canon_q();

    mt_vl_config c0 = cfg;
    c0.link.multipath_gain = 0.0f;
    mt_video_link l_nomp;
    CHECK(mt_vl_eval_link(&l_nomp, &c0, &home, &pose, NULL, 0.0f, NULL) == MT_OK,
          "eval no multipath OK");
    mt_video_link l0, l2;
    CHECK(mt_vl_eval_link(&l0, &cfg, &home, &pose, NULL, 0.0f, NULL) == MT_OK,
          "eval multipath t=0 OK");
    CHECK(l0.fade_db <= -8.5f && l0.fade_db >= -9.0001f, "multipath fade ~ -9 dB");
    CHECK((l0.flags & MT_LINKF_MULTIPATH) != 0u, "multipath flag");
    CHECK(l0.snr_db < l_nomp.snr_db, "multipath reduces SNR");
    CHECK(mt_vl_eval_link(&l2, &cfg, &home, &pose, NULL, 1.57079633f, NULL) == MT_OK,
          "eval multipath t=pi/2 OK");
    /* T-095 / HR-002-2d: no time-driven oscillation while hovering. */
    CHECK(l2.fade_db == l0.fade_db && l2.snr_db == l0.snr_db,
          "multipath fade/SNR time-independent (no periodic blur)");
    mt_pose pose_hi = pose;
    pose_hi.pos.y = 20.0f;
    mt_video_link l3;
    CHECK(mt_vl_eval_link(&l3, &cfg, &home, &pose_hi, NULL, 0.0f, NULL) == MT_OK,
          "eval multipath height change OK");
    CHECK(l3.fade_db > l0.fade_db + 5.0f,
          "multipath phase follows real geometry (height)");
    {
        mt_vl_state stg;
        mt_vl_state_init(&stg);
        cp_state cs_hi;
        set_pose(&cs_hi, pose_hi.pos, pose_hi.rot);
        mt_vl_frame fhi;
        CHECK(mt_vl_update(&stg, &cfg, &home, &cs_hi, NULL, 0.0f, 1.0f / 60.0f, &fhi) == MT_OK,
              "update multipath height change OK");
        CHECK(fhi.analog.ghost >= 0.0f && fhi.analog.ghost <= 1.0f &&
                  fhi.analog.ghost_offset_px >= 2.0f && fhi.analog.ghost_offset_px <= 24.0f,
              "ghost bounded after geometry change");
    }

    mt_vl_state st;
    mt_vl_state_init(&st);
    cp_state cs;
    set_pose(&cs, pose.pos, pose.rot);
    mt_vl_frame f0;
    CHECK(mt_vl_update(&st, &cfg, &home, &cs, NULL, 0.0f, 1.0f / 60.0f, &f0) == MT_OK,
          "update multipath t=0 OK");
    CHECK(f0.analog.ghost > 0.2f, "multipath ghost in analog params");
    CHECK(f0.link.fade_db <= -8.5f, "update carries fade diagnostic");
    CHECK_NEAR(f0.analog.ghost_offset_px, 0.25 * 13.85, 1e-3,
               "ghost echo offset follows 0.25 us cable delay (canon ~3.46 px)");
    mt_vl_frame f1;
    CHECK(mt_vl_update(&st, &cfg, &home, &cs, NULL, 100.0f, 1.0f / 60.0f, &f1) == MT_OK,
          "update multipath t=100 OK");
    CHECK(f1.analog.ghost == f0.analog.ghost && f1.link.fade_db == f0.link.fade_db,
          "ghost/fade constant while hovering (no periodic blur)");
    mt_vl_state st_h;
    mt_vl_state_init(&st_h);
    cp_state cs_h;
    set_pose(&cs_h, pose_hi.pos, pose_hi.rot);
    mt_vl_frame fh;
    CHECK(mt_vl_update(&st_h, &cfg, &home, &cs_h, NULL, 0.0f, 1.0f / 60.0f, &fh) == MT_OK,
          "update multipath moved pose OK");
    CHECK(fh.analog.ghost != f0.analog.ghost || fh.link.fade_db != f0.link.fade_db,
          "ghost/fade react to real movement (height change)");
}

static void test_occlusion(const char* race_path) {
    size_t len = 0;
    char* data = slurp(race_path, &len);
    CHECK(data != NULL, "race_ring.mtlvl readable for occlusion");
    if (!data) return;
    rr_level_gpu* lvl = NULL;
    mt_status lst = rr_level_load(data, len, &lvl);
    CHECK(lst == MT_OK && lvl != NULL, "rr_level_load race_ring OK");
    if (!lvl) { free(data); return; }
    mt_vl_home home;
    CHECK(mt_vl_home_from_mtlvl(data, len, MT_VL_SPAWN_ANY, &home) == MT_OK,
          "home from race_ring mtlvl");
    free(data);

    mt_vl_config cfg = fspl_cfg();
    cfg.link.fresnel_samples = 4;
    cfg.link.tx_power_dbm = 27.0f;

    /* За домом/складом: симметричная точка через центр (0,0), склад 12x6x8 м. */
    mt_pose blocked;
    memset(&blocked, 0, sizeof(blocked));
    blocked.pos.x = -home.pos.x;
    blocked.pos.y = home.pos.y;
    blocked.pos.z = -home.pos.z;
    blocked.rot = canon_q();
    uint32_t rays_block = 0;
    mt_video_link lb;
    CHECK(mt_vl_eval_link(&lb, &cfg, &home, &blocked, lvl, 0.0f, &rays_block) == MT_OK,
          "eval blocked OK");
    CHECK(rays_block == 5u, "blocked rays = 1+4");
    CHECK(lb.obstruction >= 0.9f, "blocked central obstruction ~1");
    CHECK((lb.flags & MT_LINKF_LOS) == 0u, "blocked LOS cleared");
    CHECK((lb.flags & MT_LINKF_FRESNEL_BLOCKED) != 0u, "blocked fresnel flag");
    mt_video_link lb_nolevel;
    CHECK(mt_vl_eval_link(&lb_nolevel, &cfg, &home, &blocked, NULL, 0.0f, NULL) == MT_OK,
          "eval blocked no level OK");
    CHECK(lb_nolevel.snr_db - lb.snr_db >= 30.0f,
          "obstruction drops SNR >= 30 dB");

    /* Чистая точка над спавном: вертикальный луч вверх, без перекрытия. */
    mt_pose clear;
    memset(&clear, 0, sizeof(clear));
    clear.pos = home.pos;
    clear.pos.y += 9.0f;
    clear.rot = canon_q();
    uint32_t rays_clear = 0;
    mt_video_link lc;
    CHECK(mt_vl_eval_link(&lc, &cfg, &home, &clear, lvl, 0.0f, &rays_clear) == MT_OK,
          "eval clear OK");
    CHECK(rays_clear == 5u, "clear rays = 1+4");
    CHECK(lc.obstruction <= 0.001f, "clear central obstruction 0");
    CHECK((lc.flags & MT_LINKF_LOS) != 0u, "clear LOS set");
    mt_video_link lc_nolevel;
    CHECK(mt_vl_eval_link(&lc_nolevel, &cfg, &home, &clear, NULL, 0.0f, NULL) == MT_OK,
          "eval clear no level OK");
    CHECK(absf_l(lc_nolevel.snr_db - lc.snr_db) < 1.5f, "clear SNR close to free space");

    rr_level_free(lvl);
}

/* ---------------------------------------------------------- analog/state */

static mt_status update_at_tx(mt_vl_state* st, float tx_dbm, float dist_m, float dt,
                              mt_vl_frame* out) {
    mt_vl_config cfg = fspl_cfg();
    cfg.link.tx_power_dbm = tx_dbm;
    mt_vl_home home;
    mt_vl_home_set_pose(&home, (mt_vec3){ 0.0f, 0.0f, 0.0f }, NULL);
    cp_state cs;
    set_pose(&cs, (mt_vec3){ 0.0f, 0.0f, -dist_m }, canon_q());
    return mt_vl_update(st, &cfg, &home, &cs, NULL, 0.0f, dt, out);
}

static void test_analog_levels(void) {
    mt_vl_state st;
    mt_vl_frame fhi, fmid, flow, fzero;
    /* 100 м, 500 мВт -> 43.76 дБ (высокий); tx подбираем под 25/8/-3 дБ. */
    mt_vl_state_init(&st);
    CHECK(update_at_tx(&st, 27.0f, 100.0f, 1.0f / 60.0f, &fhi) == MT_OK,
          "analog high SNR update OK");
    CHECK(fhi.link.snr_db > 38.0f, "high SNR > 38");
    CHECK(fhi.analog.noise == 0.0f && fhi.analog.snow == 0.0f &&
              fhi.analog.chroma_bleed == 0.0f && fhi.analog.saturation == 1.0f,
          "high SNR -> clean analog");
    CHECK(frame_finite(&fhi), "high frame finite");

    mt_vl_state_init(&st);
    CHECK(update_at_tx(&st, 8.24f, 100.0f, 1.0f / 60.0f, &fmid) == MT_OK,
          "analog medium SNR update OK");
    CHECK(fmid.link.snr_db > 22.0f && fmid.link.snr_db < 30.0f,
          "medium SNR 22..30");
    CHECK(fmid.analog.noise > 0.0f && fmid.analog.snow == 0.0f,
          "medium SNR -> grain no snow");
    CHECK(fmid.analog.chroma_bleed > 0.05f && fmid.analog.chroma_bleed < 1.0f,
          "medium SNR chroma bleed");

    mt_vl_state_init(&st);
    CHECK(update_at_tx(&st, -9.0f, 100.0f, 1.0f / 60.0f, &flow) == MT_OK,
          "analog low SNR update OK");
    CHECK(flow.link.snr_db > 6.0f && flow.link.snr_db < 15.0f, "low SNR 6..15");
    CHECK(flow.analog.noise > fmid.analog.noise, "noise grows as SNR drops");
    CHECK(flow.analog.snow > 0.5f, "low SNR snow > 0.5");
    CHECK(flow.analog.chroma_bleed > fmid.analog.chroma_bleed,
          "chroma bleed grows as SNR drops");
    CHECK(flow.analog.sync_jitter > 0.5f, "low SNR sync jitter");
    CHECK(flow.analog.saturation <= 0.2f, "low SNR desaturated");
    CHECK((flow.link.flags & MT_LINKF_LOS) != 0u, "low free-space LOS");
    CHECK((flow.link.flags & MT_LINKF_OVER_RANGE) == 0u, "low but usable");
    CHECK(frame_finite(&flow), "low frame finite");

    mt_vl_state_init(&st);
    CHECK(update_at_tx(&st, -25.0f, 100.0f, 1.0f / 60.0f, &fzero) == MT_OK,
          "analog very low SNR update OK");
    CHECK(fzero.link.snr_db < 0.0f, "very low SNR < 0");
    CHECK((fzero.link.flags & MT_LINKF_OVER_RANGE) != 0u, "over range flag");
    CHECK(fzero.analog.noise == 1.0f && fzero.analog.snow == 1.0f,
          "very low SNR full grain/snow");
    CHECK((fzero.analog.flags & MT_POSTF_SNOW) != 0u, "snow feature flag");
    CHECK((fzero.analog.flags & MT_POSTF_NOISE) != 0u, "noise feature flag");
    CHECK(frame_finite(&fzero), "very low frame finite");

    /* Маска фич. */
    mt_vl_config mcfg = fspl_cfg();
    mcfg.link.tx_power_dbm = -9.0f;
    mcfg.feature_mask = (uint32_t)MT_POSTF_NOISE | (uint32_t)MT_POSTF_SNOW;
    mt_vl_home home;
    mt_vl_home_set_pose(&home, (mt_vec3){ 0.0f, 0.0f, 0.0f }, NULL);
    cp_state cs;
    set_pose(&cs, (mt_vec3){ 0.0f, 0.0f, -100.0f }, canon_q());
    mt_vl_state_init(&st);
    mt_vl_frame fm;
    CHECK(mt_vl_update(&st, &mcfg, &home, &cs, NULL, 0.0f, 1.0f / 60.0f, &fm) == MT_OK,
          "feature mask update OK");
    CHECK((fm.analog.flags & ~mcfg.feature_mask) == 0u, "feature mask applied");
    CHECK((fm.analog.flags & (uint32_t)MT_POSTF_SNOW) != 0u, "mask keeps snow");
}

static void test_agc_freeze(void) {
    mt_vl_state st;
    mt_vl_frame f0, f1, f2;
    mt_vl_state_init(&st);
    CHECK(update_at_tx(&st, -20.0f, 100.0f, 0.25f, &f0) == MT_OK, "AGC frame0 OK");
    CHECK(f0.analog.agc_gain > 1.0f && f0.analog.agc_gain < 1.4f, "AGC starts rising");
    CHECK_NEAR(f0.analog.agc_gain, 1.0 + 0.4 * (1.0 - mt_exp(-1.0)), 0.01,
               "AGC attack 0.25 s");
    CHECK_NEAR(st.agc_state, f0.analog.agc_gain, 1e-6, "AGC state persists");
    CHECK(update_at_tx(&st, -20.0f, 100.0f, 0.25f, &f1) == MT_OK, "AGC frame1 OK");
    CHECK(f1.analog.agc_gain > f0.analog.agc_gain, "AGC continues rising");
    CHECK(update_at_tx(&st, 27.0f, 100.0f, 1.20f, &f2) == MT_OK, "AGC release OK");
    CHECK(f2.analog.agc_gain < f1.analog.agc_gain && f2.analog.agc_gain >= 0.70f &&
              f2.analog.agc_gain <= 1.40f,
          "AGC release toward 1.0");

    /* Freeze: SNR ~16 дБ -> freeze активен, freeze_state ограничен max_freeze_s. */
    mt_vl_state_init(&st);
    mt_vl_frame fr;
    CHECK(update_at_tx(&st, -0.8f, 100.0f, 0.05f, &fr) == MT_OK, "freeze frame OK");
    CHECK(fr.link.snr_db > 14.0f && fr.link.snr_db < 18.0f, "freeze SNR ~16");
    CHECK((fr.analog.flags & MT_POSTF_FREEZE) != 0u, "freeze active at low SNR");
    CHECK(st.freeze_state > 0.0f && st.freeze_state <= 0.3001f,
          "freeze_state bounded by max_freeze_s");
    for (int i = 0; i < 5; ++i)
        CHECK(update_at_tx(&st, -0.8f, 100.0f, 0.05f, &fr) == MT_OK, "freeze steps OK");
    CHECK(st.freeze_state <= 0.3001f, "freeze_state stays <= max_freeze_s");
    mt_vl_frame fr_hi;
    CHECK(update_at_tx(&st, 27.0f, 100.0f, 1.0f / 60.0f, &fr_hi) == MT_OK,
          "freeze recovery OK");
    CHECK(st.freeze_state == 0.0f, "freeze_state reset on SNR recovery");
    CHECK((fr_hi.analog.flags & MT_POSTF_FREEZE) == 0u, "freeze flag cleared");
}

static void test_determinism_and_physics(const char* p5) {
    mt_vl_config cfg;
    mt_vl_config_default(&cfg);
    mt_vl_home home;
    mt_vl_home_set_pose(&home, (mt_vec3){ 10.0f, 1.5f, 20.0f }, NULL);
    mt_vl_state sa, sb;
    mt_vl_state_init(&sa);
    mt_vl_state_init(&sb);
    int det_ok = 1;
    for (int i = 0; i < 60; ++i) {
        float ang = (float)i * 0.1f;
        float c = 0.0f;
        float s = mt_sincos(ang, &c);
        cp_state cs;
        mt_vec3 pos;
        pos.x = home.pos.x + 25.0f * c;
        pos.y = home.pos.y + 4.0f + 2.0f * s;
        pos.z = home.pos.z + 25.0f * s;
        set_pose(&cs, pos, canon_q());
        float t = (float)i / 60.0f;
        mt_vl_frame fa, fb;
        mt_status sta = mt_vl_update(&sa, &cfg, &home, &cs, NULL, t, 1.0f / 60.0f, &fa);
        mt_status stb = mt_vl_update(&sb, &cfg, &home, &cs, NULL, t, 1.0f / 60.0f, &fb);
        if (sta != stb || memcmp(&fa, &fb, sizeof(fa)) != 0) det_ok = 0;
    }
    CHECK(det_ok != 0, "video link determinism x2 sequence");
    CHECK(memcmp(&sa, &sb, sizeof(sa)) == 0, "state determinism x2");

    /* seed меняется с номером кадра при одинаковых входах. */
    mt_vl_state sc, sd;
    mt_vl_state_init(&sc);
    mt_vl_state_init(&sd);
    cp_state cs;
    set_pose(&cs, (mt_vec3){ 10.0f, 2.0f, 20.0f }, canon_q());
    mt_vl_frame fc, fd, fe;
    CHECK(mt_vl_update(&sc, &cfg, &home, &cs, NULL, 0.0f, 1.0f / 60.0f, &fc) == MT_OK,
          "seed frame0 OK");
    CHECK(mt_vl_update(&sd, &cfg, &home, &cs, NULL, 0.0f, 1.0f / 60.0f, &fd) == MT_OK,
          "seed frame0 second run OK");
    CHECK(fc.frame_index == 0u && memcmp(&fc, &fd, sizeof(fc)) == 0,
          "frame0 bitwise identical");
    CHECK(mt_vl_update(&sc, &cfg, &home, &cs, NULL, 0.0f, 1.0f / 60.0f, &fe) == MT_OK,
          "seed frame1 OK");
    CHECK(fe.frame_index == 1u && fe.analog.noise_seed != fc.analog.noise_seed,
          "noise_seed mixes frame index");

    /* Валидация/крайние случаи. */
    mt_vl_state sv;
    mt_vl_state_init(&sv);
    mt_vl_frame fv;
    CHECK(mt_vl_update(NULL, &cfg, &home, &cs, NULL, 0.0f, 0.016f, &fv) == MT_ERR_INVALID,
          "update NULL state -> INVALID");
    CHECK(mt_vl_update(&sv, NULL, &home, &cs, NULL, 0.0f, 0.016f, &fv) == MT_ERR_INVALID,
          "update NULL cfg -> INVALID");
    CHECK(mt_vl_update(&sv, &cfg, &home, NULL, NULL, 0.0f, 0.016f, &fv) == MT_ERR_INVALID,
          "update NULL state pose -> INVALID");
    mt_vl_config bad = cfg;
    bad.link.freq_mhz = mt_bits_f32(0x7FC00000u);
    bad.link.range_scale = -1.0f;
    bad.link.fresnel_samples = 99;
    mt_vl_state_init(&sv);
    mt_status stbad = mt_vl_update(&sv, &bad, &home, &cs, NULL, 0.0f, 0.016f, &fv);
    CHECK(stbad == MT_ERR_CONFIG, "invalid config -> CONFIG");
    CHECK(frame_finite(&fv), "invalid config output finite");
    bad = cfg;
    cp_state csbad;
    set_pose(&csbad, (mt_vec3){ 0.0f, 0.0f, 0.0f }, canon_q());
    csbad.pose.pos.x = mt_bits_f32(0x7FC00000u);
    mt_vl_state_init(&sv);
    stbad = mt_vl_update(&sv, &bad, &home, &csbad, NULL, 0.0f, 0.016f, &fv);
    CHECK(stbad == MT_ERR_CONFIG, "NaN pose -> CONFIG");
    CHECK(frame_finite(&fv), "NaN pose output finite");
    mt_vl_state_init(&sv);
    stbad = mt_vl_update(&sv, &cfg, &home, &cs, NULL, 0.0f, -1.0f, &fv);
    CHECK(stbad == MT_ERR_CONFIG && frame_finite(&fv), "negative dt -> CONFIG finite");
    mt_vl_state_init(&sv);
    stbad = mt_vl_update(&sv, &cfg, &home, &cs, NULL,
                         mt_bits_f32(0x7FC00000u), 0.016f, &fv);
    CHECK(stbad == MT_ERR_CONFIG && frame_finite(&fv), "NaN time -> CONFIG finite");
    mt_video_link lnull;
    uint32_t rays = 7u;
    CHECK(mt_vl_eval_link(NULL, &cfg, &home, &cs.pose, NULL, 0.0f, &rays) ==
                  MT_ERR_INVALID &&
              rays == 0u,
          "eval_link NULL out -> INVALID");
    CHECK(mt_vl_eval_link(&lnull, &cfg, &home, NULL, NULL, 0.0f, NULL) == MT_ERR_INVALID,
          "eval_link NULL pose -> INVALID");

    /* Физика/хеш не затронуты: cp_state_hash до и после update. */
    cp_desc cp;
    char err[256];
    if (mt_preset_load_file(p5, &cp, err, sizeof(err)) == MT_OK) {
        cp_world* w = cp_create(&cp, NULL);
        CHECK(w != NULL, "cp_world create for isolation test");
        if (w) {
            cp_reset(w, &cp, 1u);
            cp_esc_input in;
            memset(&in, 0, sizeof(in));
            in.dshot_valid = 0x0Fu;
            cp_state st0;
            memset(&st0, 0, sizeof(st0));
            cp_get_state(w, &st0);
            cp_step(w, &in, &st0);
            uint64_t h0 = cp_state_hash(w);
            cp_state before = st0;
            mt_vl_state vst;
            mt_vl_state_init(&vst);
            mt_vl_frame vf;
            CHECK(mt_vl_update(&vst, &cfg, &home, &st0, NULL, 0.5f, 1.0f / 60.0f, &vf) ==
                      MT_OK,
                  "update with cp_state snapshot OK");
            CHECK(memcmp(&before, &st0, sizeof(st0)) == 0,
                  "video link does not modify cp_state snapshot");
            CHECK(cp_state_hash(w) == h0, "cp_state_hash unchanged by video link");
            cp_destroy(w);
        }
    } else {
        CHECK(0, "load 5in preset for physics isolation");
    }
}

/* T-096 (HR-002-2c, Q3): вариант C — постоянный SNR + ручное изменение. */
static void test_fixed_snr_variant_c(const char *race_path, const char *bando_path) {
    mt_vl_config cfg;
    mt_vl_config_default(&cfg);
    CHECK(cfg.snr_fixed == 1, "variant C: fixed SNR enabled by default");
    CHECK_NEAR(cfg.snr_fixed_db, MT_VL_SNR_FIXED_DEFAULT_DB, 1e-4,
               "variant C: default fixed SNR 40 dB");

    mt_vl_config c2 = cfg;
    mt_vl_set_fixed_snr(&c2, 100.0f);
    CHECK(c2.snr_fixed == 1 && c2.snr_fixed_db == MT_VL_SNR_FIXED_MAX_DB, "set_fixed clamps high");
    mt_vl_set_fixed_snr(&c2, -100.0f);
    CHECK(c2.snr_fixed_db == MT_VL_SNR_FIXED_MIN_DB, "set_fixed clamps low");
    mt_vl_set_fixed_snr(&c2, mt_bits_f32(0x7FC00000u));
    CHECK(c2.snr_fixed_db == MT_VL_SNR_FIXED_DEFAULT_DB, "set_fixed NaN -> default");
    mt_vl_set_fixed_snr(&c2, 20.0f);
    mt_vl_adjust_fixed_snr(&c2, MT_VL_SNR_FIXED_STEP_DB);
    CHECK_NEAR(c2.snr_fixed_db, 21.0, 1e-5, "adjust +1 dB");
    mt_vl_adjust_fixed_snr(&c2, -MT_VL_SNR_FIXED_STEP_DB);
    CHECK_NEAR(c2.snr_fixed_db, 20.0, 1e-5, "adjust -1 dB");
    mt_vl_adjust_fixed_snr(&c2, -1000.0f);
    CHECK(c2.snr_fixed_db == MT_VL_SNR_FIXED_MIN_DB, "adjust clamps low");
    mt_vl_adjust_fixed_snr(&c2, 1000.0f);
    CHECK(c2.snr_fixed_db == MT_VL_SNR_FIXED_MAX_DB, "adjust clamps high");
    mt_vl_adjust_fixed_snr(&c2, mt_bits_f32(0x7FC00000u));
    CHECK(c2.snr_fixed_db == MT_VL_SNR_FIXED_MAX_DB, "adjust NaN delta ignored");
    c2.snr_fixed = 0;
    mt_vl_set_fixed_snr(&c2, 33.0f);
    CHECK(c2.snr_fixed == 1 && near_f(c2.snr_fixed_db, 33.0f, 1e-4f),
          "set_fixed enables variant C");

    size_t len = 0;
    char *data = slurp(race_path, &len);
    CHECK(data != NULL, "race_ring readable for fixed SNR");
    if (data) {
        rr_level_gpu *lvl = NULL;
        mt_status lst = rr_level_load(data, len, &lvl);
        CHECK(lst == MT_OK && lvl != NULL, "rr_level_load race_ring for fixed SNR");
        mt_vl_home home;
        CHECK(mt_vl_home_from_mtlvl(data, len, MT_VL_SPAWN_ANY, &home) == MT_OK,
              "home from race_ring for fixed SNR");
        free(data);
        if (lvl) {
            mt_pose blocked;
            memset(&blocked, 0, sizeof(blocked));
            blocked.pos.x = -home.pos.x;
            blocked.pos.y = home.pos.y;
            blocked.pos.z = -home.pos.z;
            blocked.rot = canon_q();
            mt_pose clear = blocked;
            clear.pos = home.pos;
            clear.pos.y += 9.0f;
            mt_pose farp = clear;
            farp.pos.x = home.pos.x + 320.0f;
            farp.pos.z = home.pos.z - 140.0f;

            mt_video_link lb, lc, lf;
            uint32_t rays = 99u;
            CHECK(mt_vl_eval_link(&lb, &cfg, &home, &blocked, lvl, 0.0f, &rays) == MT_OK,
                  "fixed eval blocked OK");
            CHECK(rays == 0u, "fixed mode skips occlusion rays");
            CHECK_NEAR(lb.snr_db, 40.0, 1e-4, "fixed blocked SNR stays 40 dB");
            CHECK((lb.flags & MT_LINKF_LOS) != 0u, "fixed blocked LOS set");
            CHECK((lb.flags & (MT_LINKF_OVER_RANGE | MT_LINKF_FRESNEL_BLOCKED |
                               MT_LINKF_POL_MISMATCH | MT_LINKF_MULTIPATH)) == 0u,
                  "fixed blocked has no degradation flags");
            CHECK(lb.obstruction == 0.0f && lb.fade_db == 0.0f && lb.fresnel_clearance == 1.0f &&
                      lb.pol_loss_db == 0.0f,
                  "fixed blocked clears obstruction/fade/pol");
            CHECK(mt_vl_eval_link(&lc, &cfg, &home, &clear, lvl, 10.0f, &rays) == MT_OK &&
                      lc.snr_db == lb.snr_db,
                  "fixed clear SNR equals blocked");
            CHECK(mt_vl_eval_link(&lf, &cfg, &home, &farp, lvl, 123.0f, &rays) == MT_OK &&
                      lf.snr_db == lb.snr_db && rays == 0u,
                  "fixed far/time SNR equals blocked");

            mt_vl_config phys = fspl_cfg();
            phys.link.fresnel_samples = 4;
            mt_video_link lp;
            CHECK(mt_vl_eval_link(&lp, &phys, &home, &blocked, lvl, 0.0f, NULL) == MT_OK,
                  "physical blocked eval OK");
            CHECK(lp.snr_db < lb.snr_db - 20.0f, "physical blocked drops >=20 dB vs fixed");

            mt_vl_state st;
            mt_vl_state_init(&st);
            cp_state cs;
            set_pose(&cs, blocked.pos, blocked.rot);
            mt_vl_frame fr;
            CHECK(mt_vl_update(&st, &cfg, &home, &cs, lvl, 0.0f, 1.0f / 60.0f, &fr) == MT_OK,
                  "fixed update blocked OK");
            CHECK_NEAR(fr.link.snr_db, 40.0, 1e-4, "fixed update blocked SNR 40");
            CHECK(fr.ray_calls == 0u, "fixed update blocked 0 rays");
            CHECK(frame_finite(&fr), "fixed update blocked frame finite");
            CHECK(fr.analog.noise == 0.0f && fr.analog.snow == 0.0f &&
                      fr.analog.chroma_bleed == 0.0f && fr.analog.ringing == 0.0f &&
                      fr.analog.ghost == 0.0f && fr.analog.sync_jitter == 0.0f &&
                      fr.analog.saturation == 1.0f,
                  "fixed 40 dB analog clean in concrete");
            CHECK((fr.analog.flags &
                   (MT_POSTF_NOISE | MT_POSTF_SNOW | MT_POSTF_CHROMA | MT_POSTF_RINGING |
                    MT_POSTF_GHOST | MT_POSTF_SYNC | MT_POSTF_FREEZE)) == 0u,
                  "fixed 40 dB no degradation flags");

            mt_vl_config mcfg = cfg;
            mt_vl_set_fixed_snr(&mcfg, 25.0f);
            mt_vl_state_init(&st);
            mt_vl_frame fm;
            CHECK(mt_vl_update(&st, &mcfg, &home, &cs, lvl, 0.0f, 1.0f / 60.0f, &fm) == MT_OK,
                  "manual SNR 25 update OK");
            CHECK_NEAR(fm.link.snr_db, 25.0, 1e-4, "manual SNR 25 applied");
            CHECK(fm.analog.noise > 0.0f && fm.analog.snow == 0.0f,
                  "manual SNR 25 -> grain, no snow");
            mt_vl_adjust_fixed_snr(&mcfg, 10.0f);
            CHECK(mt_vl_update(&st, &mcfg, &home, &cs, lvl, 0.0f, 1.0f / 60.0f, &fm) == MT_OK,
                  "manual SNR +10 update OK");
            CHECK_NEAR(fm.link.snr_db, 35.0, 1e-4, "manual SNR 35 applied");
            CHECK(fm.analog.noise == 0.0f && fm.analog.snow == 0.0f,
                  "manual SNR 35 -> clean again");
            mt_vl_adjust_fixed_snr(&mcfg, -37.0f);
            CHECK(mt_vl_update(&st, &mcfg, &home, &cs, lvl, 0.0f, 1.0f / 60.0f, &fm) == MT_OK,
                  "manual SNR -2 update OK");
            CHECK_NEAR(fm.link.snr_db, -2.0, 1e-4, "manual SNR -2 applied");
            CHECK((fm.link.flags & MT_LINKF_OVER_RANGE) != 0u, "manual SNR -2 sets OVER_RANGE");
            CHECK(fm.analog.snow > 0.5f, "manual SNR -2 -> snow");

            /* Постоянство при последовательности кадров и детерминизм с ручным
             * изменением SNR. */
            mt_vl_config da = cfg;
            mt_vl_config db = cfg;
            mt_vl_state sa, sb;
            mt_vl_state_init(&sa);
            mt_vl_state_init(&sb);
            int det = 1;
            int const_ok = 1;
            for (int i = 0; i < 30; ++i) {
                if (i == 10) {
                    mt_vl_adjust_fixed_snr(&da, -5.0f);
                    mt_vl_adjust_fixed_snr(&db, -5.0f);
                }
                if (i == 20) {
                    mt_vl_adjust_fixed_snr(&da, 2.0f);
                    mt_vl_adjust_fixed_snr(&db, 2.0f);
                }
                cp_state csi;
                set_pose(&csi, (i & 1) ? blocked.pos : clear.pos, canon_q());
                mt_vl_frame fa, fb;
                mt_status s1 =
                    mt_vl_update(&sa, &da, &home, &csi, lvl, (float)i / 60.0f, 1.0f / 60.0f, &fa);
                mt_status s2 =
                    mt_vl_update(&sb, &db, &home, &csi, lvl, (float)i / 60.0f, 1.0f / 60.0f, &fb);
                if (s1 != MT_OK || s2 != MT_OK || memcmp(&fa, &fb, sizeof(fa)) != 0)
                    det = 0;
                float want = (i < 10) ? 40.0f : (i < 20 ? 35.0f : 37.0f);
                if (!near_f(fa.link.snr_db, want, 1e-4f) || fa.analog.noise != 0.0f ||
                    fa.analog.snow != 0.0f)
                    const_ok = 0;
            }
            CHECK(det != 0, "fixed SNR manual sequence determinism x2");
            CHECK(memcmp(&sa, &sb, sizeof(sa)) == 0, "fixed SNR manual state determinism x2");
            CHECK(const_ok != 0, "fixed SNR constant across concrete/clear frames");
            rr_level_free(lvl);
        }
    }

    size_t blen = 0;
    char *bdata = slurp(bando_path, &blen);
    CHECK(bdata != NULL, "bando readable for fixed SNR");
    if (bdata) {
        rr_level_gpu *blvl = NULL;
        CHECK(rr_level_load(bdata, blen, &blvl) == MT_OK && blvl != NULL,
              "rr_level_load bando for fixed SNR");
        mt_vl_home bhome;
        CHECK(mt_vl_home_from_mtlvl(bdata, blen, MT_VL_SPAWN_ANY, &bhome) == MT_OK,
              "home from bando for fixed SNR");
        free(bdata);
        if (blvl) {
            mt_pose p;
            memset(&p, 0, sizeof(p));
            p.pos = bhome.pos;
            p.pos.x += 3.0f;
            p.pos.y += 2.0f;
            p.pos.z += 3.0f;
            p.rot = canon_q();
            mt_video_link lb;
            uint32_t rays = 77u;
            CHECK(mt_vl_eval_link(&lb, &cfg, &bhome, &p, blvl, 0.0f, &rays) == MT_OK,
                  "fixed bando eval OK");
            CHECK(rays == 0u && near_f(lb.snr_db, 40.0f, 1e-4f), "fixed bando SNR 40 with 0 rays");
            rr_level_free(blvl);
        }
    }
}

int main(int argc, char** argv) {
    const char* defs[5] = {
        "presets/drone_3_cinewhoop.json", "presets/drone_5_freestyle.json",
        "presets/drone_7_longrange.json", "levels/race_ring/race_ring.mtlvl",
        "levels/bando/bando.mtlvl"
    };
    const char* args[5];
    for (int i = 0; i < 5; ++i) args[i] = (argc > 1 + i) ? argv[1 + i] : defs[i];
    printf("== video_link tests (T-082) ==\n");
    test_presets(args[0], args[1], args[2]);
    test_home(args[3], args[4]);
    test_link_fspl();
    test_preset_power_delta(args[0], args[1], args[2]);
    test_polarization(args[1]);
    test_multipath();
    test_occlusion(args[3]);
    test_analog_levels();
    test_agc_freeze();
    test_fixed_snr_variant_c(args[3], args[4]);
    test_determinism_and_physics(args[1]);
    printf("== checks=%d fails=%d ==\n", checks, fails);
    if (fails == 0) printf("ALL TESTS PASSED\n");
    return fails ? 1 : 0;
}
