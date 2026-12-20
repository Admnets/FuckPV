/* test_app_graphics.c — T-114: unit-тесты settings_graphics.json (сериализация,
 * валидация/клампы, битый/отсутствующий файл без перезаписи, миграция из
 * settings_ui.json), 7 пресетов, Custom-сравнения и auto-detect GPU. */
#include "app_graphics.h"
#include "ui_gfx.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int checks = 0;
static int fails = 0;

#define CHECK(cond, msg)                                                                           \
    do {                                                                                           \
        checks++;                                                                                  \
        if (!(cond)) {                                                                             \
            printf("FAIL: %s (%s:%d)\n", msg, __FILE__, __LINE__);                                 \
            fails++;                                                                               \
        }                                                                                          \
    } while (0)

static int write_text(const char *path, const char *text) {
    FILE *f = fopen(path, "wb");
    size_t n = strlen(text);
    if (!f)
        return -1;
    if (fwrite(text, 1u, n, f) != n) {
        fclose(f);
        return -1;
    }
    fclose(f);
    return 0;
}

static char *read_text(const char *path, size_t *out_len) {
    FILE *f = fopen(path, "rb");
    long sz;
    char *buf;
    size_t rd;
    if (!f)
        return NULL;
    fseek(f, 0, SEEK_END);
    sz = ftell(f);
    if (sz < 0 || sz > 1024 * 1024) {
        fclose(f);
        return NULL;
    }
    fseek(f, 0, SEEK_SET);
    buf = (char *)malloc((size_t)sz + 1u);
    if (!buf) {
        fclose(f);
        return NULL;
    }
    rd = fread(buf, 1u, (size_t)sz, f);
    fclose(f);
    buf[rd] = '\0';
    if (out_len)
        *out_len = rd;
    return buf;
}

static int file_exists(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f)
        return 0;
    fclose(f);
    return 1;
}

static int floats_eq(float a, float b) {
    float d = a - b;
    return (d < 0.0005f && d > -0.0005f) ? 1 : 0;
}

static int preset_fields_eq(const ui_gfx_settings *a, const ui_gfx_settings *b) {
    return ui_gfx_preset_fields_equal(a, b);
}

static void test_defaults_and_presets(void) {
    ui_gfx_settings d;
    static const uint8_t scales[7] = {25, 30, 35, 40, 50, 100, 125};
    static const uint8_t quals[7] = {1, 1, 1, 1, 2, 2, 2};
    static const uint8_t passes[7] = {5, 7, 7, 7, 7, 7, 7};
    static const uint8_t effects[7] = {0, 5, 29, 29, 61, 63, 63};
    static const uint8_t vis[7] = {3, 3, 3, 3, 3, 0, 0};
    int i;

    ui_gfx_defaults(&d);
    CHECK(d.preset == 0u && d.base_preset == 0u, "defaults preset=performance");
    CHECK(d.internal_scale_pct == 25u && d.quality == 1u, "defaults scale/quality 25/medium");
    CHECK(d.post_enabled == 1u && d.post_passes == 5u && d.post_effects == 0u,
          "defaults Performance post: optics|grade, no heavy FPV effects");
    CHECK(d.vis_mode == UI_GFX_VIS_CONTRAST_PRESHARP && floats_eq(d.vis_contrast, 1.5f) &&
              floats_eq(d.vis_presharp, 1.0f),
          "defaults visibility contrast+presharp 1.5/1.0");
    CHECK(d.osd == 1u && d.hud == 1u && d.osd_readable == 1u && d.hud_scale_pct == 100u &&
              d.osd_alpha_pct == 80u && d.camera_profile == 0u,
          "defaults OSD/HUD/camera");
    CHECK(d.resolution_idx == 0u && d.window_mode == 0u && d.vsync == 1u,
          "defaults independent window/res/vsync");

    for (i = 0; i < 7; i++) {
        ui_gfx_settings p;
        memset(&p, 0, sizeof(p));
        CHECK(ui_gfx_preset_values((uint8_t)i, &p), "preset_values ok");
        CHECK(p.preset == (uint8_t)i && p.base_preset == (uint8_t)i, "preset index stored");
        CHECK(p.internal_scale_pct == scales[i], "preset scale");
        CHECK(p.quality == quals[i], "preset quality");
        CHECK(p.post_enabled == 1u && p.post_passes == passes[i], "preset post passes");
        CHECK(p.post_effects == effects[i], "preset post effects");
        CHECK(p.vis_mode == vis[i], "preset visibility mode");
        CHECK(ui_gfx_match_preset(&p) == (uint8_t)i, "preset matches itself");
        CHECK(strcmp(ui_gfx_preset_name((uint8_t)i), ui_gfx_preset_title_key((uint8_t)i) + 5) != 0,
              "preset name/title key both present");
    }
    /* Independent fields survive preset selection. */
    ui_gfx_defaults(&d);
    d.resolution_idx = 2u;
    d.window_mode = 1u;
    d.vsync = 0u;
    for (i = 0; i < 7; i++) {
        CHECK(ui_gfx_select_preset(&d, (uint8_t)i), "select preset");
        CHECK(d.resolution_idx == 2u && d.window_mode == 1u && d.vsync == 0u,
              "select preset preserves window/res/vsync");
        CHECK(d.internal_scale_pct == scales[i] && d.preset == (uint8_t)i, "select applies values");
    }
    /* True is SSAA 1.25x. */
    (void)ui_gfx_select_preset(&d, 6u);
    CHECK(d.internal_scale_pct == 125u && d.quality == 2u, "True = 125% SSAA + HIGH");
    (void)ui_gfx_select_preset(&d, 5u);
    CHECK(d.internal_scale_pct == 100u && d.post_effects == UI_GFX_POST_FX_ALL,
          "Ultra = 100% + full post");
}

static void test_custom_compare_and_reset(void) {
    ui_gfx_settings s, ref;
    ui_gfx_defaults(&s);
    (void)ui_gfx_select_preset(&s, 1u); /* competitive */
    s.internal_scale_pct = 35u;
    ui_gfx_normalize(&s);
    CHECK(s.preset == UI_GFX_PRESET_CUSTOM && s.base_preset == 1u,
          "edit scale -> custom, base competitive");
    /* Toggle a post effect too. */
    s.post_effects ^= (uint8_t)UI_GFX_POST_FX_DITHER;
    ui_gfx_normalize(&s);
    CHECK(s.preset == UI_GFX_PRESET_CUSTOM && s.base_preset == 1u, "edit effect stays custom");
    /* Revert manually to the preset values -> name returns to preset. */
    memset(&ref, 0, sizeof(ref));
    (void)ui_gfx_preset_values(1u, &ref);
    ref.resolution_idx = s.resolution_idx;
    ref.window_mode = s.window_mode;
    ref.vsync = s.vsync;
    s = ref;
    ui_gfx_normalize(&s);
    CHECK(s.preset == 1u && s.base_preset == 1u, "manual revert returns preset name");
    /* Independent fields never cause Custom. */
    s.resolution_idx = 3u;
    s.window_mode = 2u;
    s.vsync = 0u;
    ui_gfx_normalize(&s);
    CHECK(s.preset == 1u, "independent window/res/vsync do not change preset");
    /* Reset to base preserves independent fields. */
    s.internal_scale_pct = 70u;
    ui_gfx_normalize(&s);
    CHECK(s.preset == UI_GFX_PRESET_CUSTOM, "scale 70 -> custom");
    CHECK(ui_gfx_reset_to_base(&s), "reset_to_base");
    CHECK(s.preset == 1u && s.internal_scale_pct == 30u && s.resolution_idx == 3u &&
              s.window_mode == 2u && s.vsync == 0u,
          "reset_to_base restores preset fields, keeps independent");
    /* Visibility strength difference is Custom. */
    s.vis_contrast = 1.2f;
    ui_gfx_normalize(&s);
    CHECK(s.preset == UI_GFX_PRESET_CUSTOM && s.base_preset == 1u, "vis strength diff -> custom");
    s.vis_contrast = 1.5f;
    ui_gfx_normalize(&s);
    CHECK(s.preset == 1u, "vis strength revert -> preset");
    /* Default reset returns Performance. */
    ui_gfx_defaults(&s);
    CHECK(s.preset == 0u && s.internal_scale_pct == 25u && s.resolution_idx == 0u,
          "defaults reset = Performance + independent defaults");
}

static void test_clamps(void) {
    ui_gfx_settings s;
    ui_gfx_defaults(&s);
    s.internal_scale_pct = 5u;
    s.vis_contrast = -1.0f;
    s.vis_presharp = 9.0f;
    s.quality = 9u;
    s.post_passes = 0xFFu;
    s.post_effects = 0xFFu;
    s.vis_mode = 9u;
    s.hud_scale_pct = 10u;
    s.osd_alpha_pct = 250u;
    s.camera_profile = 9u;
    s.resolution_idx = 9u;
    s.window_mode = 7u;
    ui_gfx_clamp(&s);
    CHECK(s.internal_scale_pct == 25u, "clamp scale low 25");
    CHECK(floats_eq(s.vis_contrast, 0.0f) && floats_eq(s.vis_presharp, 2.0f),
          "clamp strength 0..2");
    CHECK(s.quality == 1u, "invalid quality -> medium");
    CHECK(s.post_passes == UI_GFX_POST_PASS_ALL && s.post_effects == UI_GFX_POST_FX_ALL,
          "masks limited");
    CHECK(s.vis_mode == UI_GFX_VIS_OFF, "invalid vis mode -> off");
    CHECK(s.hud_scale_pct == 75u, "hud scale snaps to 75");
    CHECK(s.osd_alpha_pct == 100u, "osd alpha <=100");
    CHECK(s.camera_profile == 4u && s.resolution_idx == 1u && s.window_mode == 1u,
          "enum modulo clamps");
    s.internal_scale_pct = 250u;
    s.hud_scale_pct = 200u;
    s.osd_alpha_pct = 0u;
    s.vis_contrast = 1000000000.0f;
    ui_gfx_clamp(&s);
    CHECK(s.internal_scale_pct == 200u && s.hud_scale_pct == 100u && s.osd_alpha_pct == 0u,
          "clamp scale high / hud scale invalid / alpha 0");
    CHECK(floats_eq(s.vis_contrast, 2.0f), "large finite strength clamps to 2");
}

static void test_json_roundtrip_and_parse(void) {
    ui_gfx_settings s, out, ref;
    char buf[8192];
    size_t len = 0u;
    char err[160];

    ui_gfx_defaults(&s);
    (void)ui_gfx_select_preset(&s, 4u); /* high */
    s.internal_scale_pct = 45u;
    s.post_effects &= (uint8_t)(UI_GFX_POST_FX_ALL & ~UI_GFX_POST_FX_DITHER);
    s.vis_mode = UI_GFX_VIS_CONTRAST;
    s.vis_contrast = 1.2f;
    s.vis_presharp = 0.7f;
    s.hud = 0u;
    s.osd_readable = 0u;
    s.hud_scale_pct = 125u;
    s.osd_alpha_pct = 65u;
    s.camera_profile = 3u;
    s.resolution_idx = 2u;
    s.window_mode = 2u;
    s.vsync = 0u;
    ui_gfx_normalize(&s);
    CHECK(s.preset == UI_GFX_PRESET_CUSTOM && s.base_preset == 4u, "custom base high");

    CHECK(app_graphics_build_json(&s, buf, sizeof(buf), &len) == 0, "build_json ok");
    CHECK(strstr(buf, "\"format_version\": 1") != NULL, "json format_version 1");
    CHECK(strstr(buf, "\"$schema\": \"urn:fuckpv:schema:settings_graphics:v1\"") != NULL,
          "json schema");
    CHECK(strstr(buf, "\"preset\": \"custom\"") != NULL &&
              strstr(buf, "\"base_preset\": \"high\"") != NULL,
          "json preset names");
    CHECK(strstr(buf, "\"internal_scale_pct\": 45") != NULL, "json scale");
    CHECK(strstr(buf, "\"visibility_contrast_strength\": 1.200") != NULL, "json vis contrast");
    CHECK(strstr(buf, "\"window_mode\": \"fullscreen\"") != NULL, "json window mode");
    CHECK(strstr(buf, "\"resolution\": \"1920x1080\"") != NULL, "json resolution");
    CHECK(strstr(buf, "\"camera_profile\": 3") != NULL, "json camera");

    memset(&out, 0, sizeof(out));
    err[0] = '\0';
    CHECK(app_graphics_parse_json(buf, &out, err, sizeof(err)) == 0, "parse own json ok");
    CHECK(out.preset == s.preset && out.base_preset == s.base_preset, "roundtrip preset");
    CHECK(preset_fields_eq(&out, &s), "roundtrip preset fields");
    CHECK(out.resolution_idx == 2u && out.window_mode == 2u && out.vsync == 0u,
          "roundtrip independent");

    /* Missing fields get preset values; independent defaults. */
    err[0] = '\0';
    CHECK(app_graphics_parse_json(
              "{\"format_version\":1,\"preset\":\"quality\",\"settings\":{\"window_mode\":"
              "\"borderless\"}}",
              &out, err, sizeof(err)) == 0,
          "parse partial ok");
    memset(&ref, 0, sizeof(ref));
    (void)ui_gfx_preset_values(3u, &ref);
    CHECK(out.preset == 3u && out.base_preset == 3u && out.internal_scale_pct == 40u &&
              out.quality == 1u && out.vis_mode == UI_GFX_VIS_CONTRAST_PRESHARP,
          "missing fields from preset quality");
    CHECK(out.window_mode == 1u && out.resolution_idx == 0u && out.vsync == 1u,
          "missing independent fields -> defaults");
    CHECK(preset_fields_eq(&out, &ref), "partial equals preset fields");

    /* Unknown fields ignored. */
    CHECK(app_graphics_parse_json(
              "{\"format_version\":1,\"preset\":\"balanced\",\"unknown\":123,"
              "\"settings\":{\"future_field\":{\"x\":[1,2,3]},\"internal_scale_pct\":35,"
              "\"hud\":true,\"osd\":true,\"osd_mode\":\"readable\",\"hud_scale_pct\":100,"
              "\"osd_alpha_pct\":80,\"camera_profile\":0,\"visibility_mode\":"
              "\"contrast_presharp\",\"visibility_contrast_strength\":1.5,"
              "\"visibility_presharp_strength\":1.0,\"quality\":\"medium\","
              "\"post_enabled\":true,\"post_optics\":true,\"post_vtx\":true,"
              "\"post_grade\":true,\"fx_agc\":true,\"fx_crt\":false,\"fx_vignette\":true,"
              "\"fx_dither\":true,\"fx_saturation\":true,\"fx_ca\":false}}",
              &out, err, sizeof(err)) == 0,
          "parse unknown fields ignored");
    CHECK(out.preset == 2u && out.base_preset == 2u, "unknown ignored -> balanced");

    /* Declared preset but values differ -> custom, base preserved. */
    err[0] = '\0';
    CHECK(app_graphics_parse_json("{\"format_version\":1,\"preset\":\"balanced\",\"settings\":{"
                                  "\"internal_scale_pct\":50}}",
                                  &out, err, sizeof(err)) == 0,
          "parse mismatch ok");
    CHECK(out.preset == UI_GFX_PRESET_CUSTOM && out.base_preset == 2u &&
              out.internal_scale_pct == 50u && out.post_effects == 29u,
          "preset != custom with mismatch -> custom base balanced");

    /* Clamps on parse. */
    CHECK(app_graphics_parse_json(
              "{\"format_version\":1,\"preset\":\"performance\",\"settings\":{"
              "\"internal_scale_pct\":500,\"visibility_contrast_strength\":5,"
              "\"visibility_presharp_strength\":-2,\"hud_scale_pct\":1,\"osd_alpha_pct\":200,"
              "\"window_mode\":\"bogus\",\"quality\":\"bogus\",\"resolution\":\"999x999\"}}",
              &out, err, sizeof(err)) == 0,
          "parse clamp values ok");
    CHECK(out.internal_scale_pct == 200u && floats_eq(out.vis_contrast, 2.0f) &&
              floats_eq(out.vis_presharp, 0.0f),
          "parse clamps scale/strengths");
    CHECK(out.hud_scale_pct == 75u && out.osd_alpha_pct == 100u, "parse clamps hud/alpha");
    CHECK(out.window_mode == 0u && out.quality == 1u && out.resolution_idx == 0u,
          "invalid enums keep preset/default");

    /* Broken JSON / version / preset. */
    CHECK(app_graphics_parse_json("{not a settings json", &out, err, sizeof(err)) < 0,
          "broken JSON rejected");
    CHECK(app_graphics_parse_json("{\"format_version\":2,\"preset\":\"performance\"}", &out, err,
                                  sizeof(err)) < 0,
          "unsupported format_version rejected");
    CHECK(app_graphics_parse_json("{\"format_version\":1,\"preset\":\"bogus\"}", &out, err,
                                  sizeof(err)) < 0,
          "invalid preset enum rejected");
}

static void test_files_and_migration(void) {
    const char *gfx = "t114_test_settings_graphics.json";
    const char *ui = "t114_test_settings_ui.json";
    ui_gfx_settings s, out;
    char err[160];
    char warn[256];
    char *txt;
    int migrated = 0;
    int first_run = 0;
    int rc;

    remove(gfx);
    remove(ui);

    /* Missing file -> defaults in memory, warning, NOT written. */
    ui_gfx_defaults(&s);
    warn[0] = '\0';
    rc = app_graphics_load_file(&out, gfx, ui, &migrated, &first_run, warn, sizeof(warn));
    CHECK(rc == 0 && first_run == 1 && migrated == 0, "missing file -> defaults/first_run");
    CHECK(out.preset == 0u && out.internal_scale_pct == 25u, "missing file -> Performance");
    CHECK(!file_exists(gfx), "missing file is not auto-created");
    CHECK(strstr(warn, "missing") != NULL, "missing file warning");

    /* Save + load roundtrip. */
    ui_gfx_defaults(&s);
    (void)ui_gfx_select_preset(&s, 2u);
    s.resolution_idx = 1u;
    s.window_mode = 1u;
    s.vsync = 0u;
    CHECK(app_graphics_save_file(&s, gfx, err, sizeof(err)) == 0, "save_file ok");
    CHECK(file_exists(gfx), "gfx file created");
    migrated = 0;
    first_run = 0;
    rc = app_graphics_load_file(&out, gfx, ui, &migrated, &first_run, warn, sizeof(warn));
    CHECK(rc == 1 && migrated == 0 && first_run == 0, "load_file existing ok");
    CHECK(out.preset == 2u && out.internal_scale_pct == 35u && out.resolution_idx == 1u &&
              out.window_mode == 1u && out.vsync == 0u,
          "load_file roundtrip values");
    remove(gfx);

    /* Corrupt file -> error/defaults, file NOT overwritten. */
    CHECK(write_text(gfx, "{broken json") == 0, "write corrupt gfx");
    ui_gfx_defaults(&s);
    warn[0] = '\0';
    rc = app_graphics_load_file(&out, gfx, ui, &migrated, &first_run, warn, sizeof(warn));
    CHECK(rc < 0 && out.preset == 0u && out.internal_scale_pct == 25u,
          "corrupt file -> defaults in memory");
    CHECK(strstr(warn, "defaults in memory") != NULL, "corrupt warning");
    txt = read_text(gfx, NULL);
    CHECK(txt && strcmp(txt, "{broken json") == 0, "corrupt file not overwritten");
    free(txt);
    remove(gfx);

    /* Migration from legacy settings_ui.json ("graphics" object + HUD/OSD). */
    CHECK(write_text(ui, "{\n"
                         "  \"format_version\": 1,\n"
                         "  \"lang\": \"en\",\n"
                         "  \"hud_scale_pct\": 125,\n"
                         "  \"osd_alpha_pct\": 85,\n"
                         "  \"graphics\": {\n"
                         "    \"resolution\": \"1920x1080\",\n"
                         "    \"resolution_idx\": 2,\n"
                         "    \"window_mode\": \"borderless\",\n"
                         "    \"quality\": \"high\",\n"
                         "    \"internal_scale_pct\": 125,\n"
                         "    \"vsync\": 0,\n"
                         "    \"hud\": 0,\n"
                         "    \"osd\": 0,\n"
                         "    \"osd_mode\": \"realistic\",\n"
                         "    \"scanlines\": 1,\n"
                         "    \"crt\": 1,\n"
                         "    \"camera_profile\": 2\n"
                         "  },\n"
                         "  \"drone\": {\"vtx_power_dbm\": 27, \"vtx_power_override\": 0}\n"
                         "}\n") == 0,
          "write legacy settings_ui");
    migrated = 0;
    first_run = 0;
    warn[0] = '\0';
    rc = app_graphics_load_file(&out, gfx, ui, &migrated, &first_run, warn, sizeof(warn));
    CHECK(rc == 1 && migrated == 1 && first_run == 0, "migration rc=1 migrated=1");
    CHECK(file_exists(gfx), "migration writes settings_graphics.json");
    CHECK(out.resolution_idx == 2u && out.window_mode == 1u && out.vsync == 0u,
          "migrated independent fields");
    CHECK(out.internal_scale_pct == 125u && out.quality == 2u, "migrated scale/quality");
    CHECK((out.post_effects & UI_GFX_POST_FX_CRT) != 0u, "migrated scanlines/crt -> CRT bit");
    CHECK(out.hud == 0u && out.osd == 0u && out.osd_readable == 0u, "migrated HUD/OSD");
    CHECK(out.hud_scale_pct == 125u && out.osd_alpha_pct == 85u, "migrated HUD scale/OSD alpha");
    CHECK(out.camera_profile == 2u, "migrated camera profile");
    CHECK(out.vis_mode == UI_GFX_VIS_OFF, "legacy migration keeps visibility off");
    CHECK(out.preset == UI_GFX_PRESET_CUSTOM && out.base_preset == 0u, "migrated -> custom");
    /* Second load uses file (no repeated migration / no overwrite). */
    migrated = 0;
    rc = app_graphics_load_file(&out, gfx, ui, &migrated, &first_run, warn, sizeof(warn));
    CHECK(rc == 1 && migrated == 0, "second load from migrated file");
    remove(gfx);
    /* Legacy-free settings_ui -> no migration, no file created. */
    CHECK(write_text(ui, "{\"format_version\":1,\"lang\":\"ru\",\"a11y_flashes\":1}\n") == 0,
          "write new settings_ui");
    rc = app_graphics_load_file(&out, gfx, ui, &migrated, &first_run, warn, sizeof(warn));
    CHECK(rc == 0 && migrated == 0 && first_run == 1 && !file_exists(gfx),
          "no legacy fields -> defaults, no migration file");
    remove(ui);
}

static void test_gpu_detect(void) {
    CHECK(app_graphics_detect_gpu_tier("NVIDIA Corporation", "GeForce 9600 GT/PCIe/SSE2") ==
              UI_GPU_TIER_GT_9600,
          "detect GeForce 9600 GT");
    CHECK(app_graphics_detect_gpu_tier("NVIDIA Corporation", "GeForce 8600 GT/PCIe/SSE2") ==
              UI_GPU_TIER_WEAK,
          "detect GeForce 8600 GT weak");
    CHECK(app_graphics_detect_gpu_tier("Intel", "Intel(R) HD Graphics 4000") == UI_GPU_TIER_WEAK,
          "detect Intel HD 4000 weak");
    CHECK(app_graphics_detect_gpu_tier("NVIDIA Corporation", "NVIDIA GeForce RTX 3060/PCIe") ==
              UI_GPU_TIER_MODERN,
          "detect RTX 3060 modern");
    CHECK(app_graphics_detect_gpu_tier("AMD", "AMD Radeon RX 6600 XT") == UI_GPU_TIER_MODERN,
          "detect Radeon RX modern");
    CHECK(app_graphics_detect_gpu_tier("Mesa", "llvmpipe (LLVM 15.0.7, 256 bits)") ==
              UI_GPU_TIER_WEAK,
          "detect llvmpipe weak");
    CHECK(app_graphics_detect_gpu_tier("Foo", "Bar GPU") == UI_GPU_TIER_UNKNOWN,
          "unknown GPU tier");
    CHECK(strcmp(app_graphics_gpu_tier_name(UI_GPU_TIER_GT_9600), "geforce_9600_gt") == 0 &&
              strcmp(app_graphics_gpu_tier_name(UI_GPU_TIER_UNKNOWN), "unknown") == 0,
          "gpu tier names");
}

static void test_note_keys(void) {
    ui_gfx_settings s;
    const char *keys[8];
    int n;
    int i;
    int seen_first = 0, seen_custom = 0, seen_9600 = 0, seen_ssaa = 0;
    ui_gfx_defaults(&s);
    (void)ui_gfx_select_preset(&s, 6u); /* true (SSAA 1.25x) */
    n = ui_gfx_note_keys(&s, UI_GPU_TIER_GT_9600, 1, keys, 8);
    for (i = 0; i < n; i++) {
        if (strcmp(keys[i], "gfx.note_first_run") == 0)
            seen_first = 1;
        if (strcmp(keys[i], "gfx.warn_9600_ultra") == 0)
            seen_9600 = 1;
        if (strcmp(keys[i], "gfx.warn_ssaa") == 0)
            seen_ssaa = 1;
    }
    CHECK(seen_first && seen_9600 && seen_ssaa, "note keys first/9600-ultra/ssaa");
    s.internal_scale_pct = 130u;
    ui_gfx_normalize(&s);
    n = ui_gfx_note_keys(&s, UI_GPU_TIER_GT_9600, 0, keys, 8);
    for (i = 0; i < n; i++) {
        if (strcmp(keys[i], "gfx.note_custom") == 0)
            seen_custom = 1;
    }
    CHECK(seen_custom, "note keys custom");
    ui_gfx_defaults(&s);
    (void)ui_gfx_select_preset(&s, 6u);
    n = ui_gfx_note_keys(&s, UI_GPU_TIER_MODERN, 0, keys, 8);
    for (i = 0; i < n; i++) {
        CHECK(strcmp(keys[i], "gfx.warn_9600_ultra") != 0 && strcmp(keys[i], "gfx.warn_ssaa") != 0,
              "modern GPU: no 9600/ssaa warnings");
        CHECK(strcmp(keys[i], "gfx.warn_gpu_depends") == 0,
              "High/Ultra/True depends on GPU warning");
    }
    /* Performance on 9600 GT suggests borderless/fullscreen. */
    ui_gfx_defaults(&s);
    n = ui_gfx_note_keys(&s, UI_GPU_TIER_GT_9600, 0, keys, 8);
    {
        int seen_b = 0, seen_weak = 0;
        for (i = 0; i < n; i++) {
            if (strcmp(keys[i], "gfx.hint_borderless") == 0)
                seen_b = 1;
            if (strcmp(keys[i], "gfx.note_gpu_weak") == 0)
                seen_weak = 1;
        }
        CHECK(seen_b && seen_weak, "9600 Performance: borderless hint + weak GPU note");
    }
    /* Scale < 100 % with visibility off -> Custom + warning. */
    ui_gfx_defaults(&s);
    s.vis_mode = UI_GFX_VIS_OFF;
    ui_gfx_normalize(&s);
    n = ui_gfx_note_keys(&s, UI_GPU_TIER_GT_9600, 0, keys, 8);
    {
        int seen_b = 0, seen_vis = 0, seen_cust = 0;
        for (i = 0; i < n; i++) {
            if (strcmp(keys[i], "gfx.hint_borderless") == 0)
                seen_b = 1;
            if (strcmp(keys[i], "gfx.warn_vis_off") == 0)
                seen_vis = 1;
            if (strcmp(keys[i], "gfx.note_custom") == 0)
                seen_cust = 1;
        }
        CHECK(seen_vis && seen_cust && !seen_b, "custom vis off: warning + custom, no preset hint");
    }
}

int main(void) {
    test_defaults_and_presets();
    test_custom_compare_and_reset();
    test_clamps();
    test_json_roundtrip_and_parse();
    test_files_and_migration();
    test_gpu_detect();
    test_note_keys();
    if (fails == 0) {
        printf("test_app_graphics: PASS (%d checks)\n", checks);
        return 0;
    }
    printf("test_app_graphics: FAIL (%d fails / %d checks)\n", fails, checks);
    return 1;
}
