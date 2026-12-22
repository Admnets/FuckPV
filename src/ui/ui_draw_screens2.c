/* ui_draw_screens2.c — SETTINGS, CALIBRATION, BINDINGS and frame dispatcher. */
#include "ui_draw_priv.h"

#include <string.h>

#define UI_LAYER_BG 0u
#define UI_LAYER_PANEL 10u
#define UI_LAYER_HEADER 20u
#define UI_LAYER_CONTENT 30u
#define UI_LAYER_HINT 60u

static void ui_s2_cat(char *dst, size_t cap, const char *s) {
    size_t n;
    if (!dst || cap == 0u)
        return;
    n = strlen(dst);
    while (s && *s && n + 1u < cap)
        dst[n++] = *s++;
    dst[n] = '\0';
}

static void ui_s2_cat_int(char *dst, size_t cap, int32_t v) {
    char b[24];
    (void)ui_fmt_int(b, sizeof(b), v);
    ui_s2_cat(dst, cap, b);
}

static const char *ui_mode_str(uint8_t mode) {
    switch (mode) {
    case 0u:
        return "MODE 2";
    case 1u:
        return "MODE 1";
    case 2u:
        return "MODE 3";
    default:
        return "MODE 4";
    }
}

static const char *ui_s2_device_label(const struct ui_ctx *ctx, const ui_state *st) {
    if ((st->flags & UI_STATE_FLAG_PAD_CONNECTED) && ctx->hid_device_name[0] != '\0')
        return ctx->hid_device_name;
    return ui_tr(ctx, (st->flags & UI_STATE_FLAG_PAD_CONNECTED) ? "preset.input_hid"
                                                                : "preset.input_keyboard");
}

const char *ui_settings_row_title_key(int tab, uint16_t row) {
    static const char *t_ui[5] = {"set.lang", "set.units", "set.hints", "set.show_fps",
                                  "set.stick_indicators"};
    static const char *t_gfx[24] = {
        "gfx.preset",      "gfx.reset",       "gfx.internal_scale", "gfx.post",
        "gfx.post_optics", "gfx.post_vtx",    "gfx.post_grade",     "gfx.fx_agc",
        "gfx.fx_crt",      "gfx.fx_vignette", "gfx.fx_dither",      "gfx.fx_saturation",
        "gfx.fx_ca",       "gfx.vis_mode",    "gfx.vis_contrast",   "gfx.vis_presharp",
        "set.window_mode", "set.resolution",  "set.vsync",          "set.flight_hud",
        "set.osd",         "set.osd_mode",    "set.hud_scale",      "set.osd_alpha"};
    static const char *t_in[19] = {
        "set.device",   "set.stick_mode", "set.calibration",  "set.bindings",   "set.dz_roll",
        "set.dz_pitch", "set.dz_yaw",     "set.dz_thr",       "set.trim_roll",  "set.trim_pitch",
        "set.trim_yaw", "set.trim_thr",   "set.inv_roll",     "set.inv_pitch",  "set.inv_yaw",
        "set.inv_thr",  "set.reset_cal",  "set.repeat_delay", "set.repeat_rate"};
    static const char *t_dr[9] = {"set.preset",    "set.camera_profile", "set.vtx_power",
                                  "set.antenna",   "set.frequency",      "set.mass_tw",
                                  "set.pid_rates", "set.garage_parts",   "set.bf_bridge"};
    static const char *t_a11y[2] = {"set.flicker", "set.flashes"};
    static const char *t_sys[7] = {"set.version",  "set.engine", "set.fc",  "set.audio",
                                   "set.licenses", "set.reset",  "set.quit"};
    switch (tab) {
    case 0:
        return row < 5u ? t_ui[row] : "";
    case 1:
        return row < 24u ? t_gfx[row] : "";
    case 2:
        return row < 19u ? t_in[row] : "";
    case 3:
        return row < 9u ? t_dr[row] : "";
    case 4:
        return row < 2u ? t_a11y[row] : "";
    case 5:
        return row < 7u ? t_sys[row] : "";
    default:
        return "";
    }
}

static void ui_s2_cat_tenths(char *buf, size_t cap, float v) {
    int t;
    if (v < 0.0f)
        v = 0.0f;
    if (v > 2.0f)
        v = 2.0f;
    t = (int)(v * 10.0f + 0.5f);
    ui_s2_cat_int(buf, cap, (int32_t)(t / 10));
    ui_s2_cat(buf, cap, ".");
    ui_s2_cat_int(buf, cap, (int32_t)(t % 10));
}

static const char *ui_gfx_res_str(uint8_t idx) {
    switch (idx % 4u) {
    case 0u:
        return "1280×720";
    case 1u:
        return "1600×900";
    case 2u:
        return "1920×1080";
    default:
        return "2560×1440";
    }
}

static const char *ui_gfx_cam_key(uint8_t idx) {
    switch (idx % 5u) {
    case 0u:
        return "set.cam_p1";
    case 1u:
        return "set.cam_p2";
    case 2u:
        return "set.cam_p3";
    case 3u:
        return "set.cam_p4";
    default:
        return "set.cam_p5";
    }
}

void ui_settings_row_get(const struct ui_ctx *ctx, const ui_state *st, int tab, uint16_t row,
                         char *buf, size_t cap, ui_row_meta *meta) {
    const ui_settings *s = &ctx->settings;
    if (buf && cap > 0u)
        buf[0] = '\0';
    if (!meta)
        return;
    meta->arrows = 0;
    meta->action = 0;
    meta->disabled = 0;
    meta->tip_key = NULL;
    if (!buf || cap == 0u)
        return;
    switch (tab) {
    case 0:
        meta->arrows = 1;
        switch (row) {
        case 0:
            ui_s2_cat(buf, cap, s->lang == 1u ? "EN" : "RU");
            break;
        case 1:
            ui_s2_cat(buf, cap, ui_tr(ctx, s->units ? "set.units_aviation" : "set.units_metric"));
            break;
        case 2:
            ui_s2_cat(buf, cap, ui_tr(ctx, s->show_hints ? "set.on" : "set.off"));
            break;
        case 3:
            ui_s2_cat(buf, cap, ui_tr(ctx, s->show_fps ? "set.on" : "set.off"));
            break;
        case 4:
            ui_s2_cat(buf, cap, ui_tr(ctx, s->show_stick_indicators ? "set.on" : "set.off"));
            break;
        default:
            meta->arrows = 0;
            break;
        }
        break;
    case 1: /* GFX/Video (T-114): 24 строки (UI_MAX_ROWS=24) */
        meta->arrows = 1;
        switch (row) {
        case 0:
            ui_s2_cat(buf, cap, ui_tr(ctx, ui_gfx_preset_title_key(ctx->gfx.preset)));
            meta->tip_key = ui_gfx_preset_tip_key(ctx->gfx.preset);
            break;
        case 1:
            ui_s2_cat(buf, cap, ui_tr(ctx, "gfx.reset_action"));
            meta->arrows = 0;
            meta->action = 1;
            break;
        case 2:
            ui_s2_cat_int(buf, cap, (int32_t)ctx->gfx.internal_scale_pct);
            ui_s2_cat(buf, cap, " %");
            meta->tip_key = "gfx.scale_tip";
            break;
        case 3:
            ui_s2_cat(buf, cap, ui_tr(ctx, ctx->gfx.post_enabled ? "set.on" : "set.off"));
            meta->tip_key = "gfx.post_tip";
            break;
        case 4:
            ui_s2_cat(buf, cap,
                      ui_tr(ctx, (ctx->gfx.post_passes & UI_GFX_POST_PASS_OPTICS) ? "set.on"
                                                                                  : "set.off"));
            break;
        case 5:
            ui_s2_cat(
                buf, cap,
                ui_tr(ctx, (ctx->gfx.post_passes & UI_GFX_POST_PASS_VTX) ? "set.on" : "set.off"));
            break;
        case 6:
            ui_s2_cat(
                buf, cap,
                ui_tr(ctx, (ctx->gfx.post_passes & UI_GFX_POST_PASS_GRADE) ? "set.on" : "set.off"));
            break;
        case 7:
            ui_s2_cat(
                buf, cap,
                ui_tr(ctx, (ctx->gfx.post_effects & UI_GFX_POST_FX_AGC) ? "set.on" : "set.off"));
            break;
        case 8:
            ui_s2_cat(
                buf, cap,
                ui_tr(ctx, (ctx->gfx.post_effects & UI_GFX_POST_FX_CRT) ? "set.on" : "set.off"));
            break;
        case 9:
            ui_s2_cat(buf, cap,
                      ui_tr(ctx, (ctx->gfx.post_effects & UI_GFX_POST_FX_VIGNETTE) ? "set.on"
                                                                                   : "set.off"));
            break;
        case 10:
            ui_s2_cat(
                buf, cap,
                ui_tr(ctx, (ctx->gfx.post_effects & UI_GFX_POST_FX_DITHER) ? "set.on" : "set.off"));
            break;
        case 11:
            ui_s2_cat(buf, cap,
                      ui_tr(ctx, (ctx->gfx.post_effects & UI_GFX_POST_FX_SATURATION) ? "set.on"
                                                                                     : "set.off"));
            break;
        case 12:
            ui_s2_cat(
                buf, cap,
                ui_tr(ctx, (ctx->gfx.post_effects & UI_GFX_POST_FX_CA) ? "set.on" : "set.off"));
            break;
        case 13: {
            static const char *vk[4] = {"gfx.vis_val_off", "gfx.vis_val_contrast",
                                        "gfx.vis_val_presharp", "gfx.vis_val_contrast_presharp"};
            ui_s2_cat(buf, cap, ui_tr(ctx, vk[ctx->gfx.vis_mode % 4u]));
            meta->tip_key = "gfx.vis_tip";
            break;
        }
        case 14:
            ui_s2_cat_tenths(buf, cap, ctx->gfx.vis_contrast);
            break;
        case 15:
            ui_s2_cat_tenths(buf, cap, ctx->gfx.vis_presharp);
            break;
        case 16: {
            static const char *wk[3] = {"set.viewport", "set.borderless", "set.fullscreen"};
            ui_s2_cat(buf, cap, ui_tr(ctx, wk[ctx->gfx.window_mode % 3u]));
            meta->tip_key = "gfx.window_tip";
            break;
        }
        case 17:
            ui_s2_cat(buf, cap, ui_gfx_res_str(ctx->gfx.resolution_idx));
            break;
        case 18:
            ui_s2_cat(buf, cap, ui_tr(ctx, ctx->gfx.vsync ? "set.on" : "set.off"));
            break;
        case 19:
            ui_s2_cat(buf, cap, ui_tr(ctx, ctx->gfx.hud ? "set.on" : "set.off"));
            break;
        case 20:
            ui_s2_cat(buf, cap, ui_tr(ctx, ctx->gfx.osd ? "set.on" : "set.off"));
            break;
        case 21:
            ui_s2_cat(
                buf, cap,
                ui_tr(ctx, ctx->gfx.osd_readable ? "preset.osd_readable" : "set.osd_realistic"));
            break;
        case 22:
            ui_s2_cat_int(buf, cap, (int32_t)ctx->gfx.hud_scale_pct);
            ui_s2_cat(buf, cap, " %");
            break;
        case 23:
            ui_s2_cat_int(buf, cap, (int32_t)ctx->gfx.osd_alpha_pct);
            ui_s2_cat(buf, cap, " %");
            break;
        default:
            meta->arrows = 0;
            break;
        }
        break;
    case 2: {
        hid_profile prof;
        int have_prof = ui_cal_profile_get(ctx, &prof);
        switch (row) {
        case 0:
            ui_s2_cat(buf, cap, ui_s2_device_label(ctx, st));
            break;
        case 1:
            ui_s2_cat(buf, cap, ui_mode_str(s->stick_mode));
            meta->arrows = 1;
            break;
        case 2:
            ui_s2_cat(buf, cap, ui_tr(ctx, "set.run"));
            meta->action = 1;
            break;
        case 3:
            ui_s2_cat(buf, cap, ui_tr(ctx, "set.open"));
            meta->action = 1;
            break;
        case 4:
        case 5:
        case 6:
        case 7: {
            static const uint8_t chs[4] = {0u, 1u, 3u, 2u};
            int ch = (int)chs[(row - 4u) & 3u];
            float dz = have_prof ? prof.deadband[ch] : 0.0f;
            int pct = (int)(dz * 100.0f + 0.5f);
            ui_s2_cat_int(buf, cap, (int32_t)pct);
            ui_s2_cat(buf, cap, " %");
            meta->arrows = 1;
            meta->tip_key = "set.deadzone_tip";
            break;
        }
        case 8:
        case 9:
        case 10:
        case 11: {
            static const uint8_t chs[4] = {0u, 1u, 3u, 2u};
            int ch = (int)chs[(row - 8u) & 3u];
            float tr = have_prof ? prof.trim[ch] : 0.0f;
            int pct = (int)(tr * 100.0f + (tr >= 0.0f ? 0.5f : -0.5f));
            if (pct > 0)
                ui_s2_cat(buf, cap, "+");
            ui_s2_cat_int(buf, cap, (int32_t)pct);
            ui_s2_cat(buf, cap, " %");
            meta->arrows = 1;
            break;
        }
        case 12:
        case 13:
        case 14:
        case 15: {
            static const uint8_t chs[4] = {0u, 1u, 3u, 2u};
            int ch = (int)chs[(row - 12u) & 3u];
            int inv = have_prof ? (int)prof.invert[ch] : 0;
            ui_s2_cat(buf, cap, inv ? "[✓] " : "[ ] ");
            ui_s2_cat(buf, cap, ui_tr(ctx, inv ? "set.on" : "set.off"));
            meta->arrows = 1;
            break;
        }
        case 16:
            ui_s2_cat(buf, cap, ui_tr(ctx, "set.run"));
            meta->action = 1;
            break;
        case 17:
            ui_s2_cat_int(buf, cap, (int32_t)s->repeat_delay_ms);
            ui_s2_cat(buf, cap, " ms");
            meta->arrows = 1;
            break;
        case 18:
            ui_s2_cat_int(buf, cap, (int32_t)s->repeat_rate_ms);
            ui_s2_cat(buf, cap, " ms");
            meta->arrows = 1;
            break;
        default:
            break;
        }
        break;
    }
    case 3:
        switch (row) {
        case 0:
            ui_s2_cat(buf, cap, ui_tr(ctx, ui_preset_name_key(st->drone_preset_id)));
            meta->arrows = 1;
            break;
        case 1:
            ui_s2_cat(buf, cap, ui_tr(ctx, ui_gfx_cam_key(ctx->gfx.camera_profile)));
            meta->arrows = 1;
            break;
        case 2: {
            char tx[24];
            uint8_t dbm = ui_vtx_power_effective(ctx, st);
            ui_fmt_int(tx, sizeof(tx), (int32_t)dbm);
            ui_s2_cat(buf, cap, tx);
            ui_s2_cat(buf, cap, " dBm");
            meta->arrows = 1;
            break;
        }
        case 3:
            if (ctx->drone_info_valid && ctx->drone_antenna[0] != '\0')
                ui_s2_cat(buf, cap, ctx->drone_antenna);
            else
                ui_s2_cat(buf, cap, "RHCP 2 dBi");
            meta->disabled = 1;
            break;
        case 4:
            if (ctx->drone_info_valid && ctx->drone_frequency[0] != '\0')
                ui_s2_cat(buf, cap, ctx->drone_frequency);
            else
                ui_s2_cat(buf, cap, "5800 MHz");
            meta->disabled = 1;
            break;
        case 5:
            if (ctx->drone_info_valid && ctx->drone_mass_tw[0] != '\0') {
                ui_s2_cat(buf, cap, ctx->drone_mass_tw);
            } else {
                const char *auw =
                    st->drone_preset_id % 3u == 1u
                        ? "600 g · 9.3"
                        : (st->drone_preset_id % 3u == 0u ? "275 g · ≈5.6" : "940 g · ≈5.2");
                ui_s2_cat(buf, cap, auw);
            }
            meta->disabled = 1;
            break;
        case 6:
            if (ctx->drone_pid_valid && ctx->drone_pid_rates[0] != '\0')
                ui_s2_cat(buf, cap, ctx->drone_pid_rates);
            else
                ui_s2_cat(buf, cap, ui_tr(ctx, "set.postmvp"));
            meta->disabled = 1;
            break;
        case 7:
            ui_s2_cat(buf, cap, ui_tr(ctx, "set.postmvp"));
            meta->disabled = 1;
            break;
        case 8:
            /* T-102 (PP5, Q9): кнопка «Подключить/Отключить» Betaflight
             * Configurator; в cleanroom-сборке строка недоступна и помечена. */
            if (!ctx->bf_bridge_available) {
                ui_s2_cat(buf, cap, ui_tr(ctx, "set.bf_unavailable"));
                meta->disabled = 1;
            } else {
                ui_s2_cat(
                    buf, cap,
                    ui_tr(ctx, ctx->bf_bridge_running ? "set.bf_disconnect" : "set.bf_connect"));
                meta->action = 1;
            }
            break;
        default:
            break;
        }
        break;
    case 4:
        meta->arrows = 1;
        switch (row) {
        case 0:
            ui_s2_cat(buf, cap, ui_tr(ctx, ctx->a11y_flicker_reduce ? "set.on" : "set.off"));
            meta->tip_key = "set.flicker_tip";
            break;
        case 1:
            ui_s2_cat(buf, cap, ui_tr(ctx, ctx->a11y_flashes ? "set.on" : "set.off"));
            break;
        default:
            meta->arrows = 0;
            break;
        }
        break;
    case 5:
        switch (row) {
        case 0:
            ui_s2_cat(buf, cap, "v0.1 MVP");
            break;
        case 1:
            ui_s2_cat(buf, cap, "GL 2.1 / WebGL1");
            break;
        case 2:
            ui_s2_cat(buf, cap, "Betaflight 4.5.1 SITL");
            break;
        case 3:
            ui_s2_cat(buf, cap, ui_tr(ctx, "set.audio_off"));
            meta->disabled = 1;
            break;
        case 4:
            ui_s2_cat(buf, cap, ui_tr(ctx, "set.open"));
            meta->action = 1;
            break;
        case 5:
            ui_s2_cat(buf, cap, ui_tr(ctx, "set.run"));
            meta->action = 1;
            meta->tip_key = "set.reset_tip";
            break;
        case 6:
            ui_s2_cat(buf, cap, ui_tr(ctx, "set.quit_action"));
            meta->action = 1;
            break;
        default:
            break;
        }
        break;
    default:
        break;
    }
    if (meta->disabled) {
        meta->arrows = 0;
        meta->action = 0;
    }
}

int ui_settings_row_is_action(const struct ui_ctx *ctx, const ui_state *st, int tab, uint16_t row) {
    char b[8];
    ui_row_meta meta;
    ui_settings_row_get(ctx, st, tab, row, b, sizeof(b), &meta);
    return meta.action && !meta.disabled;
}

static void ui_draw_setting_row(struct ui_ctx *ctx, const ui_state *st, int tab, uint16_t row,
                                float x, float y, float w, float h) {
    char val[128];
    char tmp_full[UI_FULL_TEXT_CAP];
    ui_row_meta meta;
    int focused = (st->focus == row);
    /* T-097 (8c): non-overlapping hit ids per tab/widget (previously rows of
     * tab 2 collided with settings tabs 0x3300+i and other widgets). */
    uint32_t id_row = 0x100000u + (uint32_t)tab * 0x1000u + row;
    uint32_t id_la = 0x110000u + (uint32_t)tab * 0x1000u + row * 2u;
    uint32_t id_ra = id_la + 1u;
    uint32_t id_act = 0x120000u + (uint32_t)tab * 0x1000u + row;
    uint32_t id_tip = 0x130000u + (uint32_t)tab * 0x1000u + row;
    int hover_row;
    int hover_la;
    int hover_ra;
    int hover_act;
    int hover_tip;
    uint32_t fg;
    uint32_t dim;
    const char *key = ui_tr(ctx, ui_settings_row_title_key(tab, row));
    const char *tip_text = NULL;
    float kw;
    float tip_x = 0.0f, tip_y = 0.0f, tip_sz = 0.0f;
    uint8_t tr_val = 0u, tr_key = 0u;
    ui_hit *hit;
    tmp_full[0] = '\0';
    ui_settings_row_get(ctx, st, tab, row, val, sizeof(val), &meta);
    hover_row = ui_hit_hovered(ctx, id_row);
    hover_la = ui_hit_hovered(ctx, id_la);
    hover_ra = ui_hit_hovered(ctx, id_ra);
    hover_act = ui_hit_hovered(ctx, id_act);
    hover_tip = ui_hit_hovered(ctx, id_tip);
    fg = focused ? UI_COL_BG : (meta.disabled ? UI_COL_DIM : UI_COL_HI);
    dim = focused ? UI_COL_BG : UI_COL_DIM;
    if (meta.disabled && !focused) {
        fg = UI_COL_DIM;
        dim = UI_COL_DIM;
    }
    if (focused) {
        ui_d_quad(ctx, x, y, w, h, UI_COL_AMBER, UI_LAYER_CONTENT);
    } else if (hover_row && !meta.disabled) {
        ui_d_quad(ctx, x, y, w, h, UI_COL_PANEL2, UI_LAYER_CONTENT);
        ui_d_outline(ctx, x, y, w, h, 1.0f, UI_COL_LINE2, UI_LAYER_CONTENT + 1u);
    } else {
        ui_d_dotted_hline(ctx, x, y + h - 1.0f, w, UI_COL_LINE, UI_LAYER_CONTENT);
    }
    {
        float label_max = meta.arrows ? 244.0f : (meta.action ? 300.0f : 200.0f);
        if (meta.tip_key)
            label_max = 236.0f;
        kw = ui_d_text_clip(ctx, x + 10.0f, y + 11.0f, label_max, key, 0, fg, UI_LAYER_CONTENT + 1u,
                            0, dim, &tr_key);
        if (tr_key) {
            size_t n = strlen(key);
            if (n >= sizeof(tmp_full))
                n = sizeof(tmp_full) - 1u;
            memcpy(tmp_full, key, n);
            tmp_full[n] = '\0';
        }
    }
    if (meta.tip_key) {
        tip_text = ui_tr(ctx, meta.tip_key);
        tip_x = x + 10.0f + kw + 6.0f;
        tip_y = y + 11.0f;
        tip_sz = ui_d_tip_icon(ctx, tip_x, tip_y, 0, fg, hover_tip && !focused);
    }
    {
        float la_x = x + 290.0f;
        float ra_x = x + w - 32.0f;
        uint32_t value_col = (meta.disabled && !focused) ? UI_COL_DIM : fg;
        if (tab == 2 && row == 0 && !(st->flags & UI_STATE_FLAG_PAD_CONNECTED) && !focused)
            value_col = UI_COL_DIM; /* HR-002-8g: KEYBOARD shown as disabled */
        if (tab == 1 && row == 0 && ctx->gfx.preset == UI_GFX_PRESET_CUSTOM && !focused)
            value_col = UI_COL_AMBER; /* T-114: индикация Custom */
        if (meta.arrows) {
            /* T-097 (8f): on the amber focused row arrows stay dark on hover. */
            ui_d_text_clip_align(ctx, la_x, y + 13.0f, 28.0f, 28.0f, "←", 1,
                                 focused ? fg : (hover_la ? UI_COL_AMBER : dim),
                                 UI_LAYER_CONTENT + 1u, 0, 1, 0u, NULL);
            ui_d_text_clip_align(ctx, ra_x, y + 13.0f, 28.0f, 28.0f, "→", 1,
                                 focused ? fg : (hover_ra ? UI_COL_AMBER : dim),
                                 UI_LAYER_CONTENT + 1u, 0, 1, 0u, NULL);
            {
                float vx = la_x + 32.0f;
                float vw = ra_x - vx - 4.0f;
                if (vw < 30.0f)
                    vw = 30.0f;
                ui_d_text_clip_align(ctx, vx, y + 11.0f, vw, vw, val, 0, value_col,
                                     UI_LAYER_CONTENT + 1u, 0, 1, dim, &tr_val);
            }
        } else if (meta.action) {
            float vx = x + 320.0f;
            float vw = ra_x - vx - 4.0f;
            if (vw < 40.0f)
                vw = 40.0f;
            if (hover_act && !focused)
                ui_d_outline(ctx, x + w - 252.0f, y + 4.0f, 244.0f, h - 8.0f, 1.0f, UI_COL_AMBER,
                             UI_LAYER_CONTENT + 1u);
            ui_d_text_clip_align(ctx, vx, y + 11.0f, vw, vw, val, 0,
                                 focused ? fg : (hover_act ? UI_COL_AMBER : value_col),
                                 UI_LAYER_CONTENT + 1u, 0, 1, dim, &tr_val);
            ui_d_text_clip_align(ctx, ra_x, y + 13.0f, 28.0f, 28.0f, "→", 1,
                                 focused ? fg : (hover_act ? UI_COL_AMBER : dim),
                                 UI_LAYER_CONTENT + 1u, 0, 1, 0u, NULL);
        } else {
            float vx = x + 220.0f;
            float vw = x + w - 12.0f - vx;
            if (vw < 40.0f)
                vw = 40.0f;
            ui_d_text_clip_align(ctx, vx, y + 11.0f, vw, vw, val, 0, value_col,
                                 UI_LAYER_CONTENT + 1u, 0, 2, dim, &tr_val);
        }
    }
    hit = ui_d_hit(ctx, id_row, UI_HIT_ROW, row, 0, row, x, y, w, h);
    if (hit) {
        if (tr_val)
            ui_d_hit_full(hit, val, 1);
        else if (tr_key)
            ui_d_hit_full(hit, tmp_full, 1);
    }
    if (meta.arrows) {
        float la_x = x + 290.0f;
        float ra_x = x + w - 32.0f;
        hit = ui_d_hit(ctx, id_la, UI_HIT_ARROW, row, -1, row, la_x, y, 28.0f, h);
        (void)hit;
        hit = ui_d_hit(ctx, id_ra, UI_HIT_ARROW, row, 1, row, ra_x, y, 28.0f, h);
        (void)hit;
    } else if (meta.action) {
        hit = ui_d_hit(ctx, id_act, UI_HIT_ACTION, row, 0, row, x + w - 252.0f, y, 244.0f, h);
        (void)hit;
    }
    if (tip_text) {
        hit = ui_d_hit(ctx, id_tip, UI_HIT_TIP, row, 0, row, tip_x, tip_y, tip_sz, tip_sz);
        if (hit) {
            ui_d_hit_tip(hit, tip_text);
            hit->tip_id = id_tip;
        }
    }
}

static void ui_draw_tabs_simple(struct ui_ctx *ctx, const ui_state *st, int menu, float start_x,
                                float y, float tab_h, uint32_t hit_base) {
    const char *tabs[6];
    int n = 0, i;
    float x = start_x;
    ui_tab_menu_labels(menu, tabs, &n);
    for (i = 0; i < n; i++) {
        const char *lab = ui_tr(ctx, tabs[i]);
        float tw = ui_d_text_width_virtual(ctx, lab, 1);
        float w = tw + 20.0f;
        int on = (st->tab == (uint8_t)i);
        int hov = ui_hit_hovered(ctx, hit_base + (uint32_t)i);
        if (w < 40.0f)
            w = 40.0f;
        if (x + w > 1214.0f)
            break;
        if (on) {
            ui_d_quad(ctx, x, y, w, tab_h, UI_COL_AMBER, UI_LAYER_HEADER + 1u);
            ui_d_text_clip_align(ctx, x, y + 4.0f, w, w - 4.0f, lab, 1, UI_COL_BG,
                                 UI_LAYER_HEADER + 2u, 0, 1, 0u, NULL);
        } else {
            if (hov)
                ui_d_quad(ctx, x, y, w, tab_h, UI_COL_BG2, UI_LAYER_HEADER);
            ui_d_outline(ctx, x, y, w, tab_h, 1.0f, hov ? UI_COL_AMBER : UI_COL_LINE,
                         UI_LAYER_HEADER + 1u);
            ui_d_text_clip_align(ctx, x, y + 4.0f, w, w - 4.0f, lab, 1,
                                 hov ? UI_COL_HI : UI_COL_DIM, UI_LAYER_HEADER + 2u, 0, 1, 0u,
                                 NULL);
        }
        ui_d_hit(ctx, hit_base + (uint32_t)i, UI_HIT_TAB, 0u, (int16_t)i, 0u, x, y, w, tab_h);
        x += w + 6.0f;
    }
}

/* T-102: статус/уведомление моста Betaflight Configurator на вкладке «Дрон/VTX». */
static void ui_s2_draw_bf_status(struct ui_ctx *ctx, float xv, float yv, float wv) {
    char body[160];
    char notice_line[96];
    uint32_t col = UI_COL_DIM;
    uint32_t ncol = UI_COL_OK;
    int lines;
    float h;
    body[0] = '\0';
    notice_line[0] = '\0';
    if (!ctx->bf_bridge_available) {
        ui_s2_cat(body, sizeof(body), ui_tr(ctx, "set.bf_status_unavail"));
        col = UI_COL_DIM;
    } else if (ctx->bf_bridge_error == UI_BF_ERR_PORT_BUSY) {
        ui_s2_cat(body, sizeof(body), ui_tr(ctx, "set.bf_status_err"));
        ui_s2_cat(body, sizeof(body), ": ");
        ui_s2_cat(body, sizeof(body), ui_tr(ctx, "set.bf_err_busy"));
        col = UI_COL_ERR;
    } else if (ctx->bf_bridge_error == UI_BF_ERR_GENERAL) {
        ui_s2_cat(body, sizeof(body), ui_tr(ctx, "set.bf_status_err"));
        ui_s2_cat(body, sizeof(body), ": ");
        ui_s2_cat(body, sizeof(body), ui_tr(ctx, "set.bf_err_start"));
        col = UI_COL_ERR;
    } else if (ctx->bf_bridge_running) {
        ui_s2_cat(body, sizeof(body), ui_tr(ctx, "set.bf_status_on"));
        ui_s2_cat(body, sizeof(body), " · 127.0.0.1:");
        ui_s2_cat_int(body, sizeof(body), (int32_t)ctx->bf_bridge_port);
        col = UI_COL_OK;
    } else {
        ui_s2_cat(body, sizeof(body), ui_tr(ctx, "set.bf_status_off"));
        ui_s2_cat(body, sizeof(body), " · 127.0.0.1:");
        ui_s2_cat_int(body, sizeof(body), (int32_t)ctx->bf_bridge_port);
        col = UI_COL_DIM;
    }
    lines = ui_d_wrap_count(ctx, body, wv - 24.0f, 1);
    if (lines < 1)
        lines = 1;
    h = 8.0f + 18.0f + 4.0f + (float)lines * 18.0f + 8.0f;
    if (ctx->bf_bridge_notice != (uint8_t)UI_BF_NOTICE_NONE &&
        ctx->now_tick < ctx->bf_bridge_notice_until) {
        const char *nk = "set.bf_notice_stopped";
        int nlines;
        switch (ctx->bf_bridge_notice) {
        case UI_BF_NOTICE_STARTED:
            nk = "set.bf_notice_started";
            ncol = UI_COL_OK;
            break;
        case UI_BF_NOTICE_STOPPED:
            nk = "set.bf_notice_stopped";
            ncol = UI_COL_AMBER;
            break;
        case UI_BF_NOTICE_ERR_BUSY:
            nk = "set.bf_notice_busy";
            ncol = UI_COL_ERR;
            break;
        case UI_BF_NOTICE_ERR_START:
            nk = "set.bf_notice_start";
            ncol = UI_COL_ERR;
            break;
        case UI_BF_NOTICE_ERR_UNAVAILABLE:
            nk = "set.bf_notice_unavail";
            ncol = UI_COL_WARN;
            break;
        default:
            nk = NULL;
            break;
        }
        if (nk) {
            ui_s2_cat(notice_line, sizeof(notice_line), ui_tr(ctx, nk));
            nlines = ui_d_wrap_count(ctx, notice_line, wv - 24.0f, 1);
            if (nlines < 1)
                nlines = 1;
            h += 4.0f + (float)nlines * 18.0f;
        }
    }
    ui_d_well(ctx, xv, yv, wv, h);
    ui_d_text(ctx, xv + 12.0f, yv + 8.0f, ui_tr(ctx, "set.bf_note_title"), 1, UI_COL_CYAN,
              UI_LAYER_CONTENT, 0);
    ui_d_text_wrap(ctx, xv + 12.0f, yv + 30.0f, wv - 24.0f, body, 1, col, UI_LAYER_CONTENT, 0);
    if (notice_line[0] != '\0') {
        float ny = yv + 30.0f + (float)lines * 18.0f + 4.0f;
        ui_d_text_wrap(ctx, xv + 12.0f, ny, wv - 24.0f, notice_line, 1, ncol, UI_LAYER_CONTENT, 0);
    }
}

/* T-114: блок подсказок/предупреждений на вкладке «Графика/Видео»: первый
 * запуск, Custom, предупреждения High/Ultra/True на 9600 GT / «зависит от
 * GPU», visibility off, post off, окно на слабом GPU, определённый GPU. */
static float ui_s2_draw_gfx_notes(struct ui_ctx *ctx, float xv, float yv, float wv) {
    const char *keys[8];
    char gpu_line[160];
    float inner_w = wv - 24.0f;
    float h;
    float y;
    int n;
    int i;
    keys[0] = NULL;
    n = ui_gfx_note_keys(&ctx->gfx, ctx->gfx_gpu_tier, ctx->gfx_first_run, keys, 8);
    gpu_line[0] = '\0';
    if (ctx->gfx_gpu_renderer[0]) {
        ui_s2_cat(gpu_line, sizeof(gpu_line), "GPU: ");
        ui_s2_cat(gpu_line, sizeof(gpu_line), ctx->gfx_gpu_renderer);
    }
    if (n <= 0 && gpu_line[0] == '\0')
        return 0.0f;
    h = 8.0f + 18.0f + 4.0f + 8.0f;
    for (i = 0; i < n; i++) {
        int lines = ui_d_wrap_count(ctx, ui_tr(ctx, keys[i]), inner_w, 1);
        if (lines < 1)
            lines = 1;
        h += (float)lines * 18.0f + 2.0f;
    }
    if (gpu_line[0] != '\0') {
        int lines = ui_d_wrap_count(ctx, gpu_line, inner_w, 1);
        if (lines < 1)
            lines = 1;
        h += (float)lines * 18.0f;
    }
    if (yv + h > 558.0f)
        h = 558.0f - yv;
    if (h < 30.0f)
        return 0.0f;
    ui_d_well(ctx, xv, yv, wv, h);
    ui_d_text(ctx, xv + 12.0f, yv + 8.0f, ui_tr(ctx, "gfx.notes_title"), 1, UI_COL_CYAN,
              UI_LAYER_CONTENT, 0);
    y = yv + 30.0f;
    for (i = 0; i < n; i++) {
        uint32_t col = UI_COL_DIM;
        const char *k = keys[i];
        if (strstr(k, "warn") != NULL)
            col = UI_COL_WARN;
        else if (strstr(k, "custom") != NULL)
            col = UI_COL_AMBER;
        if (y + 18.0f > yv + h)
            break;
        y += ui_d_text_wrap(ctx, xv + 12.0f, y, inner_w, ui_tr(ctx, k), 1, col, UI_LAYER_CONTENT,
                            0) +
             2.0f;
    }
    if (gpu_line[0] != '\0' && y + 18.0f <= yv + h)
        (void)ui_d_text_wrap(ctx, xv + 12.0f, y, inner_w, gpu_line, 1, UI_COL_DIM, UI_LAYER_CONTENT,
                             0);
    return h;
}

/* T-144: статус калибровки активного пульта + предупреждение о центре/триме. */
static float ui_s2_draw_cal_status(struct ui_ctx *ctx, float xv, float yv, float wv) {
    const char *st_key = "cal.status_exempt";
    uint32_t st_col = UI_COL_DIM;
    float inner_w = wv - 24.0f;
    float h;
    float y;
    int sl;
    int cl = 0;
    int hl = 0;
    int shl = 0;
    if (ctx->hid_cal_state == UI_CAL_STATE_EXEMPT && !ctx->hid_center_warn && !ctx->hid_cal_shared)
        return 0.0f;
    switch (ctx->hid_cal_state) {
    case UI_CAL_STATE_REQUIRED:
        st_key = "cal.status_required";
        st_col = UI_COL_ERR;
        break;
    case UI_CAL_STATE_OK:
        st_key = "cal.status_ok";
        st_col = UI_COL_OK;
        break;
    case UI_CAL_STATE_SHARED:
        st_key = "cal.status_shared";
        st_col = UI_COL_WARN;
        break;
    default:
        st_key = "cal.status_exempt";
        st_col = UI_COL_DIM;
        break;
    }
    sl = ui_d_wrap_count(ctx, ui_tr(ctx, st_key), inner_w, 1);
    if (sl < 1)
        sl = 1;
    if (ctx->hid_center_warn) {
        cl = ui_d_wrap_count(ctx, ui_tr(ctx, "cal.warn_center"), inner_w, 1);
        if (cl < 1)
            cl = 1;
    }
    if (ctx->hid_cal_state == UI_CAL_STATE_REQUIRED) {
        hl = ui_d_wrap_count(ctx, ui_tr(ctx, "cal.status_required_hint"), inner_w, 1);
        if (hl < 1)
            hl = 1;
    }
    if (ctx->hid_cal_state == UI_CAL_STATE_SHARED) {
        shl = ui_d_wrap_count(ctx, ui_tr(ctx, "cal.status_shared_tip"), inner_w, 1);
        if (shl < 1)
            shl = 1;
    }
    h = 8.0f + 18.0f + 4.0f + (float)sl * 18.0f;
    if (cl > 0)
        h += (float)cl * 18.0f;
    if (shl > 0)
        h += (float)shl * 18.0f + 2.0f;
    if (hl > 0)
        h += (float)hl * 18.0f;
    if (ctx->hid_cal_label[0] != '\0')
        h += 16.0f;
    h += 8.0f;
    if (yv + h > 618.0f)
        h = 618.0f - yv;
    if (h < 30.0f)
        return 0.0f;
    ui_d_well(ctx, xv, yv, wv, h);
    ui_d_text(ctx, xv + 12.0f, yv + 8.0f, ui_tr(ctx, "set.cal_status_title"), 1, UI_COL_CYAN,
              UI_LAYER_CONTENT, 0);
    y = yv + 30.0f;
    y += ui_d_text_wrap(ctx, xv + 12.0f, y, inner_w, ui_tr(ctx, st_key), 1, st_col,
                        UI_LAYER_CONTENT, 0);
    if (ctx->hid_center_warn && y + 18.0f <= yv + h) {
        y += ui_d_text_wrap(ctx, xv + 12.0f, y, inner_w, ui_tr(ctx, "cal.warn_center"), 1,
                            UI_COL_WARN, UI_LAYER_CONTENT, 0);
    }
    if (ctx->hid_cal_state == UI_CAL_STATE_SHARED && y + 18.0f <= yv + h) {
        y += ui_d_text_wrap(ctx, xv + 12.0f, y, inner_w, ui_tr(ctx, "cal.status_shared_tip"), 1,
                            UI_COL_WARN, UI_LAYER_CONTENT, 0) +
             2.0f;
    }
    if (ctx->hid_cal_state == UI_CAL_STATE_REQUIRED && y + 18.0f <= yv + h) {
        y += ui_d_text_wrap(ctx, xv + 12.0f, y, inner_w, ui_tr(ctx, "cal.status_required_hint"), 1,
                            UI_COL_DIM, UI_LAYER_CONTENT, 0);
    }
    if (ctx->hid_cal_label[0] != '\0' && y + 14.0f <= yv + h) {
        char lab[160];
        lab[0] = '\0';
        ui_s2_cat(lab, sizeof(lab), ui_tr(ctx, "cal.device"));
        ui_s2_cat(lab, sizeof(lab), ": ");
        ui_s2_cat(lab, sizeof(lab), ctx->hid_cal_label);
        ui_d_text_clip(ctx, xv + 12.0f, y, inner_w, lab, 1, UI_COL_DIM, UI_LAYER_CONTENT, 0, 0u,
                       NULL);
    }
    return h;
}

/* T-145: баннер статуса подключения hot-plug пульта (блокировка калибровки,
 * отключение/безопасный режим, клавиатурный fallback). Рисуется только при
 * ненулевом/нештатном состоянии — обычные сценарии/золотые хеши не меняются. */
static void ui_s2_draw_hid_link_banner(struct ui_ctx *ctx, const ui_state *st) {
    const char *key;
    uint32_t col;
    float x = 64.0f;
    float w = 1152.0f;
    float y;
    float h;
    if (!ctx || !st)
        return;
    if (ctx->hid_link_state == UI_HID_LINK_NONE ||
        ctx->hid_link_state == UI_HID_LINK_CONNECTED)
        return;
    if (st->screen == UI_SCREEN_CALIBRATION || st->screen == UI_SCREEN_BINDINGS)
        return;
    switch (ctx->hid_link_state) {
    case UI_HID_LINK_BLOCKED:
        key = "hid.link_blocked";
        col = UI_COL_ERR;
        break;
    case UI_HID_LINK_FALLBACK:
        key = "hid.link_fallback";
        col = UI_COL_WARN;
        break;
    case UI_HID_LINK_DISCONNECTED:
        key = "hid.link_disconnected";
        col = UI_COL_WARN;
        break;
    default:
        return;
    }
    if (st->screen == UI_SCREEN_FLIGHT) {
        y = 48.0f;
        h = 22.0f;
    } else {
        y = 78.0f;
        h = 18.0f;
    }
    ui_d_quad(ctx, x, y, w, h, ui_d_col_alpha(UI_COL_BG2, 0xE0), UI_LAYER_HINT - 4u);
    ui_d_outline(ctx, x, y, w, h, 1.0f, col, UI_LAYER_HINT - 3u);
    ui_d_text_clip_align(ctx, x + 8.0f, y + (st->screen == UI_SCREEN_FLIGHT ? 2.0f : 0.0f),
                         w - 16.0f, w - 16.0f, ui_tr(ctx, key), 1, col, UI_LAYER_HINT - 2u, 0, 1,
                         0u, NULL);
}

/* ------------------------------------------------------------------ SETTINGS */

void ui_d_screen_settings(struct ui_ctx *ctx, const ui_state *st, const ui_frame_in *in) {
    static const char *keys[5] = {"↑↓", "←→", "Q/E", "Enter", "Esc"};
    static const char *labels[5] = {"hint.row", "hint.value", "hint.tab", "hint.confirm",
                                    "hint.back_save"};
    static const char *foot_keys[6] = {"set.foot_ui",    "set.foot_gfx",  "set.foot_input",
                                       "set.foot_drone", "set.foot_a11y", "set.foot_sys"};
    static const char *tab_titles[6] = {"set.ui",    "set.gfx",  "set.input",
                                        "set.drone", "set.a11y", "set.sys"};
    static const char *note_titles[6] = {"set.defaults_note_title", "gfx.note_title",
                                         "set.input_binds_title",   "set.drone_note_title",
                                         "set.a11y_note_title",     "set.sys_note_title"};
    static const char *note_bodies[6] = {"set.defaults_note", "gfx.note_body", "set.input_note",
                                         "set.drone_note",    "set.a11y_note", "set.sys_note"};
    int tab = st->tab < 6u ? (int)st->tab : 0;
    int total_rows = ui_settings_row_count(tab);
    int visible = (int)st->visible_rows;
    int i;
    float row_y = 146.0f;
    char title[96];
    if (visible < 2)
        visible = 2;
    if (visible > 12)
        visible = 12;
    ui_d_header(ctx, st, "set.title", NULL, "Q/E · L RU/EN");
    ui_draw_tabs_simple(ctx, st, 0, 250.0f, 44.0f, 28.0f, 0x3300u);
    ui_d_panel(ctx, 64.0f, 98.0f, 1152.0f, 524.0f);
    title[0] = '\0';
    ui_s2_cat(title, sizeof(title), ui_tr(ctx, tab_titles[tab]));
    ui_s2_cat(title, sizeof(title), " / Q · E");
    ui_d_text(ctx, 92.0f, 116.0f, title, 1, UI_COL_OK, UI_LAYER_CONTENT, 0);
    for (i = 0; i < visible; i++) {
        int row = (int)st->scroll + i;
        if (row >= total_rows)
            break;
        ui_draw_setting_row(ctx, st, tab, (uint16_t)row, 92.0f, row_y + (float)i * 44.0f, 600.0f,
                            44.0f);
    }
    if (total_rows > visible) {
        ui_d_scrollbar(ctx, 700.0f, row_y, 16.0f, (float)visible * 44.0f, st->scroll,
                       (uint16_t)visible, (uint16_t)total_rows, 0x3A00u, UI_SCROLL_SETTINGS);
    }
    if (tab == 5) {
        static const char *lic[10] = {"FuckPV — GPL-3.0-or-later",
                                      "Betaflight 4.5.1 — GPL-3.0-or-later",
                                      "IBM Plex Sans — SIL OFL 1.1",
                                      "SDL3 — zlib · own modules — MIT",
                                      "ui_font_xs: 8 px, 191 glyphs, 256×128 R8",
                                      "ui_font_small: 12 px, 191 glyphs, 256×256 R8",
                                      "ui_font: 16 px, 191 glyphs, 512×256 R8",
                                      "ui_font_large: 24/32/48 px strikes R8 AA",
                                      "TTF files are not shipped (OFL-IBM-Plex.txt)",
                                      "UI_API v2 · render_retro v0.6 · OSD 30×16"};
        float x = 740.0f;
        float y = 146.0f;
        float w = 452.0f;
        uint8_t lscroll = ctx->licenses_scroll;
        if (lscroll > 2u)
            lscroll = 2u;
        ui_d_well(ctx, x, y, w, 300.0f);
        ui_d_text(ctx, x + 12.0f, y + 10.0f, ui_tr(ctx, "set.sys_lic_title"), 1, UI_COL_CYAN,
                  UI_LAYER_CONTENT, 0);
        for (i = 0; i < 8; i++) {
            int li = (int)lscroll + i;
            if (li >= 10)
                break;
            ui_d_text_clip(ctx, x + 12.0f, y + 38.0f + (float)i * 26.0f, w - 40.0f, lic[li], 1,
                           UI_COL_HI, UI_LAYER_CONTENT, 0, 0u, NULL);
        }
        ui_d_scrollbar(ctx, x + w - 20.0f, y + 34.0f, 16.0f, 258.0f, lscroll, 8u, 10u, 0x3B00u,
                       UI_SCROLL_LICENSES);
        ui_d_note_box(ctx, 740.0f, 462.0f, 452.0f, ui_tr(ctx, note_titles[tab]),
                      ui_tr(ctx, note_bodies[tab]));
    } else if (tab == 2) {
        static const char *bk[8] = {"P", "R", "O", "L", "F3", "Q/E", "Enter", "Esc"};
        static const char *bl[8] = {"flight.pause", "flight.restart", "flight.osd",   "hint.lang",
                                    "flight.stats", "hint.tab",       "hint.confirm", "hint.back"};
        float x = 740.0f, y = 146.0f, w = 452.0f;
        float hbox = 8.0f + 18.0f + 4.0f + 8.0f * 26.0f + 8.0f;
        ui_d_well(ctx, x, y, w, hbox);
        ui_d_text(ctx, x + 12.0f, y + 8.0f, ui_tr(ctx, "set.input_binds_title"), 1, UI_COL_CYAN,
                  UI_LAYER_CONTENT, 0);
        for (i = 0; i < 8; i++) {
            float yy = y + 34.0f + (float)i * 26.0f;
            float kw = ui_d_text_width_virtual(ctx, bk[i], 1) + 12.0f;
            if (kw < 24.0f)
                kw = 24.0f;
            ui_d_outline(ctx, x + 12.0f, yy, kw, 22.0f, 1.0f, UI_COL_LINE2, UI_LAYER_CONTENT);
            ui_d_text_align(ctx, x + 12.0f, yy + 2.0f, kw, bk[i], 1, UI_COL_OK, UI_LAYER_CONTENT, 0,
                            1);
            ui_d_text_clip(ctx, x + 12.0f + kw + 8.0f, yy + 2.0f, w - 24.0f - kw - 12.0f,
                           ui_tr(ctx, bl[i]), 1, UI_COL_HI, UI_LAYER_CONTENT, 0, 0u, NULL);
        }
        {
            float nh2 =
                ui_d_note_box(ctx, 740.0f, y + hbox + 12.0f, 452.0f,
                              ui_tr(ctx, "set.input_note_title"), ui_tr(ctx, "set.input_note"));
            float sy = y + hbox + 12.0f + nh2 + 8.0f;
            if (sy < 600.0f)
                (void)ui_s2_draw_cal_status(ctx, 740.0f, sy, 452.0f);
        }
    } else {
        float nh = ui_d_note_box(ctx, 740.0f, 146.0f, 452.0f, ui_tr(ctx, note_titles[tab]),
                                 ui_tr(ctx, note_bodies[tab]));
        if (tab == 3) {
            /* T-102: статус/уведомление Betaflight Configurator под заметкой. */
            float by = 146.0f + nh + 10.0f;
            if (by < 560.0f)
                ui_s2_draw_bf_status(ctx, 740.0f, by, 452.0f);
        } else if (tab == 1) {
            /* T-114: подсказки/предупреждения пресетов и Custom. */
            float by = 146.0f + nh + 10.0f;
            if (by < 558.0f)
                (void)ui_s2_draw_gfx_notes(ctx, 740.0f, by, 452.0f);
        }
    }
    /* T-097 (8d): footer wraps to multiple lines instead of ellipsis. */
    ui_d_text_wrap(ctx, 92.0f, 572.0f, 1096.0f, ui_tr(ctx, foot_keys[tab]), 1, UI_COL_DIM,
                   UI_LAYER_CONTENT, 0);
    ui_d_hintbar(ctx, st, in, keys, labels, 5);
}

/* ------------------------------------------------------------------ CALIBRATION */

static void ui_cal_s2_pct(char *buf, size_t cap, float v, int sign_plus) {
    int pct;
    buf[0] = '\0';
    pct = (int)(v * 100.0f + (v >= 0.0f ? 0.5f : -0.5f));
    if (sign_plus && pct > 0)
        ui_s2_cat(buf, cap, "+");
    ui_s2_cat_int(buf, cap, (int32_t)pct);
    ui_s2_cat(buf, cap, " %");
}

void ui_d_screen_calibration(struct ui_ctx *ctx, const ui_state *st, const ui_frame_in *in) {
    static const char *keys[4] = {"↑↓", "Enter", "Q/E", "Esc"};
    static const char *labels[4] = {"hint.select", "hint.confirm", "hint.step", "hint.cancel"};
    static const char *step_keys[6] = {"cal.device",     "cal.center",   "cal.extremes",
                                       "cal.directions", "cal.deadzone", "cal.verify"};
    static const char *inst_keys[6] = {"cal.device_inst",   "cal.center_inst",
                                       "cal.extremes_inst", "cal.directions_inst",
                                       "cal.deadzone_inst", "cal.verify_inst"};
    static const char *dir_keys[4] = {"cal.dir_roll_right", "cal.dir_pitch_up",
                                      "cal.dir_throttle_up", "cal.dir_yaw_right"};
    static const char *btn_keys[4] = {"cal.next", "cal.back", "cal.retry", "cal.cancel"};
    static const uint8_t bar_ch[4] = {2u, 3u, 0u, 1u}; /* THR, YAW, ROLL, PITCH (8i1) */
    static const char *bar_names[4] = {"THR", "YAW", "ROLL", "PITCH"};
    static const char *axis_names[4] = {"ROLL", "PITCH", "YAW", "THR"};
    static const uint8_t edit_ch[4] = {0u, 1u, 3u, 2u}; /* roll, pitch, yaw, throttle */
    int step = ctx->cal_step < 6u ? (int)ctx->cal_step : 0;
    int i;
    int active_dir = (step == 3) ? ui_cal_next_dir(ctx) : -1;
    const char *inst_key = inst_keys[step];
    hid_profile prof;
    int have_prof;
    char buf[96], right[160];
    float lx = 0.0f, ly = 0.0f, rx = 0.0f, ry = 0.0f;
    int mode = st->stick_mode;
    if (step == 3) {
        if (active_dir >= 0 && active_dir < 4)
            inst_key = dir_keys[active_dir];
        else
            inst_key = "cal.dir_done";
    }
    have_prof = ui_cal_profile_get(ctx, &prof);
    if (ctx->hid_connected) {
        if (mode == 0) {
            lx = ctx->hid_ch[3];
            ly = ctx->hid_ch[2];
            rx = ctx->hid_ch[0];
            ry = ctx->hid_ch[1];
        } else if (mode == 1) {
            lx = ctx->hid_ch[3];
            ly = ctx->hid_ch[1];
            rx = ctx->hid_ch[0];
            ry = ctx->hid_ch[2];
        } else if (mode == 2) {
            lx = ctx->hid_ch[0];
            ly = ctx->hid_ch[1];
            rx = ctx->hid_ch[3];
            ry = ctx->hid_ch[2];
        } else {
            lx = ctx->hid_ch[0];
            ly = ctx->hid_ch[2];
            rx = ctx->hid_ch[3];
            ry = ctx->hid_ch[1];
        }
    }
    right[0] = '\0';
    ui_s2_cat(right, sizeof(right), ui_s2_device_label(ctx, st));
    ui_s2_cat(right, sizeof(right), " · ");
    ui_s2_cat(right, sizeof(right), ui_mode_str(st->stick_mode));
    if (ctx->hid_cal_state == UI_CAL_STATE_REQUIRED) {
        ui_s2_cat(right, sizeof(right), " · ");
        ui_s2_cat(right, sizeof(right), ui_tr(ctx, "cal.hdr_required"));
    } else if (ctx->hid_cal_state == UI_CAL_STATE_SHARED) {
        ui_s2_cat(right, sizeof(right), " · ");
        ui_s2_cat(right, sizeof(right), ui_tr(ctx, "cal.hdr_shared"));
    }
    ui_d_header(ctx, st, "cal.title", step_keys[step], right);
    ui_d_panel(ctx, 64.0f, 98.0f, 340.0f, 524.0f);
    ui_d_text(ctx, 92.0f, 116.0f, ui_tr(ctx, "cal.steps"), 1, UI_COL_OK, UI_LAYER_CONTENT, 0);
    ui_d_text(ctx, 92.0f + ui_d_text_width_virtual(ctx, ui_tr(ctx, "cal.steps"), 1) + 8.0f, 116.0f,
              "/ 6", 1, UI_COL_DIM, UI_LAYER_CONTENT, 0);
    for (i = 0; i < 6; i++) {
        float y = 152.0f + (float)i * 44.0f;
        uint8_t status = ctx->cal_status[i];
        uint32_t col = (status == 1u) ? UI_COL_OK : ((i == step) ? UI_COL_AMBER : UI_COL_DIM);
        char num[8];
        num[0] = '0';
        num[1] = (char)('1' + i);
        num[2] = '\0';
        if (i == step)
            ui_d_quad(ctx, 76.0f, y, 3.0f, 36.0f, UI_COL_AMBER, UI_LAYER_CONTENT);
        if (status == 1u) {
            ui_d_icon(ctx, 88.0f, y + 10.0f, 16.0f, 18, UI_COL_OK, UI_LAYER_CONTENT + 1u);
        } else if (i == step) {
            ui_d_text(ctx, 90.0f, y + 8.0f, ">", 1, UI_COL_AMBER, UI_LAYER_CONTENT + 1u, 0);
        } else {
            ui_d_text(ctx, 96.0f, y + 8.0f, "·", 1, UI_COL_DIM, UI_LAYER_CONTENT + 1u, 0);
        }
        ui_d_text(ctx, 118.0f, y + 8.0f, num, 1, col, UI_LAYER_CONTENT + 1u, 0);
        ui_d_text_clip(ctx, 148.0f, y + 8.0f, 230.0f, ui_tr(ctx, step_keys[i]), 1, col,
                       UI_LAYER_CONTENT + 1u, 0, 0u, NULL);
    }
    {
        float frac = (float)(step + 1) / 6.0f;
        int pct = (int)(frac * 100.0f + 0.5f);
        ui_d_well(ctx, 90.0f, 436.0f, 288.0f, 14.0f);
        ui_d_quad(ctx, 92.0f, 438.0f, 284.0f * frac, 10.0f, UI_COL_AMBER, UI_LAYER_CONTENT);
        buf[0] = '\0';
        ui_s2_cat(buf, sizeof(buf), st->lang == UI_LANG_EN ? "STEP " : "ШАГ ");
        ui_s2_cat_int(buf, sizeof(buf), step + 1);
        ui_s2_cat(buf, sizeof(buf), st->lang == UI_LANG_EN ? " OF 6 · " : " ИЗ 6 · ");
        ui_s2_cat_int(buf, sizeof(buf), pct);
        ui_s2_cat(buf, sizeof(buf), " %");
        ui_d_text(ctx, 90.0f, 458.0f, buf, 1, UI_COL_DIM, UI_LAYER_CONTENT, 0);
    }
    ui_d_text_wrap(ctx, 92.0f, 490.0f, 288.0f, ui_tr(ctx, "cal.hold_note"), 1, UI_COL_DIM,
                   UI_LAYER_CONTENT, 0);

    ui_d_panel(ctx, 420.0f, 98.0f, 500.0f, 524.0f);
    ui_d_text(ctx, 444.0f, 116.0f, ui_tr(ctx, step_keys[step]), 1, UI_COL_OK, UI_LAYER_CONTENT, 0);
    ui_d_text_wrap(ctx, 444.0f, 146.0f, 452.0f, ui_tr(ctx, inst_key), 1,
                   (step == 3 && active_dir >= 0) ? UI_COL_AMBER : UI_COL_HI, UI_LAYER_CONTENT, 0);
    if (step == 3) {
        ui_d_text_clip(ctx, 444.0f, 188.0f, 452.0f, ui_tr(ctx, "cal.directions_inst"), 1,
                       UI_COL_DIM, UI_LAYER_CONTENT, 0, 0u, NULL);
    }
    if (step == 4) {
        /* T-099 (8i2-b/8i4/Q10): deadzone, trim and inversion per axis with arrows. */
        for (i = 0; i < 4; i++) {
            float y = 172.0f + (float)i * 46.0f;
            int ch = (int)edit_ch[i];
            ui_d_text(ctx, 444.0f, y + 8.0f, axis_names[i], 1, UI_COL_OK, UI_LAYER_CONTENT, 0);
            /* deadzone cell: edit_row = i*3 + 0 */
            {
                int er = i * 3;
                float x = 522.0f;
                float w = 132.0f;
                int sel = (ctx->cal_edit_row == (uint8_t)er);
                int hovl = ui_hit_hovered(ctx, 0x8300u + (uint32_t)er * 2u);
                int hovr = ui_hit_hovered(ctx, 0x8300u + (uint32_t)er * 2u + 1u);
                ui_cal_s2_pct(buf, sizeof(buf), have_prof ? prof.deadband[ch] : 0.0f, 0);
                if (sel)
                    ui_d_outline(ctx, x, y + 2.0f, w, 34.0f, 1.0f, UI_COL_AMBER,
                                 UI_LAYER_CONTENT + 1u);
                ui_d_text_clip_align(ctx, x, y + 9.0f, 24.0f, 24.0f, "←", 1,
                                     hovl ? UI_COL_AMBER : UI_COL_DIM, UI_LAYER_CONTENT + 1u, 0, 1,
                                     0u, NULL);
                ui_d_text_clip_align(ctx, x + 22.0f, y + 7.0f, w - 44.0f, w - 44.0f, buf, 0,
                                     sel ? UI_COL_AMBER : UI_COL_HI, UI_LAYER_CONTENT + 1u, 0, 1,
                                     0u, NULL);
                ui_d_text_clip_align(ctx, x + w - 24.0f, y + 9.0f, 24.0f, 24.0f, "→", 1,
                                     hovr ? UI_COL_AMBER : UI_COL_DIM, UI_LAYER_CONTENT + 1u, 0, 1,
                                     0u, NULL);
                ui_d_hit(ctx, 0x8300u + (uint32_t)er * 2u, UI_HIT_ARROW, (uint16_t)er, -1, 0u, x,
                         y + 2.0f, 24.0f, 34.0f);
                ui_d_hit(ctx, 0x8300u + (uint32_t)er * 2u + 1u, UI_HIT_ARROW, (uint16_t)er, 1, 0u,
                         x + w - 24.0f, y + 2.0f, 24.0f, 34.0f);
            }
            /* trim cell: edit_row = i*3 + 1 */
            {
                int er = i * 3 + 1;
                float x = 664.0f;
                float w = 132.0f;
                int sel = (ctx->cal_edit_row == (uint8_t)er);
                int hovl = ui_hit_hovered(ctx, 0x8300u + (uint32_t)er * 2u);
                int hovr = ui_hit_hovered(ctx, 0x8300u + (uint32_t)er * 2u + 1u);
                ui_cal_s2_pct(buf, sizeof(buf), have_prof ? prof.trim[ch] : 0.0f, 1);
                if (sel)
                    ui_d_outline(ctx, x, y + 2.0f, w, 34.0f, 1.0f, UI_COL_AMBER,
                                 UI_LAYER_CONTENT + 1u);
                ui_d_text_clip_align(ctx, x, y + 9.0f, 24.0f, 24.0f, "←", 1,
                                     hovl ? UI_COL_AMBER : UI_COL_DIM, UI_LAYER_CONTENT + 1u, 0, 1,
                                     0u, NULL);
                ui_d_text_clip_align(ctx, x + 22.0f, y + 7.0f, w - 44.0f, w - 44.0f, buf, 0,
                                     sel ? UI_COL_AMBER : UI_COL_HI, UI_LAYER_CONTENT + 1u, 0, 1,
                                     0u, NULL);
                ui_d_text_clip_align(ctx, x + w - 24.0f, y + 9.0f, 24.0f, 24.0f, "→", 1,
                                     hovr ? UI_COL_AMBER : UI_COL_DIM, UI_LAYER_CONTENT + 1u, 0, 1,
                                     0u, NULL);
                ui_d_hit(ctx, 0x8300u + (uint32_t)er * 2u, UI_HIT_ARROW, (uint16_t)er, -1, 0u, x,
                         y + 2.0f, 24.0f, 34.0f);
                ui_d_hit(ctx, 0x8300u + (uint32_t)er * 2u + 1u, UI_HIT_ARROW, (uint16_t)er, 1, 0u,
                         x + w - 24.0f, y + 2.0f, 24.0f, 34.0f);
            }
            /* invert checkbox cell: edit_row = i*3 + 2 */
            {
                int er = i * 3 + 2;
                float x = 806.0f;
                float w = 100.0f;
                int sel = (ctx->cal_edit_row == (uint8_t)er);
                int inv = have_prof ? (int)prof.invert[ch] : 0;
                int hov = ui_hit_hovered(ctx, 0x8400u + (uint32_t)er);
                if (sel || hov)
                    ui_d_outline(ctx, x, y + 2.0f, w, 34.0f, 1.0f,
                                 sel ? UI_COL_AMBER : UI_COL_LINE2, UI_LAYER_CONTENT + 1u);
                buf[0] = '\0';
                ui_s2_cat(buf, sizeof(buf), inv ? "[✓] " : "[ ] ");
                ui_s2_cat(buf, sizeof(buf), ui_tr(ctx, inv ? "set.on" : "set.off"));
                ui_d_text_clip_align(ctx, x, y + 7.0f, w, w, buf, 0, sel ? UI_COL_AMBER : UI_COL_HI,
                                     UI_LAYER_CONTENT + 1u, 0, 1, 0u, NULL);
                ui_d_hit(ctx, 0x8400u + (uint32_t)er, UI_HIT_ACTION, (uint16_t)er, 0, 0u, x,
                         y + 2.0f, w, 34.0f);
            }
        }
    } else {
        int throttle_left = (mode == 0 || mode == 2) ? 1 : 0;
        float ldy = throttle_left ? (ly * 0.5f + 0.5f) : ly;
        float rdy = throttle_left ? ry : (ry * 0.5f + 0.5f);
        ui_d_stickbox(ctx, 460.0f, 238.0f, lx, ldy, throttle_left);
        ui_d_stickbox(ctx, 760.0f, 238.0f, rx, rdy, !throttle_left);
    }
    {
        float bar_y = (step == 4) ? 392.0f : 376.0f;
        for (i = 0; i < 4; i++) {
            int ch = (int)bar_ch[i];
            float v = ctx->hid_connected ? ctx->hid_ch[ch] : 0.0f;
            float y = bar_y + (float)i * 30.0f;
            float norm = v;
            uint32_t lcol = UI_COL_DIM;
            if (step == 3 && active_dir >= 0 && active_dir == ch)
                lcol = UI_COL_AMBER;
            else if (step == 2) {
                int sa = (int)ctx->cal_profile.src_axis[ch];
                if (sa < 0 || sa >= (int)HID_MAX_AXES)
                    sa = ch;
                if ((ctx->cal_capture_mask & (uint8_t)(1u << sa)) == 0u)
                    lcol = UI_COL_AMBER;
            }
            if (norm < -1.0f)
                norm = -1.0f;
            if (norm > 1.0f)
                norm = 1.0f;
            ui_d_text(ctx, 444.0f, y + 1.0f, bar_names[i], 1, lcol, UI_LAYER_CONTENT, 0);
            ui_d_well(ctx, 512.0f, y, 320.0f, 14.0f);
            ui_d_vline(ctx, 512.0f + 160.0f, y, 14.0f, 1.0f, UI_COL_LINE2, UI_LAYER_CONTENT);
            if (norm >= 0.0f)
                ui_d_quad(ctx, 512.0f + 160.0f, y + 2.0f, 156.0f * norm, 10.0f, UI_COL_CYAN,
                          UI_LAYER_CONTENT + 1u);
            else
                ui_d_quad(ctx, 512.0f + 160.0f + 156.0f * norm, y + 2.0f, -156.0f * norm, 10.0f,
                          UI_COL_CYAN, UI_LAYER_CONTENT + 1u);
            buf[0] = '\0';
            ui_s2_cat_int(buf, sizeof(buf), (int32_t)(1500.0f + v * 500.0f));
            ui_d_text_clip(ctx, 842.0f, y + 1.0f, 64.0f, buf, 1, UI_COL_HI, UI_LAYER_CONTENT, 0, 0u,
                           NULL);
        }
    }
    ui_d_text_wrap(ctx, 444.0f, 520.0f, 452.0f, ui_tr(ctx, "cal.hint_edge"), 1, UI_COL_DIM,
                   UI_LAYER_CONTENT, 0);

    ui_d_panel(ctx, 936.0f, 98.0f, 280.0f, 524.0f);
    ui_d_text(ctx, 960.0f, 116.0f, ui_tr(ctx, "cal.verify_title"), 1, UI_COL_OK, UI_LAYER_CONTENT,
              0);
    ui_d_kv(ctx, 960.0f, 152.0f, 232.0f, ui_tr(ctx, "cal.device"), ui_s2_device_label(ctx, st),
            UI_COL_HI, 1);
    ui_d_kv(ctx, 960.0f, 184.0f, 232.0f, ui_tr(ctx, "flight.mode"), ui_mode_str(st->stick_mode),
            UI_COL_HI, 1);
    {
        uint8_t m = (step == 3) ? ctx->cal_dir_done : ctx->cal_capture_mask;
        uint32_t cnt = 0u;
        while (m) {
            cnt += (uint32_t)(m & 1u);
            m >>= 1;
        }
        buf[0] = '\0';
        ui_s2_cat_int(buf, sizeof(buf), (int32_t)(cnt > 4u ? 4u : cnt));
        ui_s2_cat(buf, sizeof(buf), " / 4");
        ui_d_kv(ctx, 960.0f, 216.0f, 232.0f,
                ui_tr(ctx, (step == 3) ? "cal.directions" : "cal.captured"), buf,
                (cnt >= 4u) ? UI_COL_OK : UI_COL_HI, 1);
    }
    {
        float drift_pct = (float)ctx->cal_drift_permille / 10.0f;
        ui_d_text(ctx, 960.0f, 250.0f, ui_tr(ctx, "cal.center_drift"), 1, UI_COL_DIM,
                  UI_LAYER_CONTENT, 0);
        {
            float kw = ui_d_text_width_virtual(ctx, ui_tr(ctx, "cal.center_drift"), 1);
            float tsz = ui_d_tip_icon(ctx, 960.0f + kw + 6.0f, 248.0f, 1, UI_COL_DIM,
                                      ui_hit_hovered(ctx, 0x8200u));
            ui_hit *th =
                ui_d_hit(ctx, 0x8200u, UI_HIT_TIP, 0u, 0, 0u, 960.0f + kw + 6.0f, 248.0f, tsz, tsz);
            if (th) {
                ui_d_hit_tip(th, ui_tr(ctx, "cal.center_drift_tip"));
                th->tip_id = 0x8200u;
            }
        }
        (void)ui_fmt_fixed(buf, sizeof(buf), drift_pct, 1);
        {
            char tmp[32];
            size_t n = strlen(buf);
            if (n + 3u < sizeof(tmp)) {
                memcpy(tmp, buf, n);
                memcpy(tmp + n, " %", 3u);
            } else {
                tmp[0] = '\0';
            }
            ui_d_text_align(ctx, 960.0f, 250.0f, 232.0f, tmp, 1, UI_COL_HI, UI_LAYER_CONTENT, 0, 2);
        }
        ui_d_dotted_hline(ctx, 960.0f, 280.0f, 232.0f, UI_COL_LINE, UI_LAYER_CONTENT);
    }
    ui_d_kv(ctx, 960.0f, 288.0f, 232.0f, ui_tr(ctx, "cal.save_file"),
            ui_tr(ctx, "cal.save_file_value"), UI_COL_HI, 1);
    if (ctx->hid_center_warn)
        (void)ui_d_text_wrap(ctx, 960.0f, 308.0f, 232.0f, ui_tr(ctx, "cal.warn_center_short"), 1,
                             UI_COL_WARN, UI_LAYER_CONTENT, 0);
    for (i = 0; i < 4; i++) {
        float y = 340.0f + (float)i * 46.0f;
        ui_d_button(ctx, 956.0f, y, 240.0f, 38.0f, ui_tr(ctx, btn_keys[i]),
                    st->focus == (uint16_t)i, ui_hit_hovered(ctx, 0x8100u + (uint32_t)i));
        ui_d_hit(ctx, 0x8100u + (uint32_t)i, UI_HIT_BUTTON, (uint16_t)i, 0, (uint16_t)i, 956.0f, y,
                 240.0f, 38.0f);
    }
    ui_d_text_wrap(ctx, 960.0f, 534.0f, 232.0f, ui_tr(ctx, "cal.cancel_note"), 1, UI_COL_DIM,
                   UI_LAYER_CONTENT, 0);
    ui_d_hintbar(ctx, st, in, keys, labels, 4);
}

/* ------------------------------------------------------------------ BINDINGS */

void ui_d_screen_bindings(struct ui_ctx *ctx, const ui_state *st, const ui_frame_in *in) {
    static const char *keys[5] = {"↑↓", "Enter", "←→", "Q/E", "Esc"};
    static const char *labels[5] = {"hint.select", "hint.assign", "bind.hint_range",
                                    "bind.hint_field", "hint.cancel"};
    static const char *fn_keys[8] = {"bind.arm",      "bind.prearm",  "bind.mode",
                                     "bind.flip",     "bind.beeper",  "bind.vtx_pit",
                                     "bind.blackbox", "bind.free_aux"};
    static const char *stage_keys[8] = {"bind.mvp_fc",  "bind.mvp",     "bind.mvp",
                                        "bind.postmvp", "bind.postmvp", "bind.postmvp",
                                        "bind.postmvp", "set.postmvp"};
    int i;
    uint32_t sel = st->focus < UI_BINDING_COUNT ? st->focus : 0u;
    char buf[160], buf2[80];
    ui_d_header(ctx, st, "bind.title", "bind.subtitle", ui_tr(ctx, "bind.range"));
    ui_d_panel(ctx, 64.0f, 98.0f, 680.0f, 524.0f);
    ui_d_text(ctx, 92.0f, 116.0f, ui_tr(ctx, "bind.functions"), 1, UI_COL_OK, UI_LAYER_CONTENT, 0);
    ui_d_text(ctx, 92.0f + ui_d_text_width_virtual(ctx, ui_tr(ctx, "bind.functions"), 1) + 8.0f,
              116.0f, "/ BIND", 1, UI_COL_DIM, UI_LAYER_CONTENT, 0);
    ui_d_text_clip(ctx, 92.0f, 150.0f, 300.0f, ui_tr(ctx, "bind.function"), 1, UI_COL_DIM,
                   UI_LAYER_CONTENT, 0, 0u, NULL);
    ui_d_text_clip(ctx, 420.0f, 150.0f, 70.0f, ui_tr(ctx, "bind.channel"), 1, UI_COL_DIM,
                   UI_LAYER_CONTENT, 0, 0u, NULL);
    ui_d_text_clip(ctx, 500.0f, 150.0f, 110.0f, ui_tr(ctx, "bind.range_hdr"), 1, UI_COL_DIM,
                   UI_LAYER_CONTENT, 0, 0u, NULL);
    ui_d_text_clip(ctx, 620.0f, 150.0f, 80.0f, ui_tr(ctx, "bind.stage"), 1, UI_COL_DIM,
                   UI_LAYER_CONTENT, 0, 0u, NULL);
    ui_d_dotted_hline(ctx, 92.0f, 176.0f, 624.0f, UI_COL_LINE, UI_LAYER_CONTENT);
    for (i = 0; i < 8; i++) {
        float y = 184.0f + (float)i * 40.0f;
        int focused = ((int)sel == i);
        int hov = ui_hit_hovered(ctx, 0x9100u + (uint32_t)i);
        uint32_t fg = focused ? UI_COL_BG : UI_COL_HI;
        uint32_t dim = focused ? UI_COL_BG : UI_COL_DIM;
        const ui_binding *b = &ctx->bindings[i];
        if (focused) {
            ui_d_quad(ctx, 88.0f, y, 630.0f, 36.0f, UI_COL_AMBER, UI_LAYER_CONTENT);
        } else if (hov) {
            ui_d_quad(ctx, 88.0f, y, 630.0f, 36.0f, UI_COL_PANEL2, UI_LAYER_CONTENT);
            ui_d_outline(ctx, 88.0f, y, 630.0f, 36.0f, 1.0f, UI_COL_LINE2, UI_LAYER_CONTENT);
        } else if (i % 2 == 0) {
            ui_d_quad(ctx, 88.0f, y, 630.0f, 36.0f, UI_COL_BG2, UI_LAYER_CONTENT);
        }
        ui_d_text_clip(ctx, 96.0f, y + 8.0f, 300.0f, ui_tr(ctx, fn_keys[i]), 1, fg,
                       UI_LAYER_CONTENT + 1u, 0, 0u, NULL);
        if (b->set) {
            buf[0] = '\0';
            ui_s2_cat(buf, sizeof(buf), "AUX ");
            ui_s2_cat_int(buf, sizeof(buf), (int32_t)b->aux + 1);
            ui_d_text_clip(ctx, 420.0f, y + 8.0f, 70.0f, buf, 1, fg, UI_LAYER_CONTENT + 1u, 0, 0u,
                           NULL);
            buf2[0] = '\0';
            ui_s2_cat_int(buf2, sizeof(buf2), (int32_t)b->lo);
            ui_s2_cat(buf2, sizeof(buf2), "–");
            ui_s2_cat_int(buf2, sizeof(buf2), (int32_t)b->hi);
            ui_d_text_clip(ctx, 500.0f, y + 8.0f, 110.0f, buf2, 1, fg, UI_LAYER_CONTENT + 1u, 0, 0u,
                           NULL);
        } else {
            ui_d_text(ctx, 420.0f, y + 8.0f, "—", 1, dim, UI_LAYER_CONTENT + 1u, 0);
            ui_d_text(ctx, 500.0f, y + 8.0f, "—", 1, dim, UI_LAYER_CONTENT + 1u, 0);
        }
        {
            uint32_t tagc =
                focused ? UI_COL_BG : (i < 3 ? UI_COL_OK : (i < 7 ? UI_COL_AMBER : UI_COL_DIM));
            ui_d_tag(ctx, 620.0f, y + 7.0f, ui_tr(ctx, stage_keys[i]), tagc, 1, 0);
        }
        ui_d_hit(ctx, 0x9100u + (uint32_t)i, UI_HIT_ROW, (uint16_t)i, 0, (uint16_t)i, 88.0f, y,
                 630.0f, 36.0f);
    }
    ui_d_note_box(ctx, 92.0f, 514.0f, 624.0f, NULL, ui_tr(ctx, "bind.note"));

    ui_d_panel(ctx, 760.0f, 98.0f, 456.0f, 524.0f);
    ui_d_text(ctx, 784.0f, 116.0f, ui_tr(ctx, "bind.detect"), 1, UI_COL_OK, UI_LAYER_CONTENT, 0);
    ui_d_text(ctx, 784.0f + ui_d_text_width_virtual(ctx, ui_tr(ctx, "bind.detect"), 1) + 8.0f,
              116.0f, "/ AUTO", 1, UI_COL_DIM, UI_LAYER_CONTENT, 0);
    ui_d_kv(ctx, 784.0f, 150.0f, 408.0f, ui_tr(ctx, "bind.function"), ui_tr(ctx, fn_keys[sel]),
            UI_COL_HI, 1);
    buf[0] = '\0';
    if (ctx->bindings[sel].set) {
        ui_s2_cat(buf, sizeof(buf), "AUX ");
        ui_s2_cat_int(buf, sizeof(buf), (int32_t)ctx->bindings[sel].aux + 1);
        if (ctx->detect_active && ctx->detect_func == sel) {
            ui_s2_cat(buf, sizeof(buf), " · ");
            ui_s2_cat(buf, sizeof(buf), ui_tr(ctx, "bind.waiting_ch"));
        }
    } else {
        ui_s2_cat(buf, sizeof(buf), "—");
    }
    ui_d_kv(ctx, 784.0f, 182.0f, 408.0f, ui_tr(ctx, "bind.channel"), buf, UI_COL_HI, 1);
    {
        float dx = 784.0f, dy = 216.0f, dw = 408.0f, dh = 150.0f;
        int btn_hover = ui_hit_hovered(ctx, 0x9200u);
        int cancel_hover = ui_hit_hovered(ctx, 0x9201u);
        ui_d_well(ctx, dx, dy, dw, dh);
        if (ctx->detect_conflict) {
            const uint8_t aux = ctx->detect_conflict_aux;
            const uint8_t cf = ctx->detect_conflict_func;
            buf[0] = '\0';
            if (ctx->detect_conflict_reason == 2u || aux == 0xFFu) {
                ui_s2_cat(buf, sizeof(buf), ui_tr(ctx, "bind.conflict_none"));
            } else {
                ui_s2_cat(buf, sizeof(buf), "AUX ");
                ui_s2_cat_int(buf, sizeof(buf), (int32_t)aux + 1);
                ui_s2_cat(buf, sizeof(buf), " — ");
                ui_s2_cat(buf, sizeof(buf), ui_tr(ctx, "bind.busy_reason"));
                ui_s2_cat(buf, sizeof(buf), " ");
                if (cf < UI_BINDING_COUNT)
                    ui_s2_cat(buf, sizeof(buf), ui_tr(ctx, fn_keys[cf]));
                if (cf < UI_BINDING_COUNT && ctx->bindings[cf].set) {
                    ui_s2_cat(buf, sizeof(buf), " (");
                    ui_s2_cat_int(buf, sizeof(buf), (int32_t)ctx->bindings[cf].lo);
                    ui_s2_cat(buf, sizeof(buf), "–");
                    ui_s2_cat_int(buf, sizeof(buf), (int32_t)ctx->bindings[cf].hi);
                    ui_s2_cat(buf, sizeof(buf), ")");
                }
            }
            ui_d_text_wrap(ctx, dx + 12.0f, dy + 8.0f, dw - 24.0f, buf, 1, UI_COL_ERR,
                           UI_LAYER_CONTENT, 0);
            ui_d_well(ctx, dx + 12.0f, dy + 44.0f, dw - 24.0f, 10.0f);
            ui_d_quad(ctx, dx + 14.0f, dy + 46.0f, dw - 28.0f, 6.0f, UI_COL_ERR, UI_LAYER_CONTENT);
            {
                const char *blab = ui_tr(
                    ctx, ctx->detect_conflict_reason == 2u ? "bind.retry" : "bind.confirm_replace");
                /* T-100 (HR-002-8j2): «Отмена» рядом с подтверждением замены. */
                ui_d_button(ctx, dx + 12.0f, dy + 78.0f, 232.0f, 40.0f, blab, 1, btn_hover);
                ui_d_hit(ctx, 0x9200u, UI_HIT_ACTION, 0u, 0, 0u, dx + 12.0f, dy + 78.0f, 232.0f,
                         40.0f);
                ui_d_button(ctx, dx + 254.0f, dy + 78.0f, 142.0f, 40.0f, ui_tr(ctx, "bind.cancel"),
                            0, cancel_hover);
                ui_d_hit(ctx, 0x9201u, UI_HIT_ACTION, 1u, 1, 0u, dx + 254.0f, dy + 78.0f, 142.0f,
                         40.0f);
            }
        } else if (ctx->detect_timeout) {
            ui_d_text_wrap(ctx, dx + 12.0f, dy + 8.0f, dw - 24.0f, ui_tr(ctx, "bind.timeout"), 1,
                           UI_COL_AMBER, UI_LAYER_CONTENT, 0);
            ui_d_well(ctx, dx + 12.0f, dy + 44.0f, dw - 24.0f, 10.0f);
            ui_d_button(ctx, dx + 12.0f, dy + 78.0f, dw - 24.0f, 40.0f, ui_tr(ctx, "bind.retry"), 0,
                        btn_hover);
            ui_d_hit(ctx, 0x9200u, UI_HIT_ACTION, 0u, 0, 0u, dx + 12.0f, dy + 78.0f, dw - 24.0f,
                     40.0f);
        } else if (ctx->detect_active) {
            buf[0] = '\0';
            ui_s2_cat(buf, sizeof(buf), ui_tr(ctx, "bind.flip_switch"));
            ui_s2_cat(buf, sizeof(buf), " ");
            ui_s2_cat(buf, sizeof(buf), ui_tr(ctx, fn_keys[sel]));
            ui_d_text_wrap(ctx, dx + 12.0f, dy + 10.0f, dw - 24.0f, buf, 1, UI_COL_CYAN,
                           UI_LAYER_CONTENT, 0);
            ui_d_text(ctx, dx + 12.0f, dy + 34.0f, ui_tr(ctx, "bind.hold_hint"), 1, UI_COL_DIM,
                      UI_LAYER_CONTENT, 0);
            ui_d_well(ctx, dx + 12.0f, dy + 62.0f, dw - 24.0f, 10.0f);
            {
                float fill = 0.0f;
                if (in && in->tick >= ctx->detect_start_tick) {
                    mt_tick_t el = in->tick - ctx->detect_start_tick;
                    if (el > UI_DETECT_PROGRESS_TICKS)
                        el = UI_DETECT_PROGRESS_TICKS;
                    fill = (float)el / (float)UI_DETECT_PROGRESS_TICKS;
                }
                if (fill > 0.0f)
                    ui_d_quad(ctx, dx + 14.0f, dy + 64.0f, (dw - 28.0f) * fill, 6.0f, UI_COL_AMBER,
                              UI_LAYER_CONTENT);
            }
            ui_d_text_clip(ctx, dx + 12.0f, dy + 82.0f, dw - 24.0f, ui_tr(ctx, "bind.waiting"), 1,
                           UI_COL_DIM, UI_LAYER_CONTENT, 0, 0u, NULL);
        } else {
            buf[0] = '\0';
            ui_s2_cat(buf, sizeof(buf), ui_tr(ctx, "bind.flip_switch"));
            ui_s2_cat(buf, sizeof(buf), " ");
            ui_s2_cat(buf, sizeof(buf), ui_tr(ctx, fn_keys[sel]));
            ui_d_text_wrap(ctx, dx + 12.0f, dy + 10.0f, dw - 24.0f, buf, 1, UI_COL_CYAN,
                           UI_LAYER_CONTENT, 0);
            ui_d_text(ctx, dx + 12.0f, dy + 40.0f, ui_tr(ctx, "bind.hold_hint"), 1, UI_COL_DIM,
                      UI_LAYER_CONTENT, 0);
            ui_d_button(ctx, dx + 12.0f, dy + 78.0f, dw - 24.0f, 40.0f, ui_tr(ctx, "bind.assign"),
                        0, btn_hover);
            ui_d_hit(ctx, 0x9200u, UI_HIT_ACTION, 0u, 0, 0u, dx + 12.0f, dy + 78.0f, dw - 24.0f,
                     40.0f);
        }
    }
    /* T-100 (HR-002-8j3): окно со скроллбаром, 12 баров AUX, белая полоска — реальное значение. */
    {
        float wx = UI_BIND_AUX_X, wy = UI_BIND_AUX_Y, ww = UI_BIND_AUX_W, wh = UI_BIND_AUX_H;
        int scroll = (int)ctx->bind_aux_scroll;
        int row;
        int max_scroll = (int)UI_BIND_AUX_COUNT - (int)UI_BIND_AUX_VISIBLE;
        if (scroll < 0)
            scroll = 0;
        if (scroll > max_scroll)
            scroll = max_scroll;
        ui_d_well(ctx, wx, wy, ww, wh);
        for (row = 0; row < (int)UI_BIND_AUX_VISIBLE; row++) {
            int ci = scroll + row;
            float y = wy + 6.0f + (float)row * 22.0f;
            float lx = wx + 8.0f;
            float bx = wx + 56.0f;
            float bw = 236.0f;
            int used = 0;
            uint32_t k;
            if (ci >= (int)UI_BIND_AUX_COUNT)
                break;
            for (k = 0u; k < UI_BINDING_COUNT; k++) {
                if (ctx->bindings[k].set && ctx->bindings[k].aux == (uint8_t)ci) {
                    used = 1;
                    break;
                }
            }
            buf[0] = '\0';
            ui_s2_cat(buf, sizeof(buf), "AUX");
            ui_s2_cat_int(buf, sizeof(buf), ci + 1);
            ui_d_text_clip(ctx, lx, y + 1.0f, 46.0f, buf, 1, used ? UI_COL_CYAN : UI_COL_DIM,
                           UI_LAYER_CONTENT, 0, 0u, NULL);
            ui_d_well(ctx, bx, y, bw, 16.0f);
            if (used) {
                uint32_t kk;
                for (kk = 0u; kk < UI_BINDING_COUNT; kk++) {
                    if (ctx->bindings[kk].set && ctx->bindings[kk].aux == (uint8_t)ci) {
                        float lo = (float)ctx->bindings[kk].lo;
                        float hi2 = (float)ctx->bindings[kk].hi;
                        float x0, x1;
                        if (lo < 1000.0f)
                            lo = 1000.0f;
                        if (lo > 2100.0f)
                            lo = 2100.0f;
                        if (hi2 < lo)
                            hi2 = lo;
                        if (hi2 > 2100.0f)
                            hi2 = 2100.0f;
                        x0 = bx + 2.0f + (lo - 1000.0f) / 1100.0f * (bw - 4.0f);
                        x1 = bx + 2.0f + (hi2 - 1000.0f) / 1100.0f * (bw - 4.0f);
                        if (x0 < bx + 2.0f)
                            x0 = bx + 2.0f;
                        if (x1 > bx + bw - 2.0f)
                            x1 = bx + bw - 2.0f;
                        if (x1 < x0 + 2.0f)
                            x1 = x0 + 2.0f;
                        if (x1 > bx + bw - 2.0f)
                            x1 = bx + bw - 2.0f;
                        ui_d_quad(ctx, x0, y + 3.0f, x1 - x0, 10.0f, UI_COL_AMBER,
                                  UI_LAYER_CONTENT + 1u);
                        break;
                    }
                }
            }
            if (ctx->bind_aux_connected) {
                float v = ctx->bind_aux_val[ci];
                float mx;
                if (!(v == v))
                    v = 0.0f;
                if (v < -1.0f)
                    v = -1.0f;
                if (v > 1.0f)
                    v = 1.0f;
                mx = bx + 2.0f + (v + 1.0f) * 0.5f * (bw - 4.0f);
                if (mx < bx + 2.0f)
                    mx = bx + 2.0f;
                if (mx > bx + bw - 2.0f)
                    mx = bx + bw - 2.0f;
                /* белая вертикальная полоска выступает на 2 px за границы бара */
                ui_d_quad(ctx, mx - 1.5f, y - 2.0f, 3.0f, 20.0f, UI_COL_WHITE,
                          UI_LAYER_CONTENT + 2u);
            }
            buf2[0] = '\0';
            if (used) {
                int found = 0;
                for (k = 0u; k < UI_BINDING_COUNT; k++) {
                    if (ctx->bindings[k].set && ctx->bindings[k].aux == (uint8_t)ci) {
                        ui_s2_cat_int(buf2, sizeof(buf2), (int32_t)ctx->bindings[k].lo);
                        ui_s2_cat(buf2, sizeof(buf2), "–");
                        ui_s2_cat_int(buf2, sizeof(buf2), (int32_t)ctx->bindings[k].hi);
                        found = 1;
                        break;
                    }
                }
                if (!found)
                    ui_s2_cat(buf2, sizeof(buf2), "—");
            } else
                ui_s2_cat(buf2, sizeof(buf2), "—");
            ui_d_text_clip(ctx, bx + bw + 4.0f, y + 1.0f, 76.0f, buf2, 1, UI_COL_HI,
                           UI_LAYER_CONTENT, 0, 0u, NULL);
        }
        ui_d_scrollbar(ctx, wx + 386.0f, wy + 4.0f, 16.0f, wh - 8.0f, (uint16_t)scroll,
                       (uint16_t)UI_BIND_AUX_VISIBLE, (uint16_t)UI_BIND_AUX_COUNT, 0x9400u,
                       UI_SCROLL_BINDINGS_AUX);
    }
    /* T-100 (HR-002-8j4): редактируемые МИН/МАКС выбранной привязки со стрелками ←/→. */
    {
        float rx = 784.0f, ry = 496.0f, rw = 408.0f, rh = 42.0f;
        const ui_binding *b = &ctx->bindings[sel];
        int field;
        ui_d_well(ctx, rx, ry, rw, rh);
        for (field = 0; field < 2; field++) {
            float fx = rx + 8.0f + (float)field * 204.0f;
            uint32_t lid = 0x9310u + (uint32_t)field * 2u;
            uint32_t rid = lid + 1u;
            int hov_l = ui_hit_hovered(ctx, lid);
            int hov_r = ui_hit_hovered(ctx, rid);
            int en = b->set ? 1 : 0;
            uint32_t cl = !en ? UI_COL_DIM : (hov_l ? UI_COL_AMBER : UI_COL_HI);
            uint32_t cr = !en ? UI_COL_DIM : (hov_r ? UI_COL_AMBER : UI_COL_HI);
            uint32_t cv = !en ? UI_COL_DIM
                              : (((int)ctx->bind_edit_field == field) ? UI_COL_AMBER : UI_COL_HI);
            ui_d_text_clip(ctx, fx, ry + 13.0f, 36.0f,
                           ui_tr(ctx, field == 0 ? "bind.range_min" : "bind.range_max"), 1,
                           UI_COL_DIM, UI_LAYER_CONTENT, 0, 0u, NULL);
            ui_d_text_clip_align(ctx, fx + 40.0f, ry + 11.0f, 24.0f, 24.0f, "←", 1, cl,
                                 UI_LAYER_CONTENT, 0, 1, 0u, NULL);
            buf[0] = '\0';
            if (en) {
                ui_s2_cat_int(buf, sizeof(buf), field == 0 ? (int32_t)b->lo : (int32_t)b->hi);
            } else {
                ui_s2_cat(buf, sizeof(buf), "—");
            }
            ui_d_text_clip_align(ctx, fx + 68.0f, ry + 11.0f, 68.0f, 68.0f, buf, 1, cv,
                                 UI_LAYER_CONTENT, 0, 1, 0u, NULL);
            ui_d_text_clip_align(ctx, fx + 140.0f, ry + 11.0f, 24.0f, 24.0f, "→", 1, cr,
                                 UI_LAYER_CONTENT, 0, 1, 0u, NULL);
            if (en) {
                ui_d_hit(ctx, lid, UI_HIT_ARROW, (uint16_t)field, -1, (uint16_t)sel, fx + 38.0f,
                         ry + 2.0f, 28.0f, 38.0f);
                ui_d_hit(ctx, rid, UI_HIT_ARROW, (uint16_t)field, 1, (uint16_t)sel, fx + 138.0f,
                         ry + 2.0f, 28.0f, 38.0f);
            }
        }
    }
    {
        const ui_binding *b = &ctx->bindings[sel];
        float y = 544.0f;
        ui_d_text(ctx, 784.0f, y, ui_tr(ctx, "bind.result"), 1, UI_COL_DIM, UI_LAYER_CONTENT, 0);
        buf[0] = '\0';
        if (ctx->detect_conflict)
            ui_s2_cat(buf, sizeof(buf), ui_tr(ctx, "bind.conflict"));
        else if (ctx->detect_timeout)
            ui_s2_cat(buf, sizeof(buf), ui_tr(ctx, "bind.timeout"));
        else if (b->set) {
            ui_s2_cat(buf, sizeof(buf), "AUX ");
            ui_s2_cat_int(buf, sizeof(buf), (int32_t)b->aux + 1);
            ui_s2_cat(buf, sizeof(buf), " · ");
            ui_s2_cat_int(buf, sizeof(buf), (int32_t)b->lo);
            ui_s2_cat(buf, sizeof(buf), "–");
            ui_s2_cat_int(buf, sizeof(buf), (int32_t)b->hi);
        } else
            ui_s2_cat(buf, sizeof(buf), "—");
        ui_d_text_clip_align(ctx, 784.0f, y, 408.0f, 408.0f, buf, 1,
                             ctx->detect_conflict ? UI_COL_ERR : UI_COL_OK, UI_LAYER_CONTENT, 0, 2,
                             0u, NULL);
    }
    ui_d_text_wrap(ctx, 784.0f, 566.0f, 408.0f, ui_tr(ctx, "bind.timeout_note"), 1, UI_COL_DIM,
                   UI_LAYER_CONTENT, 0);
    ui_d_hintbar(ctx, st, in, keys, labels, 5);
}

/* ------------------------------------------------------------------ frame */

void ui_draw_frame(struct ui_ctx *ctx, const ui_state *st, const ui_frame_in *in) {
    const ui_screen_info *info;
    if (!ctx || !st || !in)
        return;
    if (st->screen == UI_SCREEN_FLIGHT &&
        (ctx->load_active || (ctx->boot_active && in->tick < ctx->boot_until_tick))) {
        ui_d_boot(ctx, st, in);
        ui_d_tooltip(ctx, st);
        return;
    }
    info = ui_screen_info_get(st->screen);
    if (!info)
        return;
    if (!info->draws_world) {
        if (!(in->flags & UI_FRAME_HIDE_WORLD))
            ui_d_quad(ctx, 0.0f, 0.0f, 1280.0f, 720.0f, UI_COL_BG, UI_LAYER_BG);
    } else if (st->screen == UI_SCREEN_PAUSE || st->screen == UI_SCREEN_OSD_MENU) {
        ui_d_quad(ctx, 0.0f, 0.0f, 1280.0f, 720.0f, UI_COL_VEIL, 1u);
    }
    if (st->screen != UI_SCREEN_FLIGHT && st->screen != UI_SCREEN_PAUSE &&
        st->screen != UI_SCREEN_OSD_MENU) {
        ui_d_hline(ctx, 0.0f, 0.0f, 1280.0f, 2.0f, UI_COL_LINE2, UI_LAYER_BG + 1u);
        {
            const uint32_t c = UI_COL_LINE2;
            ui_d_hline(ctx, 50.0f, 22.0f, 12.0f, 1.0f, c, UI_LAYER_HEADER);
            ui_d_vline(ctx, 50.0f, 22.0f, 10.0f, 1.0f, c, UI_LAYER_HEADER);
            ui_d_hline(ctx, 1218.0f, 22.0f, 12.0f, 1.0f, c, UI_LAYER_HEADER);
            ui_d_vline(ctx, 1229.0f, 22.0f, 10.0f, 1.0f, c, UI_LAYER_HEADER);
            ui_d_hline(ctx, 50.0f, 697.0f, 12.0f, 1.0f, c, UI_LAYER_HEADER);
            ui_d_vline(ctx, 50.0f, 688.0f, 10.0f, 1.0f, c, UI_LAYER_HEADER);
            ui_d_hline(ctx, 1218.0f, 697.0f, 12.0f, 1.0f, c, UI_LAYER_HEADER);
            ui_d_vline(ctx, 1229.0f, 688.0f, 10.0f, 1.0f, c, UI_LAYER_HEADER);
        }
    }
    switch (st->screen) {
    case UI_SCREEN_MAIN:
        ui_d_screen_main(ctx, st, in);
        break;
    case UI_SCREEN_LEVELS:
        ui_d_screen_levels(ctx, st, in);
        break;
    case UI_SCREEN_GARAGE:
        ui_d_screen_garage(ctx, st, in);
        break;
    case UI_SCREEN_FLIGHT:
        ui_d_screen_flight(ctx, st, in);
        break;
    case UI_SCREEN_PAUSE:
        ui_d_screen_pause(ctx, st, in);
        break;
    case UI_SCREEN_OSD_MENU:
        ui_d_screen_osd_menu(ctx, st, in);
        break;
    case UI_SCREEN_RESULTS:
        ui_d_screen_results(ctx, st, in);
        break;
    case UI_SCREEN_RECORDS:
        ui_d_screen_records(ctx, st, in);
        break;
    case UI_SCREEN_SETTINGS:
        ui_d_screen_settings(ctx, st, in);
        break;
    case UI_SCREEN_CALIBRATION:
        ui_d_screen_calibration(ctx, st, in);
        break;
    case UI_SCREEN_BINDINGS:
        ui_d_screen_bindings(ctx, st, in);
        break;
    default:
        break;
    }
    ui_s2_draw_hid_link_banner(ctx, st);
    ui_d_cms_banner(ctx, st);
    ui_d_modal(ctx, st, in);
    ui_d_debug(ctx, st, in);
    ui_d_tooltip(ctx, st);
}
