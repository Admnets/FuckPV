/* ui_draw_core.c — drawing primitives, modal/tooltip/debug/boot overlays. */
#include "ui_draw_priv.h"

#include <stdio.h>
#include <string.h>

#define UI_LAYER_BG 0u
#define UI_LAYER_PANEL 10u
#define UI_LAYER_HEADER 20u
#define UI_LAYER_CONTENT 30u
#define UI_LAYER_FOCUS 40u
#define UI_LAYER_VEIL 45u
#define UI_LAYER_MODAL 50u
#define UI_LAYER_HINT 60u
#define UI_LAYER_CMS 70u
#define UI_LAYER_DEBUG 75u
#define UI_LAYER_TIP 85u

static float ui_rnd(float v) {
    if (v >= 0.0f)
        return (float)(int32_t)(v + 0.5f);
    return (float)(int32_t)(v - 0.5f);
}

static float ui_phys_x(const ui_ctx *ctx, float xv) {
    return ui_rnd(ctx->off_x + xv * ctx->scale);
}

static float ui_phys_y(const ui_ctx *ctx, float yv) {
    return ui_rnd(ctx->off_y + yv * ctx->scale);
}

static float ui_phys_w(const ui_ctx *ctx, float wv) {
    float w = ui_rnd(wv * ctx->scale);
    if (wv > 0.0f && w < 1.0f)
        w = 1.0f;
    return w;
}

static void ui_identity(float m[16]) {
    int i;
    for (i = 0; i < 16; i++)
        m[i] = 0.0f;
    m[0] = 1.0f;
    m[5] = 1.0f;
    m[10] = 1.0f;
    m[15] = 1.0f;
}

static void ui_push_cmd(ui_ctx *ctx, const rr_draw_cmd *cmd) {
    if (!ctx)
        return;
    if (ctx->cmd_count >= UI_MAX_CMDS) {
        ctx->dropped++;
        return;
    }
    ctx->cmds[ctx->cmd_count++] = *cmd;
}

void ui_d_quad(ui_ctx *ctx, float xv, float yv, float wv, float hv, uint32_t color,
               uint32_t layer) {
    rr_draw_cmd c;
    if (!ctx || wv <= 0.0f || hv <= 0.0f)
        return;
    memset(&c, 0, sizeof(c));
    c.struct_size = (uint32_t)sizeof(c);
    c.kind = (uint32_t)RR_CMD_QUAD;
    c.layer = layer;
    c.color = color;
    c.material = 0u;
    ui_identity(c.transform);
    c.rect[0] = ui_phys_x(ctx, xv);
    c.rect[1] = ui_phys_y(ctx, yv);
    c.rect[2] = ui_phys_w(ctx, wv);
    c.rect[3] = ui_phys_w(ctx, hv);
    c.uv[2] = 1.0f;
    c.uv[3] = 1.0f;
    ui_push_cmd(ctx, &c);
}

void ui_d_quad_uv(ui_ctx *ctx, float xv, float yv, float wv, float hv, mt_id_t mat, float u0,
                  float v0, float u1, float v1, uint32_t color, uint32_t layer) {
    rr_draw_cmd c;
    if (!ctx || wv <= 0.0f || hv <= 0.0f)
        return;
    memset(&c, 0, sizeof(c));
    c.struct_size = (uint32_t)sizeof(c);
    c.kind = (uint32_t)RR_CMD_QUAD;
    c.layer = layer;
    c.color = color;
    c.material = mat;
    ui_identity(c.transform);
    c.rect[0] = ui_phys_x(ctx, xv);
    c.rect[1] = ui_phys_y(ctx, yv);
    c.rect[2] = ui_phys_w(ctx, wv);
    c.rect[3] = ui_phys_w(ctx, hv);
    c.uv[0] = u0;
    c.uv[1] = v0;
    c.uv[2] = u1;
    c.uv[3] = v1;
    ui_push_cmd(ctx, &c);
}

void ui_d_hline(ui_ctx *ctx, float xv, float yv, float wv, float hv, uint32_t color,
                uint32_t layer) {
    ui_d_quad(ctx, xv, yv, wv, hv, color, layer);
}

void ui_d_vline(ui_ctx *ctx, float xv, float yv, float hv, float wv, uint32_t color,
                uint32_t layer) {
    ui_d_quad(ctx, xv, yv, wv, hv, color, layer);
}

void ui_d_outline(ui_ctx *ctx, float xv, float yv, float wv, float hv, float thick, uint32_t color,
                  uint32_t layer) {
    if (thick <= 0.0f)
        thick = 1.0f;
    ui_d_hline(ctx, xv, yv, wv, thick, color, layer);
    ui_d_hline(ctx, xv, yv + hv - thick, wv, thick, color, layer);
    ui_d_vline(ctx, xv, yv, hv, thick, color, layer);
    ui_d_vline(ctx, xv + wv - thick, yv, hv, thick, color, layer);
}

void ui_d_dotted_hline(ui_ctx *ctx, float xv, float yv, float wv, uint32_t color, uint32_t layer) {
    float x = xv;
    float end = xv + wv;
    while (x < end) {
        float seg = (x + 2.0f <= end) ? 2.0f : (end - x);
        ui_d_hline(ctx, x, yv, seg, 1.0f, color, layer);
        x += 8.0f;
    }
}

void ui_d_dotted_rect(ui_ctx *ctx, float xv, float yv, float wv, float hv, uint32_t color,
                      uint32_t layer) {
    float x = xv;
    float y = yv;
    while (x < xv + wv) {
        ui_d_hline(ctx, x, yv, 1.0f, 1.0f, color, layer);
        ui_d_hline(ctx, x, yv + hv - 1.0f, 1.0f, 1.0f, color, layer);
        x += 4.0f;
    }
    while (y < yv + hv) {
        ui_d_vline(ctx, xv, y, 1.0f, 1.0f, color, layer);
        ui_d_vline(ctx, xv + wv - 1.0f, y, 1.0f, 1.0f, color, layer);
        y += 4.0f;
    }
}

uint32_t ui_d_col_alpha(uint32_t c, uint8_t a) {
    return (c & 0x00FFFFFFu) | ((uint32_t)a << 24);
}

int ui_hit_hovered(const ui_ctx *ctx, uint32_t id) {
    return ctx && id != 0u && ctx->hover_id == id;
}

/* ------------------------------------------------------------------ text */

float ui_d_text_width_virtual(ui_ctx *ctx, const char *text, int small) {
    int strike;
    uint32_t w;
    if (!ctx || !text || text[0] == '\0')
        return 0.0f;
    strike = ui_strike_index(ctx->scale, small);
    w = ui_text_advance_phys(strike, text, strlen(text));
    return (float)w / ctx->scale;
}

static mt_id_t ui_strike_tex(const ui_ctx *ctx, int strike) {
    switch (strike) {
    case 0:
        return ctx->theme.font_atlas_xs;
    case 1:
        return ctx->theme.font_atlas_small;
    case 2:
        return ctx->theme.font_atlas_body;
    case 3:
        return ctx->theme.font_atlas_small_lg;
    case 4:
        return ctx->theme.font_atlas_lg;
    case 5:
        return ctx->theme.font_atlas_2x;
    case 6:
        return ctx->theme.font_atlas_small_2x;
    case 7:
        return ctx->theme.font_atlas_3x;
    case 8:
        return ctx->theme.font_atlas_small_3x;
    default:
        return ctx->theme.font_texture;
    }
}

static void ui_text_emit(ui_ctx *ctx, float xphys, float yphys, const char *text, size_t len,
                         int small, uint32_t color, uint32_t layer, int bold) {
    int strike;
    uint32_t w;
    uint32_t off;
    const ui_font_strike_data *st;
    rr_draw_cmd c;
    if (!ctx || !text || len == 0u)
        return;
    strike = ui_strike_index(ctx->scale, small);
    st = ui_font_strike(strike);
    w = ui_text_advance_phys(strike, text, len);
    if (w == 0u)
        w = 1u;
    if (ctx->text_used + len > UI_MAX_TEXT_BYTES) {
        ctx->dropped++;
        return;
    }
    off = ctx->text_used;
    memcpy(ctx->text + off, text, len);
    ctx->text_used += (uint32_t)len;
    memset(&c, 0, sizeof(c));
    c.struct_size = (uint32_t)sizeof(c);
    c.kind = (uint32_t)RR_CMD_TEXT;
    c.layer = layer;
    c.color = color;
    c.material = ui_strike_tex(ctx, strike);
    if (c.material == 0u)
        c.material = ctx->theme.font_texture;
    ui_identity(c.transform);
    c.rect[0] = xphys;
    c.rect[1] = yphys;
    c.rect[2] = (float)w;
    c.rect[3] = (float)st->line_height;
    c.text_offset = off;
    c.text_len = (uint32_t)len;
    ui_push_cmd(ctx, &c);
    if (bold) {
        c.rect[0] = xphys + (ctx->scale > 0.75f ? 1.0f : 0.0f);
        ui_push_cmd(ctx, &c);
    }
}

float ui_d_text(ui_ctx *ctx, float xv, float yv, const char *text, int small, uint32_t color,
                uint32_t layer, int bold) {
    size_t len;
    if (!ctx || !text || text[0] == '\0')
        return 0.0f;
    len = strlen(text);
    ui_text_emit(ctx, ui_phys_x(ctx, xv), ui_phys_y(ctx, yv), text, len, small, color, layer, bold);
    return (float)ui_text_advance_phys(ui_strike_index(ctx->scale, small), text, len) / ctx->scale;
}

float ui_d_text_align(ui_ctx *ctx, float xv, float yv, float wv, const char *text, int small,
                      uint32_t color, uint32_t layer, int bold, int align) {
    float tw = ui_d_text_width_virtual(ctx, text, small);
    float x = xv;
    if (align == 1)
        x = xv + (wv - tw) * 0.5f;
    else if (align == 2)
        x = xv + wv - tw;
    return ui_d_text(ctx, x, yv, text, small, color, layer, bold);
}

float ui_d_text_clip(ui_ctx *ctx, float xv, float yv, float maxwv, const char *text, int small,
                     uint32_t color, uint32_t layer, int bold, uint32_t underline_color,
                     uint8_t *out_truncated) {
    char tmp[512];
    int strike;
    uint8_t trunc = 0u;
    float wvirt;
    if (out_truncated)
        *out_truncated = 0u;
    if (!ctx || !text || text[0] == '\0')
        return 0.0f;
    strike = ui_strike_index(ctx->scale, small);
    ui_utf8_copy_trunc(strike, text, tmp, sizeof(tmp), maxwv * ctx->scale, &trunc);
    wvirt = ui_d_text(ctx, xv, yv, tmp, small, color, layer, bold);
    if (trunc) {
        float lh = small ? 18.0f : 22.0f;
        ui_d_dotted_hline(ctx, xv, yv + lh - 2.0f, wvirt,
                          underline_color ? underline_color : UI_COL_LINE2, layer + 1u);
    }
    if (out_truncated)
        *out_truncated = trunc;
    return wvirt;
}

/* Shared greedy wrap engine: produces one line per call into out (NUL-terminated), without
 * allocations.  ui_d_wrap_count/ui_text_wrap_lines and ui_d_text_wrap use the same engine, so
 * box heights and actual wrapped text always agree (T-085). */
static int ui_wrap_next_line(const ui_ctx *ctx, const char *text, float maxwv, int small,
                             size_t *io_pos, char *out, size_t cap, size_t *out_len) {
    int strike = ui_strike_index(ctx->scale, small);
    float max_phys = maxwv * ctx->scale;
    uint32_t spacing = (uint32_t)ui_font_strike(strike)->letter_spacing_px;
    uint32_t space_adv = 4u;
    size_t len = strlen(text);
    size_t pos = *io_pos;
    size_t lpos = 0u;
    uint32_t cur = 0u;
    int has = 0;
    int gi = ui_glyph_lookup(strike, 32u);
    if (gi >= 0)
        space_adv = (uint32_t)ui_font_strike(strike)->advance[gi];
    if (max_phys < 1.0f)
        max_phys = 1.0f;
    if (out && cap > 0u)
        out[0] = '\0';
    while (pos < len) {
        size_t ws, we;
        uint32_t ww;
        while (pos < len && text[pos] == ' ')
            pos++;
        if (pos >= len)
            break;
        ws = pos;
        while (pos < len && text[pos] != ' ')
            pos++;
        we = pos;
        ww = ui_text_advance_phys(strike, text + ws, we - ws);
        if ((float)ww > max_phys) {
            size_t gp = ws;
            if (has) {
                if (out && cap > 0u && lpos < cap)
                    out[lpos] = '\0';
                *io_pos = ws;
                *out_len = lpos;
                return 1;
            }
            while (gp < we) {
                size_t gstart = gp;
                uint32_t cp = ui_utf8_decode(text, we, &gp);
                int gidx = ui_glyph_lookup(strike, cp);
                uint32_t adv = gidx >= 0 ? (uint32_t)ui_font_strike(strike)->advance[gidx]
                                         : (uint32_t)(ui_font_strike(strike)->cell_w / 2);
                if (adv == 0u)
                    adv = 4u;
                if (has && (float)(cur + spacing + adv) > max_phys) {
                    if (out && cap > 0u && lpos < cap)
                        out[lpos] = '\0';
                    *io_pos = gstart;
                    *out_len = lpos;
                    return 1;
                }
                if (has)
                    cur += spacing;
                cur += adv;
                if (out && lpos + (gp - gstart) + 1u < cap) {
                    memcpy(out + lpos, text + gstart, gp - gstart);
                    lpos += gp - gstart;
                }
                has = 1;
            }
            continue;
        }
        if (has && (float)(cur + spacing + space_adv + spacing + ww) > max_phys) {
            if (out && cap > 0u && lpos < cap)
                out[lpos] = '\0';
            *io_pos = ws;
            *out_len = lpos;
            return 1;
        }
        if (has) {
            cur += spacing + space_adv + spacing;
            if (out && lpos + 1u < cap)
                out[lpos++] = ' ';
        }
        cur += ww;
        if (out && lpos + (we - ws) + 1u < cap) {
            memcpy(out + lpos, text + ws, we - ws);
            lpos += we - ws;
        }
        has = 1;
    }
    if (out && cap > 0u && lpos < cap)
        out[lpos] = '\0';
    *io_pos = pos;
    *out_len = lpos;
    return has;
}

int ui_text_wrap_lines(const ui_ctx *ctx, const char *text, float maxwv, int small) {
    char line[512];
    size_t pos = 0u;
    size_t l = 0u;
    int n = 0;
    if (!ctx || !text || text[0] == '\0')
        return 0;
    while (ui_wrap_next_line(ctx, text, maxwv, small, &pos, line, sizeof(line), &l)) {
        n++;
        if (pos == 0u)
            break;
    }
    return n;
}

int ui_d_wrap_count(ui_ctx *ctx, const char *text, float maxwv, int small) {
    return ui_text_wrap_lines(ctx, text, maxwv, small);
}

float ui_d_text_wrap(ui_ctx *ctx, float xv, float yv, float maxwv, const char *text, int small,
                     uint32_t color, uint32_t layer, int bold) {
    char line[512];
    size_t pos = 0u;
    size_t l = 0u;
    float y = yv;
    float lh = small ? 18.0f : 22.0f;
    if (!ctx || !text || text[0] == '\0')
        return 0.0f;
    while (ui_wrap_next_line(ctx, text, maxwv, small, &pos, line, sizeof(line), &l)) {
        if (l > 0u)
            ui_text_emit(ctx, ui_phys_x(ctx, xv), ui_phys_y(ctx, y), line, l, small, color, layer,
                         bold);
        y += lh;
        if (pos == 0u)
            break;
    }
    return y - yv;
}

float ui_d_text_clip_align(ui_ctx *ctx, float xv, float yv, float wv, float maxwv, const char *text,
                           int small, uint32_t color, uint32_t layer, int bold, int align,
                           uint32_t underline_color, uint8_t *out_truncated) {
    char tmp[512];
    int strike;
    uint8_t trunc = 0u;
    float tw;
    float x = xv;
    float maxw = maxwv;
    if (out_truncated)
        *out_truncated = 0u;
    if (!ctx || !text || text[0] == '\0')
        return 0.0f;
    if (maxw > wv)
        maxw = wv;
    if (maxw < 1.0f)
        maxw = 1.0f;
    strike = ui_strike_index(ctx->scale, small);
    ui_utf8_copy_trunc(strike, text, tmp, sizeof(tmp), maxw * ctx->scale, &trunc);
    tw = ui_d_text_width_virtual(ctx, tmp, small);
    if (align == 1)
        x = xv + (wv - tw) * 0.5f;
    else if (align == 2)
        x = xv + wv - tw;
    if (x < xv)
        x = xv;
    ui_d_text_clip(ctx, x, yv, maxw, tmp, small, color, layer, bold, underline_color, NULL);
    if (out_truncated)
        *out_truncated = trunc;
    return tw;
}

/* ------------------------------------------------------------------ widgets */

void ui_d_panel(ui_ctx *ctx, float xv, float yv, float wv, float hv) {
    if (!ctx)
        return;
    if (ctx->theme.panel_texture != 0u && wv > 8.0f && hv > 8.0f) {
        float inset = ctx->theme.panel_inset_px;
        float u0 = 0.0f, v0 = 0.0f, u1 = 0.25f, v1 = 1.0f;
        float du = (u1 - u0) * (inset / 32.0f);
        float dv = (v1 - v0) * (inset / 32.0f);
        float x0 = xv, x1 = xv + inset, x2 = xv + wv - inset, x3 = xv + wv;
        float y0 = yv, y1 = yv + inset, y2 = yv + hv - inset, y3 = yv + hv;
        if (inset > wv * 0.5f)
            inset = wv * 0.5f;
        if (inset > hv * 0.5f)
            inset = hv * 0.5f;
        x1 = xv + inset;
        x2 = xv + wv - inset;
        y1 = yv + inset;
        y2 = yv + hv - inset;
        /* corners */
        ui_d_quad_uv(ctx, x0, y0, x1 - x0, y1 - y0, ctx->theme.panel_texture, u0, v0, u0 + du,
                     v0 + dv, UI_COL_WHITE, UI_LAYER_PANEL);
        ui_d_quad_uv(ctx, x2, y0, x3 - x2, y1 - y0, ctx->theme.panel_texture, u1 - du, v0, u1,
                     v0 + dv, UI_COL_WHITE, UI_LAYER_PANEL);
        ui_d_quad_uv(ctx, x0, y2, x1 - x0, y3 - y2, ctx->theme.panel_texture, u0, v1 - dv, u0 + du,
                     v1, UI_COL_WHITE, UI_LAYER_PANEL);
        ui_d_quad_uv(ctx, x2, y2, x3 - x2, y3 - y2, ctx->theme.panel_texture, u1 - du, v1 - dv, u1,
                     v1, UI_COL_WHITE, UI_LAYER_PANEL);
        /* edges */
        ui_d_quad_uv(ctx, x1, y0, x2 - x1, y1 - y0, ctx->theme.panel_texture, u0 + du, v0, u1 - du,
                     v0 + dv, UI_COL_WHITE, UI_LAYER_PANEL);
        ui_d_quad_uv(ctx, x1, y2, x2 - x1, y3 - y2, ctx->theme.panel_texture, u0 + du, v1 - dv,
                     u1 - du, v1, UI_COL_WHITE, UI_LAYER_PANEL);
        ui_d_quad_uv(ctx, x0, y1, x1 - x0, y2 - y1, ctx->theme.panel_texture, u0, v0 + dv, u0 + du,
                     v1 - dv, UI_COL_WHITE, UI_LAYER_PANEL);
        ui_d_quad_uv(ctx, x2, y1, x3 - x2, y2 - y1, ctx->theme.panel_texture, u1 - du, v0 + dv, u1,
                     v1 - dv, UI_COL_WHITE, UI_LAYER_PANEL);
        ui_d_quad_uv(ctx, x1, y1, x2 - x1, y2 - y1, ctx->theme.panel_texture, u0 + du, v0 + dv,
                     u1 - du, v1 - dv, UI_COL_WHITE, UI_LAYER_PANEL);
        return;
    }
    ui_d_quad(ctx, xv, yv, wv, hv, UI_COL_PANEL, UI_LAYER_PANEL);
    ui_d_outline(ctx, xv, yv, wv, hv, 1.0f, UI_COL_LINE2, UI_LAYER_PANEL + 1u);
    if (wv > 8.0f && hv > 8.0f)
        ui_d_outline(ctx, xv + 3.0f, yv + 3.0f, wv - 6.0f, hv - 6.0f, 1.0f, UI_COL_LINE,
                     UI_LAYER_PANEL + 1u);
}

void ui_d_well(ui_ctx *ctx, float xv, float yv, float wv, float hv) {
    ui_d_quad(ctx, xv, yv, wv, hv, UI_COL_BG2, UI_LAYER_PANEL);
    ui_d_outline(ctx, xv, yv, wv, hv, 1.0f, UI_COL_LINE, UI_LAYER_PANEL + 1u);
}

void ui_d_header(ui_ctx *ctx, const ui_state *st, const char *title_key, const char *sub_key,
                 const char *right_text) {
    const char *title = ui_tr(ctx, title_key);
    float tw = ui_d_text(ctx, 64.0f, 44.0f, title, 0, UI_COL_HI, UI_LAYER_HEADER, 1);
    if (sub_key && sub_key[0]) {
        ui_d_text(ctx, 64.0f + tw + 14.0f, 48.0f, ui_tr(ctx, sub_key), 1, UI_COL_DIM,
                  UI_LAYER_HEADER, 0);
    }
    if (right_text && right_text[0]) {
        ui_d_text_align(ctx, 64.0f, 48.0f, 1152.0f, right_text, 1, UI_COL_DIM, UI_LAYER_HEADER, 0,
                        2);
    }
    (void)st;
    ui_d_hline(ctx, 64.0f, 75.0f, 1152.0f, 1.0f, UI_COL_LINE, UI_LAYER_HEADER);
}

static void ui_d_hintbar_impl(ui_ctx *ctx, const ui_state *st, const ui_frame_in *in,
                              const char *const *keys, const char *const *labels, int n,
                              int flight) {
    int i;
    float total = 0.0f;
    float gap = flight ? 16.0f : 26.0f;
    float x;
    float bx = flight ? 32.0f : 64.0f;
    float by = flight ? 674.0f : 640.0f;
    float bw = flight ? 1216.0f : 1152.0f;
    float bh = flight ? 30.0f : 44.0f;
    float key_y = flight ? (by + 5.0f) : 650.0f;
    float key_h = flight ? 20.0f : 24.0f;
    float text_y = flight ? (by + 6.0f) : 653.0f;
    uint32_t bar_col = flight ? ui_d_col_alpha(UI_COL_HINTBAR, 0x80) : UI_COL_HINTBAR;
    uint32_t key_bg = flight ? ui_d_col_alpha(UI_COL_BG2, 0x90) : UI_COL_BG2;
    uint32_t key_line = flight ? ui_d_col_alpha(UI_COL_LINE2, 0xb0) : UI_COL_LINE2;
    uint32_t key_fg = flight ? ui_d_col_alpha(UI_COL_OK, 0xd8) : UI_COL_OK;
    uint32_t lbl_fg = flight ? ui_d_col_alpha(UI_COL_HI, 0xc8) : UI_COL_HI;
    int draw = 0;
    if (!ctx || !st || !in || n <= 0)
        return;
    if (in->flags & UI_FRAME_DRAW_HINTS)
        draw = 1;
    else if ((st->flags & UI_STATE_FLAG_SHOW_HINTS) && !(in->flags & UI_FRAME_COMPACT) &&
             !(ctx->cfg.flags & UI_CFG_COMPACT))
        draw = 1;
    if (!draw)
        return;
    for (i = 0; i < n; i++) {
        float kw = ui_d_text_width_virtual(ctx, keys[i], 1) + (flight ? 10.0f : 12.0f);
        if (kw < (flight ? 20.0f : 24.0f))
            kw = flight ? 20.0f : 24.0f;
        total += kw + 6.0f + ui_d_text_width_virtual(ctx, ui_tr(ctx, labels[i]), 1);
        if (i + 1 < n)
            total += gap;
    }
    if (total > bw - 20.0f) {
        gap = flight ? 8.0f : 12.0f;
        total = 0.0f;
        for (i = 0; i < n; i++) {
            float kw = ui_d_text_width_virtual(ctx, keys[i], 1) + (flight ? 10.0f : 12.0f);
            if (kw < (flight ? 20.0f : 24.0f))
                kw = flight ? 20.0f : 24.0f;
            total += kw + 6.0f + ui_d_text_width_virtual(ctx, ui_tr(ctx, labels[i]), 1);
            if (i + 1 < n)
                total += gap;
        }
    }
    x = bx + (bw - total) * 0.5f;
    if (x < bx + 6.0f)
        x = bx + 6.0f;
    ui_d_quad(ctx, bx, by, bw, bh, bar_col, UI_LAYER_HINT);
    ui_d_outline(ctx, bx, by, bw, bh, 1.0f,
                 flight ? ui_d_col_alpha(UI_COL_LINE, 0x80) : UI_COL_LINE, UI_LAYER_HINT + 1u);
    for (i = 0; i < n; i++) {
        const char *k = keys[i];
        const char *lb = ui_tr(ctx, labels[i]);
        float kw = ui_d_text_width_virtual(ctx, k, 1) + (flight ? 10.0f : 12.0f);
        float lw = ui_d_text_width_virtual(ctx, lb, 1);
        if (kw < (flight ? 20.0f : 24.0f))
            kw = flight ? 20.0f : 24.0f;
        if (x + kw > bx + bw - 6.0f)
            break;
        if (k && k[0]) {
            ui_d_quad(ctx, x, key_y, kw, key_h, key_bg, UI_LAYER_HINT + 2u);
            ui_d_outline(ctx, x, key_y, kw, key_h, 1.0f, key_line, UI_LAYER_HINT + 3u);
            ui_d_text_clip_align(ctx, x, key_y + (flight ? 1.0f : 2.0f), kw, kw - 4.0f, k, 1,
                                 key_fg, UI_LAYER_HINT + 4u, 0, 1, 0u, NULL);
        }
        x += kw + 6.0f;
        if (x + lw > bx + bw - 6.0f)
            lw = bx + bw - 6.0f - x;
        if (lw > 0.0f)
            ui_d_text_clip(ctx, x, text_y, lw, lb, 1, lbl_fg, UI_LAYER_HINT + 4u, 0, 0u, NULL);
        x += lw + gap;
    }
}

void ui_d_hintbar(ui_ctx *ctx, const ui_state *st, const ui_frame_in *in, const char *const *keys,
                  const char *const *labels, int n) {
    ui_d_hintbar_impl(ctx, st, in, keys, labels, n, 0);
}

void ui_d_hintbar_flight(ui_ctx *ctx, const ui_state *st, const ui_frame_in *in,
                         const char *const *keys, const char *const *labels, int n) {
    ui_d_hintbar_impl(ctx, st, in, keys, labels, n, 1);
}

void ui_d_tag_layer(ui_ctx *ctx, float xv, float yv, const char *text, uint32_t color, int small,
                    int focused_bg, uint32_t layer) {
    float tw;
    float w;
    if (!ctx || !text)
        return;
    tw = ui_d_text_width_virtual(ctx, text, small);
    w = tw + 12.0f;
    if (focused_bg) {
        ui_d_quad(ctx, xv, yv, w, small ? 20.0f : 24.0f, color, layer);
        ui_d_text(ctx, xv + 6.0f, yv + (small ? 1.0f : 1.0f), text, small, UI_COL_BG, layer + 1u, 0);
    } else {
        ui_d_outline(ctx, xv, yv, w, small ? 20.0f : 24.0f, 1.0f, color, layer);
        ui_d_text(ctx, xv + 6.0f, yv + (small ? 1.0f : 1.0f), text, small, color, layer + 1u, 0);
    }
}

void ui_d_tag(ui_ctx *ctx, float xv, float yv, const char *text, uint32_t color, int small,
              int focused_bg) {
    ui_d_tag_layer(ctx, xv, yv, text, color, small, focused_bg, UI_LAYER_CONTENT);
}

float ui_d_button_layer(ui_ctx *ctx, float xv, float yv, float wv, float hv, const char *text,
                        int focused, int hovered, uint32_t layer) {
    if (focused) {
        ui_d_quad(ctx, xv, yv, wv, hv, UI_COL_AMBER, layer);
        ui_d_outline(ctx, xv, yv, wv, hv, 1.0f, hovered ? UI_COL_HI : UI_COL_AMBER, layer + 1u);
        ui_d_text_clip_align(ctx, xv + 6.0f, yv + (hv - 22.0f) * 0.5f, wv - 12.0f, wv - 12.0f, text,
                             0, UI_COL_BG, layer + 1u, 1, 1, UI_COL_BG, NULL);
    } else if (hovered) {
        ui_d_quad(ctx, xv, yv, wv, hv, UI_COL_PANEL2, layer);
        ui_d_outline(ctx, xv, yv, wv, hv, 1.0f, UI_COL_AMBER, layer + 1u);
        ui_d_text_clip_align(ctx, xv + 6.0f, yv + (hv - 22.0f) * 0.5f, wv - 12.0f, wv - 12.0f, text,
                             0, UI_COL_HI, layer + 1u, 0, 1, 0u, NULL);
    } else {
        ui_d_quad(ctx, xv, yv, wv, hv, UI_COL_BG2, layer);
        ui_d_outline(ctx, xv, yv, wv, hv, 1.0f, UI_COL_LINE2, layer + 1u);
        ui_d_text_clip_align(ctx, xv + 6.0f, yv + (hv - 22.0f) * 0.5f, wv - 12.0f, wv - 12.0f, text,
                             0, UI_COL_HI, layer + 1u, 0, 1, 0u, NULL);
    }
    return wv;
}

float ui_d_button(ui_ctx *ctx, float xv, float yv, float wv, float hv, const char *text,
                  int focused, int hovered) {
    return ui_d_button_layer(ctx, xv, yv, wv, hv, text, focused, hovered, UI_LAYER_CONTENT);
}

void ui_d_menu_row(ui_ctx *ctx, float xv, float yv, float wv, float hv, const char *text,
                   const char *hint, const char *index, int focused, int disabled,
                   uint32_t hit_id) {
    uint32_t fg = UI_COL_HI;
    uint32_t dim = UI_COL_DIM;
    uint32_t cur = UI_COL_OK;
    int hovered = ui_hit_hovered(ctx, hit_id);
    if (focused) {
        ui_d_quad(ctx, xv, yv, wv, hv, UI_COL_AMBER, UI_LAYER_CONTENT);
        fg = UI_COL_BG;
        dim = UI_COL_BG;
        cur = UI_COL_BG;
    } else if (hovered && !disabled) {
        ui_d_quad(ctx, xv, yv, wv, hv, UI_COL_PANEL2, UI_LAYER_CONTENT);
        ui_d_outline(ctx, xv, yv, wv, hv, 1.0f, UI_COL_LINE2, UI_LAYER_CONTENT + 1u);
        fg = UI_COL_HI;
        cur = UI_COL_AMBER;
    } else if (disabled) {
        fg = UI_COL_DIM;
        dim = UI_COL_DIM;
        cur = UI_COL_LINE2;
    }
    if (focused)
        ui_d_text(ctx, xv + 8.0f, yv + (hv - 22.0f) * 0.5f, "›", 0, cur, UI_LAYER_CONTENT + 1u, 0);
    if (index)
        ui_d_text(ctx, xv + 32.0f, yv + (hv - 22.0f) * 0.5f, index, 1, dim, UI_LAYER_CONTENT + 1u,
                  0);
    {
        float tx = xv + 72.0f;
        float hw = (hint && hint[0]) ? ui_d_text_width_virtual(ctx, hint, 1) : 0.0f;
        float maxw = wv - 72.0f - 24.0f - (hw > 0.0f ? hw + 14.0f : 0.0f);
        if (maxw < 30.0f)
            maxw = 30.0f;
        ui_d_text_clip(ctx, tx, yv + (hv - 22.0f) * 0.5f, maxw, text, 0, fg, UI_LAYER_CONTENT + 1u,
                       0, 0u, NULL);
    }
    if (hint && hint[0]) {
        float maxw = wv - 72.0f - 24.0f;
        if (maxw > 20.0f)
            ui_d_text_clip_align(ctx, xv, yv + (hv - 18.0f) * 0.5f, wv - 44.0f, maxw, hint, 1, dim,
                                 UI_LAYER_CONTENT + 1u, 0, 2, 0u, NULL);
    }
    if (!disabled) {
        ui_d_text_align(ctx, xv, yv + (hv - 18.0f) * 0.5f, wv - 8.0f, "→", (hv >= 32.0f) ? 0 : 1,
                        focused ? fg : (hovered ? UI_COL_AMBER : dim), UI_LAYER_CONTENT + 1u, 0, 2);
    }
}

void ui_d_kv(ui_ctx *ctx, float xv, float yv, float wv, const char *key, const char *value,
             uint32_t value_color, int small) {
    float y = yv + (small ? 4.0f : 2.0f);
    float kw = ui_d_text_width_virtual(ctx, key, small);
    float maxk = wv * 0.55f;
    if (maxk < 40.0f)
        maxk = 40.0f;
    ui_d_text_clip(ctx, xv, y, maxk, key, small, UI_COL_DIM, UI_LAYER_CONTENT, 0, 0u, NULL);
    {
        float vx = xv + (kw > maxk ? maxk : kw) + 8.0f;
        float maxv = xv + wv - vx;
        if (maxv < 20.0f)
            maxv = 20.0f;
        ui_d_text_clip_align(ctx, vx, y, maxv, maxv, value, small, value_color, UI_LAYER_CONTENT, 0,
                             2, 0u, NULL);
    }
    ui_d_dotted_hline(ctx, xv, yv + (small ? 25.0f : 29.0f), wv, UI_COL_LINE, UI_LAYER_CONTENT);
}

float ui_d_note_box(ui_ctx *ctx, float xv, float yv, float wv, const char *title,
                    const char *body) {
    int lines = ui_d_wrap_count(ctx, body, wv - 24.0f, 1);
    float h = 8.0f + (title && title[0] ? 18.0f + 4.0f : 0.0f) + (float)lines * 18.0f + 8.0f;
    if (lines == 0 && (!title || !title[0]))
        h = 16.0f;
    ui_d_well(ctx, xv, yv, wv, h);
    if (title && title[0]) {
        ui_d_text(ctx, xv + 12.0f, yv + 8.0f, title, 1, UI_COL_CYAN, UI_LAYER_CONTENT, 0);
    }
    if (body && body[0]) {
        ui_d_text_wrap(ctx, xv + 12.0f, yv + 8.0f + (title && title[0] ? 22.0f : 0.0f), wv - 24.0f,
                       body, 1, UI_COL_DIM, UI_LAYER_CONTENT, 0);
    }
    return h;
}

void ui_d_scrollbar(ui_ctx *ctx, float xv, float yv, float wv, float hv, uint16_t scroll,
                    uint16_t visible, uint16_t total, uint32_t id_base, uint8_t scroll_id) {
    float top, bottom, track_h, thumb_h, pos;
    float thumb_y = 0.0f;
    int hover_up, hover_down, hover_track;
    if (!ctx || total <= visible || hv < 40.0f || wv < 12.0f)
        return;
    hover_up = ui_hit_hovered(ctx, id_base + 0u);
    hover_down = ui_hit_hovered(ctx, id_base + 1u);
    hover_track = ui_hit_hovered(ctx, id_base + 2u) || ui_hit_hovered(ctx, id_base + 3u);
    ui_d_quad(ctx, xv, yv, wv, hv, UI_COL_BG2, UI_LAYER_CONTENT);
    ui_d_outline(ctx, xv, yv, wv, hv, 1.0f,
                 (hover_up || hover_down || hover_track) ? UI_COL_LINE2 : UI_COL_LINE,
                 UI_LAYER_CONTENT + 1u);
    ui_d_text_clip_align(ctx, xv, yv + 1.0f, wv, wv, "↑", 1, hover_up ? UI_COL_AMBER : UI_COL_DIM,
                         UI_LAYER_CONTENT + 1u, 0, 1, 0u, NULL);
    ui_d_text_clip_align(ctx, xv, yv + hv - 19.0f, wv, wv, "↓", 1,
                         hover_down ? UI_COL_AMBER : UI_COL_DIM, UI_LAYER_CONTENT + 1u, 0, 1, 0u,
                         NULL);
    top = yv + 16.0f;
    bottom = yv + hv - 16.0f;
    track_h = bottom - top;
    if (track_h < 8.0f)
        return;
    thumb_h = track_h * (float)visible / (float)total;
    if (thumb_h < 24.0f)
        thumb_h = 24.0f;
    if (thumb_h > track_h)
        thumb_h = track_h;
    {
        float max_scroll = (float)(total - visible);
        pos = (max_scroll > 0.0f) ? (float)scroll / max_scroll : 0.0f;
    }
    if (pos < 0.0f)
        pos = 0.0f;
    if (pos > 1.0f)
        pos = 1.0f;
    {
        float ty = top + (track_h - thumb_h) * pos;
        if (ty < top)
            ty = top;
        if (ty + thumb_h > bottom)
            ty = bottom - thumb_h;
        thumb_y = ty;
        ui_d_quad(ctx, xv + 3.0f, ty, wv - 6.0f, thumb_h, hover_track ? UI_COL_AMBER : UI_COL_OK,
                  UI_LAYER_CONTENT + 2u);
    }
    if (scroll_id < UI_SCROLL_COUNT) {
        ctx->sb_top[scroll_id] = top;
        ctx->sb_track_h[scroll_id] = track_h;
        ctx->sb_thumb_h[scroll_id] = thumb_h;
    }
    if (id_base != 0u) {
        ui_hit *h;
        h = ui_d_hit(ctx, id_base + 0u, UI_HIT_SCROLL, (uint16_t)scroll_id, -1, 0u, xv, yv, wv,
                     16.0f);
        (void)h;
        h = ui_d_hit(ctx, id_base + 1u, UI_HIT_SCROLL, (uint16_t)scroll_id, 1, 0u, xv,
                     yv + hv - 16.0f, wv, 16.0f);
        (void)h;
        h = ui_d_hit(ctx, id_base + 2u, UI_HIT_SCROLL, (uint16_t)scroll_id, 0, 0u, xv, top, wv,
                     track_h);
        (void)h;
        /* T-097 (8e): thumb is a separate hit so it can be grabbed and dragged. */
        h = ui_d_hit(ctx, id_base + 3u, UI_HIT_SCROLL, (uint16_t)scroll_id, 2, 0u, xv, thumb_y, wv,
                     thumb_h);
        (void)h;
    }
}

ui_hit *ui_d_hit(ui_ctx *ctx, uint32_t id, uint16_t kind, uint16_t row, int16_t aux,
                 uint16_t focus_row, float xv, float yv, float wv, float h) {
    ui_hit *hit;
    if (!ctx || ctx->hit_count >= UI_HIT_MAX)
        return NULL;
    hit = &ctx->hits[ctx->hit_count];
    memset(hit, 0, sizeof(*hit));
    hit->id = id ? id : (0x1000u + (uint32_t)ctx->hit_count + 1u);
    hit->kind = kind;
    hit->row = row;
    hit->aux = aux;
    hit->focus_row = focus_row;
    hit->x = xv;
    hit->y = yv;
    hit->w = wv;
    hit->h = h;
    ctx->hit_count++;
    return hit;
}

void ui_d_hit_tip(ui_hit *hit, const char *text) {
    size_t n;
    if (!hit || !text)
        return;
    n = strlen(text);
    if (n >= sizeof(hit->tip_text))
        n = sizeof(hit->tip_text) - 1u;
    memcpy(hit->tip_text, text, n);
    hit->tip_text[n] = '\0';
    hit->has_tip = 1u;
    hit->tip_id = hit->id;
}

void ui_d_hit_full(ui_hit *hit, const char *full_text, int ellipsis) {
    size_t n;
    if (!hit || !full_text)
        return;
    n = strlen(full_text);
    if (n >= sizeof(hit->full_text))
        n = sizeof(hit->full_text) - 1u;
    memcpy(hit->full_text, full_text, n);
    hit->full_text[n] = '\0';
    hit->ellipsis = ellipsis ? 1u : 0u;
}

float ui_d_tip_icon(ui_ctx *ctx, float xv, float yv, int small, uint32_t color, int hovered) {
    float sz = small ? 18.0f : 22.0f;
    uint32_t col = hovered ? UI_COL_AMBER : color;
    if (!ctx)
        return sz;
    ui_d_dotted_rect(ctx, xv, yv, sz, sz, col, UI_LAYER_CONTENT + 2u);
    ui_d_text_clip_align(ctx, xv, yv, sz, sz, "?", small, col, UI_LAYER_CONTENT + 3u, 0, 1, 0u,
                         NULL);
    return sz;
}

void ui_d_icon(ui_ctx *ctx, float xv, float yv, float size, int icon_index, uint32_t color,
               uint32_t layer) {
    int idx = icon_index;
    if (!ctx)
        return;
    if (ctx->theme.icon_texture != 0u && idx >= 0 && idx < 64) {
        int col = idx % 8;
        int row = idx / 8;
        float u0 = (float)col / 8.0f;
        float v0 = (float)row / 8.0f;
        float du = 1.0f / 8.0f;
        ui_d_quad_uv(ctx, xv, yv, size, size, ctx->theme.icon_texture, u0, v0, u0 + du, v0 + du,
                     color, layer);
    } else {
        const char *g = "*";
        if (idx == 18)
            g = "v";
        else if (idx == 17)
            g = ">";
        else if (idx == 2)
            g = "<";
        else if (idx == 3)
            g = ">";
        else if (idx == 4)
            g = "^";
        else if (idx == 5)
            g = "v";
        else if (idx == 0)
            g = "*";
        else if (idx == 1)
            g = "-";
        ui_d_text_align(ctx, xv, yv + (size - 18.0f) * 0.5f, size, g, 1, color, layer, 0, 1);
    }
}

/* ------------------------------------------------------------------ overlays */

void ui_d_modal(ui_ctx *ctx, const ui_state *st, const ui_frame_in *in) {
    const char *tk = NULL, *bk = NULL, *hk = NULL;
    const char *title;
    const char *body;
    const char *hint;
    int body_lines, hint_lines;
    float w = 560.0f, x, y, h, cy;
    if (!ctx || !st || st->modal == (uint8_t)UI_MODAL_NONE)
        return;
    if (st->modal == (uint8_t)UI_MODAL_ERROR_BANNER) {
        ui_d_quad(ctx, 64.0f, 596.0f, 1152.0f, 32.0f, UI_COL_BG2, UI_LAYER_MODAL);
        ui_d_outline(ctx, 64.0f, 596.0f, 1152.0f, 32.0f, 1.0f, UI_COL_ERR, UI_LAYER_MODAL + 1u);
        ui_d_tag_layer(ctx, 72.0f, 602.0f, "UE", UI_COL_ERR, 1, 0, UI_LAYER_MODAL + 2u);
        ui_d_text_clip(ctx, 120.0f, 602.0f, 300.0f, ui_tr(ctx, "modal.error_banner"), 1, UI_COL_ERR,
                       UI_LAYER_MODAL + 1u, 0, 0u, NULL);
        ui_d_text_clip(ctx, 430.0f, 602.0f, 220.0f, ui_tr(ctx, "err.level_missing"), 1, UI_COL_DIM,
                       UI_LAYER_MODAL + 1u, 0, 0u, NULL);
        ui_d_text_clip_align(ctx, 660.0f, 602.0f, 540.0f, 540.0f, ui_tr(ctx, "modal.banner_note"),
                             1, UI_COL_HI, UI_LAYER_MODAL + 1u, 0, 2, 0u, NULL);
        {
            ui_hit *hit =
                ui_d_hit(ctx, 0x5000u, UI_HIT_ACTION, 0u, 0, 0u, 64.0f, 596.0f, 1152.0f, 32.0f);
            (void)hit;
        }
        return;
    }
    ui_modal_content_info((ui_modal)st->modal, &tk, &bk, &hk);
    title = ui_tr(ctx, tk);
    body = ui_tr(ctx, bk);
    hint = ui_tr(ctx, hk);
    body_lines = ui_d_wrap_count(ctx, body, 500.0f, 0);
    hint_lines = ui_d_wrap_count(ctx, hint, 500.0f, 1);
    h = 8.0f + 22.0f + 6.0f + (float)body_lines * 22.0f + 6.0f + (float)hint_lines * 18.0f + 12.0f +
        42.0f + 16.0f;
    if (h < 160.0f)
        h = 160.0f;
    if (h > 648.0f)
        h = 648.0f;
    x = (1280.0f - w) * 0.5f;
    y = (720.0f - h) * 0.5f;
    if (y < 36.0f)
        y = 36.0f;
    if (y + h > 720.0f - 36.0f)
        y = 720.0f - 36.0f - h;
    ui_d_quad(ctx, 0.0f, 0.0f, 1280.0f, 720.0f, UI_COL_VEIL, UI_LAYER_VEIL);
    ui_d_quad(ctx, x, y, w, h, UI_COL_PANEL, UI_LAYER_MODAL);
    ui_d_outline(ctx, x, y, w, h, 1.0f, UI_COL_AMBER, UI_LAYER_MODAL + 1u);
    ui_d_outline(ctx, x + 3.0f, y + 3.0f, w - 6.0f, h - 6.0f, 1.0f, UI_COL_LINE,
                 UI_LAYER_MODAL + 1u);
    cy = y + 8.0f;
    ui_d_text_clip(ctx, x + 18.0f, cy, 524.0f, title, 0, UI_COL_AMBER, UI_LAYER_MODAL + 2u, 1, 0u,
                   NULL);
    cy += 22.0f + 6.0f;
    if (body_lines > 0) {
        float used =
            ui_d_text_wrap(ctx, x + 18.0f, cy, 500.0f, body, 0, UI_COL_HI, UI_LAYER_MODAL + 2u, 0);
        cy += used;
    }
    cy += 6.0f;
    if (hint_lines > 0) {
        float used =
            ui_d_text_wrap(ctx, x + 18.0f, cy, 500.0f, hint, 1, UI_COL_DIM, UI_LAYER_MODAL + 2u, 0);
        cy += used;
    }
    {
        float bw = (w - 36.0f - 12.0f) * 0.5f;
        float by = y + h - 16.0f - 42.0f;
        const char *ok_text = ui_tr(ctx, "modal.yes");
        if (by < cy + 8.0f)
            by = cy + 8.0f;
        if (by + 42.0f > y + h - 8.0f)
            by = y + h - 8.0f - 42.0f;
        if (st->modal == (uint8_t)UI_MODAL_CONFIRM_EXIT_FLIGHT)
            ok_text = ui_tr(ctx, "modal.yes_exit");
        else if (st->modal == (uint8_t)UI_MODAL_CONFIRM_RESTART)
            ok_text = ui_tr(ctx, "modal.restart_ok");
        else if (st->modal == (uint8_t)UI_MODAL_CONFIRM_DELETE_PRESET)
            ok_text = ui_tr(ctx, "modal.delete_ok");
        else if (st->modal == (uint8_t)UI_MODAL_CONFIRM_QUIT_APP)
            ok_text = ui_tr(ctx, "modal.quit_ok");
        ui_d_button_layer(ctx, x + 18.0f, by, bw, 42.0f, ui_tr(ctx, "modal.no"),
                          st->dialog_choice == 0u, ui_hit_hovered(ctx, 0x5100u),
                          UI_LAYER_MODAL + 2u);
        ui_d_button_layer(ctx, x + 18.0f + bw + 12.0f, by, bw, 42.0f, ok_text,
                          st->dialog_choice == 1u, ui_hit_hovered(ctx, 0x5101u),
                          UI_LAYER_MODAL + 2u);
        ui_d_hit(ctx, 0x5100u, UI_HIT_BUTTON, 0u, 0, 0u, x + 18.0f, by, bw, 42.0f);
        ui_d_hit(ctx, 0x5101u, UI_HIT_BUTTON, 1u, 1, 0u, x + 18.0f + bw + 12.0f, by, bw, 42.0f);
        (void)in;
    }
}

void ui_d_tooltip(ui_ctx *ctx, const ui_state *st) {
    const char *text;
    int lines;
    float w = 360.0f;
    float h, x, y;
    uint32_t tip_text_color = UI_COL_HI;
    if (!ctx || !st || !ctx->tip_visible || ctx->tip_text[0] == '\0')
        return;
    text = ctx->tip_text;
    lines = ui_d_wrap_count(ctx, text, w - 24.0f, 1);
    if (lines < 1)
        lines = 1;
    h = (float)lines * 18.0f + 20.0f;
    if (ctx->tip_reason == 0u && ctx->pointer_connected) {
        float dx = (float)ctx->tip_mouse_x - ctx->tip_start_mx;
        float dy = (float)ctx->tip_mouse_y - ctx->tip_start_my;
        x = ctx->tip_base_x + dx;
        y = ctx->tip_base_y + dy;
    } else {
        x = ctx->tip_base_x;
        y = ctx->tip_base_y;
        if (y + h > 720.0f - 36.0f)
            y = ctx->tip_base_y - ctx->tip_anchor_h - 6.0f - h;
    }
    if (x + w > 1280.0f - 64.0f)
        x = 1280.0f - 64.0f - w;
    if (x < 64.0f)
        x = 64.0f;
    if (y + h > 720.0f - 36.0f)
        y = 720.0f - 36.0f - h;
    if (y < 36.0f)
        y = 36.0f;
    ui_d_quad(ctx, x, y, w, h, UI_COL_PANEL, UI_LAYER_TIP);
    ui_d_outline(ctx, x, y, w, h, 1.0f, UI_COL_LINE2, UI_LAYER_TIP + 1u);
    ui_d_outline(ctx, x + 3.0f, y + 3.0f, w - 6.0f, h - 6.0f, 1.0f, UI_COL_LINE, UI_LAYER_TIP + 1u);
    ui_d_text_wrap(ctx, x + 12.0f, y + 10.0f, w - 24.0f, text, 1, tip_text_color, UI_LAYER_TIP + 2u,
                   0);
}

void ui_d_cms_banner(ui_ctx *ctx, const ui_state *st) {
    uint32_t a;
    if (!ctx || !st)
        return;
    a = st->cms_hint_alpha;
    if (!st->cms_active && a == 0u)
        return;
    if (a > 255u)
        a = 255u;
    ui_d_quad(ctx, 460.0f, 82.0f, 360.0f, 30.0f, ui_d_col_alpha(UI_COL_BG2, (uint8_t)a),
              UI_LAYER_CMS);
    ui_d_outline(ctx, 460.0f, 82.0f, 360.0f, 30.0f, 1.0f, ui_d_col_alpha(UI_COL_AMBER, (uint8_t)a),
                 UI_LAYER_CMS + 1u);
    ui_d_text_align(ctx, 460.0f, 87.0f, 360.0f, ui_tr(ctx, "osd.sticks_fc"), 1,
                    ui_d_col_alpha(UI_COL_AMBER, (uint8_t)a), UI_LAYER_CMS + 1u, 0, 1);
}

void ui_d_debug(ui_ctx *ctx, const ui_state *st, const ui_frame_in *in) {
    char b1[64], b2[64], b3[64];
    if (!ctx || !st || !in)
        return;
    if (!(in->flags & UI_FRAME_DEBUG_STATS) && !ctx->debug_overlay)
        return;
    ui_d_quad(ctx, 880.0f, 84.0f, 336.0f, 104.0f, UI_COL_BG2, UI_LAYER_DEBUG);
    ui_d_outline(ctx, 880.0f, 84.0f, 336.0f, 104.0f, 1.0f, UI_COL_LINE2, UI_LAYER_DEBUG + 1u);
    (void)ui_fmt_int(b1, sizeof(b1), (int32_t)in->perf_fps);
    ui_d_text(ctx, 892.0f, 92.0f, "FPS", 1, UI_COL_DIM, UI_LAYER_DEBUG + 1u, 0);
    ui_d_text(ctx, 960.0f, 92.0f, b1, 1, UI_COL_HI, UI_LAYER_DEBUG + 1u, 0);
    (void)ui_fmt_int(b2, sizeof(b2), (int32_t)in->perf_cpu_us);
    ui_d_text(ctx, 892.0f, 114.0f, "CPU us", 1, UI_COL_DIM, UI_LAYER_DEBUG + 1u, 0);
    ui_d_text(ctx, 960.0f, 114.0f, b2, 1, UI_COL_HI, UI_LAYER_DEBUG + 1u, 0);
    (void)ui_fmt_int(b3, sizeof(b3), (int32_t)ctx->cmd_count);
    ui_d_text(ctx, 892.0f, 136.0f, "CMDS", 1, UI_COL_DIM, UI_LAYER_DEBUG + 1u, 0);
    ui_d_text(ctx, 960.0f, 136.0f, b3, 1, UI_COL_HI, UI_LAYER_DEBUG + 1u, 0);
    (void)ui_fmt_int(b3, sizeof(b3), (int32_t)in->perf_overflow_cmds);
    ui_d_text(ctx, 892.0f, 158.0f, "OVF", 1, UI_COL_DIM, UI_LAYER_DEBUG + 1u, 0);
    ui_d_text(ctx, 960.0f, 158.0f, b3, 1, UI_COL_HI, UI_LAYER_DEBUG + 1u, 0);
}

void ui_d_boot(ui_ctx *ctx, const ui_state *st, const ui_frame_in *in) {
    static const char *keys[1] = {"F3"};
    static const char *labels[1] = {"hint.stats"};
    static const char *const stage_keys[UI_LOAD_STAGE_COUNT] = {
        "boot.stage.read",    "boot.stage.parse",  "boot.stage.upload", "boot.stage.preset",
        "boot.stage.physics", "boot.stage.rebind", "boot.stage.ready"};
    uint8_t pct = (ctx->load_percent <= 100u) ? ctx->load_percent : 100u;
    uint8_t stage = (ctx->load_stage < UI_LOAD_STAGE_COUNT) ? ctx->load_stage : UI_LOAD_STAGE_READY;
    float fill_w = 512.0f * ((float)pct / 100.0f);
    char pct_str[16];
    char line[192];
    (void)in;
    ui_d_quad(ctx, 0.0f, 0.0f, 1280.0f, 720.0f, UI_COL_BG, UI_LAYER_BG);
    ui_d_hline(ctx, 0.0f, 0.0f, 1280.0f, 2.0f, UI_COL_LINE2, UI_LAYER_BG + 1u);
    ui_d_panel(ctx, 360.0f, 180.0f, 560.0f, 360.0f);
    ui_d_text(ctx, 384.0f, 196.0f, ui_tr(ctx, "boot.title"), 1, UI_COL_OK, UI_LAYER_CONTENT, 0);
    ui_d_text(ctx, 384.0f, 236.0f, ui_tr(ctx, "app.title"), 0, UI_COL_AMBER, UI_LAYER_CONTENT, 1);
    ui_d_text(ctx, 384.0f, 266.0f, ui_tr(ctx, ui_preset_name_key(st->drone_preset_id)), 1,
              UI_COL_HI, UI_LAYER_CONTENT, 0);
    ui_d_well(ctx, 384.0f, 310.0f, 512.0f, 18.0f);
    if (fill_w > 0.0f)
        ui_d_quad(ctx, 386.0f, 312.0f, fill_w, 14.0f, UI_COL_AMBER, UI_LAYER_CONTENT + 1u);
    (void)ui_fmt_int(pct_str, sizeof(pct_str), (int32_t)pct);
    (void)snprintf(line, sizeof(line), ui_tr(ctx, "boot.progress_fmt"),
                   ui_tr(ctx, stage_keys[stage]), pct_str);
    ui_d_text(ctx, 384.0f, 340.0f, line, 1, UI_COL_HI, UI_LAYER_CONTENT, 0);
    ui_d_text_align(ctx, 384.0f, 340.0f, 512.0f, ui_tr(ctx, "boot.cancel"), 1, UI_COL_DIM,
                    UI_LAYER_CONTENT, 0, 2);
    ui_d_text_wrap(ctx, 384.0f, 380.0f, 512.0f, ui_tr(ctx, "boot.note"), 1, UI_COL_DIM,
                   UI_LAYER_CONTENT, 0);
    ui_d_hintbar(ctx, st, in, keys, labels, 1);
}
