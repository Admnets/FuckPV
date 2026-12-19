/* ui_draw_priv.h — private draw helpers shared by ui_draw_core.c/ui_draw_screens.c. */
#ifndef UI_DRAW_PRIV_H
#define UI_DRAW_PRIV_H

#include "ui_internal.h"

uint32_t ui_d_col_alpha(uint32_t c, uint8_t a);
int ui_hit_hovered(const struct ui_ctx *ctx, uint32_t id);

void ui_d_quad(struct ui_ctx *ctx, float xv, float yv, float wv, float hv, uint32_t color,
               uint32_t layer);
void ui_d_quad_uv(struct ui_ctx *ctx, float xv, float yv, float wv, float hv, mt_id_t mat, float u0,
                  float v0, float u1, float v1, uint32_t color, uint32_t layer);
void ui_d_hline(struct ui_ctx *ctx, float xv, float yv, float wv, float hv, uint32_t color,
                uint32_t layer);
void ui_d_vline(struct ui_ctx *ctx, float xv, float yv, float hv, float wv, uint32_t color,
                uint32_t layer);
void ui_d_outline(struct ui_ctx *ctx, float xv, float yv, float wv, float hv, float thick,
                  uint32_t color, uint32_t layer);
void ui_d_dotted_hline(struct ui_ctx *ctx, float xv, float yv, float wv, uint32_t color,
                       uint32_t layer);
void ui_d_dotted_rect(struct ui_ctx *ctx, float xv, float yv, float wv, float hv, uint32_t color,
                      uint32_t layer);

float ui_d_text(struct ui_ctx *ctx, float xv, float yv, const char *text, int small, uint32_t color,
                uint32_t layer, int bold);
float ui_d_text_align(struct ui_ctx *ctx, float xv, float yv, float wv, const char *text, int small,
                      uint32_t color, uint32_t layer, int bold, int align);
float ui_d_text_clip(struct ui_ctx *ctx, float xv, float yv, float maxwv, const char *text,
                     int small, uint32_t color, uint32_t layer, int bold, uint32_t underline_color,
                     uint8_t *out_truncated);
float ui_d_text_wrap(struct ui_ctx *ctx, float xv, float yv, float maxwv, const char *text,
                     int small, uint32_t color, uint32_t layer, int bold);
int ui_d_wrap_count(struct ui_ctx *ctx, const char *text, float maxwv, int small);
float ui_d_text_width_virtual(struct ui_ctx *ctx, const char *text, int small);
float ui_d_text_clip_align(struct ui_ctx *ctx, float xv, float yv, float wv, float maxwv,
                           const char *text, int small, uint32_t color, uint32_t layer, int bold,
                           int align, uint32_t underline_color, uint8_t *out_truncated);

void ui_d_panel(struct ui_ctx *ctx, float xv, float yv, float wv, float hv);
void ui_d_well(struct ui_ctx *ctx, float xv, float yv, float wv, float hv);
void ui_d_header(struct ui_ctx *ctx, const ui_state *st, const char *title_key, const char *sub_key,
                 const char *right_text);
void ui_d_hintbar(struct ui_ctx *ctx, const ui_state *st, const ui_frame_in *in,
                  const char *const *keys, const char *const *labels, int n);
void ui_d_hintbar_flight(struct ui_ctx *ctx, const ui_state *st, const ui_frame_in *in,
                         const char *const *keys, const char *const *labels, int n);
void ui_d_tag(struct ui_ctx *ctx, float xv, float yv, const char *text, uint32_t color, int small,
              int focused_bg);
void ui_d_tag_layer(struct ui_ctx *ctx, float xv, float yv, const char *text, uint32_t color,
                    int small, int focused_bg, uint32_t layer);
float ui_d_button(struct ui_ctx *ctx, float xv, float yv, float wv, float hv, const char *text,
                  int focused, int hovered);
float ui_d_button_layer(struct ui_ctx *ctx, float xv, float yv, float wv, float hv, const char *text,
                        int focused, int hovered, uint32_t layer);
void ui_d_menu_row(struct ui_ctx *ctx, float xv, float yv, float wv, float hv, const char *text,
                   const char *hint, const char *index, int focused, int disabled, uint32_t hit_id);
void ui_d_kv(struct ui_ctx *ctx, float xv, float yv, float wv, const char *key, const char *value,
             uint32_t value_color, int small);
float ui_d_note_box(struct ui_ctx *ctx, float xv, float yv, float wv, const char *title,
                    const char *body);
void ui_d_scrollbar(struct ui_ctx *ctx, float xv, float yv, float wv, float hv, uint16_t scroll,
                    uint16_t visible, uint16_t total, uint32_t id_base, uint8_t scroll_id);
float ui_d_tip_icon(struct ui_ctx *ctx, float xv, float yv, int small, uint32_t color, int hovered);
void ui_d_icon(struct ui_ctx *ctx, float xv, float yv, float size, int icon_index, uint32_t color,
               uint32_t layer);
void ui_d_stickbox(struct ui_ctx *ctx, float xv, float yv, int armed, float dx, float dy,
                   int is_throttle, const char *label, int label_right, const char *status1,
                   const char *status2, int show_label);
ui_hit *ui_d_hit(struct ui_ctx *ctx, uint32_t id, uint16_t kind, uint16_t row, int16_t aux,
                 uint16_t focus_row, float xv, float yv, float wv, float h);
void ui_d_hit_tip(ui_hit *hit, const char *text);
void ui_d_hit_full(ui_hit *hit, const char *full_text, int ellipsis);

void ui_d_modal(struct ui_ctx *ctx, const ui_state *st, const ui_frame_in *in);
void ui_d_tooltip(struct ui_ctx *ctx, const ui_state *st);
void ui_d_cms_banner(struct ui_ctx *ctx, const ui_state *st);
void ui_d_debug(struct ui_ctx *ctx, const ui_state *st, const ui_frame_in *in);
void ui_d_boot(struct ui_ctx *ctx, const ui_state *st, const ui_frame_in *in);

/* screen functions (ui_draw_screens.c) */
void ui_d_screen_main(struct ui_ctx *ctx, const ui_state *st, const ui_frame_in *in);
void ui_d_screen_levels(struct ui_ctx *ctx, const ui_state *st, const ui_frame_in *in);
void ui_d_screen_garage(struct ui_ctx *ctx, const ui_state *st, const ui_frame_in *in);
void ui_d_screen_flight(struct ui_ctx *ctx, const ui_state *st, const ui_frame_in *in);
void ui_d_screen_pause(struct ui_ctx *ctx, const ui_state *st, const ui_frame_in *in);
void ui_d_screen_osd_menu(struct ui_ctx *ctx, const ui_state *st, const ui_frame_in *in);
void ui_d_screen_results(struct ui_ctx *ctx, const ui_state *st, const ui_frame_in *in);
void ui_d_screen_records(struct ui_ctx *ctx, const ui_state *st, const ui_frame_in *in);
void ui_d_screen_settings(struct ui_ctx *ctx, const ui_state *st, const ui_frame_in *in);
void ui_d_screen_calibration(struct ui_ctx *ctx, const ui_state *st, const ui_frame_in *in);
void ui_d_screen_bindings(struct ui_ctx *ctx, const ui_state *st, const ui_frame_in *in);

#endif
