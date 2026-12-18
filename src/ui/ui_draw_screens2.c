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

static const char *ui_row_title_key(int tab, uint16_t row) {
    static const char *t_ui[7] = {"set.lang",  "set.units",    "set.hud_scale", "set.osd_alpha",
                                  "set.hints", "set.show_fps", "set.anim"};
    static const char *t_gfx[10] = {"set.resolution", "set.window_mode",    "set.quality",
                                    "set.vsync",      "set.flight_hud",     "set.osd",
                                    "set.osd_mode",   "set.camera_profile", "set.scanlines",
                                    "set.crt"};
    static const char *t_in[9] = {"set.device",       "set.stick_mode",  "set.calibration",
                                  "set.bindings",     "set.deadzone",    "set.trim",
                                  "set.repeat_delay", "set.repeat_rate", "set.invert_y"};
    static const char *t_dr[8] = {"set.preset",    "set.camera_profile", "set.vtx_power",
                                  "set.antenna",   "set.frequency",      "set.mass_tw",
                                  "set.pid_rates", "set.garage_parts"};
    static const char *t_a11y[9] = {"set.osd_mode", "set.flicker",   "set.scanlines",
                                    "set.crt",      "set.hud_scale", "set.stick_indicators",
                                    "set.flashes",  "set.hints",     "set.osd_alpha"};
    static const char *t_sys[7] = {"set.version",  "set.engine", "set.fc",  "set.audio",
                                   "set.licenses", "set.reset",  "set.quit"};
    switch (tab) {
    case 0:
        return row < 7u ? t_ui[row] : "";
    case 1:
        return row < 10u ? t_gfx[row] : "";
    case 2:
        return row < 9u ? t_in[row] : "";
    case 3:
        return row < 8u ? t_dr[row] : "";
    case 4:
        return row < 9u ? t_a11y[row] : "";
    case 5:
        return row < 7u ? t_sys[row] : "";
    default:
        return "";
    }
}

typedef struct {
    int arrows;
    int disabled;
    int action;
    const char *tip_key;
} ui_row_meta;

static void ui_setting_value(struct ui_ctx *ctx, const ui_state *st, int tab, uint16_t row,
                             char *buf, size_t cap, ui_row_meta *meta) {
    const ui_settings *s = &ctx->settings;
    buf[0] = '\0';
    meta->arrows = 1;
    meta->disabled = 0;
    meta->action = 0;
    meta->tip_key = NULL;
    switch (tab) {
    case 0:
        switch (row) {
        case 0:
            ui_s2_cat(buf, cap, ui_tr(ctx, s->lang == 1u ? "app.lang" : "app.lang"));
            buf[0] = '\0';
            ui_s2_cat(buf, cap, s->lang == 1u ? "EN" : "RU");
            break;
        case 1:
            ui_s2_cat(buf, cap, ui_tr(ctx, s->units ? "set.units_aviation" : "set.units_metric"));
            meta->arrows = 0;
            break;
        case 2:
            ui_s2_cat_int(buf, cap, (int32_t)s->hud_scale_pct);
            ui_s2_cat(buf, cap, " %");
            break;
        case 3:
            ui_s2_cat_int(buf, cap, (int32_t)s->osd_alpha_pct);
            ui_s2_cat(buf, cap, " %");
            break;
        case 4:
            ui_s2_cat(buf, cap, ui_tr(ctx, s->show_hints ? "set.on" : "set.off"));
            meta->arrows = 0;
            break;
        case 5:
            ui_s2_cat(buf, cap, ui_tr(ctx, s->show_fps ? "set.on" : "set.off"));
            meta->arrows = 0;
            break;
        case 6:
            ui_s2_cat(buf, cap,
                      ui_tr(ctx, (ctx->cfg.flags & UI_CFG_NO_ANIM) ? "set.off" : "set.on"));
            meta->arrows = 0;
            break;
        default:
            break;
        }
        break;
    case 1:
        switch (row) {
        case 0:
            ui_s2_cat(buf, cap, "1280×720");
            break;
        case 1:
            ui_s2_cat(buf, cap, ui_tr(ctx, "set.viewport"));
            break;
        case 2:
            ui_s2_cat(buf, cap, "MEDIUM");
            break;
        case 3:
            ui_s2_cat(buf, cap, ui_tr(ctx, "set.on"));
            break;
        case 4:
            ui_s2_cat(buf, cap, ui_tr(ctx, "set.on"));
            break;
        case 5:
            ui_s2_cat(buf, cap, ui_tr(ctx, "set.on"));
            break;
        case 6:
            ui_s2_cat(
                buf, cap,
                ui_tr(ctx, ctx->a11y_osd_readable ? "preset.osd_readable" : "set.osd_realistic"));
            break;
        case 7:
            ui_s2_cat(buf, cap, "P1 RATEL 2");
            break;
        case 8:
            ui_s2_cat(buf, cap, ui_tr(ctx, "set.on"));
            break;
        case 9:
            ui_s2_cat(buf, cap, ui_tr(ctx, "set.crt_low"));
            break;
        default:
            break;
        }
        meta->arrows = 0;
        break;
    case 2:
        switch (row) {
        case 0:
            ui_s2_cat(buf, cap,
                      ui_tr(ctx, (st->flags & UI_STATE_FLAG_PAD_CONNECTED)
                                     ? "preset.input_hid"
                                     : "preset.input_keyboard"));
            meta->arrows = 0;
            break;
        case 1:
            ui_s2_cat(buf, cap, ui_mode_str(s->stick_mode));
            break;
        case 2:
            ui_s2_cat(buf, cap, ui_tr(ctx, "set.run"));
            meta->arrows = 0;
            meta->action = 1;
            break;
        case 3:
            ui_s2_cat(buf, cap, ui_tr(ctx, "set.open"));
            meta->arrows = 0;
            meta->action = 1;
            break;
        case 4:
            ui_s2_cat_int(buf, cap, ((int32_t)s->deadzone_permille + 5) / 10);
            ui_s2_cat(buf, cap, " %");
            meta->tip_key = "set.deadzone_tip";
            break;
        case 5:
            ui_s2_cat(buf, cap, "1500 · 1000–2000");
            meta->arrows = 0;
            break;
        case 6:
            ui_s2_cat_int(buf, cap, (int32_t)s->repeat_delay_ms);
            ui_s2_cat(buf, cap, " ms");
            break;
        case 7:
            ui_s2_cat_int(buf, cap, (int32_t)s->repeat_rate_ms);
            ui_s2_cat(buf, cap, " ms");
            break;
        case 8:
            ui_s2_cat(buf, cap, ui_tr(ctx, s->invert_stick_y ? "set.on" : "set.off"));
            meta->arrows = 0;
            break;
        default:
            break;
        }
        break;
    case 3:
        switch (row) {
        case 0:
            ui_s2_cat(buf, cap, ui_tr(ctx, ui_preset_name_key(st->drone_preset_id)));
            break;
        case 1:
            ui_s2_cat(buf, cap, "P1 RATEL 2");
            meta->arrows = 0;
            break;
        case 2: {
            const char *tx = "27 dBm";
            if (st->drone_preset_id % 3u == 0u)
                tx = "23 dBm";
            else if (st->drone_preset_id % 3u == 2u)
                tx = "30 dBm";
            ui_s2_cat(buf, cap, tx);
            meta->disabled = 1;
            break;
        }
        case 3:
            ui_s2_cat(buf, cap, "RHCP 2 dBi");
            meta->disabled = 1;
            break;
        case 4:
            ui_s2_cat(buf, cap, "5800 MHz");
            meta->disabled = 1;
            break;
        case 5: {
            const char *auw =
                st->drone_preset_id % 3u == 1u
                    ? "600 g · 9.3"
                    : (st->drone_preset_id % 3u == 0u ? "275 g · ≈5.6" : "940 g · ≈5.2");
            ui_s2_cat(buf, cap, auw);
            meta->disabled = 1;
            break;
        }
        case 6:
            ui_s2_cat(buf, cap, ui_tr(ctx, "set.open_postmvp"));
            meta->disabled = 1;
            meta->arrows = 0;
            meta->action = 1;
            break;
        case 7:
            ui_s2_cat(buf, cap, ui_tr(ctx, "set.postmvp"));
            meta->disabled = 1;
            meta->arrows = 0;
            break;
        default:
            break;
        }
        break;
    case 4:
        switch (row) {
        case 0:
            ui_s2_cat(
                buf, cap,
                ui_tr(ctx, ctx->a11y_osd_readable ? "preset.osd_readable" : "set.osd_realistic"));
            break;
        case 1:
            ui_s2_cat(buf, cap, ui_tr(ctx, ctx->a11y_flicker_reduce ? "set.on" : "set.off"));
            meta->arrows = 0;
            meta->tip_key = "set.flicker_tip";
            break;
        case 2:
            ui_s2_cat(buf, cap, ui_tr(ctx, ctx->a11y_scanlines ? "set.on" : "set.off"));
            meta->arrows = 0;
            break;
        case 3:
            ui_s2_cat(buf, cap, ui_tr(ctx, ctx->a11y_crt ? "set.on" : "set.off"));
            meta->arrows = 0;
            break;
        case 4:
            ui_s2_cat_int(buf, cap, (int32_t)s->hud_scale_pct);
            ui_s2_cat(buf, cap, " %");
            break;
        case 5:
            ui_s2_cat(buf, cap, ui_tr(ctx, s->show_stick_indicators ? "set.on" : "set.off"));
            meta->arrows = 0;
            break;
        case 6:
            ui_s2_cat(buf, cap, ui_tr(ctx, ctx->a11y_flashes ? "set.on" : "set.off"));
            meta->arrows = 0;
            break;
        case 7:
            ui_s2_cat(buf, cap, ui_tr(ctx, s->show_hints ? "set.on" : "set.off"));
            meta->arrows = 0;
            break;
        case 8:
            ui_s2_cat_int(buf, cap, (int32_t)s->osd_alpha_pct);
            ui_s2_cat(buf, cap, " %");
            break;
        default:
            break;
        }
        break;
    case 5:
        switch (row) {
        case 0:
            ui_s2_cat(buf, cap, "v0.1 MVP");
            meta->arrows = 0;
            break;
        case 1:
            ui_s2_cat(buf, cap, "GL 2.1 / WebGL1");
            meta->arrows = 0;
            break;
        case 2:
            ui_s2_cat(buf, cap, "Betaflight 4.5.1 SITL");
            meta->arrows = 0;
            break;
        case 3:
            ui_s2_cat(buf, cap, ui_tr(ctx, "set.audio_off"));
            meta->arrows = 0;
            meta->disabled = 1;
            break;
        case 4:
            ui_s2_cat(buf, cap, ui_tr(ctx, "set.open"));
            meta->arrows = 0;
            meta->action = 1;
            break;
        case 5:
            ui_s2_cat(buf, cap, ui_tr(ctx, "set.run"));
            meta->arrows = 0;
            meta->action = 1;
            meta->tip_key = "set.reset_tip";
            break;
        case 6:
            ui_s2_cat(buf, cap, ui_tr(ctx, "set.quit_action"));
            meta->arrows = 0;
            meta->action = 1;
            break;
        default:
            break;
        }
        break;
    default:
        break;
    }
}

static void ui_draw_setting_row(struct ui_ctx *ctx, const ui_state *st, int tab, uint16_t row,
                                float x, float y, float w, float h, float scroll) {
    char val[128];
    ui_row_meta meta;
    int focused = (st->focus == row);
    uint32_t fg = focused ? UI_COL_BG : UI_COL_HI;
    uint32_t dim = focused ? UI_COL_BG : UI_COL_DIM;
    const char *key = ui_tr(ctx, ui_row_title_key(tab, row));
    float kw;
    const char *tip_text = NULL;
    uint8_t trunc = 0u;
    ui_hit *hit;
    ui_setting_value(ctx, st, tab, row, val, sizeof(val), &meta);
    if (meta.disabled && !focused) {
        fg = UI_COL_DIM;
        dim = UI_COL_DIM;
    }
    if (focused) {
        ui_d_quad(ctx, x, y, w, h, UI_COL_AMBER, UI_LAYER_CONTENT);
    } else {
        ui_d_dotted_hline(ctx, x, y + h - 1.0f, w, UI_COL_LINE, UI_LAYER_CONTENT);
    }
    ui_d_text(ctx, x + 10.0f, y + 11.0f, key, 0, fg, UI_LAYER_CONTENT + 1u, 0);
    kw = ui_d_text_width_virtual(ctx, key, 0);
    if (meta.tip_key) {
        tip_text = ui_tr(ctx, meta.tip_key);
        ui_d_tip_icon(ctx, x + 10.0f + kw + 6.0f, y + 11.0f, 0, fg, tip_text);
    }
    {
        float val_end = x + w - (meta.arrows ? 80.0f : 10.0f);
        float maxw = val_end - (x + 190.0f);
        float vw = ui_d_text_width_virtual(ctx, val, 0);
        float vx;
        if (maxw < 40.0f)
            maxw = 40.0f;
        if (vw > maxw)
            vx = val_end - maxw;
        else
            vx = val_end - vw;
        ui_d_text_clip(ctx, vx, y + 11.0f, maxw, val, 0,
                       meta.disabled && !focused ? UI_COL_DIM : fg, UI_LAYER_CONTENT + 1u, 0, dim,
                       &trunc);
        if (meta.arrows) {
            ui_d_text(ctx, val_end + 6.0f, y + 14.0f, "←", 1, dim, UI_LAYER_CONTENT + 1u, 0);
            ui_d_text(ctx, x + w - 20.0f, y + 14.0f, "→", 1, dim, UI_LAYER_CONTENT + 1u, 0);
        }
        (void)scroll;
    }
    hit =
        ui_d_hit(ctx, 0x3100u + (uint32_t)tab * 0x100u + row, UI_HIT_ROW, row, 0, row, x, y, w, h);
    if (hit) {
        if (trunc)
            ui_d_hit_full(hit, val, 1);
        if (tip_text)
            ui_d_hit_tip(hit, tip_text);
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
        if (w < 40.0f)
            w = 40.0f;
        if (x + w > 1214.0f)
            break;
        if (st->tab == (uint8_t)i) {
            ui_d_quad(ctx, x, y, w, tab_h, UI_COL_AMBER, UI_LAYER_HEADER + 1u);
            ui_d_text_align(ctx, x, y + 4.0f, w, lab, 1, UI_COL_BG, UI_LAYER_HEADER + 2u, 0, 1);
        } else {
            ui_d_outline(ctx, x, y, w, tab_h, 1.0f, UI_COL_LINE, UI_LAYER_HEADER + 1u);
            ui_d_text_align(ctx, x, y + 4.0f, w, lab, 1, UI_COL_DIM, UI_LAYER_HEADER + 2u, 0, 1);
        }
        ui_d_hit(ctx, hit_base + (uint32_t)i, UI_HIT_TAB, 0u, (int16_t)i, 0u, x, y, w, tab_h);
        x += w + 6.0f;
    }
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
    static const char *note_titles[6] = {"set.defaults_note_title", "set.cam_note_title",
                                         "set.input_binds_title",   "set.drone_note_title",
                                         "set.a11y_note_title",     "set.sys_note_title"};
    static const char *note_bodies[6] = {"set.defaults_note", "set.cam_note",  "set.input_note",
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
                            44.0f, (float)st->scroll);
    }
    if (total_rows > visible) {
        ui_d_scrollbar(ctx, 700.0f, row_y, (float)visible * 44.0f, st->scroll, (uint16_t)visible,
                       (uint16_t)total_rows);
    }
    if (tab == 5) {
        static const char *lic[10] = {"FuckPV — GPL-3.0-or-later",
                                      "Betaflight 4.5.1 — GPL-3.0",
                                      "IBM Plex Sans — SIL OFL 1.1",
                                      "JetBrains Mono — SIL OFL 1.1",
                                      "ui_font_xs: 8 px, 191 glyphs, 256×128 R8",
                                      "ui_font_small: 12 px, 191 glyphs, 256×256 R8",
                                      "ui_font: 16 px, 191 glyphs, 512×256 R8",
                                      "ui_font_large: 24/32/48 px strikes R8 AA",
                                      "TTF files are not shipped (LICENSES/)",
                                      "UI_API v2 · render_retro v0.6 · OSD 30×16"};
        float x = 740.0f;
        float y = 146.0f;
        float w = 452.0f;
        ui_d_well(ctx, x, y, w, 300.0f);
        ui_d_text(ctx, x + 12.0f, y + 10.0f, ui_tr(ctx, "set.sys_lic_title"), 1, UI_COL_CYAN,
                  UI_LAYER_CONTENT, 0);
        for (i = 0; i < 8; i++) {
            int li = (int)ctx->licenses_scroll + i;
            if (li >= 10)
                break;
            ui_d_text_clip(ctx, x + 12.0f, y + 38.0f + (float)i * 26.0f, w - 40.0f, lic[li], 1,
                           UI_COL_HI, UI_LAYER_CONTENT, 0, 0u, NULL);
        }
        if (ctx->licenses_scroll > 0u || 10 > 8)
            ui_d_scrollbar(ctx, x + w - 20.0f, y + 34.0f, 258.0f, ctx->licenses_scroll, 8u, 10u);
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
            ui_d_text(ctx, x + 12.0f + kw + 8.0f, yy + 2.0f, ui_tr(ctx, bl[i]), 1, UI_COL_HI,
                      UI_LAYER_CONTENT, 0);
        }
        ui_d_note_box(ctx, 740.0f, y + hbox + 12.0f, 452.0f, ui_tr(ctx, "set.input_note_title"),
                      ui_tr(ctx, "set.input_note"));
    } else {
        ui_d_note_box(ctx, 740.0f, 146.0f, 452.0f, ui_tr(ctx, note_titles[tab]),
                      ui_tr(ctx, note_bodies[tab]));
    }
    ui_d_text_clip(ctx, 92.0f, 578.0f, 1096.0f, ui_tr(ctx, foot_keys[tab]), 1, UI_COL_DIM,
                   UI_LAYER_CONTENT, 0, 0u, NULL);
    ui_d_hintbar(ctx, st, in, keys, labels, 5);
}

/* ------------------------------------------------------------------ CALIBRATION */

void ui_d_screen_calibration(struct ui_ctx *ctx, const ui_state *st, const ui_frame_in *in) {
    static const char *keys[4] = {"↑↓", "Enter", "Q/E", "Esc"};
    static const char *labels[4] = {"hint.select", "hint.confirm", "hint.step", "hint.cancel"};
    static const char *step_keys[6] = {"cal.device",   "cal.center",   "cal.extremes",
                                       "cal.throttle", "cal.deadzone", "cal.verify"};
    static const char *inst_keys[6] = {"cal.device_inst",   "cal.center_inst",
                                       "cal.extremes_inst", "cal.throttle_inst",
                                       "cal.deadzone_inst", "cal.verify_inst"};
    static const char *btn_keys[4] = {"cal.next", "cal.back", "cal.retry", "cal.cancel"};
    int step = ctx->cal_step < 6u ? (int)ctx->cal_step : 0;
    int i;
    char buf[96], right[96];
    float lx = 0.0f, ly = 0.0f, rx = 0.0f, ry = 0.0f;
    int mode = st->stick_mode;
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
            ly = ctx->hid_ch[2];
            rx = ctx->hid_ch[3];
            ry = ctx->hid_ch[1];
        } else {
            lx = ctx->hid_ch[0];
            ly = ctx->hid_ch[1];
            rx = ctx->hid_ch[3];
            ry = ctx->hid_ch[2];
        }
    }
    right[0] = '\0';
    ui_s2_cat(right, sizeof(right),
              ui_tr(ctx, (st->flags & UI_STATE_FLAG_PAD_CONNECTED) ? "preset.input_hid"
                                                                   : "preset.input_keyboard"));
    ui_s2_cat(right, sizeof(right), " · ");
    ui_s2_cat(right, sizeof(right), ui_mode_str(st->stick_mode));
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
    ui_d_text_wrap(ctx, 92.0f, 490.0f, 288.0f, ui_tr(ctx, "cal.timeout_note"), 1, UI_COL_DIM,
                   UI_LAYER_CONTENT, 0);

    ui_d_panel(ctx, 420.0f, 98.0f, 500.0f, 524.0f);
    ui_d_text(ctx, 444.0f, 116.0f, ui_tr(ctx, step_keys[step]), 1, UI_COL_OK, UI_LAYER_CONTENT, 0);
    ui_d_text_wrap(ctx, 444.0f, 146.0f, 452.0f, ui_tr(ctx, inst_keys[step]), 1, UI_COL_HI,
                   UI_LAYER_CONTENT, 0);
    {
        int throttle_left = (mode == 0 || mode == 2) ? 1 : 0;
        float ldy = throttle_left ? (ly * 0.5f + 0.5f) : ly;
        float rdy = throttle_left ? ry : (ry * 0.5f + 0.5f);
        ui_d_stickbox(ctx, 460.0f, 238.0f, 1, lx, ldy, throttle_left, ui_tr(ctx, "flight.hud_left"),
                      0, ui_tr(ctx, step == 2 ? "flight.edge" : "flight.armed"));
        ui_d_stickbox(ctx, 760.0f, 238.0f, 1, rx, rdy, !throttle_left,
                      ui_tr(ctx, "flight.hud_right"), 1,
                      ui_tr(ctx, step == 2 ? "flight.corner" : "flight.armed"));
    }
    {
        static const char *chnames[4] = {"ROLL", "PITCH", "YAW", "THR"};
        for (i = 0; i < 4; i++) {
            float v = ctx->hid_connected ? ctx->hid_ch[i] : 0.0f;
            float y = 376.0f + (float)i * 30.0f;
            float norm = v;
            if (i == 3)
                norm = v * 0.5f; /* throttle -1..0..1 displayed around center */
            if (norm < -1.0f)
                norm = -1.0f;
            if (norm > 1.0f)
                norm = 1.0f;
            ui_d_text(ctx, 444.0f, y + 1.0f, chnames[i], 1, UI_COL_DIM, UI_LAYER_CONTENT, 0);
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
            ui_d_text(ctx, 842.0f, y + 1.0f, buf, 1, UI_COL_HI, UI_LAYER_CONTENT, 0);
        }
    }
    ui_d_text_wrap(ctx, 444.0f, 520.0f, 452.0f, ui_tr(ctx, "cal.hint_edge"), 1, UI_COL_DIM,
                   UI_LAYER_CONTENT, 0);

    ui_d_panel(ctx, 936.0f, 98.0f, 280.0f, 524.0f);
    ui_d_text(ctx, 960.0f, 116.0f, ui_tr(ctx, "cal.verify_title"), 1, UI_COL_OK, UI_LAYER_CONTENT,
              0);
    ui_d_kv(ctx, 960.0f, 152.0f, 232.0f, ui_tr(ctx, "cal.device"),
            ui_tr(ctx, (st->flags & UI_STATE_FLAG_PAD_CONNECTED) ? "preset.input_hid"
                                                                 : "preset.input_keyboard"),
            UI_COL_HI, 1);
    ui_d_kv(ctx, 960.0f, 184.0f, 232.0f, ui_tr(ctx, "flight.mode"), ui_mode_str(st->stick_mode),
            UI_COL_HI, 1);
    {
        uint8_t m = ctx->cal_capture_mask;
        int cnt = 0;
        while (m) {
            cnt += (m & 1);
            m >>= 1;
        }
        buf[0] = '\0';
        ui_s2_cat_int(buf, sizeof(buf), cnt);
        ui_s2_cat(buf, sizeof(buf), " / 4");
        ui_d_kv(ctx, 960.0f, 216.0f, 232.0f, ui_tr(ctx, "cal.captured"), buf,
                (cnt >= 4) ? UI_COL_OK : UI_COL_HI, 1);
    }
    {
        float drift_pct = (float)ctx->cal_drift_permille / 10.0f;
        ui_d_text(ctx, 960.0f, 250.0f, ui_tr(ctx, "cal.center_drift"), 1, UI_COL_DIM,
                  UI_LAYER_CONTENT, 0);
        {
            float kw = ui_d_text_width_virtual(ctx, ui_tr(ctx, "cal.center_drift"), 1);
            ui_d_tip_icon(ctx, 960.0f + kw + 6.0f, 248.0f, 1, UI_COL_DIM,
                          ui_tr(ctx, "cal.center_drift_tip"));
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
    ui_d_kv(ctx, 960.0f, 288.0f, 232.0f, ui_tr(ctx, "cal.step_timeout"),
            ctx->cal_timeout ? ui_tr(ctx, "cal.timeout_err") : "20 s",
            ctx->cal_timeout ? UI_COL_AMBER : UI_COL_HI, 1);
    for (i = 0; i < 4; i++) {
        float y = 340.0f + (float)i * 46.0f;
        ui_d_button(ctx, 956.0f, y, 240.0f, 38.0f, ui_tr(ctx, btn_keys[i]),
                    st->focus == (uint16_t)i);
        ui_d_hit(ctx, 0x8100u + (uint32_t)i, UI_HIT_BUTTON, (uint16_t)i, 0, (uint16_t)i, 956.0f, y,
                 240.0f, 38.0f);
    }
    ui_d_text_wrap(ctx, 960.0f, 534.0f, 232.0f, ui_tr(ctx, "cal.cancel_note"), 1, UI_COL_DIM,
                   UI_LAYER_CONTENT, 0);
    ui_d_hintbar(ctx, st, in, keys, labels, 4);
}

/* ------------------------------------------------------------------ BINDINGS */

void ui_d_screen_bindings(struct ui_ctx *ctx, const ui_state *st, const ui_frame_in *in) {
    static const char *keys[4] = {"↑↓", "Enter", "Del", "Esc"};
    static const char *labels[4] = {"hint.select", "hint.assign", "hint.clear", "hint.cancel"};
    static const char *fn_keys[8] = {"bind.arm",      "bind.prearm",  "bind.mode",
                                     "bind.flip",     "bind.beeper",  "bind.vtx_pit",
                                     "bind.blackbox", "bind.free_aux"};
    static const char *stage_keys[8] = {"bind.mvp_fc",  "bind.mvp",     "bind.mvp",
                                        "bind.postmvp", "bind.postmvp", "bind.postmvp",
                                        "bind.postmvp", "set.postmvp"};
    int i;
    uint32_t sel = st->focus < UI_BINDING_COUNT ? st->focus : 0u;
    char buf[128], buf2[64];
    ui_d_header(ctx, st, "bind.title", "bind.subtitle", ui_tr(ctx, "bind.range"));
    ui_d_panel(ctx, 64.0f, 98.0f, 680.0f, 524.0f);
    ui_d_text(ctx, 92.0f, 116.0f, ui_tr(ctx, "bind.functions"), 1, UI_COL_OK, UI_LAYER_CONTENT, 0);
    ui_d_text(ctx, 92.0f + ui_d_text_width_virtual(ctx, ui_tr(ctx, "bind.functions"), 1) + 8.0f,
              116.0f, "/ BIND", 1, UI_COL_DIM, UI_LAYER_CONTENT, 0);
    ui_d_text(ctx, 92.0f, 150.0f, ui_tr(ctx, "bind.function"), 1, UI_COL_DIM, UI_LAYER_CONTENT, 0);
    ui_d_text(ctx, 420.0f, 150.0f, ui_tr(ctx, "bind.channel"), 1, UI_COL_DIM, UI_LAYER_CONTENT, 0);
    ui_d_text(ctx, 500.0f, 150.0f, ui_tr(ctx, "bind.range_hdr"), 1, UI_COL_DIM, UI_LAYER_CONTENT,
              0);
    ui_d_text(ctx, 620.0f, 150.0f, ui_tr(ctx, "bind.stage"), 1, UI_COL_DIM, UI_LAYER_CONTENT, 0);
    ui_d_dotted_hline(ctx, 92.0f, 176.0f, 624.0f, UI_COL_LINE, UI_LAYER_CONTENT);
    for (i = 0; i < 8; i++) {
        float y = 184.0f + (float)i * 40.0f;
        int focused = ((int)sel == i);
        uint32_t fg = focused ? UI_COL_BG : UI_COL_HI;
        uint32_t dim = focused ? UI_COL_BG : UI_COL_DIM;
        const ui_binding *b = &ctx->bindings[i];
        if (focused) {
            ui_d_quad(ctx, 88.0f, y, 630.0f, 36.0f, UI_COL_AMBER, UI_LAYER_CONTENT);
        } else if (i % 2 == 0) {
            ui_d_quad(ctx, 88.0f, y, 630.0f, 36.0f, UI_COL_BG2, UI_LAYER_CONTENT);
        }
        ui_d_text_clip(ctx, 96.0f, y + 8.0f, 300.0f, ui_tr(ctx, fn_keys[i]), 1, fg,
                       UI_LAYER_CONTENT + 1u, 0, 0u, NULL);
        if (b->set) {
            buf[0] = '\0';
            ui_s2_cat(buf, sizeof(buf), "AUX ");
            ui_s2_cat_int(buf, sizeof(buf), (int32_t)b->aux + 1);
            ui_d_text(ctx, 420.0f, y + 8.0f, buf, 1, fg, UI_LAYER_CONTENT + 1u, 0);
            buf2[0] = '\0';
            ui_s2_cat_int(buf2, sizeof(buf2), (int32_t)b->lo);
            ui_s2_cat(buf2, sizeof(buf2), "–");
            ui_s2_cat_int(buf2, sizeof(buf2), (int32_t)b->hi);
            ui_d_text(ctx, 500.0f, y + 8.0f, buf2, 1, fg, UI_LAYER_CONTENT + 1u, 0);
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
        ui_d_well(ctx, dx, dy, dw, dh);
        if (ctx->detect_conflict) {
            ui_d_text(ctx, dx + 12.0f, dy + 12.0f, ui_tr(ctx, "bind.conflict"), 1, UI_COL_ERR,
                      UI_LAYER_CONTENT, 0);
        } else if (ctx->detect_timeout) {
            ui_d_text(ctx, dx + 12.0f, dy + 12.0f, ui_tr(ctx, "bind.timeout"), 1, UI_COL_AMBER,
                      UI_LAYER_CONTENT, 0);
        } else {
            buf[0] = '\0';
            ui_s2_cat(buf, sizeof(buf), ui_tr(ctx, "bind.flip_switch"));
            ui_s2_cat(buf, sizeof(buf), " ");
            ui_s2_cat(buf, sizeof(buf), ui_tr(ctx, fn_keys[sel]));
            ui_d_text(ctx, dx + 12.0f, dy + 12.0f, buf, 1, UI_COL_CYAN, UI_LAYER_CONTENT, 0);
        }
        ui_d_text(ctx, dx + 12.0f, dy + 34.0f, ui_tr(ctx, "bind.hold_hint"), 1, UI_COL_DIM,
                  UI_LAYER_CONTENT, 0);
        ui_d_well(ctx, dx + 12.0f, dy + 62.0f, dw - 24.0f, 10.0f);
        {
            float fill = 0.0f;
            if (ctx->detect_active && in && in->tick >= ctx->detect_start_tick) {
                mt_tick_t el = in->tick - ctx->detect_start_tick;
                if (el > UI_DETECT_PROGRESS_TICKS)
                    el = UI_DETECT_PROGRESS_TICKS;
                fill = (float)el / (float)UI_DETECT_PROGRESS_TICKS;
            } else if (ctx->detect_conflict)
                fill = 1.0f;
            if (fill > 0.0f)
                ui_d_quad(ctx, dx + 14.0f, dy + 64.0f, (dw - 28.0f) * fill, 6.0f,
                          ctx->detect_conflict ? UI_COL_ERR : UI_COL_AMBER, UI_LAYER_CONTENT);
        }
        ui_d_text(ctx, dx + 12.0f, dy + 82.0f, ui_tr(ctx, "bind.waiting"), 1, UI_COL_DIM,
                  UI_LAYER_CONTENT, 0);
        if (ctx->detect_conflict) {
            ui_d_text(ctx, dx + 12.0f, dy + 108.0f, ui_tr(ctx, "hint.confirm"), 1, UI_COL_ERR,
                      UI_LAYER_CONTENT, 0);
        }
    }
    {
        float ax = 784.0f, ay = 386.0f;
        for (i = 0; i < 4; i++) {
            float y = ay + (float)i * 30.0f;
            int used = 0;
            int hi = 0;
            uint32_t k;
            for (k = 0u; k < UI_BINDING_COUNT; k++) {
                if (ctx->bindings[k].set && ctx->bindings[k].aux == (uint8_t)i)
                    used = 1;
            }
            if (ctx->detect_pending_aux == (uint8_t)i)
                hi = 1;
            (void)hi;
            buf[0] = '\0';
            ui_s2_cat(buf, sizeof(buf), "AUX");
            ui_s2_cat_int(buf, sizeof(buf), i + 1);
            ui_d_text(ctx, ax, y + 1.0f, buf, 1, used ? UI_COL_CYAN : UI_COL_DIM, UI_LAYER_CONTENT,
                      0);
            ui_d_well(ctx, ax + 70.0f, y, 250.0f, 14.0f);
            if (used) {
                uint32_t kk;
                for (kk = 0u; kk < UI_BINDING_COUNT; kk++) {
                    if (ctx->bindings[kk].set && ctx->bindings[kk].aux == (uint8_t)i) {
                        float lo = (float)ctx->bindings[kk].lo;
                        float hi2 = (float)ctx->bindings[kk].hi;
                        ui_d_quad(ctx, ax + 72.0f + (lo - 1000.0f) / 1000.0f * 246.0f, y + 2.0f,
                                  (hi2 - lo) / 1000.0f * 246.0f, 10.0f, UI_COL_AMBER,
                                  UI_LAYER_CONTENT + 1u);
                        break;
                    }
                }
            }
            buf2[0] = '\0';
            if (used) {
                for (k = 0u; k < UI_BINDING_COUNT; k++) {
                    if (ctx->bindings[k].set && ctx->bindings[k].aux == (uint8_t)i) {
                        ui_s2_cat_int(buf2, sizeof(buf2), (int32_t)ctx->bindings[k].lo);
                        break;
                    }
                }
            } else
                ui_s2_cat(buf2, sizeof(buf2), "—");
            ui_d_text(ctx, ax + 332.0f, y + 1.0f, buf2, 1, UI_COL_HI, UI_LAYER_CONTENT, 0);
        }
    }
    {
        const ui_binding *b = &ctx->bindings[sel];
        float y = 520.0f;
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
        ui_d_text_align(ctx, 784.0f, y, 408.0f, buf, 1,
                        ctx->detect_conflict ? UI_COL_ERR : UI_COL_OK, UI_LAYER_CONTENT, 0, 2);
    }
    ui_d_text_wrap(ctx, 784.0f, 552.0f, 408.0f, ui_tr(ctx, "bind.timeout_note"), 1, UI_COL_DIM,
                   UI_LAYER_CONTENT, 0);
    ui_d_hintbar(ctx, st, in, keys, labels, 4);
}

/* ------------------------------------------------------------------ frame */

void ui_draw_frame(struct ui_ctx *ctx, const ui_state *st, const ui_frame_in *in) {
    const ui_screen_info *info;
    if (!ctx || !st || !in)
        return;
    if (ctx->boot_active && st->screen == UI_SCREEN_FLIGHT && in->tick < ctx->boot_until_tick) {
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
    ui_d_cms_banner(ctx, st);
    ui_d_modal(ctx, st, in);
    ui_d_debug(ctx, st, in);
    ui_d_tooltip(ctx, st);
}
