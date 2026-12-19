/* ui_draw_screens.c — MAIN/LEVELS/GARAGE/FLIGHT/PAUSE/OSD_MENU/RESULTS/RECORDS. */
#include "ui_draw_priv.h"

#include <string.h>

#define UI_LAYER_BG 0u
#define UI_LAYER_PANEL 10u
#define UI_LAYER_HEADER 20u
#define UI_LAYER_CONTENT 30u
#define UI_LAYER_FOCUS 40u
#define UI_LAYER_HINT 60u

static void ui_cat(char *dst, size_t cap, const char *s) {
    size_t n;
    if (!dst || cap == 0u)
        return;
    n = strlen(dst);
    while (s && *s && n + 1u < cap)
        dst[n++] = *s++;
    dst[n] = '\0';
}

static void ui_cat_int(char *dst, size_t cap, int32_t v) {
    char b[24];
    (void)ui_fmt_int(b, sizeof(b), v);
    ui_cat(dst, cap, b);
}

static void ui_draw_corners(ui_ctx *ctx) {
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

static void ui_top_scan(ui_ctx *ctx) {
    ui_d_hline(ctx, 0.0f, 0.0f, 1280.0f, 2.0f, UI_COL_LINE2, UI_LAYER_BG + 1u);
    ui_d_hline(ctx, 0.0f, 2.0f, 1280.0f, 1.0f, UI_COL_LINE, UI_LAYER_BG + 1u);
}

static const char *preset_auw_str(uint32_t id) {
    switch (id % 3u) {
    case 0u:
        return "275 g";
    case 1u:
        return "600 g";
    default:
        return "940 g";
    }
}
static const char *preset_tw_str(uint32_t id) {
    switch (id % 3u) {
    case 0u:
        return "≈5.6";
    case 1u:
        return "9.3";
    default:
        return "≈5.2";
    }
}
static const char *preset_time_str(uint32_t id) {
    switch (id % 3u) {
    case 0u:
        return "—";
    case 1u:
        return "~3.0 min";
    default:
        return "—";
    }
}
static const char *level_name_key(uint32_t id) {
    return (id % 2u == 0u) ? "levels.ring_name" : "levels.bando_name";
}

/* ------------------------------------------------------------------ MAIN */

void ui_d_screen_main(struct ui_ctx *ctx, const ui_state *st, const ui_frame_in *in) {
    static const char *keys[4] = {"↑↓", "Enter", "L", "F3"};
    static const char *labels[4] = {"hint.select", "hint.open", "hint.lang", "hint.stats"};
    static const char *row_keys[3] = {"menu.flight", "menu.settings", "menu.quit"};
    static const char *row_hints[3] = {"menu.fly_hint", "menu.settings_hint", "menu.quit_hint"};
    char right[64];
    uint32_t y;
    uint32_t i;
    (void)in;
    ui_d_header(ctx, st, "app.title", "app.subtitle", "RU/EN · OSD 30×16 · F3");
    ui_d_panel(ctx, 64.0f, 104.0f, 560.0f, 496.0f);
    ui_d_text(ctx, 92.0f, 124.0f, ui_tr(ctx, "menu.main"), 1, UI_COL_OK, UI_LAYER_CONTENT, 0);
    ui_d_text(ctx, 92.0f + ui_d_text_width_virtual(ctx, ui_tr(ctx, "menu.main"), 1) + 8.0f, 124.0f,
              "/ MAIN", 1, UI_COL_DIM, UI_LAYER_CONTENT, 0);
    for (i = 0u; i < 3u; i++) {
        char idx[4];
        idx[0] = '0';
        idx[1] = (char)('1' + i);
        idx[2] = '\0';
        y = 160.0f + (float)i * 42.0f;
        ui_d_menu_row(ctx, 92.0f, y, 504.0f, 40.0f, ui_tr(ctx, row_keys[i]),
                      ui_tr(ctx, row_hints[i]), idx, (int)(st->focus == i), 0, 0x0100u + i);
        ui_d_hit(ctx, 0x0100u + i, UI_HIT_ROW, (uint16_t)i, 0, (uint16_t)i, 92.0f, y, 504.0f,
                 40.0f);
    }
    ui_d_text(ctx, 92.0f, 500.0f, ui_tr(ctx, "menu.post_mvp_note"), 1, UI_COL_DIM, UI_LAYER_CONTENT,
              0);
    ui_d_text_wrap(ctx, 92.0f, 526.0f, 504.0f, ui_tr(ctx, "menu.note"), 1, UI_COL_DIM,
                   UI_LAYER_CONTENT, 0);

    ui_d_panel(ctx, 656.0f, 104.0f, 560.0f, 496.0f);
    ui_d_text(ctx, 684.0f, 124.0f, ui_tr(ctx, "preset.active"), 1, UI_COL_OK, UI_LAYER_CONTENT, 0);
    ui_d_text(ctx, 684.0f + ui_d_text_width_virtual(ctx, ui_tr(ctx, "preset.active"), 1) + 8.0f,
              124.0f, "/ PRESET", 1, UI_COL_DIM, UI_LAYER_CONTENT, 0);
    ui_d_text(ctx, 684.0f, 162.0f, ui_tr(ctx, ui_preset_name_key(st->drone_preset_id)), 0,
              UI_COL_AMBER, UI_LAYER_CONTENT, 1);
    ui_d_text_clip(ctx, 684.0f, 198.0f, 500.0f, ui_tr(ctx, ui_preset_sub_key(st->drone_preset_id)),
                   1, UI_COL_DIM, UI_LAYER_CONTENT, 0, 0u, NULL);
    ui_d_hline(ctx, 684.0f, 230.0f, 504.0f, 1.0f, UI_COL_LINE, UI_LAYER_CONTENT);
    ui_d_kv(ctx, 684.0f, 244.0f, 504.0f, ui_tr(ctx, "preset.auw"),
            preset_auw_str(st->drone_preset_id), UI_COL_HI, 0);
    ui_d_kv(ctx, 684.0f, 280.0f, 504.0f, ui_tr(ctx, "preset.tw"),
            preset_tw_str(st->drone_preset_id), UI_COL_HI, 0);
    ui_d_kv(ctx, 684.0f, 316.0f, 504.0f, ui_tr(ctx, "preset.time_mix"),
            preset_time_str(st->drone_preset_id), UI_COL_HI, 0);
    ui_d_kv(ctx, 684.0f, 352.0f, 504.0f, ui_tr(ctx, "preset.level"),
            ui_tr(ctx, level_name_key(st->level_id)), UI_COL_HI, 0);
    ui_d_kv(ctx, 684.0f, 388.0f, 504.0f, ui_tr(ctx, "preset.input"),
            ui_tr(ctx, (st->flags & UI_STATE_FLAG_PAD_CONNECTED) ? "preset.input_hid"
                                                                 : "preset.input_keyboard"),
            UI_COL_HI, 0);
    ui_d_kv(ctx, 684.0f, 424.0f, 504.0f, ui_tr(ctx, "preset.osd"),
            ui_tr(ctx, ctx->a11y_osd_readable ? "preset.osd_readable" : "set.osd_realistic"),
            UI_COL_OK, 0);
    ui_d_text_wrap(ctx, 684.0f, 486.0f, 504.0f, ui_tr(ctx, "preset.note"), 1, UI_COL_DIM,
                   UI_LAYER_CONTENT, 0);
    right[0] = '\0';
    (void)right;
    ui_d_hintbar(ctx, st, in, keys, labels, 4);
}

/* ------------------------------------------------------------------ LEVELS */

void ui_d_screen_levels(struct ui_ctx *ctx, const ui_state *st, const ui_frame_in *in) {
    static const char *keys[5] = {"↑↓", "Enter/→", "Q/E", "Esc", "L"};
    static const char *labels[5] = {"hint.select", "hint.fly", "hint.preset", "hint.back",
                                    "hint.lang"};
    uint32_t i;
    ui_d_header(ctx, st, "levels.title", "levels.subtitle",
                st->lang == UI_LANG_EN ? "MODE: FREE FLIGHT" : "РЕЖИМ: СВОБОДНЫЙ ПОЛЁТ");
    ui_d_panel(ctx, 64.0f, 98.0f, 380.0f, 520.0f);
    ui_d_text(ctx, 92.0f, 118.0f, ui_tr(ctx, "levels.preset"), 1, UI_COL_OK, UI_LAYER_CONTENT, 0);
    ui_d_text(ctx, 92.0f + ui_d_text_width_virtual(ctx, ui_tr(ctx, "levels.preset"), 1) + 8.0f,
              118.0f, "/ PRESET", 1, UI_COL_DIM, UI_LAYER_CONTENT, 0);
    for (i = 0u; i < 3u; i++) {
        float y = 150.0f + (float)i * 136.0f;
        int sel = ((uint32_t)st->preset_cursor == i);
        int hov = ui_hit_hovered(ctx, 0x1100u + i);
        if (sel) {
            ui_d_quad(ctx, 84.0f, y, 340.0f, 122.0f, UI_COL_PANEL2, UI_LAYER_CONTENT);
            ui_d_outline(ctx, 84.0f, y, 340.0f, 122.0f, 2.0f, UI_COL_AMBER, UI_LAYER_CONTENT + 1u);
        } else if (hov) {
            ui_d_quad(ctx, 84.0f, y, 340.0f, 122.0f, UI_COL_BG2, UI_LAYER_CONTENT);
            ui_d_outline(ctx, 84.0f, y, 340.0f, 122.0f, 1.0f, UI_COL_LINE2, UI_LAYER_CONTENT + 1u);
        } else {
            ui_d_outline(ctx, 84.0f, y, 340.0f, 122.0f, 1.0f, UI_COL_LINE, UI_LAYER_CONTENT);
        }
        ui_d_text_clip(ctx, 100.0f, y + 12.0f, 304.0f, ui_tr(ctx, ui_preset_name_key(i)), 0,
                       sel ? UI_COL_AMBER : UI_COL_HI, UI_LAYER_CONTENT + 1u, 1, 0u, NULL);
        {
            uint8_t tr_sub = 0u;
            uint8_t tr_meta = 0u;
            const char *subs = ui_tr(ctx, ui_preset_sub_key(i));
            const char *meta = ui_tr(ctx, ui_preset_meta_key(i));
            ui_hit *h;
            ui_d_text_clip(ctx, 100.0f, y + 42.0f, 304.0f, subs, 1, UI_COL_HI,
                           UI_LAYER_CONTENT + 1u, 0, 0u, &tr_sub);
            ui_d_text_clip(ctx, 100.0f, y + 66.0f, 304.0f, meta, 1, UI_COL_DIM,
                           UI_LAYER_CONTENT + 1u, 0, 0u, &tr_meta);
            if (sel)
                ui_d_tag(ctx, 300.0f, y + 96.0f, ui_tr(ctx, "preset.selected"), UI_COL_AMBER, 1, 0);
            h = ui_d_hit(ctx, 0x1100u + i, UI_HIT_ROW, (uint16_t)i, 1, 0u, 84.0f, y, 340.0f,
                         122.0f);
            if (h) {
                if (tr_sub)
                    ui_d_hit_full(h, subs, 1);
                else if (tr_meta)
                    ui_d_hit_full(h, meta, 1);
            }
        }
    }
    ui_d_text_wrap(ctx, 92.0f, 556.0f, 324.0f, ui_tr(ctx, "levels.preset_note"), 1, UI_COL_DIM,
                   UI_LAYER_CONTENT, 0);

    ui_d_panel(ctx, 460.0f, 98.0f, 756.0f, 520.0f);
    ui_d_text(ctx, 488.0f, 118.0f, ui_tr(ctx, "levels.level"), 1, UI_COL_OK, UI_LAYER_CONTENT, 0);
    ui_d_text(ctx, 488.0f + ui_d_text_width_virtual(ctx, ui_tr(ctx, "levels.level"), 1) + 8.0f,
              118.0f, "/ LEVEL", 1, UI_COL_DIM, UI_LAYER_CONTENT, 0);
    for (i = 0u; i < 2u; i++) {
        float y = 150.0f + (float)i * 190.0f;
        int sel = ((uint32_t)st->focus == i);
        int hov = ui_hit_hovered(ctx, 0x1200u + i) || ui_hit_hovered(ctx, 0x1300u + i);
        const char *nk = (i == 0u) ? "levels.ring_name" : "levels.bando_name";
        const char *sk = (i == 0u) ? "levels.ring_sub" : "levels.bando_sub";
        if (sel) {
            ui_d_quad(ctx, 486.0f, y, 704.0f, 170.0f, UI_COL_PANEL2, UI_LAYER_CONTENT);
            ui_d_outline(ctx, 486.0f, y, 704.0f, 170.0f, 2.0f, UI_COL_AMBER, UI_LAYER_CONTENT + 1u);
        } else if (hov) {
            ui_d_quad(ctx, 486.0f, y, 704.0f, 170.0f, UI_COL_BG2, UI_LAYER_CONTENT);
            ui_d_outline(ctx, 486.0f, y, 704.0f, 170.0f, 1.0f, UI_COL_LINE2, UI_LAYER_CONTENT + 1u);
        } else {
            ui_d_outline(ctx, 486.0f, y, 704.0f, 170.0f, 1.0f, UI_COL_LINE, UI_LAYER_CONTENT);
        }
        ui_d_text_clip(ctx, 506.0f, y + 14.0f, 470.0f, ui_tr(ctx, nk), 0,
                       sel ? UI_COL_AMBER : UI_COL_HI, UI_LAYER_CONTENT + 1u, 1, 0u, NULL);
        ui_d_text_wrap(ctx, 506.0f, y + 50.0f, 660.0f, ui_tr(ctx, sk), 1, UI_COL_HI,
                       UI_LAYER_CONTENT + 1u, 0);
        ui_d_text(ctx, 506.0f, y + 112.0f, ui_tr(ctx, "levels.type"), 1, UI_COL_DIM,
                  UI_LAYER_CONTENT + 1u, 0);
        ui_d_text(ctx, 506.0f + ui_d_text_width_virtual(ctx, ui_tr(ctx, "levels.type"), 1),
                  y + 112.0f, ui_tr(ctx, "app.mode_free"), 1, UI_COL_HI, UI_LAYER_CONTENT + 1u, 0);
        ui_d_text(ctx, 506.0f, y + 138.0f, ui_tr(ctx, "levels.difficulty"), 1, UI_COL_DIM,
                  UI_LAYER_CONTENT + 1u, 0);
        ui_d_icon(ctx, 506.0f + ui_d_text_width_virtual(ctx, ui_tr(ctx, "levels.difficulty"), 1),
                  y + 136.0f, 16.0f, 0, UI_COL_AMBER, UI_LAYER_CONTENT + 1u);
        ui_d_icon(ctx, 526.0f + ui_d_text_width_virtual(ctx, ui_tr(ctx, "levels.difficulty"), 1),
                  y + 136.0f, 16.0f, 0, UI_COL_AMBER, UI_LAYER_CONTENT + 1u);
        ui_d_icon(ctx, 546.0f + ui_d_text_width_virtual(ctx, ui_tr(ctx, "levels.difficulty"), 1),
                  y + 136.0f, 16.0f, i == 0u ? 1 : 0, UI_COL_AMBER, UI_LAYER_CONTENT + 1u);
        if (sel) {
            ui_d_text_align(ctx, 900.0f, y + 14.0f, 244.0f, ui_tr(ctx, "levels.fly_tag"), 1,
                            hov ? UI_COL_HI : UI_COL_AMBER, UI_LAYER_CONTENT + 2u, 0, 2);
        }
        ui_d_hit(ctx, 0x1200u + i, UI_HIT_ROW, (uint16_t)i, 0, (uint16_t)i, 486.0f, y, 704.0f,
                 170.0f);
        if (sel) {
            ui_d_hit(ctx, 0x1300u + i, UI_HIT_ACTION, (uint16_t)i, 0, (uint16_t)i, 980.0f, y + 8.0f,
                     180.0f, 26.0f);
        }
    }
    ui_d_text_clip(ctx, 488.0f, 566.0f, 700.0f, ui_tr(ctx, "levels.note"), 1, UI_COL_DIM,
                   UI_LAYER_CONTENT, 0, 0u, NULL);
    ui_d_hintbar(ctx, st, in, keys, labels, 5);
}

/* ------------------------------------------------------------------ GARAGE */

void ui_d_screen_garage(struct ui_ctx *ctx, const ui_state *st, const ui_frame_in *in) {
    static const char *keys[5] = {"Q/E", "↑↓", "←→", "Esc", "L"};
    static const char *labels[5] = {"hint.tab", "hint.row", "hint.value", "hint.back", "hint.lang"};
    const char *tabs[6];
    int ntab = 0, i;
    char tabtitle[64];
    ui_d_header(ctx, st, "garage.title", NULL, "POST-MVP");
    ui_tab_menu_labels(1, tabs, &ntab);
    for (i = 0; i < ntab; i++) {
        float x = 300.0f + (float)i * 112.0f;
        int on = (st->tab == (uint8_t)i);
        int hov = ui_hit_hovered(ctx, 0x2200u + (uint32_t)i);
        if (x + 104.0f > 1210.0f)
            break;
        if (on) {
            ui_d_quad(ctx, x, 44.0f, 104.0f, 28.0f, UI_COL_AMBER, UI_LAYER_HEADER + 1u);
            ui_d_text_clip_align(ctx, x + 4.0f, 48.0f, 96.0f, 96.0f, ui_tr(ctx, tabs[i]), 1,
                                 UI_COL_BG, UI_LAYER_HEADER + 2u, 0, 1, 0u, NULL);
        } else {
            if (hov)
                ui_d_quad(ctx, x, 44.0f, 104.0f, 28.0f, UI_COL_BG2, UI_LAYER_HEADER);
            ui_d_outline(ctx, x, 44.0f, 104.0f, 28.0f, 1.0f, hov ? UI_COL_AMBER : UI_COL_LINE,
                         UI_LAYER_HEADER + 1u);
            ui_d_text_clip_align(ctx, x + 4.0f, 48.0f, 96.0f, 96.0f, ui_tr(ctx, tabs[i]), 1,
                                 hov ? UI_COL_HI : UI_COL_DIM, UI_LAYER_HEADER + 2u, 0, 1, 0u,
                                 NULL);
        }
        ui_d_hit(ctx, 0x2200u + (uint32_t)i, UI_HIT_TAB, 0u, (int16_t)i, 0u, x, 44.0f, 104.0f,
                 28.0f);
    }
    ui_d_tag(ctx, 64.0f, 88.0f, "POST-MVP", UI_COL_AMBER, 1, 0);
    ui_d_text(ctx, 140.0f, 90.0f, ui_tr(ctx, "garage.postmvp_note"), 1, UI_COL_AMBER,
              UI_LAYER_CONTENT, 0);

    ui_d_panel(ctx, 64.0f, 124.0f, 720.0f, 498.0f);
    tabtitle[0] = '\0';
    ui_cat(tabtitle, sizeof(tabtitle), ui_tr(ctx, tabs[st->tab < 6u ? st->tab : 0u]));
    ui_cat(tabtitle, sizeof(tabtitle), " / TAB");
    ui_d_text(ctx, 92.0f, 142.0f, tabtitle, 1, UI_COL_OK, UI_LAYER_CONTENT, 0);
    {
        static const char *rows5[3] = {"Apex 5\" True X", "2306 1750KV 12N14P", "Gemfan 51466 V2"};
        static const char *rows3[3] = {"Cinelog30 Frame", "1404 4600KV 12N14P", "3×2.5×3 Cine"};
        static const char *rows7[3] = {"Long-Range 7\"", "2807 1300KV 12N14P", "7×4×3 LR"};
        const char **lists = (st->drone_preset_id % 3u == 0u)   ? rows3
                             : (st->drone_preset_id % 3u == 1u) ? rows5
                                                                : rows7;
        for (i = 0; i < 3; i++) {
            float y = 184.0f + (float)i * 54.0f;
            int sel = ((int)st->focus == i);
            int hov = ui_hit_hovered(ctx, 0x2300u + (uint32_t)i);
            if (sel) {
                ui_d_quad(ctx, 88.0f, y, 672.0f, 44.0f, UI_COL_AMBER, UI_LAYER_CONTENT);
                ui_d_text_clip(ctx, 102.0f, y + 11.0f, 500.0f, lists[i], 0, UI_COL_BG,
                               UI_LAYER_CONTENT + 1u, 0, 0u, NULL);
                ui_d_text_align(ctx, 88.0f, y + 13.0f, 660.0f, "POST-MVP", 1, UI_COL_BG,
                                UI_LAYER_CONTENT + 1u, 0, 2);
            } else if (hov) {
                ui_d_quad(ctx, 88.0f, y, 672.0f, 44.0f, UI_COL_BG2, UI_LAYER_CONTENT);
                ui_d_outline(ctx, 88.0f, y, 672.0f, 44.0f, 1.0f, UI_COL_LINE2,
                             UI_LAYER_CONTENT + 1u);
                ui_d_text_clip(ctx, 102.0f, y + 11.0f, 500.0f, lists[i], 0, UI_COL_HI,
                               UI_LAYER_CONTENT + 1u, 0, 0u, NULL);
            } else {
                ui_d_text_clip(ctx, 102.0f, y + 11.0f, 500.0f, lists[i], 0, UI_COL_HI,
                               UI_LAYER_CONTENT + 1u, 0, 0u, NULL);
                ui_d_outline(ctx, 88.0f, y, 672.0f, 44.0f, 1.0f, UI_COL_LINE,
                             UI_LAYER_CONTENT + 1u);
            }
            ui_d_hit(ctx, 0x2300u + (uint32_t)i, UI_HIT_ROW, (uint16_t)i, 0, (uint16_t)i, 88.0f, y,
                     672.0f, 44.0f);
        }
    }
    ui_d_note_box(ctx, 92.0f, 372.0f, 664.0f, ui_tr(ctx, "garage.summary_note"),
                  ui_tr(ctx, "garage.postmvp_note"));

    ui_d_panel(ctx, 800.0f, 124.0f, 416.0f, 498.0f);
    ui_d_text(ctx, 824.0f, 142.0f, ui_tr(ctx, "garage.summary"), 1, UI_COL_OK, UI_LAYER_CONTENT, 0);
    ui_d_text(ctx, 824.0f + ui_d_text_width_virtual(ctx, ui_tr(ctx, "garage.summary"), 1) + 8.0f,
              142.0f, "/ SUMMARY", 1, UI_COL_DIM, UI_LAYER_CONTENT, 0);
    ui_d_kv(ctx, 824.0f, 186.0f, 368.0f, ui_tr(ctx, "garage.auw"),
            preset_auw_str(st->drone_preset_id), UI_COL_HI, 0);
    ui_d_kv(ctx, 824.0f, 224.0f, 368.0f, ui_tr(ctx, "garage.tw"),
            preset_tw_str(st->drone_preset_id), UI_COL_HI, 0);
    ui_d_kv(ctx, 824.0f, 262.0f, 368.0f, ui_tr(ctx, "garage.hover"),
            st->drone_preset_id % 3u == 1u ? "29.8 %" : "—", UI_COL_HI, 0);
    ui_d_kv(ctx, 824.0f, 300.0f, 368.0f, ui_tr(ctx, "garage.peak_current"),
            st->drone_preset_id % 3u == 1u ? "130 A" : "—", UI_COL_HI, 0);
    ui_d_kv(ctx, 824.0f, 338.0f, 368.0f, ui_tr(ctx, "garage.flight_hover"),
            st->drone_preset_id % 3u == 1u ? "8.8 min" : "—", UI_COL_HI, 0);
    ui_d_kv(ctx, 824.0f, 376.0f, 368.0f, ui_tr(ctx, "garage.flight_mixed"),
            preset_time_str(st->drone_preset_id), UI_COL_HI, 0);
    ui_d_kv(ctx, 824.0f, 414.0f, 368.0f, ui_tr(ctx, "garage.disk"),
            st->drone_preset_id % 3u == 1u ? "1.01 g/cm²" : "—", UI_COL_HI, 0);
    ui_d_kv(ctx, 824.0f, 452.0f, 368.0f, ui_tr(ctx, "garage.status"), ui_tr(ctx, "garage.can_fly"),
            UI_COL_OK, 0);
    ui_d_text_wrap(ctx, 824.0f, 506.0f, 368.0f, ui_tr(ctx, "garage.postmvp_note"), 1, UI_COL_DIM,
                   UI_LAYER_CONTENT, 0);
    ui_d_hintbar(ctx, st, in, keys, labels, 5);
}

/* ------------------------------------------------------------------ stickbox */

void ui_d_stickbox(ui_ctx *ctx, float xv, float yv, int armed, float dx, float dy, int is_throttle,
                   const char *label, int label_right, const char *status1, const char *status2,
                   int show_label) {
    float cx = xv + 42.0f;
    float cy = yv + 42.0f;
    uint32_t border = armed ? UI_COL_CYAN : UI_COL_DIM;
    float dot_x, dot_y;
    (void)label_right;
    ui_d_outline(ctx, xv, yv, 84.0f, 84.0f, 2.0f, border, UI_LAYER_CONTENT);
    ui_d_hline(ctx, xv + 4.0f, cy - 1.0f, 76.0f, 2.0f, UI_COL_LINE, UI_LAYER_CONTENT);
    ui_d_vline(ctx, cx - 1.0f, yv + 4.0f, 76.0f, 2.0f, UI_COL_LINE, UI_LAYER_CONTENT);
    ui_d_outline(ctx, cx - 6.0f, cy - 6.0f, 12.0f, 12.0f, 1.0f, UI_COL_LINE2, UI_LAYER_CONTENT);
    ui_d_hline(ctx, xv + 6.0f, yv + 10.0f, 10.0f, 2.0f, UI_COL_LINE2, UI_LAYER_CONTENT);
    ui_d_hline(ctx, xv + 6.0f, cy - 1.0f, 10.0f, 2.0f, UI_COL_LINE2, UI_LAYER_CONTENT);
    ui_d_hline(ctx, xv + 6.0f, yv + 72.0f, 10.0f, 2.0f, UI_COL_LINE2, UI_LAYER_CONTENT);
    dot_x = cx + dx * 30.0f;
    if (is_throttle)
        dot_y = yv + 72.0f - dy * 60.0f;
    else
        dot_y = cy - dy * 30.0f;
    if (dot_x < xv + 6.0f)
        dot_x = xv + 6.0f;
    if (dot_x > xv + 74.0f)
        dot_x = xv + 74.0f;
    if (dot_y < yv + 6.0f)
        dot_y = yv + 6.0f;
    if (dot_y > yv + 78.0f)
        dot_y = yv + 78.0f;
    ui_d_quad(ctx, dot_x - 4.0f, dot_y - 4.0f, 8.0f, 8.0f, armed ? UI_COL_AMBER : UI_COL_LINE2,
              UI_LAYER_CONTENT + 1u);
    if (label && show_label) {
        ui_d_text_clip_align(ctx, xv, yv - 21.0f, 84.0f, 84.0f, label, 1, UI_COL_DIM,
                             UI_LAYER_CONTENT, 0, 1, 0u, NULL);
    }
    if (status1) {
        ui_d_text_clip_align(ctx, xv, yv + 88.0f, 84.0f, 84.0f, status1, 1,
                             armed ? UI_COL_OK : UI_COL_DIM, UI_LAYER_CONTENT, 0, 1, 0u, NULL);
    }
    if (status2 && status2[0]) {
        ui_d_text_clip_align(ctx, xv, yv + 104.0f, 84.0f, 84.0f, status2, 1, UI_COL_DIM,
                             UI_LAYER_CONTENT, 0, 1, 0u, NULL);
    }
}

/* ------------------------------------------------------------------ FLIGHT */

void ui_d_screen_flight(struct ui_ctx *ctx, const ui_state *st, const ui_frame_in *in) {
    static const char *keys[4] = {"P", "R", "O", "F3"};
    static const char *labels[4] = {"flight.pause", "flight.restart", "flight.osd", "flight.stats"};
    char b1[96], b2[96], b3[64];
    float lx = 0.0f, ly = 0.0f, rx = 0.0f, ry = 0.0f;
    int armed = 0;
    float thr_pct = 0.0f;
    int mode = st->stick_mode;
    int throttle_left = (mode == 0 || mode == 2) ? 1 : 0;
    int show_label = (ctx->settings.show_hints != 0u) && !(ctx->cfg.flags & UI_CFG_COMPACT);
    uint32_t bar_bg = ui_d_col_alpha(UI_COL_HUDPLATE, 0x72);
    uint32_t bar_line = ui_d_col_alpha(UI_COL_LINE, 0x70);
    uint32_t bar_hi = ui_d_col_alpha(UI_COL_HI, 0xd8);
    uint32_t bar_cyan = ui_d_col_alpha(UI_COL_CYAN, 0xd0);
    ui_top_scan(ctx);
    ui_draw_corners(ctx);
    /* Compact translucent top strip, close to the top edge (T-085 / HR-001-05). */
    ui_d_quad(ctx, 32.0f, 14.0f, 1216.0f, 26.0f, bar_bg, UI_LAYER_HEADER);
    ui_d_outline(ctx, 32.0f, 14.0f, 1216.0f, 26.0f, 1.0f, bar_line, UI_LAYER_HEADER + 1u);
    ui_d_quad(ctx, 44.0f, 23.0f, 8.0f, 8.0f, UI_COL_OK, UI_LAYER_HEADER + 1u);
    b1[0] = '\0';
    ui_cat(b1, sizeof(b1), ui_tr(ctx, level_name_key(st->level_id)));
    ui_cat(b1, sizeof(b1), " / ");
    ui_cat(b1, sizeof(b1), ui_tr(ctx, ui_preset_name_key(st->drone_preset_id)));
    ui_d_text_clip(ctx, 58.0f, 17.0f, 560.0f, b1, 1, bar_hi, UI_LAYER_HEADER + 1u, 0, 0u, NULL);
    b2[0] = '\0';
    ui_cat(b2, sizeof(b2), ui_tr(ctx, "flight.osd_prefix"));
    if (st->flags & UI_STATE_FLAG_OSD_HIDDEN)
        ui_cat(b2, sizeof(b2), ui_tr(ctx, "flight.osd_hidden"));
    else
        ui_cat(b2, sizeof(b2),
               ui_tr(ctx, ctx->a11y_osd_readable ? "preset.osd_readable" : "set.osd_realistic"));
    b3[0] = '\0';
    ui_cat_int(b3, sizeof(b3), (int32_t)(in && in->perf_fps ? in->perf_fps : 60u));
    ui_cat(b3, sizeof(b3), " FPS");
    {
        float fw = ui_d_text_width_virtual(ctx, b3, 1);
        ui_d_text_clip_align(ctx, 32.0f, 17.0f, 1216.0f - 12.0f, fw + 4.0f, b3, 1,
                             ui_d_col_alpha(UI_COL_DIM, 0x90), UI_LAYER_HEADER + 1u, 0, 2, 0u,
                             NULL);
        ui_d_text_clip_align(ctx, 32.0f, 17.0f, 1216.0f - 12.0f - fw - 14.0f, 180.0f, b2, 1,
                             bar_cyan, UI_LAYER_HEADER + 1u, 0, 2, 0u, NULL);
    }
    /* OSD frame (kept subtle; buffer hint removed to reduce clutter). */
    ui_d_quad(ctx, 192.0f, 90.0f, 896.0f, 540.0f, ui_d_col_alpha(UI_COL_OSD_FRAME, 0x30),
              UI_LAYER_BG + 2u);
    ui_d_outline(ctx, 192.0f, 90.0f, 896.0f, 540.0f, 1.0f, ui_d_col_alpha(UI_COL_LINE, 0x70),
                 UI_LAYER_BG + 3u);
    /* sticks */
    if (st->show_stick_indicators) {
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
            thr_pct = (ctx->hid_ch[2] * 0.5f + 0.5f) * 100.0f;
        }
        if (in && in->drone) {
            float m = (in->drone->motor_cmd_applied[0] + in->drone->motor_cmd_applied[1] +
                       in->drone->motor_cmd_applied[2] + in->drone->motor_cmd_applied[3]) *
                      0.25f;
            armed = (m > 0.02f) ? 1 : 0;
            if (armed)
                thr_pct = m * 100.0f;
        }
        if (thr_pct < 0.0f)
            thr_pct = 0.0f;
        if (thr_pct > 100.0f)
            thr_pct = 100.0f;
        {
            char st_arm[32];
            char st_thr[32];
            float ldy = throttle_left ? (ly * 0.5f + 0.5f) : ly;
            float rdy = throttle_left ? ry : (ry * 0.5f + 0.5f);
            const char *lab_l = ui_tr(ctx, "flight.hud_left_short");
            const char *lab_r = ui_tr(ctx, "flight.hud_right_short");
            st_arm[0] = '\0';
            ui_cat(st_arm, sizeof(st_arm), ui_tr(ctx, armed ? "flight.armed" : "flight.disarmed"));
            st_thr[0] = '\0';
            ui_cat(st_thr, sizeof(st_thr), "THR: ");
            ui_cat_int(st_thr, sizeof(st_thr), (int32_t)(thr_pct + 0.5f));
            ui_cat(st_thr, sizeof(st_thr), "%");
            ui_d_stickbox(ctx, 160.0f, 520.0f, armed, lx, ldy, throttle_left, lab_l, 0, st_arm,
                          st_thr, show_label);
            ui_d_stickbox(ctx, 1036.0f, 520.0f, armed, rx, rdy, !throttle_left, lab_r, 1, st_arm,
                          st_thr, show_label);
        }
    }
    ui_d_hintbar_flight(ctx, st, in, keys, labels, 4);
}

/* ------------------------------------------------------------------ PAUSE */

void ui_d_screen_pause(struct ui_ctx *ctx, const ui_state *st, const ui_frame_in *in) {
    static const char *keys[3] = {"↑↓", "Enter", "Esc"};
    static const char *labels[3] = {"hint.select", "hint.confirm", "hint.resume"};
    int i;
    int focus_row;
    ui_top_scan(ctx);
    ui_draw_corners(ctx);
    ui_d_panel(ctx, 390.0f, 130.0f, 500.0f, 430.0f);
    ui_d_text(ctx, 418.0f, 148.0f, ui_tr(ctx, "pause.title"), 0, UI_COL_HI, UI_LAYER_CONTENT, 1);
    ui_d_text(ctx, 418.0f + ui_d_text_width_virtual(ctx, ui_tr(ctx, "pause.title"), 0) + 10.0f,
              152.0f, "/ PAUSE", 1, UI_COL_DIM, UI_LAYER_CONTENT, 0);
    {
        char sub[128];
        sub[0] = '\0';
        ui_cat(sub, sizeof(sub), ui_tr(ctx, level_name_key(st->level_id)));
        ui_cat(sub, sizeof(sub), " · ");
        ui_cat(sub, sizeof(sub), ui_tr(ctx, ui_preset_name_key(st->drone_preset_id)));
        ui_cat(sub, sizeof(sub), " · ");
        ui_cat(sub, sizeof(sub), ui_tr(ctx, "app.mode_free"));
        ui_d_text_clip(ctx, 418.0f, 178.0f, 444.0f, sub, 1, UI_COL_DIM, UI_LAYER_CONTENT, 0, 0u,
                       NULL);
    }
    focus_row = 0;
    for (i = 0; i < 5; i++) {
        const char *key = "pause.resume";
        const char *hint = "hint.pause";
        int disabled = 0;
        if (i == 1) {
            key = "pause.restart";
            hint = "hint.restart";
        } else if (i == 2) {
            key = "pause.settings";
            hint = "hint.open";
        } else if (i == 3) {
            key = "pause.garage";
            hint = "pause.exit_hint";
            disabled = 1;
        } else if (i == 4) {
            key = "pause.exit";
            hint = "hint.back";
        }
        ui_d_menu_row(ctx, 418.0f, 220.0f + (float)i * 42.0f, 444.0f, 40.0f, ui_tr(ctx, key),
                      ui_tr(ctx, hint), NULL, (!disabled && st->focus == (uint16_t)focus_row),
                      disabled, disabled ? 0u : (0x4100u + (uint32_t)focus_row));
        if (!disabled) {
            ui_d_hit(ctx, 0x4100u + (uint32_t)focus_row, UI_HIT_ROW, (uint16_t)focus_row, 0,
                     (uint16_t)focus_row, 418.0f, 220.0f + (float)i * 42.0f, 444.0f, 40.0f);
            focus_row++;
        }
    }
    ui_d_text_wrap(ctx, 418.0f, 486.0f, 444.0f, ui_tr(ctx, "pause.note"), 1, UI_COL_DIM,
                   UI_LAYER_CONTENT, 0);
    ui_d_hintbar(ctx, st, in, keys, labels, 3);
}

/* ------------------------------------------------------------------ OSD menu */

void ui_d_screen_osd_menu(struct ui_ctx *ctx, const ui_state *st, const ui_frame_in *in) {
    static const char *keys[2] = {"Esc", "P"};
    static const char *labels[2] = {"hint.back", "hint.pause"};
    int i;
    ui_top_scan(ctx);
    ui_draw_corners(ctx);
    ui_d_header(ctx, st, "osd.title", "osd.readonly",
                st->cms_active ? ui_tr(ctx, "osd.sticks_fc") : "30×16");
    ui_d_panel(ctx, 64.0f, 98.0f, 1152.0f, 524.0f);
    ui_d_text(ctx, 92.0f, 118.0f, ui_tr(ctx, "osd.title"), 1, UI_COL_OK, UI_LAYER_CONTENT, 0);
    ui_d_well(ctx, 100.0f, 150.0f, 1080.0f, 420.0f);
    for (i = 0; i < 16; i++) {
        ui_d_hline(ctx, 102.0f, 152.0f + (float)i * 26.0f, 1076.0f, 1.0f, UI_COL_LINE,
                   UI_LAYER_CONTENT);
    }
    {
        char b[96];
        b[0] = '\0';
        if (in && in->osd) {
            ui_cat(b, sizeof(b), "OSD 30×16 · seq ");
            ui_cat_int(b, sizeof(b), (int32_t)in->osd->seq);
            ui_cat(b, sizeof(b), " · mode ");
            ui_cat_int(b, sizeof(b), (int32_t)in->osd->mode);
            ui_cat(b, sizeof(b), " · cols ");
            ui_cat_int(b, sizeof(b), (int32_t)in->osd->cols);
            ui_cat(b, sizeof(b), " · rows ");
            ui_cat_int(b, sizeof(b), (int32_t)in->osd->rows);
        } else {
            ui_cat(b, sizeof(b), "OSD buffer: —");
        }
        ui_d_text(ctx, 120.0f, 172.0f, b, 1, UI_COL_CYAN, UI_LAYER_CONTENT + 1u, 0);
    }
    ui_d_text_align(ctx, 100.0f, 586.0f, 1080.0f, ui_tr(ctx, "osd.note"), 1, UI_COL_DIM,
                    UI_LAYER_CONTENT, 0, 1);
    ui_d_hintbar(ctx, st, in, keys, labels, 2);
}

/* ------------------------------------------------------------------ RESULTS */

void ui_d_screen_results(struct ui_ctx *ctx, const ui_state *st, const ui_frame_in *in) {
    static const char *keys[4] = {"Tab", "↑↓", "Enter", "Esc"};
    static const char *labels[4] = {"hint.tab", "hint.select", "hint.confirm", "hint.back"};
    const char *tabs[3];
    int ntabs = 0, i;
    char b1[64], b2[64];
    const ui_flight_result *r = in ? in->result : NULL;
    ui_d_header(ctx, st,
                (r && (r->flags & UI_RESULT_CRASHED)) ? "results.crashed" : "results.title", NULL,
                (st->flags & UI_STATE_FLAG_NEW_RECORD) ? ui_tr(ctx, "results.new_record") : NULL);
    ui_tab_menu_labels(2, tabs, &ntabs);
    for (i = 0; i < ntabs; i++) {
        float x = 300.0f + (float)i * 112.0f;
        int on = (st->tab == (uint8_t)i);
        int hov = ui_hit_hovered(ctx, 0x6200u + (uint32_t)i);
        if (on) {
            ui_d_quad(ctx, x, 44.0f, 104.0f, 28.0f, UI_COL_AMBER, UI_LAYER_HEADER + 1u);
            ui_d_text_clip_align(ctx, x + 4.0f, 48.0f, 96.0f, 96.0f, ui_tr(ctx, tabs[i]), 1,
                                 UI_COL_BG, UI_LAYER_HEADER + 2u, 0, 1, 0u, NULL);
        } else {
            if (hov)
                ui_d_quad(ctx, x, 44.0f, 104.0f, 28.0f, UI_COL_BG2, UI_LAYER_HEADER);
            ui_d_outline(ctx, x, 44.0f, 104.0f, 28.0f, 1.0f, hov ? UI_COL_AMBER : UI_COL_LINE,
                         UI_LAYER_HEADER + 1u);
            ui_d_text_clip_align(ctx, x + 4.0f, 48.0f, 96.0f, 96.0f, ui_tr(ctx, tabs[i]), 1,
                                 hov ? UI_COL_HI : UI_COL_DIM, UI_LAYER_HEADER + 2u, 0, 1, 0u,
                                 NULL);
        }
        ui_d_hit(ctx, 0x6200u + (uint32_t)i, UI_HIT_TAB, 0u, (int16_t)i, 0u, x, 44.0f, 104.0f,
                 28.0f);
    }
    ui_d_panel(ctx, 64.0f, 98.0f, 756.0f, 524.0f);
    ui_d_text(ctx, 92.0f, 116.0f, ui_tr(ctx, tabs[st->tab < 3u ? st->tab : 0u]), 1, UI_COL_OK,
              UI_LAYER_CONTENT, 0);
    if (st->tab == 1u) {
        ui_d_text(ctx, 92.0f, 150.0f, ui_tr(ctx, "results.lap_col"), 1, UI_COL_DIM,
                  UI_LAYER_CONTENT, 0);
        ui_d_dotted_hline(ctx, 92.0f, 176.0f, 700.0f, UI_COL_LINE, UI_LAYER_CONTENT);
        if (in && in->lap_ticks && in->lap_count > 0u) {
            uint32_t n = in->lap_count > 12u ? 12u : in->lap_count;
            for (i = 0; i < (int)n; i++) {
                float y = 190.0f + (float)i * 28.0f;
                ui_cat_int(b1, sizeof(b1), i + 1); /* b1 reset below */
                b1[0] = '\0';
                ui_cat_int(b1, sizeof(b1), i + 1);
                ui_d_text(ctx, 92.0f, y, b1, 1, UI_COL_DIM, UI_LAYER_CONTENT, 0);
                (void)ui_fmt_time(b2, sizeof(b2), in->lap_ticks[i], 1);
                ui_d_text(ctx, 180.0f, y, b2, 0, UI_COL_HI, UI_LAYER_CONTENT, 0);
            }
            if (in->lap_count > 12u)
                ui_d_scrollbar(ctx, 780.0f, 184.0f, 16.0f, 340.0f, 0u, 12u,
                               (uint16_t)(in->lap_count > 65535u ? 65535u : in->lap_count), 0u, 0u);
        } else {
            ui_d_text(ctx, 92.0f, 200.0f, ui_tr(ctx, "results.laps"), 1, UI_COL_DIM,
                      UI_LAYER_CONTENT, 0);
        }
    } else if (st->tab == 2u) {
        if (in && in->history && in->history_count >= 2u) {
            uint32_t n = in->history_count;
            uint32_t bars = n > 64u ? 64u : n;
            uint32_t k;
            float bw = 700.0f / (float)bars;
            ui_d_outline(ctx, 100.0f, 190.0f, 700.0f, 300.0f, 1.0f, UI_COL_LINE, UI_LAYER_CONTENT);
            for (k = 0u; k < bars; k++) {
                float v = in->history[(k * (n - 1u)) / (bars > 1u ? bars - 1u : 1u)];
                float hh;
                if (!(v == v))
                    v = 0.0f;
                if (v < 0.0f)
                    v = 0.0f;
                if (v > 60.0f)
                    v = 60.0f;
                hh = v / 60.0f * 280.0f;
                if (hh < 2.0f)
                    hh = 2.0f;
                ui_d_quad(ctx, 104.0f + (float)k * bw, 486.0f - hh, bw > 2.0f ? bw - 1.0f : 1.0f,
                          hh, UI_COL_CYAN, UI_LAYER_CONTENT + 1u);
            }
        } else {
            ui_d_text(ctx, 92.0f, 200.0f, ui_tr(ctx, "results.graph_empty"), 1, UI_COL_DIM,
                      UI_LAYER_CONTENT, 0);
        }
    } else {
        static const char *k_ov[9] = {
            "results.time",      "results.best_lap",  "results.laps",
            "results.gates",     "results.crashes",   "results.distance",
            "results.max_speed", "results.avg_speed", "results.avg_throttle"};
        for (i = 0; i < 9; i++) {
            float y = 150.0f + (float)i * 34.0f;
            const char *val = "—";
            b1[0] = '\0';
            if (r) {
                switch (i) {
                case 0:
                    (void)ui_fmt_time(b1, sizeof(b1), r->flight_ticks, 1);
                    val = b1;
                    break;
                case 1:
                    if (r->best_lap_ticks) {
                        (void)ui_fmt_time(b1, sizeof(b1), r->best_lap_ticks, 1);
                        val = b1;
                    }
                    break;
                case 2:
                    ui_cat_int(b1, sizeof(b1), (int32_t)r->lap_count);
                    val = b1;
                    break;
                case 3:
                    ui_cat_int(b1, sizeof(b1), (int32_t)r->gates_passed);
                    ui_cat(b1, sizeof(b1), " / ");
                    ui_cat_int(b1, sizeof(b1), (int32_t)r->gates_total);
                    val = b1;
                    break;
                case 4:
                    ui_cat_int(b1, sizeof(b1), (int32_t)r->crash_count);
                    val = b1;
                    break;
                case 5:
                    (void)ui_fmt_fixed(b1, sizeof(b1), r->distance_m, 1);
                    ui_cat(b1, sizeof(b1), " m");
                    val = b1;
                    break;
                case 6:
                    (void)ui_fmt_speed(b1, sizeof(b1), r->max_speed_m_s,
                                       in ? in->units_aviation : 0u);
                    val = b1;
                    break;
                case 7:
                    (void)ui_fmt_speed(b1, sizeof(b1), r->avg_speed_m_s,
                                       in ? in->units_aviation : 0u);
                    val = b1;
                    break;
                case 8:
                    (void)ui_fmt_fixed(b1, sizeof(b1), r->avg_throttle_pct, 1);
                    ui_cat(b1, sizeof(b1), " %");
                    val = b1;
                    break;
                default:
                    break;
                }
            }
            ui_d_kv(ctx, 92.0f, y, 700.0f, ui_tr(ctx, k_ov[i]), val, UI_COL_HI, 0);
        }
    }
    /* action buttons */
    {
        const char *akeys[3] = {"results.repeat", "results.next", "results.to_menu"};
        for (i = 0; i < 3; i++) {
            float x = 92.0f + (float)i * 228.0f;
            ui_d_button(ctx, x, 566.0f, 216.0f, 38.0f, ui_tr(ctx, akeys[i]),
                        st->focus == (uint16_t)i, ui_hit_hovered(ctx, 0x6100u + (uint32_t)i));
            ui_d_hit(ctx, 0x6100u + (uint32_t)i, UI_HIT_BUTTON, (uint16_t)i, 0, (uint16_t)i, x,
                     566.0f, 216.0f, 38.0f);
        }
    }
    ui_d_panel(ctx, 836.0f, 98.0f, 380.0f, 524.0f);
    ui_d_text(ctx, 864.0f, 116.0f, ui_tr(ctx, "garage.summary"), 1, UI_COL_OK, UI_LAYER_CONTENT, 0);
    ui_d_kv(ctx, 864.0f, 154.0f, 324.0f, ui_tr(ctx, "results.race"),
            ui_tr(ctx, level_name_key(st->level_id)), UI_COL_HI, 0);
    ui_d_kv(ctx, 864.0f, 192.0f, 324.0f, ui_tr(ctx, "results.drone"),
            ui_tr(ctx, ui_preset_name_key(st->drone_preset_id)), UI_COL_HI, 0);
    b1[0] = '\0';
    if (r) {
        (void)ui_fmt_fixed(b1, sizeof(b1), r->energy_wh, 1);
        ui_cat(b1, sizeof(b1), " Wh");
    }
    ui_d_kv(ctx, 864.0f, 230.0f, 324.0f, ui_tr(ctx, "results.energy_wh"), r ? b1 : "—", UI_COL_HI,
            0);
    b2[0] = '\0';
    if (r)
        (void)ui_fmt_fixed(b2, sizeof(b2), r->min_vbat_v, 2); /* V total */
    ui_d_kv(ctx, 864.0f, 268.0f, 324.0f, ui_tr(ctx, "results.min_cell"), r ? b2 : "—", UI_COL_HI,
            0);
    b1[0] = '\0';
    if (r) {
        (void)ui_fmt_fixed(b1, sizeof(b1), r->max_current_a, 1);
        ui_cat(b1, sizeof(b1), " A");
    }
    ui_d_kv(ctx, 864.0f, 306.0f, 324.0f, ui_tr(ctx, "results.max_current"), r ? b1 : "—", UI_COL_HI,
            0);
    b2[0] = '\0';
    if (r) {
        (void)ui_fmt_fixed(b2, sizeof(b2), r->max_esc_temp_c, 1);
        ui_cat(b2, sizeof(b2), " °C");
    }
    ui_d_kv(ctx, 864.0f, 344.0f, 324.0f, ui_tr(ctx, "results.esc_temp"), r ? b2 : "—", UI_COL_HI,
            0);
    if (in && in->record && (in->record->flags & UI_RECORD_VALID)) {
        b1[0] = '\0';
        (void)ui_fmt_time(b1, sizeof(b1), in->record->best_time_ticks, 1);
        ui_d_kv(ctx, 864.0f, 396.0f, 324.0f, ui_tr(ctx, "results.best_lap"), b1, UI_COL_AMBER, 0);
    }
    ui_d_hintbar(ctx, st, in, keys, labels, 4);
}

/* ------------------------------------------------------------------ RECORDS */

void ui_d_screen_records(struct ui_ctx *ctx, const ui_state *st, const ui_frame_in *in) {
    static const char *keys[4] = {"↑↓", "Enter", "Tab", "Esc"};
    static const char *labels[4] = {"hint.select", "hint.fly", "hint.tab", "hint.back"};
    const char *tabs[3];
    int ntabs = 0, i;
    char b1[64], b2[64];
    ui_d_header(ctx, st, "rec.title", NULL,
                st->lang == UI_LANG_EN ? "FREE FLIGHT · MVP" : "СВОБОДНЫЙ ПОЛЁТ · MVP");
    ui_tab_menu_labels(3, tabs, &ntabs);
    for (i = 0; i < ntabs; i++) {
        float x = 300.0f + (float)i * 112.0f;
        int on = (st->tab == (uint8_t)i);
        int hov = ui_hit_hovered(ctx, 0x7200u + (uint32_t)i);
        if (on) {
            ui_d_quad(ctx, x, 44.0f, 104.0f, 28.0f, UI_COL_AMBER, UI_LAYER_HEADER + 1u);
            ui_d_text_clip_align(ctx, x + 4.0f, 48.0f, 96.0f, 96.0f, ui_tr(ctx, tabs[i]), 1,
                                 UI_COL_BG, UI_LAYER_HEADER + 2u, 0, 1, 0u, NULL);
        } else {
            if (hov)
                ui_d_quad(ctx, x, 44.0f, 104.0f, 28.0f, UI_COL_BG2, UI_LAYER_HEADER);
            ui_d_outline(ctx, x, 44.0f, 104.0f, 28.0f, 1.0f, hov ? UI_COL_AMBER : UI_COL_LINE,
                         UI_LAYER_HEADER + 1u);
            ui_d_text_clip_align(ctx, x + 4.0f, 48.0f, 96.0f, 96.0f, ui_tr(ctx, tabs[i]), 1,
                                 hov ? UI_COL_HI : UI_COL_DIM, UI_LAYER_HEADER + 2u, 0, 1, 0u,
                                 NULL);
        }
        ui_d_hit(ctx, 0x7200u + (uint32_t)i, UI_HIT_TAB, 0u, (int16_t)i, 0u, x, 44.0f, 104.0f,
                 28.0f);
    }
    ui_d_panel(ctx, 64.0f, 98.0f, 1152.0f, 524.0f);
    ui_d_text(ctx, 92.0f, 118.0f, ui_tr(ctx, "rec.level"), 1, UI_COL_DIM, UI_LAYER_CONTENT, 0);
    ui_d_text(ctx, 380.0f, 118.0f, ui_tr(ctx, "rec.class"), 1, UI_COL_DIM, UI_LAYER_CONTENT, 0);
    ui_d_text(ctx, 540.0f, 118.0f, ui_tr(ctx, "rec.time"), 1, UI_COL_DIM, UI_LAYER_CONTENT, 0);
    ui_d_text(ctx, 700.0f, 118.0f, ui_tr(ctx, "rec.lap"), 1, UI_COL_DIM, UI_LAYER_CONTENT, 0);
    ui_d_text(ctx, 840.0f, 118.0f, ui_tr(ctx, "rec.speed"), 1, UI_COL_DIM, UI_LAYER_CONTENT, 0);
    ui_d_text(ctx, 1010.0f, 118.0f, ui_tr(ctx, "rec.drone"), 1, UI_COL_DIM, UI_LAYER_CONTENT, 0);
    ui_d_dotted_hline(ctx, 92.0f, 148.0f, 1096.0f, UI_COL_LINE, UI_LAYER_CONTENT);
    for (i = 0; i < 2; i++) {
        float y = 168.0f + (float)i * 64.0f;
        int sel = ((int)st->focus == i);
        const ui_record *rec = (in && in->record && (in->record->flags & UI_RECORD_VALID) &&
                                in->record->level_id == (uint32_t)i)
                                   ? in->record
                                   : NULL;
        int hov = ui_hit_hovered(ctx, 0x7100u + (uint32_t)i);
        if (sel) {
            ui_d_quad(ctx, 88.0f, y, 1104.0f, 50.0f, UI_COL_AMBER, UI_LAYER_CONTENT);
        } else if (hov) {
            ui_d_quad(ctx, 88.0f, y, 1104.0f, 50.0f, UI_COL_PANEL2, UI_LAYER_CONTENT);
            ui_d_outline(ctx, 88.0f, y, 1104.0f, 50.0f, 1.0f, UI_COL_LINE2, UI_LAYER_CONTENT);
        } else {
            ui_d_outline(ctx, 88.0f, y, 1104.0f, 50.0f, 1.0f, UI_COL_LINE, UI_LAYER_CONTENT);
        }
        {
            uint32_t fg = sel ? UI_COL_BG : UI_COL_HI;
            uint32_t dim = sel ? UI_COL_BG : UI_COL_DIM;
            ui_d_text_clip(ctx, 100.0f, y + 14.0f, 270.0f, ui_tr(ctx, level_name_key((uint32_t)i)),
                           0, fg, UI_LAYER_CONTENT + 1u, 0, 0u, NULL);
            ui_d_text_clip(ctx, 380.0f, y + 16.0f, 150.0f,
                           ui_tr(ctx, i == 0 ? "rec.class_race" : "rec.class_free"), 1, dim,
                           UI_LAYER_CONTENT + 1u, 0, 0u, NULL);
            b1[0] = '\0';
            if (rec)
                (void)ui_fmt_time(b1, sizeof(b1), rec->best_time_ticks, 1);
            else
                ui_cat(b1, sizeof(b1), "—");
            ui_d_text_clip(ctx, 540.0f, y + 14.0f, 150.0f, b1, 0, fg, UI_LAYER_CONTENT + 1u, 0, 0u,
                           NULL);
            b2[0] = '\0';
            if (rec && rec->best_lap_ticks)
                (void)ui_fmt_time(b2, sizeof(b2), rec->best_lap_ticks, 1);
            else
                ui_cat(b2, sizeof(b2), "—");
            ui_d_text_clip(ctx, 700.0f, y + 14.0f, 130.0f, b2, 0, fg, UI_LAYER_CONTENT + 1u, 0, 0u,
                           NULL);
            b1[0] = '\0';
            if (rec)
                (void)ui_fmt_speed(b1, sizeof(b1), rec->top_speed_m_s,
                                   in ? in->units_aviation : 0u);
            else
                ui_cat(b1, sizeof(b1), "—");
            ui_d_text_clip(ctx, 840.0f, y + 14.0f, 160.0f, b1, 1, fg, UI_LAYER_CONTENT + 1u, 0, 0u,
                           NULL);
            ui_d_text_clip(ctx, 1010.0f, y + 16.0f, 170.0f,
                           rec && rec->drone_name[0]
                               ? rec->drone_name
                               : ui_tr(ctx, ui_preset_name_key(st->drone_preset_id)),
                           1, dim, UI_LAYER_CONTENT + 1u, 0, 0u, NULL);
        }
        ui_d_hit(ctx, 0x7100u + (uint32_t)i, UI_HIT_ROW, (uint16_t)i, 0, (uint16_t)i, 88.0f, y,
                 1104.0f, 50.0f);
    }
    if (!(in && in->record && (in->record->flags & UI_RECORD_VALID))) {
        ui_d_text_align(ctx, 88.0f, 330.0f, 1104.0f, ui_tr(ctx, "rec.empty"), 1, UI_COL_DIM,
                        UI_LAYER_CONTENT, 0, 1);
    }
    ui_d_text(ctx, 92.0f, 562.0f, ui_tr(ctx, "rec.note"), 1, UI_COL_DIM, UI_LAYER_CONTENT, 0);
    ui_d_hintbar(ctx, st, in, keys, labels, 4);
}
