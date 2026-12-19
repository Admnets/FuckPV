/* ui_calib.c — settings row actions, calibration wizard, binding auto-detect. */
#include "ui_internal.h"
#include "mt_api/platform_hid.h"

#include <string.h>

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
            ctx->cfg.flags ^= UI_CFG_NO_ANIM;
            ui_emit_event(ctx, UI_EVT_VALUE_CHANGED, 0x1006u,
                          (ctx->cfg.flags & UI_CFG_NO_ANIM) ? 1u : 0u, tick);
            st->state_rev++;
            return;
        default:
            break;
        }
        break;
    case 1: /* GFX: interactive UI-local graphics options (T-085 / HR-001-08) */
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
            ctx->gfx_cam_profile =
                (uint8_t)(((int)ctx->gfx_cam_profile + 5 + (dir > 0 ? 1 : -1)) % 5);
            changed = 2;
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
    case 2: /* INPUT */
        switch (row) {
        case 1:
            s.stick_mode = (uint8_t)(((int)s.stick_mode + (dir > 0 ? 1 : 3)) & 3);
            changed = 1;
            break;
        case 4:
            s.deadzone_permille = (uint8_t)((int)s.deadzone_permille + dir * 5);
            changed = 1;
            break;
        case 5: {
            int nv = (int)ctx->trim_us + dir * 25;
            if (nv < 1450)
                nv = 1450;
            if (nv > 1550)
                nv = 1550;
            if ((int16_t)nv != ctx->trim_us) {
                ctx->trim_us = (int16_t)nv;
                changed = 2;
            }
            break;
        }
        case 6:
            s.repeat_delay_ms = (uint16_t)((int)s.repeat_delay_ms + dir * 25);
            changed = 1;
            break;
        case 7:
            s.repeat_rate_ms = (uint16_t)((int)s.repeat_rate_ms + dir * 10);
            changed = 1;
            break;
        case 8:
            s.invert_stick_y = s.invert_stick_y ? 0u : 1u;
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
        }
        return;
    case 4: /* A11Y */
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
            ctx->a11y_crt = ctx->a11y_crt ? 0u : 1u;
            changed = 2;
            break;
        case 4:
            s.hud_scale_pct = ui_cycle_scale(s.hud_scale_pct, dir);
            changed = 1;
            break;
        case 5:
            s.show_stick_indicators = s.show_stick_indicators ? 0u : 1u;
            changed = 1;
            break;
        case 6:
            ctx->a11y_flashes = ctx->a11y_flashes ? 0u : 1u;
            changed = 2;
            break;
        case 7:
            s.show_hints = s.show_hints ? 0u : 1u;
            changed = 1;
            break;
        case 8:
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
        if (st->tab == 5 && row == 4) {
            ctx->licenses_scroll =
                (uint8_t)((ctx->licenses_scroll >= 2u) ? 0u : (ctx->licenses_scroll + 1u));
            ui_emit_event(ctx, UI_EVT_VALUE_CHANGED, 0x1504u, ctx->licenses_scroll, tick);
            st->state_rev++;
            return;
        }
        if (st->tab == 5 && row == 5) {
            ui_settings d;
            (void)ui_settings_defaults(&d);
            (void)ui_settings_set_and_apply(ctx, st, &d, tick);
            ctx->a11y_osd_readable = 1u;
            ctx->a11y_flicker_reduce = 1u;
            ctx->a11y_scanlines = 0u;
            ctx->a11y_crt = 0u;
            ctx->a11y_flashes = 1u;
            ui_emit_event(ctx, UI_EVT_VALUE_CHANGED, 0x1505u, 0u, tick);
            st->state_rev++;
            return;
        }
        if (st->tab == 5 && row == 6) {
            (void)ui_open_modal(ctx, st, UI_MODAL_CONFIRM_QUIT_APP, tick);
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
#define UI_CAL_EDGE_SPAN 1.2f
#define UI_CAL_DIR_THRESHOLD 0.85f

static float ui_cal_norm_axis(int32_t raw, int32_t lmin, int32_t lmax) {
    int64_t den = (int64_t)lmax - (int64_t)lmin;
    float x;
    if (den <= 0)
        return 0.0f;
    x = ((float)((int64_t)raw - (int64_t)lmin) / (float)den) * 2.0f - 1.0f;
    if (x < -1.0f)
        x = -1.0f;
    if (x > 1.0f)
        x = 1.0f;
    return x;
}

static uint32_t ui_cal_popcount4(uint8_t m) {
    uint32_t c = 0u;
    m &= 0x0Fu;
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

/* Живые значения каналов для мастера калибровки: линейная нормализация raw по
 * logical_min/max из раскладки профиля (без кривых/калибровки). Это не зависит от
 * hid_get_last_sample(), который в CALIBRATION не обновляется (hid_tick_begin выключен). */
static void ui_cal_live_from_raw(const struct ui_ctx *ctx, const hid_raw_sample *r, float out[4]) {
    const hid_profile *p;
    int c;
    p = ctx->cal_have_profile ? &ctx->cal_profile : hid_get_profile();
    for (c = 0; c < 4; c++) {
        int src = c;
        int32_t lmin = 0;
        int32_t lmax = 2047;
        int32_t raw;
        if (p && p->src_axis[c] != 0xFFu && p->src_axis[c] < HID_MAX_AXES)
            src = (int)p->src_axis[c];
        if (p && src < (int)p->layout.axis_count &&
            p->layout.axis[src].logical_max > p->layout.axis[src].logical_min) {
            lmin = p->layout.axis[src].logical_min;
            lmax = p->layout.axis[src].logical_max;
        }
        raw = (src < (int)r->axis_count) ? r->axis_raw[src] : lmin;
        out[c] = ui_cal_norm_axis(raw, lmin, lmax);
    }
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

static void ui_cal_reset_step(struct ui_ctx *ctx, uint8_t step, mt_tick_t tick) {
    ctx->cal_step = step;
    ctx->cal_step_tick = tick;
    ctx->cal_timeout = 0u;
    ctx->cal_prev_step_emit = 0u;
    if (step < UI_CAL_STEP_COUNT)
        ctx->cal_status[step] = 0u;
    if (step == 2u)
        ui_cal_reset_edges(ctx);
    else if (step == 3u)
        ctx->cal_dir_done = 0u;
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
    ctx->cal_last_raw_tick = 0u;
    ctx->cal_drift_permille = 0;
    ctx->cal_have_raw = 0u;
    ctx->cal_prev_step_emit = 0u;
    memset(ctx->cal_edge_seen, 0, sizeof(ctx->cal_edge_seen));
    memset(ctx->cal_edge_min, 0, sizeof(ctx->cal_edge_min));
    memset(ctx->cal_edge_max, 0, sizeof(ctx->cal_edge_max));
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

void ui_calibration_next(struct ui_ctx *ctx, ui_state *st, mt_tick_t tick) {
    uint32_t count;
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
        ui_cal_mark_done(ctx, 1u, tick);
        ui_emit_event(ctx, UI_EVT_CALIBRATION_CAPTURE, 0u, 4u, tick);
        ui_calibration_advance(ctx, st, 1, tick);
        break;
    }
    case 2:
        ui_cal_mark_done(ctx, 2u, tick);
        count = 0u;
        {
            uint8_t m = ctx->cal_capture_mask;
            while (m) {
                count += (m & 1u);
                m >>= 1;
            }
        }
        ui_emit_event(ctx, UI_EVT_CALIBRATION_CAPTURE, 1u, count ? count : 4u, tick);
        ui_calibration_advance(ctx, st, 1, tick);
        break;
    case 3:
        ui_cal_mark_done(ctx, 3u, tick);
        ui_emit_event(ctx, UI_EVT_CALIBRATION_CAPTURE, 3u, ui_cal_popcount4(ctx->cal_dir_done),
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
        rc = hid_calibration_finish(&ctx->cal, &layout, &prof);
        if (rc == 0)
            rc = hid_set_profile(&prof);
        if (rc < 0) {
            ctx->cal_status[5] = 2u;
            ui_emit_event(ctx, UI_EVT_CALIBRATION_STEP, 5u, 2u, tick);
            ui_emit_event(ctx, UI_EVT_CALIBRATION_COMPLETED, 2u, 0u, tick);
            break; /* stay running: user may retry/back/cancel */
        }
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
            ctx->cal_dir_done = 0u;
        }
    }
    ui_emit_event(ctx, UI_EVT_CALIBRATION_STEP, ctx->cal_step, 0u, tick);
}

void ui_calibration_cancel(struct ui_ctx *ctx, ui_state *st, mt_tick_t tick) {
    if (!ctx || !st)
        return;
    ctx->cal_running = 0u;
    ctx->cal_timeout = 0u;
    ui_request(ctx, st, UI_REQ_CALIBRATION_CANCEL, tick);
    ui_emit_event(ctx, UI_EVT_CALIBRATION_COMPLETED, 1u, 0u, tick);
    ui_return_from_sub(ctx, st, tick);
}

void ui_calibration_update(struct ui_ctx *ctx, ui_state *st, const ui_input_frame *in,
                           mt_tick_t tick) {
    hid_raw_sample raws[UI_CAL_LIVE_CAP];
    int n, i;
    (void)in;
    if (!ctx || !st)
        return;
    n = hid_poll_raw(raws, UI_CAL_LIVE_CAP);
    /* tests stubs may return negative / zero; clamp */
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
        ui_cal_live_from_raw(ctx, r, live);
        for (c = 0; c < 4; c++) {
            float av;
            ctx->hid_ch[c] = live[c];
            av = (live[c] < 0.0f) ? -live[c] : live[c];
            if (av > maxdev)
                maxdev = av;
        }
        if (ctx->cal_running && ctx->cal_step >= 1u && ctx->cal_step <= 3u)
            hid_calibration_update(&ctx->cal, r);
        if (!ctx->cal_running)
            continue;
        ctx->cal_drift_permille = (int16_t)(maxdev * 1000.0f);
        if (ctx->cal_step == 2u && ctx->cal_status[2] == 0u) {
            uint8_t mask = 0u;
            uint32_t cnt;
            for (c = 0; c < 4; c++) {
                if (ctx->cal_edge_seen[c] == 0u) {
                    ctx->cal_edge_min[c] = live[c];
                    ctx->cal_edge_max[c] = live[c];
                    ctx->cal_edge_seen[c] = 1u;
                } else {
                    if (live[c] < ctx->cal_edge_min[c])
                        ctx->cal_edge_min[c] = live[c];
                    if (live[c] > ctx->cal_edge_max[c])
                        ctx->cal_edge_max[c] = live[c];
                }
                if (ctx->cal_edge_max[c] - ctx->cal_edge_min[c] >= UI_CAL_EDGE_SPAN)
                    mask |= (uint8_t)(1u << c);
            }
            if (mask != ctx->cal_capture_mask) {
                ctx->cal_capture_mask = mask;
                cnt = ui_cal_popcount4(mask);
                ui_emit_event(ctx, UI_EVT_CALIBRATION_CAPTURE, 1u, cnt, tick);
                if (cnt == 4u)
                    ui_cal_mark_done(ctx, 2u, tick);
            }
        } else if (ctx->cal_step == 3u && ctx->cal_status[3] == 0u) {
            int d = ui_cal_next_dir(ctx);
            if (d >= 0 && ctx->hid_ch[d] >= UI_CAL_DIR_THRESHOLD) {
                uint32_t cnt;
                ctx->cal_dir_done |= (uint8_t)(1u << d);
                cnt = ui_cal_popcount4(ctx->cal_dir_done);
                ui_emit_event(ctx, UI_EVT_CALIBRATION_CAPTURE, (uint32_t)d, cnt, tick);
                if (cnt == 4u)
                    ui_cal_mark_done(ctx, 3u, tick);
            }
        }
    }
    if (!ctx->cal_running)
        return;
    if (n == 0 && ctx->hid_connected && ctx->cal_have_raw && tick > ctx->cal_last_raw_tick &&
        tick - ctx->cal_last_raw_tick > (MT_TICK_HZ / 2u)) {
        ctx->hid_connected = 0u;
    }
    if (ctx->cal_timeout == 0u && ctx->cal_step < UI_CAL_STEP_COUNT &&
        ctx->cal_status[ctx->cal_step] == 0u && tick >= ctx->cal_step_tick &&
        tick - ctx->cal_step_tick >= UI_CAL_TIMEOUT_TICKS) {
        ctx->cal_timeout = 1u;
        ctx->cal_status[ctx->cal_step] = 2u;
        ui_emit_event(ctx, UI_EVT_CALIBRATION_STEP, ctx->cal_step, 2u, tick);
    }
}

/* ------------------------------------------------------------------ bindings */

void ui_bindings_enter(struct ui_ctx *ctx, ui_state *st, mt_tick_t tick) {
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
    uint8_t dir;
    uint8_t pos = 1u;
    uint8_t other;
    if (!ctx || ctx->detect_func >= UI_BINDING_COUNT)
        return;
    if (ctx->detect_pending_aux == 0xFFu) {
        /* no valid channel detected: do not assign */
        ctx->detect_active = 0u;
        ctx->detect_conflict = 0u;
        ctx->detect_timeout = 0u;
        ctx->detect_hold_started = 0u;
        ctx->detect_seen = 0u;
        ctx->detect_conflict_reason = 0u;
        if (st)
            st->state_rev++;
        return;
    }
    b = &ctx->bindings[ctx->detect_func];
    dir = ctx->detect_dir;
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
    if (dir == 2u) {
        b->lo = 1700u;
        b->hi = 2100u;
        pos = 1u;
    } else if (dir == 1u) {
        b->lo = 1300u;
        b->hi = 1700u;
        pos = 1u;
    } else {
        b->lo = 1000u;
        b->hi = 1300u;
        pos = 0u;
    }
    b->aux = ctx->detect_pending_aux;
    b->positions = (uint8_t)(ctx->detect_pending_hi_pos - ctx->detect_pending_lo_pos + 1u);
    if (b->positions < 2u || b->positions > 3u)
        b->positions = 2u;
    (void)pos;
    b->set = 1u;
    ctx->detect_active = 0u;
    ctx->detect_conflict = 0u;
    ctx->detect_timeout = 0u;
    ctx->detect_hold_started = 0u;
    ctx->detect_seen = 0u;
    ctx->detect_conflict_reason = 0u;
    ctx->detect_conflict_aux = 0xFFu;
    ctx->detect_conflict_func = 0xFFu;
    ui_emit_event(ctx, UI_EVT_VALUE_CHANGED, 0x2000u + ctx->detect_func, b->aux, tick);
    if (st)
        st->state_rev++;
}

void ui_bindings_start_detect(struct ui_ctx *ctx, ui_state *st, mt_tick_t tick) {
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
    ctx->detect_conflict_reason = 0u;
    ctx->detect_conflict_aux = 0xFFu;
    ctx->detect_conflict_func = 0xFFu;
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
    ctx->detect_active = 0u;
    ctx->detect_conflict = 0u;
    ctx->detect_timeout = 0u;
    ctx->detect_conflict_reason = 0u;
    ctx->detect_conflict_aux = 0xFFu;
    ctx->detect_conflict_func = 0xFFu;
    ui_emit_event(ctx, UI_EVT_VALUE_CHANGED, 0x2000u + st->focus, 3u, tick);
    st->state_rev++;
}

static uint32_t ui_bindings_read_switches(ui_ctx *ctx, const ui_input_frame *in,
                                          uint8_t *out_positions, uint8_t *out_aux) {
    const hid_profile *prof = hid_get_profile();
    hid_raw_sample raws[4];
    int n = hid_poll_raw(raws, 4);
    if (n > 0) {
        const hid_raw_sample *r = &raws[n - 1];
        if (prof) {
            float axes[8];
            uint32_t i;
            for (i = 0u; i < 8u; i++)
                axes[i] = 0.0f;
            for (i = 0u; i < 8u && i < (uint32_t)prof->layout.axis_count; i++) {
                int32_t lo = prof->layout.axis[i].logical_min;
                int32_t hi = prof->layout.axis[i].logical_max;
                int32_t raw = r->axis_raw[i];
                float v = 0.0f;
                if (hi > lo) {
                    v = ((float)(raw - lo) / (float)(hi - lo)) * 2.0f - 1.0f;
                    if (v < -1.0f)
                        v = -1.0f;
                    if (v > 1.0f)
                        v = 1.0f;
                }
                axes[i] = v;
            }
            if (out_positions)
                *out_positions = 3u;
            if (out_aux) {
                int idx = (int)ctx->detect_sw_index;
                if (idx >= 0 && idx < (int)prof->switch_count)
                    *out_aux = prof->switches[idx].aux_channel;
                else
                    *out_aux = (uint8_t)idx;
            }
            return hid_eval_switches(prof, axes, r->buttons);
        }
    }
    if (in && in->hid) {
        if (out_positions)
            *out_positions = 3u;
        if (out_aux)
            *out_aux = (uint8_t)(4u + (ctx->detect_sw_index & 7u));
        return in->hid->switches;
    }
    if (out_positions)
        *out_positions = 3u;
    if (out_aux)
        *out_aux = 4u;
    return 0u;
}

void ui_bindings_update(struct ui_ctx *ctx, ui_state *st, const ui_input_frame *in,
                        mt_tick_t tick) {
    uint32_t cur, changed;
    uint8_t pos, aux = 0xFFu;
    if (!ctx || !in)
        return;
    if (!ctx->detect_active)
        return;
    if (tick >= ctx->detect_start_tick &&
        tick - ctx->detect_start_tick >= UI_DETECT_TIMEOUT_TICKS) {
        ctx->detect_active = 0u;
        ctx->detect_timeout = 1u;
        ctx->detect_conflict = 0u;
        ctx->detect_conflict_reason = 0u;
        ctx->detect_conflict_aux = 0xFFu;
        ctx->detect_conflict_func = 0xFFu;
        ctx->detect_hold_started = 0u;
        ctx->detect_seen = 0u;
        ui_emit_event(ctx, UI_EVT_VALUE_CHANGED, 0x2000u + ctx->detect_func, 4u, tick);
        if (st)
            st->state_rev++;
        return;
    }
    cur = ui_bindings_read_switches(ctx, in, &pos, &aux);
    if (ctx->detect_seen == 0u) {
        ctx->detect_prev_switches = cur;
        ctx->detect_seen = 1u;
        return;
    }
    if (!ctx->detect_hold_started) {
        changed = cur ^ ctx->detect_prev_switches;
        if (changed != 0u) {
            int idx;
            for (idx = 0; idx < 16; idx++) {
                if ((changed >> (idx * 2)) & 3u)
                    break;
            }
            if (idx < 16) {
                uint32_t oldp = (ctx->detect_prev_switches >> (idx * 2)) & 3u;
                uint32_t newp = (cur >> (idx * 2)) & 3u;
                uint32_t diff = cur ^ ctx->detect_prev_switches;
                if (diff == (1u << (idx * 2)) || diff == (2u << (idx * 2))) {
                    ctx->detect_sw_index = (uint8_t)idx;
                    cur = ui_bindings_read_switches(ctx, in, &pos, &aux);
                }
                ctx->detect_pending_aux = aux;
                ctx->detect_dir = (newp > oldp) ? 2u : ((newp == 1u && oldp != 1u) ? 1u : 0u);
                if (pos >= 3u && newp == 1u)
                    ctx->detect_dir = 1u;
                ctx->detect_pending_lo_pos = (newp >= 2u) ? 2u : (newp == 1u ? 1u : 0u);
                ctx->detect_pending_hi_pos = (pos >= 3u) ? 2u : 1u;
                if (ctx->detect_pending_hi_pos < ctx->detect_pending_lo_pos)
                    ctx->detect_pending_hi_pos = ctx->detect_pending_lo_pos;
                ctx->detect_prev_switches = cur;
                ctx->detect_hold_started = 1u;
                ctx->detect_hold_tick = tick;
                ctx->detect_seen = 2u;
                ui_emit_event(ctx, UI_EVT_CALIBRATION_CAPTURE, ctx->detect_pending_aux, 0u, tick);
            }
        }
    } else {
        /* verify the same switch stays at the new position; otherwise reset */
        uint8_t idx = ctx->detect_sw_index;
        uint32_t oldpos = (ctx->detect_prev_switches >> (idx * 2)) & 3u;
        uint32_t newpos = (cur >> (idx * 2)) & 3u;
        if (oldpos != newpos) {
            ctx->detect_hold_started = 0u;
            ctx->detect_seen = 1u;
            ctx->detect_prev_switches = cur;
        } else if (tick >= ctx->detect_hold_tick &&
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
}
