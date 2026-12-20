/* ui_calib.c — settings row actions, calibration wizard, binding auto-detect. */
#include "ui_internal.h"
#include "mt_api/platform_hid.h"

#include <string.h>

/* Axis order used by the calibration/settings rows: roll, pitch, yaw, throttle ->
 * canonical channel indices (AETR: 0=roll, 1=pitch, 2=throttle, 3=yaw). */
static const uint8_t g_ui_cal_ch[4] = {0u, 1u, 3u, 2u};

static void ui_cal_recompute_live(struct ui_ctx *ctx);

static void ui_return_from_sub(struct ui_ctx *ctx, ui_state *st, mt_tick_t tick) {
    ui_screen target = st->prev_screen;
    if (target == st->screen || (int)target < 0 || (int)target >= (int)UI_SCREEN_COUNT) {
        target = UI_SCREEN_SETTINGS;
    }
    (void)ui_go(ctx, st, target, tick);
}

/* ------------------------------------------------------------------ device name */

static void ui_cal_cat(char *dst, size_t cap, const char *src) {
    size_t n;
    if (!dst || cap == 0u)
        return;
    n = strlen(dst);
    while (src && *src && n + 1u < cap)
        dst[n++] = *src++;
    dst[n] = '\0';
}

static void ui_cal_cat_hex4(char *dst, size_t cap, uint16_t v) {
    static const char hex[] = "0123456789ABCDEF";
    size_t n;
    if (!dst || cap == 0u)
        return;
    n = strlen(dst);
    if (n + 4u >= cap)
        return;
    dst[n++] = hex[(v >> 12) & 0xFu];
    dst[n++] = hex[(v >> 8) & 0xFu];
    dst[n++] = hex[(v >> 4) & 0xFu];
    dst[n++] = hex[v & 0xFu];
    dst[n] = '\0';
}

void ui_hid_name_refresh(struct ui_ctx *ctx, mt_tick_t tick) {
    hid_device_info devs[8];
    hid_status st;
    const hid_profile *p;
    int n;
    int i;
    int best = -1;
    int supported;
    (void)tick;
    if (!ctx)
        return;
    memset(&st, 0, sizeof(st));
    st.struct_size = (uint32_t)sizeof(st);
    hid_get_status(&st);
    if (st.backend != ctx->hid_name_backend ||
        (st.event_flags & (HID_EVT_ATTACHED | HID_EVT_DETACHED)) != 0u) {
        ctx->hid_name_backend = st.backend;
        ctx->hid_name_resolved = 0u;
        ctx->hid_device_name[0] = '\0';
    }
    supported = (st.backend == (uint8_t)HID_BACKEND_HIDAPI ||
                 st.backend == (uint8_t)HID_BACKEND_SDL_JOYSTICK ||
                 st.backend == (uint8_t)HID_BACKEND_REPLAY);
    if (!supported || !st.connected || ctx->hid_name_resolved)
        return;
    ctx->hid_name_resolved = 1u;
    ctx->hid_device_name[0] = '\0';
    memset(devs, 0, sizeof(devs));
    n = hid_enumerate(devs, 8);
    if (n <= 0)
        return;
    if (n > 8)
        n = 8;
    p = hid_get_profile();
    for (i = 0; i < n; i++) {
        if (st.backend == (uint8_t)HID_BACKEND_HIDAPI &&
            devs[i].backend != (uint8_t)HID_BACKEND_HIDAPI)
            continue;
        if (st.backend == (uint8_t)HID_BACKEND_SDL_JOYSTICK &&
            devs[i].backend != (uint8_t)HID_BACKEND_SDL_JOYSTICK)
            continue;
        if (st.backend == (uint8_t)HID_BACKEND_REPLAY &&
            devs[i].backend != (uint8_t)HID_BACKEND_REPLAY)
            continue;
        if (p) {
            if (p->vendor_id != 0u && devs[i].vendor_id != p->vendor_id)
                continue;
            if (p->product_id != 0u && devs[i].product_id != p->product_id)
                continue;
            if (p->usage_page != 0u && devs[i].usage_page != 0u &&
                devs[i].usage_page != p->usage_page)
                continue;
            if (p->usage != 0u && devs[i].usage != 0u && devs[i].usage != p->usage)
                continue;
        }
        best = i;
        break;
    }
    if (best < 0) {
        for (i = 0; i < n; i++) {
            if (st.backend == (uint8_t)HID_BACKEND_HIDAPI &&
                devs[i].backend != (uint8_t)HID_BACKEND_HIDAPI)
                continue;
            if (st.backend == (uint8_t)HID_BACKEND_SDL_JOYSTICK &&
                devs[i].backend != (uint8_t)HID_BACKEND_SDL_JOYSTICK)
                continue;
            if (st.backend == (uint8_t)HID_BACKEND_REPLAY &&
                devs[i].backend != (uint8_t)HID_BACKEND_REPLAY)
                continue;
            if (devs[i].usage_page == 1u && (devs[i].usage == 4u || devs[i].usage == 5u)) {
                best = i;
                break;
            }
        }
    }
    if (best < 0)
        return;
    if (devs[best].product[0] != '\0')
        ui_cal_cat(ctx->hid_device_name, sizeof(ctx->hid_device_name), devs[best].product);
    else
        ui_cal_cat(ctx->hid_device_name, sizeof(ctx->hid_device_name), "HID");
    ui_cal_cat(ctx->hid_device_name, sizeof(ctx->hid_device_name), " (");
    ui_cal_cat_hex4(ctx->hid_device_name, sizeof(ctx->hid_device_name), devs[best].vendor_id);
    ui_cal_cat(ctx->hid_device_name, sizeof(ctx->hid_device_name), ":");
    ui_cal_cat_hex4(ctx->hid_device_name, sizeof(ctx->hid_device_name), devs[best].product_id);
    ui_cal_cat(ctx->hid_device_name, sizeof(ctx->hid_device_name), ")");
}

/* ------------------------------------------------------------------ gfx settings (T-098) */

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

void ui_gfx_defaults(ui_gfx_settings *out) {
    if (!out)
        return;
    memset(out, 0, sizeof(*out));
    out->resolution_idx = 0u;
    out->window_mode = 0u;
    out->quality = 1u;
    out->vsync = 1u;
    out->hud = 1u;
    out->osd = 1u;
    out->osd_readable = 1u;
    out->scanlines = 0u;
    out->crt = 0u;
    out->camera_profile = 0u;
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
    switch (quality % 3u) {
    case 0u:
        return 75;
    case 2u:
        return 125;
    default:
        return 100;
    }
}

const char *ui_gfx_window_mode_name(uint8_t idx) {
    switch (idx % 3u) {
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
    switch (quality % 3u) {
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

void ui_gfx_get(const ui_ctx *ctx, ui_gfx_settings *out) {
    if (!out)
        return;
    ui_gfx_defaults(out);
    if (!ctx)
        return;
    out->resolution_idx = (uint8_t)(ctx->gfx_res_idx % UI_GFX_RES_COUNT);
    out->window_mode = (uint8_t)(ctx->gfx_window_mode % UI_GFX_WINDOW_COUNT);
    out->quality = (uint8_t)(ctx->gfx_quality % UI_GFX_QUALITY_COUNT);
    out->vsync = ctx->gfx_vsync ? 1u : 0u;
    out->hud = ctx->gfx_hud ? 1u : 0u;
    out->osd = ctx->gfx_osd ? 1u : 0u;
    out->osd_readable = ctx->a11y_osd_readable ? 1u : 0u;
    out->scanlines = ctx->a11y_scanlines ? 1u : 0u;
    out->crt = ctx->a11y_crt > 2u ? 2u : ctx->a11y_crt;
    out->camera_profile = (uint8_t)(ctx->gfx_cam_profile % 5u);
}

void ui_gfx_set(ui_ctx *ctx, const ui_gfx_settings *in) {
    if (!ctx || !in)
        return;
    ctx->gfx_res_idx = (uint8_t)(in->resolution_idx % UI_GFX_RES_COUNT);
    ctx->gfx_window_mode = (uint8_t)(in->window_mode % UI_GFX_WINDOW_COUNT);
    ctx->gfx_quality = (uint8_t)(in->quality % UI_GFX_QUALITY_COUNT);
    ctx->gfx_vsync = in->vsync ? 1u : 0u;
    ctx->gfx_hud = in->hud ? 1u : 0u;
    ctx->gfx_osd = in->osd ? 1u : 0u;
    ctx->a11y_osd_readable = in->osd_readable ? 1u : 0u;
    ctx->a11y_scanlines = in->scanlines ? 1u : 0u;
    ctx->a11y_crt = in->crt > 2u ? 2u : in->crt;
    ctx->gfx_cam_profile = (uint8_t)(in->camera_profile % 5u);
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

/* ------------------------------------------------------------------ settings */

ui_result ui_settings_set_and_apply(struct ui_ctx *ctx, ui_state *st, ui_settings *s,
                                    mt_tick_t tick) {
    ui_result r;
    uint8_t old_stick = ctx->settings.stick_mode;
    uint8_t old_ind = ctx->settings.show_stick_indicators;
    uint8_t old_lang = ctx->settings.lang;
    (void)ui_settings_clamp(s);
    r = ui_settings_apply(ctx, st, s);
    if (r != UI_OK)
        return r;
    if (old_lang != s->lang) {
        ui_emit_event(ctx, UI_EVT_LANG_CHANGED, s->lang, 0u, tick);
    }
    if (old_stick != s->stick_mode) {
        ui_emit_event(ctx, UI_EVT_STICK_MODE_CHANGED, s->stick_mode, 0u, tick);
    }
    if (old_ind != s->show_stick_indicators) {
        ui_emit_event(ctx, UI_EVT_STICK_INDICATORS_CHANGED, s->show_stick_indicators, 0u, tick);
    }
    return UI_OK;
}

static uint8_t ui_cycle_scale(uint8_t cur, int dir) {
    static const uint8_t vals[3] = {75u, 100u, 125u};
    int i = 0;
    if (cur >= 113u)
        i = 2;
    else if (cur >= 88u)
        i = 1;
    i += dir;
    if (i < 0)
        i = 2;
    if (i > 2)
        i = 0;
    return vals[i];
}

static int ui_clamp_int(int v, int lo, int hi) {
    if (v < lo)
        return lo;
    if (v > hi)
        return hi;
    return v;
}

int ui_cal_profile_get(const struct ui_ctx *ctx, hid_profile *out) {
    const hid_profile *p;
    if (!ctx || !out)
        return 0;
    if (ctx->cal_running && ctx->cal_have_profile) {
        *out = ctx->cal_profile;
        return 1;
    }
    p = hid_get_profile();
    if (p) {
        *out = *p;
        return 1;
    }
    if (ctx->cal_have_profile) {
        *out = ctx->cal_profile;
        return 1;
    }
    memset(out, 0, sizeof(*out));
    out->struct_size = (uint32_t)sizeof(*out);
    out->format_version = 1u;
    out->channel_count = 8u;
    out->rate[0] = out->rate[1] = out->rate[2] = out->rate[3] = 1.0f;
    out->src_axis[0] = 0u;
    out->src_axis[1] = 1u;
    out->src_axis[2] = 2u;
    out->src_axis[3] = 3u;
    return 0;
}

static int ui_cal_apply_edit(struct ui_ctx *ctx, hid_profile *p, int ch, int field, int dir,
                             mt_tick_t tick) {
    float v;
    if (!ctx || !p || ch < 0 || ch >= 4)
        return 0;
    if (field == 0) {
        v = p->deadband[ch] + (float)dir * 0.01f;
        if (v < 0.0f)
            v = 0.0f;
        if (v > 0.30f)
            v = 0.30f;
        p->deadband[ch] = v;
    } else if (field == 1) {
        v = p->trim[ch] + (float)dir * 0.01f;
        if (v < -0.5f)
            v = -0.5f;
        if (v > 0.5f)
            v = 0.5f;
        p->trim[ch] = v;
    } else if (field == 2) {
        p->invert[ch] = p->invert[ch] ? 0u : 1u;
    } else {
        return 0;
    }
    (void)tick;
    return 1;
}

void ui_cal_edit_adjust(struct ui_ctx *ctx, ui_state *st, int edit_row, int dir, mt_tick_t tick) {
    hid_profile prof;
    int axis_idx, field, ch, changed = 0;
    if (!ctx || !st || dir == 0)
        return;
    if (edit_row < 0 || edit_row >= (int)UI_CAL_EDIT_ROWS)
        return;
    axis_idx = edit_row / 3;
    field = edit_row % 3;
    ch = (int)g_ui_cal_ch[axis_idx];
    if (ctx->cal_running && ctx->cal_have_profile) {
        changed = ui_cal_apply_edit(ctx, &ctx->cal_profile, ch, field, dir, tick);
        if (changed) {
            ctx->cal_profile_dirty = 1u;
            ctx->cal_edit_row = (uint8_t)edit_row;
            ui_cal_recompute_live(ctx);
            ui_emit_event(ctx, UI_EVT_VALUE_CHANGED, 0x8400u + (uint32_t)edit_row, (uint32_t)dir,
                          tick);
            st->state_rev++;
        }
        return;
    }
    if (!hid_get_profile())
        return;
    prof = *hid_get_profile();
    changed = ui_cal_apply_edit(ctx, &prof, ch, field, dir, tick);
    if (changed) {
        if (hid_set_profile(&prof) == 0) {
            if (ctx->cal_have_profile) {
                ctx->cal_profile = prof;
            }
            ctx->cal_profile_dirty = 1u;
            ui_cal_recompute_live(ctx);
            ui_emit_event(ctx, UI_EVT_VALUE_CHANGED,
                          0x1000u + 2u * 0x100u + (uint32_t)(4 + axis_idx + field * 4),
                          (uint32_t)dir, tick);
            st->state_rev++;
        }
    }
}

void ui_cal_profile_reset(struct ui_ctx *ctx, ui_state *st, mt_tick_t tick) {
    hid_profile prof;
    int i;
    if (!ctx || !st)
        return;
    if (!ui_cal_profile_get(ctx, &prof))
        return;
    for (i = 0; i < 4; i++) {
        prof.src_axis[i] = (uint8_t)i;
        prof.invert[i] = 0u;
        prof.deadband[i] = 0.0f;
        prof.trim[i] = 0.0f;
        prof.min[i] = 0.0f;
        prof.max[i] = 0.0f;
        prof.center[i] = 0.0f;
        ctx->cal_map_src[i] = (uint8_t)i;
        ctx->cal_map_sign[i] = 1;
    }
    if (hid_set_profile(&prof) != 0)
        return;
    if (ctx->cal_have_profile)
        ctx->cal_profile = prof;
    ctx->cal_profile_dirty = 0u;
    ui_cal_recompute_live(ctx);
    ui_emit_event(ctx, UI_EVT_VALUE_CHANGED, 0x1216u, 0u, tick);
    ui_request(ctx, st, UI_REQ_CALIBRATION_SAVE | UI_REQ_SAVE_HID_PROFILE, tick);
    st->state_rev++;
}

void ui_settings_step(struct ui_ctx *ctx, ui_state *st, uint16_t row, int dir, mt_tick_t tick) {
    ui_settings s;
    ui_row_meta meta;
    char tmp[8];
    int changed = 0;
    if (!ctx || !st || dir == 0)
        return;
    ui_settings_row_get(ctx, st, (int)st->tab, row, tmp, sizeof(tmp), &meta);
    if (meta.disabled || meta.action || !meta.arrows)
        return;
    s = ctx->settings;
    switch (st->tab) {
    case 0: /* UI */
        switch (row) {
        case 0:
            s.lang = s.lang ? 0u : 1u;
            changed = 1;
            break;
        case 1:
            s.units = s.units ? 0u : 1u;
            changed = 1;
            break;
        case 2:
            s.hud_scale_pct = ui_cycle_scale(s.hud_scale_pct, dir);
            changed = 1;
            break;
        case 3:
            s.osd_alpha_pct = (uint8_t)ui_clamp_int((int)s.osd_alpha_pct + dir * 5, 0, 100);
            changed = 1;
            break;
        case 4:
            s.show_hints = s.show_hints ? 0u : 1u;
            changed = 1;
            break;
        case 5:
            s.show_fps = s.show_fps ? 0u : 1u;
            changed = 1;
            break;
        case 6:
            /* T-098 / Q14: индикаторы стиков перенесены в «Интерфейс». */
            s.show_stick_indicators = s.show_stick_indicators ? 0u : 1u;
            changed = 1;
            break;
        default:
            break;
        }
        break;
    case 1: /* GFX: реальные настройки графики/окна/OSD/HUD (T-098) */
        switch (row) {
        case 0:
            ctx->gfx_res_idx = (uint8_t)(((int)ctx->gfx_res_idx + 4 + (dir > 0 ? 1 : -1)) % 4);
            changed = 2;
            break;
        case 1:
            ctx->gfx_window_mode =
                (uint8_t)(((int)ctx->gfx_window_mode + 3 + (dir > 0 ? 1 : -1)) % 3);
            changed = 2;
            break;
        case 2:
            ctx->gfx_quality = (uint8_t)(((int)ctx->gfx_quality + 3 + (dir > 0 ? 1 : -1)) % 3);
            changed = 2;
            break;
        case 3:
            ctx->gfx_vsync = ctx->gfx_vsync ? 0u : 1u;
            changed = 2;
            break;
        case 4:
            ctx->gfx_hud = ctx->gfx_hud ? 0u : 1u;
            changed = 2;
            break;
        case 5:
            ctx->gfx_osd = ctx->gfx_osd ? 0u : 1u;
            changed = 2;
            break;
        case 6:
            ctx->a11y_osd_readable = ctx->a11y_osd_readable ? 0u : 1u;
            changed = 2;
            break;
        case 7:
            /* Q7: профиль камеры не подключается; строка disabled. */
            break;
        case 8:
            ctx->a11y_scanlines = ctx->a11y_scanlines ? 0u : 1u;
            changed = 2;
            break;
        case 9:
            ctx->a11y_crt = (uint8_t)(((int)ctx->a11y_crt + 3 + (dir > 0 ? 1 : -1)) % 3);
            changed = 2;
            break;
        default:
            break;
        }
        if (changed == 2) {
            st->dirty = 1u;
            st->flags |= UI_STATE_FLAG_DIRTY;
        }
        break;
    case 2: /* INPUT: per-axis deadzone/trim/invert rows 4..15 (T-099, Q10/Q11) */
        switch (row) {
        case 1:
            s.stick_mode = (uint8_t)(((int)s.stick_mode + (dir > 0 ? 1 : 3)) & 3);
            changed = 1;
            break;
        case 4:
        case 5:
        case 6:
        case 7:
            ui_cal_edit_adjust(ctx, st, (int)(row - 4u) * 3, dir, tick);
            return;
        case 8:
        case 9:
        case 10:
        case 11:
            ui_cal_edit_adjust(ctx, st, (int)(row - 8u) * 3 + 1, dir, tick);
            return;
        case 12:
        case 13:
        case 14:
        case 15:
            ui_cal_edit_adjust(ctx, st, (int)(row - 12u) * 3 + 2, dir, tick);
            return;
        case 17:
            s.repeat_delay_ms = (uint16_t)((int)s.repeat_delay_ms + dir * 25);
            changed = 1;
            break;
        case 18:
            s.repeat_rate_ms = (uint16_t)((int)s.repeat_rate_ms + dir * 10);
            changed = 1;
            break;
        default:
            break;
        }
        break;
    case 3: /* DRONE */
        if (row == 0) {
            int n = (int)st->drone_preset_id + dir;
            if (n < 0)
                n = 2;
            if (n > 2)
                n = 0;
            if ((uint32_t)n != st->drone_preset_id) {
                st->drone_preset_id = (uint32_t)n;
                st->dirty = 1u;
                st->flags |= UI_STATE_FLAG_DIRTY;
                st->state_rev++;
                ui_request(ctx, st, UI_REQ_APPLY_PRESET, tick);
                ui_emit_event(ctx, UI_EVT_VALUE_CHANGED, 0x1300u, (uint32_t)n, tick);
            }
            return;
        }
        if (row == 2) {
            /* T-098 / Q13: мощность VTX редактируется (23/27/30 dBm). */
            static const uint8_t vals[3] = {23u, 27u, 30u};
            uint8_t cur = ui_vtx_power_effective(ctx, st);
            int idx = 1;
            if (cur == 23u)
                idx = 0;
            else if (cur == 30u)
                idx = 2;
            idx += (dir > 0) ? 1 : -1;
            if (idx < 0)
                idx = 2;
            if (idx > 2)
                idx = 0;
            ctx->vtx_power_override = 1u;
            ctx->vtx_power_dbm = vals[idx];
            st->dirty = 1u;
            st->flags |= UI_STATE_FLAG_DIRTY;
            st->state_rev++;
            ui_emit_event(ctx, UI_EVT_VALUE_CHANGED, 0x1302u, (uint32_t)vals[idx], tick);
            return;
        }
        return;
    case 4: /* A11Y (T-098 / Q14: без дублей HUD scale/hints/stick indicators) */
        switch (row) {
        case 0:
            ctx->a11y_osd_readable = ctx->a11y_osd_readable ? 0u : 1u;
            changed = 2;
            break;
        case 1:
            ctx->a11y_flicker_reduce = ctx->a11y_flicker_reduce ? 0u : 1u;
            changed = 2;
            break;
        case 2:
            ctx->a11y_scanlines = ctx->a11y_scanlines ? 0u : 1u;
            changed = 2;
            break;
        case 3:
            ctx->a11y_crt = (uint8_t)(((int)ctx->a11y_crt + 3 + (dir > 0 ? 1 : -1)) % 3);
            changed = 2;
            break;
        case 4:
            ctx->a11y_flashes = ctx->a11y_flashes ? 0u : 1u;
            changed = 2;
            break;
        case 5:
            s.osd_alpha_pct = (uint8_t)ui_clamp_int((int)s.osd_alpha_pct + dir * 5, 0, 100);
            changed = 1;
            break;
        default:
            break;
        }
        break;
    case 5: /* SYS */
        break;
    default:
        break;
    }
    if (changed == 1) {
        (void)ui_settings_set_and_apply(ctx, st, &s, tick);
        ui_emit_event(ctx, UI_EVT_VALUE_CHANGED,
                      (uint32_t)(0x1000u + (uint32_t)st->tab * 0x100u + row), (uint32_t)dir, tick);
        st->state_rev++;
    } else if (changed == 2) {
        ui_emit_event(ctx, UI_EVT_VALUE_CHANGED,
                      (uint32_t)(0x1000u + (uint32_t)st->tab * 0x100u + row), (uint32_t)dir, tick);
        st->state_rev++;
    }
}

void ui_settings_activate(struct ui_ctx *ctx, ui_state *st, uint16_t row, mt_tick_t tick) {
    ui_row_meta meta;
    char tmp[8];
    if (!ctx || !st)
        return;
    ui_settings_row_get(ctx, st, (int)st->tab, row, tmp, sizeof(tmp), &meta);
    if (meta.disabled)
        return;
    if (meta.action) {
        if (st->tab == 2 && row == 2) {
            ui_request(ctx, st, UI_REQ_CALIBRATION_BEGIN, tick);
            (void)ui_go(ctx, st, UI_SCREEN_CALIBRATION, tick);
            return;
        }
        if (st->tab == 2 && row == 3) {
            (void)ui_go(ctx, st, UI_SCREEN_BINDINGS, tick);
            return;
        }
        if (st->tab == 2 && row == 16) {
            ui_cal_profile_reset(ctx, st, tick);
            return;
        }
        if (st->tab == 5 && row == 4) {
            ctx->licenses_scroll =
                (uint8_t)((ctx->licenses_scroll >= 2u) ? 0u : (ctx->licenses_scroll + 1u));
            ui_emit_event(ctx, UI_EVT_VALUE_CHANGED, 0x1504u, ctx->licenses_scroll, tick);
            st->state_rev++;
            return;
        }
        if (st->tab == 5 && row == 5) {
            ui_settings d;
            ui_gfx_settings gd;
            /* T-098 / Q15: сброс только настроек settings_ui.json (UI+графика+
             * VTX-power); калибровка (settings_calibration.json, T-099) отдельно. */
            (void)ui_settings_defaults(&d);
            (void)ui_settings_set_and_apply(ctx, st, &d, tick);
            ui_gfx_defaults(&gd);
            ui_gfx_set(ctx, &gd);
            ctx->a11y_flicker_reduce = 1u;
            ctx->a11y_flashes = 1u;
            ctx->vtx_power_override = 0u;
            ctx->vtx_power_dbm = ctx->vtx_preset_dbm;
            ui_emit_event(ctx, UI_EVT_VALUE_CHANGED, 0x1505u, 0u, tick);
            st->state_rev++;
            return;
        }
        if (st->tab == 5 && row == 6) {
            (void)ui_open_modal(ctx, st, UI_MODAL_CONFIRM_QUIT_APP, tick);
            return;
        }
        if (st->tab == 3 && row == 8) {
            /* T-102 (PP5, Q9): переключение моста Betaflight Configurator.
             * Приватный id события 0x1308 ловит mt_app (контракт ui_layer.h
             * не меняется; pending_request не используется). */
            if (!ctx->bf_bridge_available)
                return;
            ui_emit_event(ctx, UI_EVT_VALUE_CHANGED, 0x1308u, ctx->bf_bridge_running ? 1u : 0u,
                          tick);
            st->state_rev++;
            return;
        }
        return;
    }
    if (meta.arrows)
        ui_settings_step(ctx, st, row, 1, tick);
}

void ui_settings_apply_action(struct ui_ctx *ctx, ui_state *st, uint16_t row, mt_tick_t tick) {
    ui_settings_activate(ctx, st, row, tick);
}

/* ------------------------------------------------------------------ calibration */

#define UI_CAL_LIVE_CAP 16

static float ui_cal_clampf(float v, float lo, float hi) {
    if (!(v == v))
        return 0.0f;
    if (v < lo)
        return lo;
    if (v > hi)
        return hi;
    return v;
}

static void ui_cal_axis_range(const hid_profile *p, int axis, int32_t *lmin, int32_t *lmax) {
    if (p && axis >= 0 && axis < (int)p->layout.axis_count &&
        p->layout.axis[axis].logical_max > p->layout.axis[axis].logical_min) {
        *lmin = p->layout.axis[axis].logical_min;
        *lmax = p->layout.axis[axis].logical_max;
    } else {
        *lmin = 0;
        *lmax = 2047;
    }
}

static float ui_cal_norm_axis(int32_t raw, int32_t lmin, int32_t lmax) {
    int64_t den = (int64_t)lmax - (int64_t)lmin;
    float x;
    if (den <= 0)
        return 0.0f;
    x = ((float)((int64_t)raw - (int64_t)lmin) / (float)den) * 2.0f - 1.0f;
    return ui_cal_clampf(x, -1.0f, 1.0f);
}

static uint32_t ui_cal_popcount8(uint8_t m) {
    uint32_t c = 0u;
    while (m) {
        c += (uint32_t)(m & 1u);
        m >>= 1;
    }
    return c;
}

int ui_cal_next_dir(const struct ui_ctx *ctx) {
    int c;
    if (!ctx)
        return -1;
    for (c = 0; c < 4; c++) {
        if ((ctx->cal_dir_done & (uint8_t)(1u << c)) == 0u)
            return c;
    }
    return -1;
}

static float ui_cal_channel_value(const struct ui_ctx *ctx, const hid_profile *prof, int c,
                                  const hid_raw_sample *r) {
    int axis;
    int32_t lmin, lmax, raw;
    float x0, mn, mx, ce, x1, x2, x3, x4, x5, x6;
    float d, e, rate, tr;

    if (!prof || !r || c < 0 || c >= 4)
        return 0.0f;
    axis = (int)prof->src_axis[c];
    if (axis < 0 || axis >= (int)HID_MAX_AXES || axis == 0xFF)
        axis = c;
    ui_cal_axis_range(prof, axis, &lmin, &lmax);
    if (axis < (int)r->axis_count)
        raw = r->axis_raw[axis];
    else
        raw = (int32_t)(((int64_t)lmin + (int64_t)lmax) / 2);
    x0 = ui_cal_norm_axis(raw, lmin, lmax);
    mn = prof->min[c];
    mx = prof->max[c];
    ce = prof->center[c];
    if (ctx && ctx->cal_running && ctx->cal.has_center && axis < (int)ctx->cal.axis_count) {
        ce = ui_cal_norm_axis(ctx->cal.center[axis], lmin, lmax);
        if (ctx->cal.max[axis] > ctx->cal.min[axis]) {
            mn = ui_cal_norm_axis(ctx->cal.min[axis], lmin, lmax);
            mx = ui_cal_norm_axis(ctx->cal.max[axis], lmin, lmax);
        } else {
            mn = -1.0f;
            mx = 1.0f;
        }
        if (ce < mn)
            mn = ce;
        if (ce > mx)
            mx = ce;
    }
    if (!(mn < mx)) {
        mn = -1.0f;
        mx = 1.0f;
        ce = 0.0f;
    } else if (!(ce >= mn && ce <= mx)) {
        ce = (mn + mx) * 0.5f;
    }
    if (x0 < ce) {
        float den = ce - mn;
        x1 = (den > 0.0f) ? (x0 - ce) / den : 0.0f;
    } else {
        float den = mx - ce;
        x1 = (den > 0.0f) ? (x0 - ce) / den : 0.0f;
    }
    x1 = ui_cal_clampf(x1, -1.0f, 1.0f);
    x2 = prof->invert[c] ? -x1 : x1;
    d = ui_cal_clampf(prof->deadband[c], 0.0f, 0.5f);
    if ((x2 < 0.0f ? -x2 : x2) <= d) {
        x3 = 0.0f;
    } else {
        float sgn = x2 < 0.0f ? -1.0f : 1.0f;
        x3 = sgn * ((x2 < 0.0f ? -x2 : x2) - d) / (1.0f - d);
    }
    e = ui_cal_clampf(prof->expo[c], 0.0f, 1.0f);
    x4 = x3 * (1.0f - e) + x3 * x3 * x3 * e;
    rate = prof->rate[c];
    if (rate == 0.0f)
        rate = 1.0f;
    rate = ui_cal_clampf(rate, 0.1f, 2.0f);
    x5 = ui_cal_clampf(x4 * rate, -1.0f, 1.0f);
    tr = ui_cal_clampf(prof->trim[c], -0.5f, 0.5f);
    x6 = ui_cal_clampf(x5 + tr, -1.0f, 1.0f);
    return x6;
}

/* Живые значения каналов для мастера калибровки: применяет текущую калибровку
 * (центр/края/маппинг/инверсию/deadzone/trim), поэтому после «установить центр»
 * бары и крестики сразу центральные (8i5). */
static void ui_cal_live_from_raw(const struct ui_ctx *ctx, const hid_raw_sample *r, float out[4]) {
    hid_profile prof;
    const hid_profile *src = NULL;
    int c;
    if (!ctx || !r)
        return;
    if (ctx->cal_have_profile)
        src = &ctx->cal_profile;
    else
        src = hid_get_profile();
    if (src) {
        prof = *src;
    } else {
        memset(&prof, 0, sizeof(prof));
        prof.struct_size = (uint32_t)sizeof(prof);
        prof.layout.axis_count = 0u;
        for (c = 0; c < 4; c++) {
            prof.src_axis[c] = (uint8_t)c;
            prof.rate[c] = 1.0f;
        }
    }
    for (c = 0; c < 4; c++) {
        if (prof.src_axis[c] == 0xFFu || prof.src_axis[c] >= HID_MAX_AXES)
            prof.src_axis[c] = (uint8_t)c;
        out[c] = ui_cal_channel_value(ctx, &prof, c, r);
    }
}

static void ui_cal_apply_live(struct ui_ctx *ctx, const hid_raw_sample *r) {
    float live[4];
    int c;
    ui_cal_live_from_raw(ctx, r, live);
    for (c = 0; c < 4; c++)
        ctx->hid_ch[c] = live[c];
}

static void ui_cal_recompute_live(struct ui_ctx *ctx) {
    if (!ctx || !ctx->cal_have_raw)
        return;
    ui_cal_apply_live(ctx, &ctx->cal_last_raw);
}

static void ui_cal_reset_edges(struct ui_ctx *ctx) {
    memset(ctx->cal_edge_seen, 0, sizeof(ctx->cal_edge_seen));
    memset(ctx->cal_edge_min, 0, sizeof(ctx->cal_edge_min));
    memset(ctx->cal_edge_max, 0, sizeof(ctx->cal_edge_max));
    ctx->cal_capture_mask = 0u;
    ctx->cal.samples = 0u;
    memset(ctx->cal.min, 0, sizeof(ctx->cal.min));
    memset(ctx->cal.max, 0, sizeof(ctx->cal.max));
}

static void ui_cal_reset_dir_map(struct ui_ctx *ctx) {
    int i;
    for (i = 0; i < 4; i++) {
        ctx->cal_map_src[i] = 0xFFu;
        ctx->cal_map_sign[i] = 1;
        if (ctx->cal_have_profile) {
            ctx->cal_profile.src_axis[i] = (uint8_t)i;
            ctx->cal_profile.invert[i] = 0u;
        }
    }
    ctx->cal_dir_done = 0u;
    ctx->cal_dir_need_release = 0u;
    ctx->cal_dir_cand_axis = 0xFFu;
    ctx->cal_dir_cand_sign = 1;
    ctx->cal_dir_cand_tick = 0u;
    ctx->cal_dir_cand_val = 0.0f;
}

static void ui_cal_reset_step(struct ui_ctx *ctx, uint8_t step, mt_tick_t tick) {
    ctx->cal_step = step;
    ctx->cal_step_tick = tick;
    ctx->cal_prev_step_emit = 0u;
    if (step < UI_CAL_STEP_COUNT)
        ctx->cal_status[step] = 0u;
    if (step == 2u)
        ui_cal_reset_edges(ctx);
    else if (step == 3u)
        ui_cal_reset_dir_map(ctx);
    else if (step == 4u)
        ctx->cal_edit_row = 0u;
}

static void ui_cal_mark_done(struct ui_ctx *ctx, uint8_t step, mt_tick_t tick) {
    if (step < UI_CAL_STEP_COUNT && ctx->cal_status[step] != 1u) {
        ctx->cal_status[step] = 1u;
        ui_emit_event(ctx, UI_EVT_CALIBRATION_STEP, step, 1u, tick);
    }
}

void ui_calibration_enter(struct ui_ctx *ctx, ui_state *st, mt_tick_t tick) {
    uint32_t i;
    const hid_profile *p;
    (void)st;
    if (!ctx)
        return;
    ctx->cal_running = 1u;
    ctx->cal_step = 0u;
    for (i = 0u; i < UI_CAL_STEP_COUNT; i++)
        ctx->cal_status[i] = 0u;
    ctx->cal_timeout = 0u;
    ctx->cal_step_tick = tick;
    ctx->cal_capture_mask = 0u;
    ctx->cal_dir_done = 0u;
    ctx->cal_dir_need_release = 0u;
    ctx->cal_dir_cand_axis = 0xFFu;
    ctx->cal_dir_cand_sign = 1;
    ctx->cal_dir_cand_tick = 0u;
    ctx->cal_dir_cand_val = 0.0f;
    ctx->cal_edit_row = 0u;
    ctx->cal_profile_dirty = 0u;
    ctx->cal_last_raw_tick = 0u;
    ctx->cal_drift_permille = 0;
    ctx->cal_have_raw = 0u;
    ctx->cal_prev_step_emit = 0u;
    memset(ctx->cal_edge_seen, 0, sizeof(ctx->cal_edge_seen));
    memset(ctx->cal_edge_min, 0, sizeof(ctx->cal_edge_min));
    memset(ctx->cal_edge_max, 0, sizeof(ctx->cal_edge_max));
    memset(ctx->cal_map_src, 0xFF, sizeof(ctx->cal_map_src));
    memset(ctx->cal_map_sign, 0, sizeof(ctx->cal_map_sign));
    memset(ctx->hid_ch, 0, sizeof(ctx->hid_ch));
    ctx->hid_connected = 0u;
    ui_hid_name_refresh(ctx, tick);
    memset(&ctx->cal_last_raw, 0, sizeof(ctx->cal_last_raw));
    memset(&ctx->cal, 0, sizeof(ctx->cal));
    hid_calibration_begin(&ctx->cal);
    p = hid_get_profile();
    if (p) {
        ctx->cal_profile = *p;
        ctx->cal_have_profile = 1u;
    } else {
        memset(&ctx->cal_profile, 0, sizeof(ctx->cal_profile));
        ctx->cal_have_profile = 0u;
    }
    for (i = 0u; i < 4u; i++) {
        ctx->cal_map_src[i] = ctx->cal_profile.src_axis[i];
        ctx->cal_map_sign[i] = ctx->cal_profile.invert[i] ? -1 : 1;
    }
    ui_emit_event(ctx, UI_EVT_CALIBRATION_STEP, 0u, 0u, tick);
}

void ui_calibration_advance(struct ui_ctx *ctx, ui_state *st, int dir, mt_tick_t tick) {
    (void)st;
    if (!ctx || !ctx->cal_running)
        return;
    if (dir == 0)
        return;
    if (dir > 0) {
        if (ctx->cal_step + 1u < UI_CAL_STEP_COUNT) {
            uint8_t old = ctx->cal_step;
            ui_cal_mark_done(ctx, old, tick);
            ui_cal_reset_step(ctx, (uint8_t)(old + 1u), tick);
            ui_emit_event(ctx, UI_EVT_CALIBRATION_STEP, ctx->cal_step, 0u, tick);
        }
    } else {
        if (ctx->cal_step > 0u) {
            ui_cal_reset_step(ctx, (uint8_t)(ctx->cal_step - 1u), tick);
            ui_emit_event(ctx, UI_EVT_CALIBRATION_STEP, ctx->cal_step, 0u, tick);
        }
    }
}

static void ui_cal_expand_margin(const hid_profile *prof, hid_calibration *c) {
    int ch;
    for (ch = 0; ch < 4; ch++) {
        int axis = prof ? (int)prof->src_axis[ch] : ch;
        int32_t lmin, lmax, span, margin, lo, hi;
        if (axis < 0 || axis >= (int)HID_MAX_AXES || axis >= (int)c->axis_count)
            continue;
        if (c->max[axis] <= c->min[axis])
            continue;
        ui_cal_axis_range(prof, axis, &lmin, &lmax);
        span = c->max[axis] - c->min[axis];
        margin = (int32_t)((float)span * 0.03f);
        if (margin < 1)
            margin = 1;
        lo = c->min[axis] - margin;
        hi = c->max[axis] + margin;
        if (lo < lmin)
            lo = lmin;
        if (hi > lmax)
            hi = lmax;
        c->min[axis] = lo;
        c->max[axis] = hi;
        if (c->center[axis] < lo)
            c->center[axis] = lo;
        if (c->center[axis] > hi)
            c->center[axis] = hi;
    }
}

void ui_calibration_next(struct ui_ctx *ctx, ui_state *st, mt_tick_t tick) {
    if (!ctx || !st || !ctx->cal_running)
        return;
    switch (ctx->cal_step) {
    case 0:
        ui_calibration_advance(ctx, st, 1, tick);
        break;
    case 1: {
        if (!ctx->cal_have_raw || ctx->cal_last_raw.axis_count == 0u) {
            ctx->cal_status[1] = 2u;
            ui_emit_event(ctx, UI_EVT_CALIBRATION_STEP, 1u, 2u, tick);
            break;
        }
        hid_calibration_capture_center(&ctx->cal, &ctx->cal_last_raw);
        ui_cal_recompute_live(ctx);
        ui_cal_mark_done(ctx, 1u, tick);
        ui_emit_event(ctx, UI_EVT_CALIBRATION_CAPTURE, 0u, 4u, tick);
        ui_calibration_advance(ctx, st, 1, tick);
        break;
    }
    case 2: {
        uint32_t cnt = ui_cal_popcount8(ctx->cal_capture_mask);
        ui_cal_mark_done(ctx, 2u, tick);
        ui_emit_event(ctx, UI_EVT_CALIBRATION_CAPTURE, 1u, cnt > 4u ? 4u : (cnt ? cnt : 4u), tick);
        ui_calibration_advance(ctx, st, 1, tick);
        break;
    }
    case 3:
        ui_cal_mark_done(ctx, 3u, tick);
        ui_emit_event(ctx, UI_EVT_CALIBRATION_CAPTURE, 3u, ui_cal_popcount8(ctx->cal_dir_done),
                      tick);
        ui_calibration_advance(ctx, st, 1, tick);
        break;
    case 4:
        ui_cal_mark_done(ctx, 4u, tick);
        ui_calibration_advance(ctx, st, 1, tick);
        break;
    case 5: {
        int rc = 0;
        hid_profile prof;
        hid_report_layout layout;
        hid_calibration calcopy;
        const hid_profile *cur = hid_get_profile();
        if (ctx->cal_have_profile)
            prof = ctx->cal_profile;
        else if (cur)
            prof = *cur;
        else
            memset(&prof, 0, sizeof(prof));
        if (prof.layout.axis_count == 0u && cur)
            prof.layout = cur->layout;
        layout = prof.layout;
        calcopy = ctx->cal;
        ui_cal_expand_margin(&prof, &calcopy);
        rc = hid_calibration_finish(&calcopy, &layout, &prof);
        if (rc == 0)
            rc = hid_set_profile(&prof);
        if (rc < 0) {
            ctx->cal_status[5] = 2u;
            ui_emit_event(ctx, UI_EVT_CALIBRATION_STEP, 5u, 2u, tick);
            ui_emit_event(ctx, UI_EVT_CALIBRATION_COMPLETED, 2u, 0u, tick);
            break; /* stay running: user may retry/back/cancel */
        }
        ctx->cal_profile = prof;
        ctx->cal_profile_dirty = 0u;
        ui_cal_mark_done(ctx, 5u, tick);
        ui_request(ctx, st, UI_REQ_CALIBRATION_SAVE | UI_REQ_SAVE_HID_PROFILE, tick);
        ui_emit_event(ctx, UI_EVT_CALIBRATION_COMPLETED, 0u, 0u, tick);
        ctx->cal_running = 0u;
        ui_return_from_sub(ctx, st, tick);
        break;
    }
    default:
        break;
    }
}

void ui_calibration_retry(struct ui_ctx *ctx, ui_state *st, mt_tick_t tick) {
    (void)st;
    if (!ctx || !ctx->cal_running)
        return;
    ctx->cal_step_tick = tick;
    ctx->cal_timeout = 0u;
    if (ctx->cal_step < UI_CAL_STEP_COUNT) {
        ctx->cal_status[ctx->cal_step] = 0u;
        if (ctx->cal_step == 1u) {
            ctx->cal.has_center = 0u;
            memset(ctx->cal.center, 0, sizeof(ctx->cal.center));
        } else if (ctx->cal_step == 2u) {
            ui_cal_reset_edges(ctx);
        } else if (ctx->cal_step == 3u) {
            ui_cal_reset_dir_map(ctx);
        } else if (ctx->cal_step == 4u) {
            ctx->cal_edit_row = 0u;
        }
    }
    ui_emit_event(ctx, UI_EVT_CALIBRATION_STEP, ctx->cal_step, 0u, tick);
}

void ui_calibration_cancel(struct ui_ctx *ctx, ui_state *st, mt_tick_t tick) {
    if (!ctx || !st)
        return;
    ctx->cal_running = 0u;
    ctx->cal_timeout = 0u;
    ctx->cal_profile_dirty = 0u;
    ui_request(ctx, st, UI_REQ_CALIBRATION_CANCEL, tick);
    ui_emit_event(ctx, UI_EVT_CALIBRATION_COMPLETED, 1u, 0u, tick);
    ui_return_from_sub(ctx, st, tick);
}

static void ui_cal_step2_capture(struct ui_ctx *ctx, uint32_t tick) {
    uint8_t mask = 0u;
    uint32_t cnt;
    int i;
    int axes = (int)ctx->cal.axis_count;
    if (axes > (int)HID_MAX_AXES)
        axes = (int)HID_MAX_AXES;
    for (i = 0; i < axes; i++) {
        int32_t lmin, lmax, span, thresh;
        ui_cal_axis_range(&ctx->cal_profile, i, &lmin, &lmax);
        span = ctx->cal.max[i] - ctx->cal.min[i];
        thresh = (int32_t)((float)(lmax - lmin) * UI_CAL_EDGE_SPAN_FRAC);
        if (thresh < 4)
            thresh = 4;
        if (span >= thresh)
            mask |= (uint8_t)(1u << i);
    }
    if (mask != ctx->cal_capture_mask) {
        ctx->cal_capture_mask = mask;
        cnt = ui_cal_popcount8(mask);
        ui_emit_event(ctx, UI_EVT_CALIBRATION_CAPTURE, 1u, cnt > 4u ? 4u : cnt, tick);
        if (cnt >= 4u)
            ui_cal_mark_done(ctx, 2u, tick);
    }
}

static float ui_cal_deflection(const struct ui_ctx *ctx, int axis, int32_t raw, int8_t *sign) {
    int32_t lmin, lmax, center, ref;
    float t;
    ui_cal_axis_range(&ctx->cal_profile, axis, &lmin, &lmax);
    center = ctx->cal.center[axis];
    if (raw >= center) {
        if (ctx->cal.max[axis] > center)
            ref = ctx->cal.max[axis] - center;
        else if (lmax > center)
            ref = lmax - center;
        else
            ref = 1;
        t = (float)(raw - center) / (float)ref;
        if (t < 0.0f)
            t = 0.0f;
        if (t > 1.0f)
            t = 1.0f;
        if (sign)
            *sign = 1;
    } else {
        if (ctx->cal.min[axis] < center)
            ref = center - ctx->cal.min[axis];
        else if (center > lmin)
            ref = center - lmin;
        else
            ref = 1;
        t = (float)(raw - center) / (float)ref;
        if (t > 0.0f)
            t = 0.0f;
        if (t < -1.0f)
            t = -1.0f;
        if (sign)
            *sign = -1;
    }
    return t;
}

static void ui_cal_step3_sample(struct ui_ctx *ctx, const hid_raw_sample *r, mt_tick_t tick) {
    int axes = (int)r->axis_count;
    int i;
    int best_axis = -1;
    int8_t best_sign = 1;
    float best_abs = 0.0f;
    int d;
    if (axes > (int)HID_MAX_AXES)
        axes = (int)HID_MAX_AXES;
    if (!ctx->cal.has_center)
        return;

    if (ctx->cal_dir_need_release) {
        for (i = 0; i < axes; i++) {
            int8_t sg = 1;
            float t = ui_cal_deflection(ctx, i, r->axis_raw[i], &sg);
            float a = t < 0.0f ? -t : t;
            if (a > best_abs)
                best_abs = a;
        }
        if (best_abs < UI_CAL_DIR_RELEASE_LEVEL) {
            ctx->cal_dir_need_release = 0u;
            ctx->cal_dir_cand_axis = 0xFFu;
        }
        return;
    }

    for (i = 0; i < axes; i++) {
        int8_t sg = 1;
        float t = ui_cal_deflection(ctx, i, r->axis_raw[i], &sg);
        float a = t < 0.0f ? -t : t;
        if (a > best_abs) {
            best_abs = a;
            best_axis = i;
            best_sign = sg;
        }
    }
    if (best_axis < 0 || best_abs < UI_CAL_DIR_HOLD_LEVEL) {
        ctx->cal_dir_cand_axis = 0xFFu;
        return;
    }
    d = ui_cal_next_dir(ctx);
    if (d < 0)
        return;
    /* reject an axis already assigned to another direction */
    for (i = 0; i < 4; i++) {
        if (i != d && (ctx->cal_dir_done & (uint8_t)(1u << i)) != 0u &&
            (int)ctx->cal_map_src[i] == best_axis) {
            ctx->cal_dir_cand_axis = 0xFFu;
            return;
        }
    }
    if (ctx->cal_dir_cand_axis != (uint8_t)best_axis || ctx->cal_dir_cand_sign != best_sign) {
        ctx->cal_dir_cand_axis = (uint8_t)best_axis;
        ctx->cal_dir_cand_sign = best_sign;
        ctx->cal_dir_cand_tick = tick;
        ctx->cal_dir_cand_val = best_abs;
        return;
    }
    if (tick >= ctx->cal_dir_cand_tick && tick - ctx->cal_dir_cand_tick >= UI_CAL_DIR_HOLD_TICKS) {
        uint32_t cnt;
        ctx->cal_map_src[d] = (uint8_t)best_axis;
        ctx->cal_map_sign[d] = best_sign;
        if (ctx->cal_have_profile) {
            ctx->cal_profile.src_axis[d] = (uint8_t)best_axis;
            ctx->cal_profile.invert[d] = (best_sign < 0) ? 1u : 0u;
        }
        ctx->cal_dir_done |= (uint8_t)(1u << d);
        ctx->cal_dir_need_release = 1u;
        ctx->cal_dir_cand_axis = 0xFFu;
        ctx->cal_dir_cand_tick = 0u;
        ui_cal_apply_live(ctx, r);
        cnt = ui_cal_popcount8(ctx->cal_dir_done);
        ui_emit_event(ctx, UI_EVT_CALIBRATION_CAPTURE, (uint32_t)d, cnt, tick);
        if (cnt >= 4u)
            ui_cal_mark_done(ctx, 3u, tick);
    }
}

void ui_calibration_update(struct ui_ctx *ctx, ui_state *st, const ui_input_frame *in,
                           mt_tick_t tick) {
    hid_raw_sample raws[UI_CAL_LIVE_CAP];
    int n, i;
    (void)in;
    if (!ctx || !st)
        return;
    n = hid_poll_raw(raws, UI_CAL_LIVE_CAP);
    if (n < 0)
        n = 0;
    if (n > (int)UI_CAL_LIVE_CAP)
        n = (int)UI_CAL_LIVE_CAP;
    for (i = 0; i < n; i++) {
        float live[4];
        float maxdev = 0.0f;
        int c;
        const hid_raw_sample *r = &raws[i];
        ctx->cal_last_raw = *r;
        ctx->cal_have_raw = 1u;
        ctx->cal_last_raw_tick = tick;
        ctx->hid_connected = 1u;
        if (ctx->cal_running && ctx->cal_step >= 1u && ctx->cal_step <= 3u)
            hid_calibration_update(&ctx->cal, r);
        ui_cal_live_from_raw(ctx, r, live);
        for (c = 0; c < 4; c++) {
            float av;
            ctx->hid_ch[c] = live[c];
            av = (live[c] < 0.0f) ? -live[c] : live[c];
            if (av > maxdev)
                maxdev = av;
        }
        if (!ctx->cal_running)
            continue;
        ctx->cal_drift_permille = (int16_t)(maxdev * 1000.0f);
        if (ctx->cal_step == 2u && ctx->cal_status[2] == 0u) {
            ui_cal_step2_capture(ctx, (uint32_t)tick);
        } else if (ctx->cal_step == 3u && ctx->cal_status[3] == 0u) {
            ui_cal_step3_sample(ctx, r, tick);
        }
    }
    if (!ctx->cal_running)
        return;
    if (n == 0 && ctx->hid_connected && ctx->cal_have_raw && tick > ctx->cal_last_raw_tick &&
        tick - ctx->cal_last_raw_tick > (MT_TICK_HZ / 2u)) {
        ctx->hid_connected = 0u;
    }
}

/* ------------------------------------------------------------------ bindings */

/* T-100 (HR-002-8j1): функция привязывается по фронту «меньшее -> большее»
 * с приростом не меньше порога (по умолчанию 15% полного диапазона канала). */
static const char *const ui_bind_func_names[UI_BINDING_COUNT] = {
    "arm", "prearm", "mode", "flip", "beeper", "vtx_pit", "blackbox", "free_aux"};

static int ui_bind_name_to_func(const char *name) {
    int i;
    if (!name)
        return -1;
    for (i = 0; i < (int)UI_BINDING_COUNT; i++) {
        if (strcmp(name, ui_bind_func_names[i]) == 0)
            return i;
    }
    if (strcmp(name, "turtle") == 0)
        return 3;
    return -1;
}

static void ui_bind_set_name(char dst[16], const char *name) {
    size_t i = 0u;
    if (!dst || !name)
        return;
    while (i < 15u && name[i] != '\0') {
        dst[i] = name[i];
        i++;
    }
    while (i < 16u)
        dst[i++] = '\0';
}

static int16_t ui_bind_us_to_milli(uint16_t us) {
    int32_t v;
    int32_t m;
    v = (int32_t)us - (int32_t)UI_BIND_US_MIN;
    if (v < 0)
        v = 0;
    if (v > (int32_t)(UI_BIND_US_MAX - UI_BIND_US_MIN))
        v = (int32_t)(UI_BIND_US_MAX - UI_BIND_US_MIN);
    m = (v * 2000 + 550) / 1100 - 1000;
    if (m < -999)
        m = -999;
    if (m > 1000)
        m = 1000;
    return (int16_t)m;
}

static uint16_t ui_bind_milli_to_us(int16_t milli) {
    int32_t m = (int32_t)milli;
    int32_t v;
    if (m < -1000)
        m = -1000;
    if (m > 1000)
        m = 1000;
    v = (m + 1000) * 1100;
    return (uint16_t)((int32_t)UI_BIND_US_MIN + (v + 1000) / 2000);
}

static void ui_binding_fix_span(uint16_t *lo, uint16_t *hi) {
    int l = (int)*lo;
    int h = (int)*hi;
    if (l < (int)UI_BIND_US_MIN)
        l = (int)UI_BIND_US_MIN;
    if (h > (int)UI_BIND_US_MAX)
        h = (int)UI_BIND_US_MAX;
    if (h < l + (int)UI_BIND_US_MIN_SPAN)
        h = l + (int)UI_BIND_US_MIN_SPAN;
    if (h > (int)UI_BIND_US_MAX) {
        h = (int)UI_BIND_US_MAX;
        if (l > h - (int)UI_BIND_US_MIN_SPAN)
            l = h - (int)UI_BIND_US_MIN_SPAN;
    }
    *lo = (uint16_t)l;
    *hi = (uint16_t)h;
}

static const hid_switch_cfg *ui_bind_switch_for_aux(const hid_profile *p, uint8_t aux) {
    uint32_t i;
    if (!p)
        return NULL;
    for (i = 0u; i < p->switch_count && i < HID_MAX_SWITCHES; i++) {
        if (p->switches[i].aux_channel == aux)
            return &p->switches[i];
    }
    return NULL;
}

static void ui_bind_pick_source(const hid_profile *p, uint8_t aux, uint8_t *src, uint8_t *idx) {
    const hid_switch_cfg *s = ui_bind_switch_for_aux(p, aux);
    if (s) {
        *src = s->source ? 1u : 0u;
        *idx = s->index;
        return;
    }
    *src = 0u;
    *idx = (uint8_t)(4u + (aux % 4u));
}

static void ui_bindings_load_profile(struct ui_ctx *ctx) {
    const hid_profile *p = hid_get_profile();
    uint32_t i;
    int any = 0;
    if (!ctx || !p || p->switch_count == 0u)
        return;
    for (i = 0u; i < p->switch_count && i < HID_MAX_SWITCHES; i++) {
        const hid_switch_cfg *s = &p->switches[i];
        if (s->aux_channel != 0xFFu && s->aux_channel < UI_BIND_AUX_COUNT &&
            ui_bind_name_to_func(s->name) >= 0) {
            any = 1;
            break;
        }
    }
    if (!any)
        return;
    for (i = 0u; i < UI_BINDING_COUNT; i++) {
        ui_binding *b = &ctx->bindings[i];
        b->aux = 0xFFu;
        b->positions = 2u;
        b->lo = (uint16_t)UI_BIND_US_MIN;
        b->hi = (uint16_t)UI_BIND_US_MAX;
        b->set = 0u;
        b->source = 0u;
        b->index = (uint8_t)(4u + (i % 4u));
    }
    for (i = 0u; i < p->switch_count && i < HID_MAX_SWITCHES; i++) {
        const hid_switch_cfg *s = &p->switches[i];
        int f = ui_bind_name_to_func(s->name);
        ui_binding *b;
        uint16_t lo;
        uint16_t hi;
        if (f < 0 || s->aux_channel == 0xFFu || s->aux_channel >= UI_BIND_AUX_COUNT)
            continue;
        b = &ctx->bindings[f];
        b->set = 1u;
        b->aux = s->aux_channel;
        b->positions = (s->positions == 3u) ? 3u : 2u;
        b->source = s->source ? 1u : 0u;
        b->index = s->index;
        lo = ui_bind_milli_to_us(s->threshold_milli[0]);
        if (s->threshold_milli[1] > s->threshold_milli[0])
            hi = ui_bind_milli_to_us(s->threshold_milli[1]);
        else
            hi = (uint16_t)UI_BIND_US_MAX;
        ui_binding_fix_span(&lo, &hi);
        b->lo = lo;
        b->hi = hi;
    }
}

static int ui_bindings_sync_profile(struct ui_ctx *ctx, ui_state *st, mt_tick_t tick) {
    const hid_profile *cur = hid_get_profile();
    hid_profile prof;
    int changed = 0;
    uint32_t i;
    if (!ctx || !cur)
        return -1;
    prof = *cur;
    for (i = 0u; i < UI_BINDING_COUNT; i++) {
        const ui_binding *b = &ctx->bindings[i];
        int idx = -1;
        uint32_t k;
        for (k = 0u; k < prof.switch_count && k < HID_MAX_SWITCHES; k++) {
            if (ui_bind_name_to_func(prof.switches[k].name) == (int)i) {
                idx = (int)k;
                break;
            }
        }
        if (idx < 0 && b->set) {
            if (prof.switch_count >= HID_MAX_SWITCHES)
                continue;
            idx = (int)prof.switch_count++;
            memset(&prof.switches[idx], 0, sizeof(prof.switches[idx]));
            ui_bind_set_name(prof.switches[idx].name, ui_bind_func_names[i]);
            prof.switches[idx].positions = (b->positions == 3u) ? 3u : 2u;
            prof.switches[idx].source = b->source;
            prof.switches[idx].index = b->index;
            changed = 1;
        }
        if (idx >= 0) {
            hid_switch_cfg *s = &prof.switches[idx];
            uint8_t new_aux = b->set ? b->aux : 0xFFu;
            uint8_t new_pos = (b->positions == 3u) ? 3u : 2u;
            int16_t t0 = ui_bind_us_to_milli(b->lo);
            int16_t t1 = ui_bind_us_to_milli(b->hi);
            if (s->aux_channel != new_aux || s->positions != new_pos ||
                s->threshold_milli[0] != t0 || s->threshold_milli[1] != t1 ||
                (b->set && (s->source != b->source || s->index != b->index)))
                changed = 1;
            s->aux_channel = new_aux;
            s->positions = new_pos;
            s->threshold_milli[0] = t0;
            s->threshold_milli[1] = t1;
            if (b->set) {
                s->source = b->source;
                s->index = b->index;
            }
        }
    }
    if (!changed)
        return 0;
    if (hid_set_profile(&prof) != 0)
        return -1;
    ctx->bind_dirty = 1u;
    if (st) {
        st->dirty = 1u;
        st->flags |= UI_STATE_FLAG_DIRTY;
        st->state_rev++;
        ui_request(ctx, st, UI_REQ_SAVE_HID_PROFILE, tick);
    }
    return 1;
}

void ui_bindings_set_rise_threshold_permille(struct ui_ctx *ctx, uint16_t permille) {
    if (!ctx)
        return;
    if (permille < 1u)
        permille = 1u;
    if (permille > 1000u)
        permille = 1000u;
    ctx->bind_rise_permille = permille;
}

uint16_t ui_bindings_get_rise_threshold_permille(const struct ui_ctx *ctx) {
    if (!ctx)
        return (uint16_t)UI_BIND_RISE_PERMILLE_DEFAULT;
    return ctx->bind_rise_permille ? ctx->bind_rise_permille
                                   : (uint16_t)UI_BIND_RISE_PERMILLE_DEFAULT;
}

void ui_bindings_enter(struct ui_ctx *ctx, ui_state *st, mt_tick_t tick) {
    uint32_t i;
    (void)st;
    (void)tick;
    if (!ctx)
        return;
    ctx->detect_active = 0u;
    ctx->detect_timeout = 0u;
    ctx->detect_conflict = 0u;
    ctx->detect_seen = 0u;
    ctx->detect_hold_started = 0u;
    ctx->detect_sw_index = 0u;
    ctx->detect_pending_aux = 0xFFu;
    ctx->detect_conflict_aux = 0xFFu;
    ctx->detect_conflict_func = 0xFFu;
    ctx->detect_conflict_reason = 0u;
    ctx->detect_dir = 0u;
    ctx->detect_pending_lo_pos = 0u;
    ctx->detect_pending_hi_pos = 0u;
    ctx->detect_prev_switches = 0u;
    ctx->bind_aux_scroll = 0u;
    ctx->bind_aux_connected = 0u;
    ctx->bind_dirty = 0u;
    ctx->bind_edit_field = 0u;
    ctx->bind_candidate_lo = 0.0f;
    ctx->bind_candidate_hi = 0.0f;
    ctx->bind_candidate_source = 0u;
    ctx->bind_candidate_index = 4u;
    for (i = 0u; i < UI_BIND_AUX_COUNT; i++) {
        ctx->bind_aux_val[i] = 0.0f;
        ctx->bind_prev_val[i] = 0.0f;
    }
    ui_bindings_load_profile(ctx);
}

static uint8_t ui_binding_channel_used(const ui_state *st, const ui_ctx *ctx, uint8_t func,
                                       uint8_t aux) {
    uint32_t i;
    (void)st;
    for (i = 0u; i < UI_BINDING_COUNT; i++) {
        if (i == func)
            continue;
        if (ctx->bindings[i].set && ctx->bindings[i].aux == aux)
            return 1u;
    }
    return 0u;
}

static uint8_t ui_binding_channel_owner(const ui_ctx *ctx, uint8_t func, uint8_t aux) {
    uint32_t i;
    for (i = 0u; i < UI_BINDING_COUNT; i++) {
        if (i == func)
            continue;
        if (ctx->bindings[i].set && ctx->bindings[i].aux == aux)
            return (uint8_t)i;
    }
    return 0xFFu;
}

static void ui_binding_apply_pending(ui_ctx *ctx, ui_state *st, mt_tick_t tick) {
    ui_binding *b;
    uint8_t other;
    uint16_t lo;
    uint16_t hi;
    const hid_switch_cfg *sw;
    int lo_us;
    int hi_us;
    if (!ctx || ctx->detect_func >= UI_BINDING_COUNT)
        return;
    if (ctx->detect_pending_aux == 0xFFu || ctx->detect_pending_aux >= UI_BIND_AUX_COUNT) {
        /* no valid channel detected: do not assign */
        ctx->detect_active = 0u;
        ctx->detect_conflict = 0u;
        ctx->detect_timeout = 0u;
        ctx->detect_hold_started = 0u;
        ctx->detect_seen = 0u;
        ctx->detect_pending_aux = 0xFFu;
        ctx->detect_conflict_reason = 0u;
        if (st)
            st->state_rev++;
        return;
    }
    b = &ctx->bindings[ctx->detect_func];
    /* replacement: clear the previous owner of the same channel */
    other = ui_binding_channel_owner(ctx, ctx->detect_func, ctx->detect_pending_aux);
    if (other < UI_BINDING_COUNT) {
        ctx->bindings[other].set = 0u;
        ctx->bindings[other].aux = 0xFFu;
        ctx->bindings[other].positions = 2u;
        ctx->bindings[other].lo = 0u;
        ctx->bindings[other].hi = 0u;
        ui_emit_event(ctx, UI_EVT_VALUE_CHANGED, 0x2000u + other, 6u, tick);
    }
    /* диапазон по умолчанию: верхнее/среднее/нижнее положение после фронта */
    if (ctx->bind_candidate_hi > 0.35f) {
        lo_us = 1700;
        hi_us = 2100;
    } else if (ctx->bind_candidate_hi > -0.35f) {
        lo_us = 1300;
        hi_us = 1700;
    } else {
        lo_us = 1000;
        hi_us = 1300;
    }
    lo = (uint16_t)lo_us;
    hi = (uint16_t)hi_us;
    ui_binding_fix_span(&lo, &hi);
    b->lo = lo;
    b->hi = hi;
    b->aux = ctx->detect_pending_aux;
    sw = ui_bind_switch_for_aux(hid_get_profile(), b->aux);
    b->positions = (sw && sw->positions == 3u) ? 3u : 2u;
    b->source = ctx->bind_candidate_source;
    b->index = ctx->bind_candidate_index;
    b->set = 1u;
    ctx->detect_active = 0u;
    ctx->detect_conflict = 0u;
    ctx->detect_timeout = 0u;
    ctx->detect_hold_started = 0u;
    ctx->detect_seen = 0u;
    ctx->detect_pending_aux = 0xFFu;
    ctx->detect_conflict_reason = 0u;
    ctx->detect_conflict_aux = 0xFFu;
    ctx->detect_conflict_func = 0xFFu;
    (void)ui_bindings_sync_profile(ctx, st, tick);
    ui_emit_event(ctx, UI_EVT_VALUE_CHANGED, 0x2000u + ctx->detect_func, b->aux, tick);
    if (st)
        st->state_rev++;
}

void ui_bindings_start_detect(struct ui_ctx *ctx, ui_state *st, mt_tick_t tick) {
    uint32_t i;
    if (!ctx || !st)
        return;
    if (st->focus >= UI_BINDING_COUNT)
        return;
    ctx->detect_func = (uint8_t)st->focus;
    ctx->detect_active = 1u;
    ctx->detect_timeout = 0u;
    ctx->detect_conflict = 0u;
    ctx->detect_seen = 0u;
    ctx->detect_hold_started = 0u;
    ctx->detect_pending_aux = 0xFFu;
    ctx->detect_conflict_aux = 0xFFu;
    ctx->detect_conflict_func = 0xFFu;
    ctx->detect_conflict_reason = 0u;
    ctx->detect_start_tick = tick;
    ctx->detect_change_tick = tick;
    ctx->detect_prev_switches = 0u;
    ctx->detect_dir = 0u;
    ctx->detect_pending_lo_pos = 0u;
    ctx->detect_pending_hi_pos = 0u;
    ctx->bind_candidate_lo = 0.0f;
    ctx->bind_candidate_hi = 0.0f;
    ctx->bind_candidate_source = 0u;
    ctx->bind_candidate_index = 4u;
    for (i = 0u; i < UI_BIND_AUX_COUNT; i++)
        ctx->bind_prev_val[i] = ctx->bind_aux_val[i];
    ui_emit_event(ctx, UI_EVT_VALUE_CHANGED, 0x2000u + ctx->detect_func, 0u, tick);
    st->state_rev++;
}

void ui_bindings_cancel_detect(struct ui_ctx *ctx, ui_state *st, mt_tick_t tick) {
    if (!ctx)
        return;
    ctx->detect_active = 0u;
    ctx->detect_conflict = 0u;
    ctx->detect_timeout = 0u;
    ctx->detect_hold_started = 0u;
    ctx->detect_seen = 0u;
    ctx->detect_pending_aux = 0xFFu;
    ctx->detect_conflict_reason = 0u;
    ctx->detect_conflict_aux = 0xFFu;
    ctx->detect_conflict_func = 0xFFu;
    ctx->bind_candidate_lo = 0.0f;
    ctx->bind_candidate_hi = 0.0f;
    ui_emit_event(ctx, UI_EVT_VALUE_CHANGED, 0x2000u + ctx->detect_func, 2u, tick);
    if (st)
        st->state_rev++;
}

void ui_bindings_confirm(struct ui_ctx *ctx, ui_state *st, mt_tick_t tick) {
    if (!ctx || !st)
        return;
    if (ctx->detect_conflict) {
        if (ctx->detect_conflict_reason == 2u || ctx->detect_conflict_aux == 0xFFu)
            ui_bindings_start_detect(ctx, st, tick);
        else
            ui_binding_apply_pending(ctx, st, tick);
        return;
    }
    ui_bindings_start_detect(ctx, st, tick);
}

void ui_bindings_clear(struct ui_ctx *ctx, ui_state *st, mt_tick_t tick) {
    if (!ctx || !st || st->focus >= UI_BINDING_COUNT)
        return;
    ctx->bindings[st->focus].set = 0u;
    ctx->bindings[st->focus].aux = 0xFFu;
    ctx->bindings[st->focus].positions = 2u;
    ctx->bindings[st->focus].lo = 0u;
    ctx->bindings[st->focus].hi = 0u;
    ctx->detect_active = 0u;
    ctx->detect_conflict = 0u;
    ctx->detect_timeout = 0u;
    ctx->detect_hold_started = 0u;
    ctx->detect_seen = 0u;
    ctx->detect_pending_aux = 0xFFu;
    ctx->detect_conflict_reason = 0u;
    ctx->detect_conflict_aux = 0xFFu;
    ctx->detect_conflict_func = 0xFFu;
    (void)ui_bindings_sync_profile(ctx, st, tick);
    ui_emit_event(ctx, UI_EVT_VALUE_CHANGED, 0x2000u + st->focus, 3u, tick);
    st->state_rev++;
}

void ui_bindings_adjust_range(struct ui_ctx *ctx, ui_state *st, uint8_t func, int field, int dir,
                              mt_tick_t tick) {
    ui_binding *b;
    int lo;
    int hi;
    int old_lo;
    int old_hi;
    if (!ctx || !st || dir == 0 || func >= UI_BINDING_COUNT)
        return;
    b = &ctx->bindings[func];
    if (!b->set)
        return;
    field = field ? 1 : 0;
    old_lo = (int)b->lo;
    old_hi = (int)b->hi;
    lo = old_lo;
    hi = old_hi;
    if (field == 0) {
        int max_lo = hi - (int)UI_BIND_US_MIN_SPAN;
        if (max_lo < (int)UI_BIND_US_MIN)
            max_lo = (int)UI_BIND_US_MIN;
        lo += (dir > 0 ? (int)UI_BIND_US_STEP : -(int)UI_BIND_US_STEP);
        if (lo < (int)UI_BIND_US_MIN)
            lo = (int)UI_BIND_US_MIN;
        if (lo > max_lo)
            lo = max_lo;
    } else {
        int min_hi = lo + (int)UI_BIND_US_MIN_SPAN;
        if (min_hi > (int)UI_BIND_US_MAX)
            min_hi = (int)UI_BIND_US_MAX;
        hi += (dir > 0 ? (int)UI_BIND_US_STEP : -(int)UI_BIND_US_STEP);
        if (hi > (int)UI_BIND_US_MAX)
            hi = (int)UI_BIND_US_MAX;
        if (hi < min_hi)
            hi = min_hi;
    }
    if (lo == old_lo && hi == old_hi)
        return;
    b->lo = (uint16_t)lo;
    b->hi = (uint16_t)hi;
    (void)ui_bindings_sync_profile(ctx, st, tick);
    ui_emit_event(ctx, UI_EVT_VALUE_CHANGED, 0x2300u + (uint32_t)func * 2u + (uint32_t)field,
                  (uint32_t)(int32_t)dir, tick);
    st->state_rev++;
}

static float ui_bind_norm_raw_axis(const hid_profile *p, const hid_raw_sample *r, uint8_t axis) {
    int32_t lmin = 0;
    int32_t lmax = 2047;
    int32_t raw;
    int64_t den;
    float x;
    if (!r || axis >= HID_MAX_AXES)
        return 0.0f;
    if (p && axis < p->layout.axis_count &&
        p->layout.axis[axis].logical_max > p->layout.axis[axis].logical_min) {
        lmin = p->layout.axis[axis].logical_min;
        lmax = p->layout.axis[axis].logical_max;
    }
    raw = (axis < r->axis_count) ? r->axis_raw[axis] : (int32_t)((lmin + lmax) / 2);
    den = (int64_t)lmax - (int64_t)lmin;
    if (den <= 0)
        return 0.0f;
    x = ((float)((int64_t)raw - (int64_t)lmin) / (float)den) * 2.0f - 1.0f;
    if (x < -1.0f)
        x = -1.0f;
    if (x > 1.0f)
        x = 1.0f;
    return x;
}

static void ui_bind_vals_from_raw(const hid_profile *p, const hid_raw_sample *r,
                                  float out[UI_BIND_AUX_COUNT]) {
    float axes[HID_MAX_AXES];
    uint32_t i;
    for (i = 0u; i < HID_MAX_AXES; i++)
        axes[i] = ui_bind_norm_raw_axis(p, r, (uint8_t)i);
    for (i = 0u; i < UI_BIND_AUX_COUNT; i++) {
        const hid_switch_cfg *s = ui_bind_switch_for_aux(p, (uint8_t)i);
        float v = 0.0f;
        if (s) {
            if (s->source == 0u)
                v = axes[s->index < HID_MAX_AXES ? s->index : 0u];
            else {
                uint32_t bit = (s->index < 32u) ? ((r->buttons >> s->index) & 1u) : 0u;
                v = bit ? 1.0f : -1.0f;
            }
            if (s->flags & 0x01u)
                v = -v;
        } else if (4u + i < HID_MAX_AXES) {
            v = axes[4u + i];
        }
        if (!(v == v))
            v = 0.0f;
        if (v < -1.0f)
            v = -1.0f;
        if (v > 1.0f)
            v = 1.0f;
        out[i] = v;
    }
}

static void ui_bind_vals_from_input(const hid_profile *p, const ui_input_frame *in,
                                    float out[UI_BIND_AUX_COUNT]) {
    uint32_t a;
    int have = (in && in->hid && in->hid->connected) ? 1 : 0;
    for (a = 0u; a < UI_BIND_AUX_COUNT; a++) {
        float v = 0.0f;
        if (have) {
            int swidx = -1;
            uint32_t k;
            int positions = 3;
            if (p) {
                for (k = 0u; k < p->switch_count && k < HID_MAX_SWITCHES; k++) {
                    if (p->switches[k].aux_channel == (uint8_t)a) {
                        swidx = (int)k;
                        positions = (p->switches[k].positions == 2u) ? 2 : 3;
                        break;
                    }
                }
            }
            if (swidx < 0 && a >= 4u && (a - 4u) < HID_MAX_SWITCHES) {
                swidx = (int)(a - 4u);
                positions = 3;
            }
            if (swidx >= 0) {
                uint32_t pos = ((uint32_t)in->hid->switches >> (2u * (uint32_t)swidx)) & 3u;
                if (positions == 2)
                    v = (pos == 0u) ? -1.0f : 1.0f;
                else
                    v = (pos == 0u) ? -1.0f : ((pos == 1u) ? 0.0f : 1.0f);
                if (p && swidx < (int)p->switch_count && (p->switches[swidx].flags & 0x01u))
                    v = -v;
            } else {
                v = in->hid->ch[4u + a];
                if (!(v == v))
                    v = 0.0f;
                if (v < -1.0f)
                    v = -1.0f;
                if (v > 1.0f)
                    v = 1.0f;
            }
        }
        out[a] = v;
    }
}

/* T-100 (HR-002-8j1): сэмпл -> живые значения AUX и детектор фронта
 * «меньшее -> большее». Переход «большее -> меньшее» не привязывается. */
static void ui_bind_feed(struct ui_ctx *ctx, const float vals[UI_BIND_AUX_COUNT], uint8_t connected,
                         mt_tick_t tick) {
    uint32_t a;
    float thr;
    ctx->bind_aux_connected = connected ? 1u : 0u;
    for (a = 0u; a < UI_BIND_AUX_COUNT; a++) {
        float v = vals[a];
        if (!(v == v))
            v = 0.0f;
        if (v < -1.0f)
            v = -1.0f;
        if (v > 1.0f)
            v = 1.0f;
        ctx->bind_aux_val[a] = v;
    }
    if (!connected || !ctx->detect_active)
        return;
    thr = 2.0f * ((float)ui_bindings_get_rise_threshold_permille(ctx) / 1000.0f);
    if (!(thr > 0.0f))
        thr = 0.3f;
    if (ctx->detect_seen == 0u) {
        for (a = 0u; a < UI_BIND_AUX_COUNT; a++)
            ctx->bind_prev_val[a] = ctx->bind_aux_val[a];
        ctx->detect_seen = 1u;
        return;
    }
    if (ctx->detect_hold_started) {
        uint8_t cand = ctx->detect_pending_aux;
        if (cand < UI_BIND_AUX_COUNT) {
            float v = ctx->bind_aux_val[cand];
            if (v < ctx->bind_candidate_hi - thr) {
                ctx->detect_hold_started = 0u;
                ctx->detect_pending_aux = 0xFFu;
                ctx->bind_candidate_lo = 0.0f;
                ctx->bind_candidate_hi = 0.0f;
            } else if (v > ctx->bind_candidate_hi) {
                ctx->bind_candidate_hi = v;
            }
        } else {
            ctx->detect_hold_started = 0u;
        }
    } else {
        int best = -1;
        float best_rise = 0.0f;
        for (a = 0u; a < UI_BIND_AUX_COUNT; a++) {
            float rise = ctx->bind_aux_val[a] - ctx->bind_prev_val[a];
            if (rise >= thr && (best < 0 || rise > best_rise)) {
                best = (int)a;
                best_rise = rise;
            }
        }
        if (best >= 0) {
            const hid_profile *p = hid_get_profile();
            ctx->detect_pending_aux = (uint8_t)best;
            ctx->detect_sw_index = (uint8_t)best;
            ctx->bind_candidate_lo = ctx->bind_prev_val[best];
            ctx->bind_candidate_hi = ctx->bind_aux_val[best];
            ui_bind_pick_source(p, (uint8_t)best, &ctx->bind_candidate_source,
                                &ctx->bind_candidate_index);
            ctx->detect_hold_started = 1u;
            ctx->detect_hold_tick = tick;
            ctx->detect_seen = 2u;
            ui_emit_event(ctx, UI_EVT_CALIBRATION_CAPTURE, (uint32_t)best, 0u, tick);
        }
    }
    for (a = 0u; a < UI_BIND_AUX_COUNT; a++)
        ctx->bind_prev_val[a] = ctx->bind_aux_val[a];
}

void ui_bindings_update(struct ui_ctx *ctx, ui_state *st, const ui_input_frame *in,
                        mt_tick_t tick) {
    hid_raw_sample raws[32];
    float vals[UI_BIND_AUX_COUNT];
    const hid_profile *prof = hid_get_profile();
    int n;
    int i;
    int got = 0;
    if (!ctx || !in)
        return;
    n = hid_poll_raw(raws, 32);
    if (n < 0)
        n = 0;
    if (n > 32)
        n = 32;
    for (i = 0; i < n; i++) {
        if (raws[i].flags & HID_RAW_FLAG_DISCONNECT)
            continue;
        ui_bind_vals_from_raw(prof, &raws[i], vals);
        ui_bind_feed(ctx, vals, 1u, tick);
        got = 1;
    }
    if (!got) {
        if (in->hid && in->hid->connected) {
            ui_bind_vals_from_input(prof, in, vals);
            ui_bind_feed(ctx, vals, 1u, tick);
        } else {
            for (i = 0; i < (int)UI_BIND_AUX_COUNT; i++)
                vals[i] = 0.0f;
            ui_bind_feed(ctx, vals, 0u, tick);
        }
    }
    if (!ctx->detect_active)
        return;
    if (tick >= ctx->detect_start_tick &&
        tick - ctx->detect_start_tick >= UI_DETECT_TIMEOUT_TICKS) {
        ctx->detect_active = 0u;
        ctx->detect_timeout = 1u;
        ctx->detect_conflict = 0u;
        ctx->detect_hold_started = 0u;
        ctx->detect_seen = 0u;
        ctx->detect_pending_aux = 0xFFu;
        ctx->detect_conflict_reason = 0u;
        ctx->detect_conflict_aux = 0xFFu;
        ctx->detect_conflict_func = 0xFFu;
        ui_emit_event(ctx, UI_EVT_VALUE_CHANGED, 0x2000u + ctx->detect_func, 4u, tick);
        if (st)
            st->state_rev++;
        return;
    }
    if (ctx->detect_hold_started && tick >= ctx->detect_hold_tick &&
        tick - ctx->detect_hold_tick >= UI_DETECT_HOLD_TICKS) {
        if (ctx->detect_pending_aux == 0xFFu ||
            ui_binding_channel_used(st, ctx, ctx->detect_func, ctx->detect_pending_aux)) {
            ctx->detect_conflict = 1u;
            ctx->detect_conflict_aux = ctx->detect_pending_aux;
            if (ctx->detect_pending_aux == 0xFFu) {
                ctx->detect_conflict_reason = 2u;
                ctx->detect_conflict_func = 0xFFu;
            } else {
                ctx->detect_conflict_reason = 1u;
                ctx->detect_conflict_func =
                    ui_binding_channel_owner(ctx, ctx->detect_func, ctx->detect_pending_aux);
                if (ctx->detect_conflict_func >= UI_BINDING_COUNT)
                    ctx->detect_conflict_func = 0xFFu;
            }
            ctx->detect_active = 0u;
            ctx->detect_hold_started = 0u;
            ctx->detect_seen = 0u;
            ui_emit_event(ctx, UI_EVT_VALUE_CHANGED, 0x2000u + ctx->detect_func, 5u, tick);
            if (st)
                st->state_rev++;
        } else {
            ui_binding_apply_pending(ctx, st, tick);
        }
    }
}
