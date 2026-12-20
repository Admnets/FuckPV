/* ui_gfx.c — графические настройки, пресеты и Custom (T-098, T-114). */
#include "ui_internal.h"

#include <string.h>

/* ------------------------------------------------------------ пресеты */

typedef struct {
    uint8_t internal_scale_pct;
    uint8_t quality;
    uint8_t post_enabled;
    uint8_t post_passes;
    uint8_t post_effects;
    uint8_t vis_mode;
    float vis_contrast;
    float vis_presharp;
} ui_gfx_preset_values_t;

/* Общие для всех пресетов пользовательские значения OSD/HUD/камеры. */
static const uint8_t k_common_osd = 1u;
static const uint8_t k_common_hud = 1u;
static const uint8_t k_common_osd_readable = 1u;
static const uint8_t k_common_hud_scale = UI_GFX_HUD_SCALE_DEFAULT;
static const uint8_t k_common_osd_alpha = UI_GFX_OSD_ALPHA_DEFAULT;
static const uint8_t k_common_camera = 0u;

/* Маппинг из RESEARCH-09 §12.3, адаптированный к фактическим controls main:
 * внутренний масштаб (T-117), rr__post_controls (T-115), visibility (T-116),
 * fused/compat-варианты (T-118/T-120). Performance — без тяжёлых FPV-эффектов
 * (только visibility contrast+presharp), Competitive — лёгкие FPV-эффекты
 * (виньетка+AGC), Ultra/True — только вручную, True = SSAA 1.25x. */
static const ui_gfx_preset_values_t k_presets[7] = {
    /* Performance */
    {25u, 1u, 1u, (uint8_t)(UI_GFX_POST_PASS_OPTICS | UI_GFX_POST_PASS_GRADE), 0u,
     UI_GFX_VIS_CONTRAST_PRESHARP, 1.5f, 1.0f},
    /* Competitive */
    {30u, 1u, 1u, (uint8_t)UI_GFX_POST_PASS_ALL,
     (uint8_t)(UI_GFX_POST_FX_AGC | UI_GFX_POST_FX_VIGNETTE), UI_GFX_VIS_CONTRAST_PRESHARP, 1.5f,
     1.0f},
    /* Balanced */
    {35u, 1u, 1u, (uint8_t)UI_GFX_POST_PASS_ALL,
     (uint8_t)(UI_GFX_POST_FX_AGC | UI_GFX_POST_FX_VIGNETTE | UI_GFX_POST_FX_DITHER |
               UI_GFX_POST_FX_SATURATION),
     UI_GFX_VIS_CONTRAST_PRESHARP, 1.5f, 1.0f},
    /* Quality */
    {40u, 1u, 1u, (uint8_t)UI_GFX_POST_PASS_ALL,
     (uint8_t)(UI_GFX_POST_FX_AGC | UI_GFX_POST_FX_VIGNETTE | UI_GFX_POST_FX_DITHER |
               UI_GFX_POST_FX_SATURATION),
     UI_GFX_VIS_CONTRAST_PRESHARP, 1.5f, 1.0f},
    /* High: полный FPV-пост без scanlines/CRT (quality HIGH -> CA/dither) */
    {50u, 2u, 1u, (uint8_t)UI_GFX_POST_PASS_ALL,
     (uint8_t)(UI_GFX_POST_FX_ALL & ~UI_GFX_POST_FX_CRT), UI_GFX_VIS_CONTRAST_PRESHARP, 1.5f, 1.0f},
    /* Ultra: 100 % nominal + полный пост + CRT/scanlines */
    {100u, 2u, 1u, (uint8_t)UI_GFX_POST_PASS_ALL, (uint8_t)UI_GFX_POST_FX_ALL, UI_GFX_VIS_OFF, 1.5f,
     1.0f},
    /* True: SSAA 1.25x (internal_scale_pct=125) + полный пост */
    {125u, 2u, 1u, (uint8_t)UI_GFX_POST_PASS_ALL, (uint8_t)UI_GFX_POST_FX_ALL, UI_GFX_VIS_OFF, 1.5f,
     1.0f}};

static int preset_index_valid(uint8_t preset) {
    return preset < 7u;
}

void ui_gfx_defaults(ui_gfx_settings *out) {
    if (!out)
        return;
    memset(out, 0, sizeof(*out));
    out->resolution_idx = 0u;
    out->window_mode = 0u;
    out->vsync = 1u;
    (void)ui_gfx_select_preset(out, 0u);
}

int ui_gfx_preset_values(uint8_t preset, ui_gfx_settings *out) {
    const ui_gfx_preset_values_t *p;
    if (!out || !preset_index_valid(preset))
        return 0;
    p = &k_presets[preset];
    out->preset = preset;
    out->base_preset = preset;
    out->internal_scale_pct = p->internal_scale_pct;
    out->quality = p->quality;
    out->post_enabled = p->post_enabled;
    out->post_passes = p->post_passes;
    out->post_effects = p->post_effects;
    out->vis_mode = p->vis_mode;
    out->vis_contrast = p->vis_contrast;
    out->vis_presharp = p->vis_presharp;
    out->osd = k_common_osd;
    out->hud = k_common_hud;
    out->osd_readable = k_common_osd_readable;
    out->hud_scale_pct = k_common_hud_scale;
    out->osd_alpha_pct = k_common_osd_alpha;
    out->camera_profile = k_common_camera;
    return 1;
}

int ui_gfx_select_preset(ui_gfx_settings *io, uint8_t preset) {
    ui_gfx_settings tmp;
    if (!io || !preset_index_valid(preset))
        return 0;
    tmp = *io;
    if (!ui_gfx_preset_values(preset, &tmp))
        return 0;
    tmp.resolution_idx = io->resolution_idx;
    tmp.window_mode = io->window_mode;
    tmp.vsync = io->vsync;
    *io = tmp;
    ui_gfx_clamp(io);
    return 1;
}

int ui_gfx_reset_to_base(ui_gfx_settings *io) {
    if (!io)
        return 0;
    if (!preset_index_valid(io->base_preset))
        io->base_preset = 0u;
    return ui_gfx_select_preset(io, io->base_preset);
}

static float gf_abs(float v) {
    return v < 0.0f ? -v : v;
}

static int strength_eq(float a, float b) {
    return gf_abs(a - b) <= 1e-4f;
}

int ui_gfx_preset_fields_equal(const ui_gfx_settings *a, const ui_gfx_settings *b) {
    if (!a || !b)
        return 0;
    return a->internal_scale_pct == b->internal_scale_pct && a->quality == b->quality &&
           a->post_enabled == b->post_enabled && a->post_passes == b->post_passes &&
           a->post_effects == b->post_effects && a->vis_mode == b->vis_mode &&
           strength_eq(a->vis_contrast, b->vis_contrast) &&
           strength_eq(a->vis_presharp, b->vis_presharp) && a->osd == b->osd && a->hud == b->hud &&
           a->osd_readable == b->osd_readable && a->hud_scale_pct == b->hud_scale_pct &&
           a->osd_alpha_pct == b->osd_alpha_pct && a->camera_profile == b->camera_profile;
}

uint8_t ui_gfx_match_preset(const ui_gfx_settings *s) {
    ui_gfx_settings ref;
    uint8_t i;
    if (!s)
        return UI_GFX_PRESET_CUSTOM;
    for (i = 0u; i < 7u; i++) {
        memset(&ref, 0, sizeof(ref));
        (void)ui_gfx_preset_values(i, &ref);
        if (ui_gfx_preset_fields_equal(s, &ref))
            return i;
    }
    return (uint8_t)UI_GFX_PRESET_CUSTOM;
}

static float clamp_strength(float v, float def) {
    if (!(v == v) || v > 3.4028234e38f || v < -3.4028234e38f)
        return def;
    if (v < 0.0f)
        return 0.0f;
    if (v > UI_GFX_STRENGTH_MAX)
        return UI_GFX_STRENGTH_MAX;
    return v;
}

void ui_gfx_clamp(ui_gfx_settings *io) {
    if (!io)
        return;
    if (io->preset >= UI_GFX_PRESET_COUNT)
        io->preset = (uint8_t)UI_GFX_PRESET_CUSTOM;
    if (!preset_index_valid(io->base_preset))
        io->base_preset = 0u;
    if (io->internal_scale_pct < UI_GFX_SCALE_MIN)
        io->internal_scale_pct = UI_GFX_SCALE_MIN;
    if (io->internal_scale_pct > UI_GFX_SCALE_MAX)
        io->internal_scale_pct = UI_GFX_SCALE_MAX;
    if (io->quality >= UI_GFX_QUALITY_COUNT)
        io->quality = 1u;
    io->post_enabled = io->post_enabled ? 1u : 0u;
    io->post_passes &= (uint8_t)UI_GFX_POST_PASS_ALL;
    io->post_effects &= (uint8_t)UI_GFX_POST_FX_ALL;
    if (io->vis_mode >= UI_GFX_VIS_COUNT)
        io->vis_mode = UI_GFX_VIS_OFF;
    io->vis_contrast = clamp_strength(io->vis_contrast, 1.5f);
    io->vis_presharp = clamp_strength(io->vis_presharp, 1.0f);
    io->osd = io->osd ? 1u : 0u;
    io->hud = io->hud ? 1u : 0u;
    io->osd_readable = io->osd_readable ? 1u : 0u;
    if (io->hud_scale_pct == 0u || io->hud_scale_pct > 125u)
        io->hud_scale_pct = 100u;
    else if (io->hud_scale_pct < 88u)
        io->hud_scale_pct = 75u;
    else if (io->hud_scale_pct < 113u)
        io->hud_scale_pct = 100u;
    else
        io->hud_scale_pct = 125u;
    if (io->osd_alpha_pct > 100u)
        io->osd_alpha_pct = 100u;
    io->camera_profile = (uint8_t)(io->camera_profile % UI_GFX_CAM_COUNT);
    io->resolution_idx = (uint8_t)(io->resolution_idx % UI_GFX_RES_COUNT);
    io->window_mode = (uint8_t)(io->window_mode % UI_GFX_WINDOW_COUNT);
    io->vsync = io->vsync ? 1u : 0u;
}

void ui_gfx_normalize(ui_gfx_settings *io) {
    uint8_t m;
    if (!io)
        return;
    ui_gfx_clamp(io);
    m = ui_gfx_match_preset(io);
    if (m < 7u) {
        io->preset = m;
        io->base_preset = m;
    } else {
        io->preset = (uint8_t)UI_GFX_PRESET_CUSTOM;
    }
}

/* ------------------------------------------------------------- имена */

const char *ui_gfx_preset_name(uint8_t preset) {
    switch (preset) {
    case 0u:
        return "performance";
    case 1u:
        return "competitive";
    case 2u:
        return "balanced";
    case 3u:
        return "quality";
    case 4u:
        return "high";
    case 5u:
        return "ultra";
    case 6u:
        return "true";
    default:
        return "custom";
    }
}

int ui_gfx_preset_parse(const char *s, uint8_t *preset) {
    static const char *names[8] = {"performance", "competitive", "balanced", "quality",
                                   "high",        "ultra",       "true",     "custom"};
    int i;
    if (!s || !preset)
        return 0;
    for (i = 0; i < 8; i++) {
        if (strcmp(s, names[i]) == 0) {
            *preset = (uint8_t)i;
            return 1;
        }
    }
    return 0;
}

const char *ui_gfx_preset_title_key(uint8_t preset) {
    switch (preset) {
    case 0u:
        return "gfx.preset_performance";
    case 1u:
        return "gfx.preset_competitive";
    case 2u:
        return "gfx.preset_balanced";
    case 3u:
        return "gfx.preset_quality";
    case 4u:
        return "gfx.preset_high";
    case 5u:
        return "gfx.preset_ultra";
    case 6u:
        return "gfx.preset_true";
    default:
        return "gfx.preset_custom";
    }
}

const char *ui_gfx_preset_tip_key(uint8_t preset) {
    switch (preset) {
    case 0u:
        return "gfx.tip_preset_performance";
    case 1u:
        return "gfx.tip_preset_competitive";
    case 2u:
        return "gfx.tip_preset_balanced";
    case 3u:
        return "gfx.tip_preset_quality";
    case 4u:
        return "gfx.tip_preset_high";
    case 5u:
        return "gfx.tip_preset_ultra";
    case 6u:
        return "gfx.tip_preset_true";
    default:
        return "gfx.tip_preset_custom";
    }
}

const char *ui_gfx_vis_mode_name(uint8_t mode) {
    switch (mode % UI_GFX_VIS_COUNT) {
    case UI_GFX_VIS_CONTRAST:
        return "contrast";
    case UI_GFX_VIS_PRESHARP:
        return "presharp";
    case UI_GFX_VIS_CONTRAST_PRESHARP:
        return "contrast_presharp";
    default:
        return "off";
    }
}

int ui_gfx_vis_mode_parse(const char *s, uint8_t *mode) {
    if (!s || !mode)
        return 0;
    if (strcmp(s, "off") == 0)
        *mode = UI_GFX_VIS_OFF;
    else if (strcmp(s, "contrast") == 0)
        *mode = UI_GFX_VIS_CONTRAST;
    else if (strcmp(s, "presharp") == 0)
        *mode = UI_GFX_VIS_PRESHARP;
    else if (strcmp(s, "contrast_presharp") == 0)
        *mode = UI_GFX_VIS_CONTRAST_PRESHARP;
    else
        return 0;
    return 1;
}

int ui_gfx_resolution_get(uint8_t idx, int *w, int *h) {
    static const int ws[UI_GFX_RES_COUNT] = {1280, 1600, 1920, 2560};
    static const int hs[UI_GFX_RES_COUNT] = {720, 900, 1080, 1440};
    idx %= (uint8_t)UI_GFX_RES_COUNT;
    if (w)
        *w = ws[idx];
    if (h)
        *h = hs[idx];
    return 1;
}

int ui_gfx_resolution_find(int w, int h, uint8_t *idx) {
    uint8_t i;
    for (i = 0u; i < (uint8_t)UI_GFX_RES_COUNT; i++) {
        int rw = 0, rh = 0;
        (void)ui_gfx_resolution_get(i, &rw, &rh);
        if (rw == w && rh == h) {
            if (idx)
                *idx = i;
            return 1;
        }
    }
    return 0;
}

int ui_gfx_quality_scale_pct(uint8_t quality) {
    switch (quality % UI_GFX_QUALITY_COUNT) {
    case 0u:
        return 75;
    case 2u:
        return 125;
    default:
        return 100;
    }
}

const char *ui_gfx_window_mode_name(uint8_t idx) {
    switch (idx % UI_GFX_WINDOW_COUNT) {
    case 1u:
        return "borderless";
    case 2u:
        return "fullscreen";
    default:
        return "window";
    }
}

int ui_gfx_window_mode_parse(const char *s, uint8_t *idx) {
    if (!s || !idx)
        return 0;
    if (strcmp(s, "window") == 0 || strcmp(s, "windowed") == 0) {
        *idx = 0u;
        return 1;
    }
    if (strcmp(s, "borderless") == 0) {
        *idx = 1u;
        return 1;
    }
    if (strcmp(s, "fullscreen") == 0 || strcmp(s, "full") == 0) {
        *idx = 2u;
        return 1;
    }
    return 0;
}

const char *ui_gfx_quality_name(uint8_t quality) {
    switch (quality % UI_GFX_QUALITY_COUNT) {
    case 0u:
        return "low";
    case 2u:
        return "high";
    default:
        return "medium";
    }
}

int ui_gfx_quality_parse(const char *s, uint8_t *idx) {
    if (!s || !idx)
        return 0;
    if (strcmp(s, "low") == 0) {
        *idx = 0u;
        return 1;
    }
    if (strcmp(s, "medium") == 0) {
        *idx = 1u;
        return 1;
    }
    if (strcmp(s, "high") == 0) {
        *idx = 2u;
        return 1;
    }
    return 0;
}

/* ---------------------------------------------------------- доступ в ctx */

void ui_gfx_get(const ui_ctx *ctx, ui_gfx_settings *out) {
    if (!out)
        return;
    if (!ctx) {
        ui_gfx_defaults(out);
        return;
    }
    *out = ctx->gfx;
    ui_gfx_clamp(out);
}

void ui_gfx_set(ui_ctx *ctx, const ui_gfx_settings *in) {
    if (!ctx || !in)
        return;
    ctx->gfx = *in;
    ui_gfx_normalize(&ctx->gfx);
    ctx->a11y_osd_readable = ctx->gfx.osd_readable;
    ctx->a11y_scanlines = (uint8_t)((ctx->gfx.post_effects & UI_GFX_POST_FX_CRT) ? 1u : 0u);
    ctx->a11y_crt = ctx->a11y_scanlines ? 1u : 0u;
}

void ui_gfx_set_gpu_info(ui_ctx *ctx, uint8_t gpu_tier, const char *renderer) {
    size_t n = 0u;
    if (!ctx)
        return;
    ctx->gfx_gpu_tier = gpu_tier <= UI_GPU_TIER_MODERN ? gpu_tier : UI_GPU_TIER_UNKNOWN;
    ctx->gfx_gpu_renderer[0] = '\0';
    if (renderer) {
        while (renderer[n] && n + 1u < sizeof(ctx->gfx_gpu_renderer)) {
            ctx->gfx_gpu_renderer[n] = renderer[n];
            n++;
        }
        ctx->gfx_gpu_renderer[n] = '\0';
    }
}

void ui_gfx_set_first_run(ui_ctx *ctx, int first_run) {
    if (!ctx)
        return;
    ctx->gfx_first_run = first_run ? 1u : 0u;
}

uint8_t ui_gfx_gpu_tier(const ui_ctx *ctx) {
    return ctx ? ctx->gfx_gpu_tier : UI_GPU_TIER_UNKNOWN;
}

const char *ui_gfx_gpu_renderer(const ui_ctx *ctx) {
    return (ctx && ctx->gfx_gpu_renderer[0]) ? ctx->gfx_gpu_renderer : "";
}

int ui_gfx_first_run(const ui_ctx *ctx) {
    return ctx && ctx->gfx_first_run;
}

static int note_push(const char **keys, int count, int max, const char *key) {
    int i;
    if (!keys || count >= max || !key)
        return count;
    for (i = 0; i < count; i++) {
        if (strcmp(keys[i], key) == 0)
            return count;
    }
    keys[count] = key;
    return count + 1;
}

int ui_gfx_note_keys(const ui_gfx_settings *s, uint8_t gpu_tier, int first_run, const char **keys,
                     int max) {
    int n = 0;
    uint8_t preset;
    if (!s)
        return 0;
    preset = s->preset;
    if (first_run)
        n = note_push(keys, n, max, "gfx.note_first_run");
    if (preset == UI_GFX_PRESET_CUSTOM)
        n = note_push(keys, n, max, "gfx.note_custom");
    if (preset == 4u || preset == 5u || preset == 6u) {
        if (gpu_tier == UI_GPU_TIER_GT_9600) {
            if (preset == 4u)
                n = note_push(keys, n, max, "gfx.warn_9600_high");
            else
                n = note_push(keys, n, max, "gfx.warn_9600_ultra");
        } else {
            n = note_push(keys, n, max, "gfx.warn_gpu_depends");
        }
    }
    if (s->internal_scale_pct > 100u && gpu_tier != UI_GPU_TIER_MODERN)
        n = note_push(keys, n, max, "gfx.warn_ssaa");
    if (s->internal_scale_pct < 100u && s->vis_mode == UI_GFX_VIS_OFF)
        n = note_push(keys, n, max, "gfx.warn_vis_off");
    if (!s->post_enabled || s->post_passes == 0u)
        n = note_push(keys, n, max, "gfx.warn_no_post");
    if (s->window_mode == 0u && (gpu_tier == UI_GPU_TIER_GT_9600 || gpu_tier == UI_GPU_TIER_WEAK) &&
        (preset == 0u || preset == 1u))
        n = note_push(keys, n, max, "gfx.hint_borderless");
    if (gpu_tier == UI_GPU_TIER_GT_9600 || gpu_tier == UI_GPU_TIER_WEAK)
        n = note_push(keys, n, max, "gfx.note_gpu_weak");
    return n;
}

/* ------------------------------------------------ доступность (T-114) */

void ui_a11y_get(const ui_ctx *ctx, uint8_t *flicker_reduce, uint8_t *flashes) {
    if (!ctx) {
        if (flicker_reduce)
            *flicker_reduce = 1u;
        if (flashes)
            *flashes = 1u;
        return;
    }
    if (flicker_reduce)
        *flicker_reduce = ctx->a11y_flicker_reduce ? 1u : 0u;
    if (flashes)
        *flashes = ctx->a11y_flashes ? 1u : 0u;
}

void ui_a11y_set(ui_ctx *ctx, uint8_t flicker_reduce, uint8_t flashes) {
    if (!ctx)
        return;
    ctx->a11y_flicker_reduce = flicker_reduce ? 1u : 0u;
    ctx->a11y_flashes = flashes ? 1u : 0u;
}

/* ------------------------------------------------------------- VTX/дрон */

static void ui_gfx_copy(char *dst, size_t cap, const char *src) {
    size_t n = 0u;
    if (!dst || cap == 0u)
        return;
    if (src) {
        while (src[n] && n + 1u < cap) {
            dst[n] = src[n];
            n++;
        }
    }
    dst[n] = '\0';
}

void ui_vtx_defaults(ui_vtx_settings *out) {
    if (!out)
        return;
    memset(out, 0, sizeof(*out));
    out->vtx_power_dbm = 27u;
    out->vtx_power_override = 0u;
}

void ui_vtx_get(const ui_ctx *ctx, ui_vtx_settings *out) {
    uint8_t v = 27u;
    if (!out)
        return;
    ui_vtx_defaults(out);
    if (!ctx)
        return;
    out->vtx_power_override = ctx->vtx_power_override ? 1u : 0u;
    if (out->vtx_power_override)
        v = ctx->vtx_power_dbm;
    else if (ctx->vtx_preset_dbm == 23u || ctx->vtx_preset_dbm == 27u || ctx->vtx_preset_dbm == 30u)
        v = ctx->vtx_preset_dbm;
    if (v < 23u || v > 30u)
        v = 27u;
    out->vtx_power_dbm = v;
}

void ui_vtx_set(ui_ctx *ctx, const ui_vtx_settings *in) {
    if (!ctx || !in)
        return;
    if (in->vtx_power_override &&
        (in->vtx_power_dbm == 23u || in->vtx_power_dbm == 27u || in->vtx_power_dbm == 30u)) {
        ctx->vtx_power_override = 1u;
        ctx->vtx_power_dbm = in->vtx_power_dbm;
    } else {
        ctx->vtx_power_override = 0u;
        if (ctx->vtx_preset_dbm >= 23u && ctx->vtx_preset_dbm <= 30u)
            ctx->vtx_power_dbm = ctx->vtx_preset_dbm;
    }
}

uint8_t ui_vtx_power_effective(const ui_ctx *ctx, const ui_state *st) {
    uint32_t pid;
    if (!ctx)
        return 27u;
    if (ctx->vtx_power_override &&
        (ctx->vtx_power_dbm == 23u || ctx->vtx_power_dbm == 27u || ctx->vtx_power_dbm == 30u))
        return ctx->vtx_power_dbm;
    if (ctx->vtx_preset_dbm == 23u || ctx->vtx_preset_dbm == 27u || ctx->vtx_preset_dbm == 30u)
        return ctx->vtx_preset_dbm;
    pid = st ? st->drone_preset_id % 3u : 1u;
    if (pid == 0u)
        return 23u;
    if (pid == 2u)
        return 30u;
    return 27u;
}

void ui_drone_info_set(ui_ctx *ctx, const ui_drone_info *in) {
    if (!ctx || !in)
        return;
    ui_gfx_copy(ctx->drone_antenna, sizeof(ctx->drone_antenna), in->antenna);
    ui_gfx_copy(ctx->drone_frequency, sizeof(ctx->drone_frequency), in->frequency);
    ui_gfx_copy(ctx->drone_mass_tw, sizeof(ctx->drone_mass_tw), in->mass_tw);
    ui_gfx_copy(ctx->drone_pid_rates, sizeof(ctx->drone_pid_rates), in->pid_rates);
    ctx->drone_info_valid = in->has_info ? 1u : 0u;
    ctx->drone_pid_valid = in->pid_valid ? 1u : 0u;
    if (in->vtx_preset_dbm == 23u || in->vtx_preset_dbm == 27u || in->vtx_preset_dbm == 30u)
        ctx->vtx_preset_dbm = in->vtx_preset_dbm;
    if (!ctx->vtx_power_override)
        ctx->vtx_power_dbm = ctx->vtx_preset_dbm;
}

void ui_drone_info_get(const ui_ctx *ctx, ui_drone_info *out) {
    if (!out)
        return;
    memset(out, 0, sizeof(*out));
    if (!ctx)
        return;
    ui_gfx_copy(out->antenna, sizeof(out->antenna), ctx->drone_antenna);
    ui_gfx_copy(out->frequency, sizeof(out->frequency), ctx->drone_frequency);
    ui_gfx_copy(out->mass_tw, sizeof(out->mass_tw), ctx->drone_mass_tw);
    ui_gfx_copy(out->pid_rates, sizeof(out->pid_rates), ctx->drone_pid_rates);
    out->vtx_preset_dbm = ctx->vtx_preset_dbm;
    out->has_info = ctx->drone_info_valid;
    out->pid_valid = ctx->drone_pid_valid;
}
