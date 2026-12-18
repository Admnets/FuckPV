/* ui_render.c — ui_build/ui_emit/ui_render_frame, stats, mapping, facade. */
#include "ui_internal.h"
#include "ui_draw_priv.h"

#include <string.h>

static uint64_t ui_hash_build(ui_ctx *ctx) {
    ui_xxh_state h;
    uint32_t i;
    ui_xxh_init(&h, 0u);
    for (i = 0u; i < ctx->cmd_count; i++) {
        const rr_draw_cmd *c = &ctx->cmds[i];
        int k;
        ui_hash_u32(&h, c->kind);
        ui_hash_u32(&h, c->material);
        ui_hash_u32(&h, c->layer);
        ui_hash_u32(&h, c->color);
        for (k = 0; k < 4; k++)
            ui_hash_f32(&h, c->rect[k]);
        for (k = 0; k < 4; k++)
            ui_hash_f32(&h, c->uv[k]);
        ui_hash_u32(&h, c->text_len);
        if (c->text_len > 0u && c->text_offset + c->text_len <= ctx->text_used) {
            ui_xxh_update(&h, ctx->text + c->text_offset, c->text_len);
        }
    }
    return ui_xxh_digest(&h);
}

static void ui_stats_refresh(ui_ctx *ctx, uint32_t screen) {
    ui_build_stats *s = &ctx->stats;
    uint32_t i;
    memset(s, 0, sizeof(*s));
    s->struct_size = (uint32_t)sizeof(*s);
    s->cmds = ctx->cmd_count;
    s->text_bytes = ctx->text_used;
    s->dropped = ctx->dropped;
    s->screen = screen;
    for (i = 0u; i < ctx->cmd_count; i++) {
        const rr_draw_cmd *c = &ctx->cmds[i];
        if (c->kind == (uint32_t)RR_CMD_QUAD)
            s->quads++;
        else if (c->kind == (uint32_t)RR_CMD_TEXT)
            s->texts++;
        else if (c->kind == (uint32_t)RR_CMD_LINE)
            s->lines++;
    }
    s->hash = ui_hash_build(ctx);
}

static void ui_update_coords(ui_ctx *ctx, int32_t w, int32_t h) {
    if (w <= 0)
        w = (int32_t)ctx->cfg.width;
    if (h <= 0)
        h = (int32_t)ctx->cfg.height;
    if (w <= 0)
        w = 1280;
    if (h <= 0)
        h = 720;
    ctx->frame_w = w;
    ctx->frame_h = h;
    ctx->scale = (float)w / 1280.0f;
    if ((float)h / 720.0f < ctx->scale)
        ctx->scale = (float)h / 720.0f;
    if (ctx->scale < 0.5f)
        ctx->scale = 0.5f;
    ctx->off_x = ((float)w - 1280.0f * ctx->scale) * 0.5f;
    ctx->off_y = ((float)h - 720.0f * ctx->scale) * 0.5f;
}

ui_result ui_build(ui_ctx *ctx, const ui_state *st, const ui_frame_in *in) {
    ui_result vres;
    if (!ctx || !st || !in)
        return UI_ERR_INVALID;
    if (in->struct_size != (uint32_t)sizeof(ui_frame_in))
        return UI_ERR_INVALID;
    vres = ui_state_validate(st, NULL, 0u);
    if (vres != UI_OK) {
        ui_set_error(ctx, "ui_state invalid");
        return UI_ERR_INVALID;
    }
    ctx->now_tick = in->tick;
    ui_update_coords(ctx, in->width, in->height);
    ctx->cmd_count = 0u;
    ctx->text_used = 0u;
    ctx->dropped = 0u;
    ctx->hit_count = 0u;
    ctx->built = 0u;
    memset(&ctx->stats, 0, sizeof(ctx->stats));
    ctx->stats.struct_size = (uint32_t)sizeof(ctx->stats);
    ui_draw_frame(ctx, st, in);
    ui_stats_refresh(ctx, (uint32_t)st->screen);
    ctx->built = 1u;
    if (ctx->dropped > 0u) {
        ui_emit_event(ctx, UI_EVT_OVERFLOW, ctx->dropped, 0u, in->tick);
        if (ctx->cfg.flags & UI_CFG_STRICT_CMDS)
            return UI_ERR_OVERFLOW;
    }
    return UI_OK;
}

ui_result ui_emit(ui_ctx *ctx, struct rr_draw_list *dl) {
    uint32_t i;
    uint32_t prev_src = 0xFFFFFFFFu;
    uint32_t prev_len = 0u;
    uint32_t prev_dst = 0u;
    if (!ctx || !dl)
        return UI_ERR_INVALID;
    if (!ctx->built)
        return UI_ERR_STATE;
    for (i = 0u; i < ctx->cmd_count; i++) {
        rr_draw_cmd c = ctx->cmds[i];
        mt_status rst;
        if (c.text_len > 0u) {
            uint32_t off;
            if (c.text_offset == prev_src && c.text_len == prev_len) {
                off = prev_dst;
            } else {
                off = rr_draw_list_text(dl, ctx->text + c.text_offset, c.text_len);
                prev_src = c.text_offset;
                prev_len = c.text_len;
                prev_dst = off;
            }
            c.text_offset = off;
        }
        rst = rr_draw_list_push(dl, &c);
        if ((int)rst != (int)RR_OK) {
            if (rst == (mt_status)RR_ERR_BUDGET) {
                ui_set_error(ctx, "draw list overflow");
                return UI_ERR_OVERFLOW;
            }
            ui_set_error(ctx, "draw list push rejected");
            return UI_ERR_STATE;
        }
    }
    return UI_OK;
}

ui_result ui_render_frame(ui_ctx *ctx, const ui_state *st, const ui_frame_in *in,
                          struct rr_draw_list *dl) {
    ui_result r;
    if (!ctx || !st || !in || !dl)
        return UI_ERR_INVALID;
    r = ui_build(ctx, st, in);
    if (r != UI_OK)
        return r;
    return ui_emit(ctx, dl);
}

void ui_build_stats_get(const ui_ctx *ctx, ui_build_stats *out) {
    if (!out)
        return;
    if (!ctx) {
        memset(out, 0, sizeof(*out));
        out->struct_size = (uint32_t)sizeof(*out);
        return;
    }
    *out = ctx->stats;
    out->struct_size = (uint32_t)sizeof(*out);
}

void ui_map_to_virtual(const ui_ctx *ctx, int32_t win_x, int32_t win_y, float *vx, float *vy) {
    float s;
    if (!ctx) {
        if (vx)
            *vx = 0.0f;
        if (vy)
            *vy = 0.0f;
        return;
    }
    s = ctx->scale > 0.0f ? ctx->scale : 1.0f;
    if (vx)
        *vx = ((float)win_x - ctx->off_x) / s;
    if (vy)
        *vy = ((float)win_y - ctx->off_y) / s;
}

float ui_ui_scale(const ui_ctx *ctx) {
    if (!ctx)
        return 1.0f;
    return ctx->scale;
}

/* ------------------------------------------------------------------ test hooks */

ui_result ui_test_pressure(ui_ctx *ctx, uint32_t extra_cmds) {
    uint32_t i;
    uint32_t before_drop;
    if (!ctx)
        return UI_ERR_INVALID;
    before_drop = ctx->dropped;
    for (i = 0u; i < extra_cmds; i++) {
        if (ctx->cmd_count >= UI_MAX_CMDS) {
            ctx->dropped++;
            continue;
        }
        ui_d_quad(ctx, 0.0f, 0.0f, 1.0f, 1.0f, UI_COL_HI, 0u);
    }
    ui_stats_refresh(ctx, ctx->stats.screen);
    if (ctx->dropped > before_drop) {
        ui_emit_event(ctx, UI_EVT_OVERFLOW, ctx->dropped - before_drop, 0u, ctx->now_tick);
        if (ctx->cfg.flags & UI_CFG_STRICT_CMDS)
            return UI_ERR_OVERFLOW;
    }
    return UI_OK;
}

uint32_t ui_test_pending_cmds(const ui_ctx *ctx) {
    return ctx ? ctx->cmd_count : 0u;
}

/* ------------------------------------------------------------------ facade */

static ui_ctx *g_facade_ctx = NULL;

int ui_init(const ui_config *cfg) {
    ui_config def;
    const ui_config *use = cfg;
    if (g_facade_ctx)
        return (int)UI_ERR_STATE;
    if (!cfg) {
        (void)ui_config_defaults(&def);
        use = &def;
    }
    g_facade_ctx = ui_create(use, NULL);
    if (!g_facade_ctx)
        return (int)UI_ERR_NOMEM;
    g_facade_ctx->facade_tick = 0u;
    g_facade_ctx->facade_cms = 0u;
    g_facade_ctx->facade_focus = 1u;
    return (int)UI_OK;
}

void ui_shutdown(void) {
    if (g_facade_ctx) {
        ui_destroy(g_facade_ctx);
        g_facade_ctx = NULL;
    }
}

void ui_facade_tick(mt_tick_t tick, uint8_t cms_active, uint8_t window_focus) {
    if (!g_facade_ctx)
        return;
    g_facade_ctx->facade_tick = tick;
    g_facade_ctx->now_tick = tick;
    g_facade_ctx->facade_cms = cms_active ? 1u : 0u;
    g_facade_ctx->facade_focus = window_focus ? 1u : 0u;
}

void ui_input(const mt_input_sample *s, ui_state *st) {
    ui_input_frame f;
    if (!g_facade_ctx || !st)
        return;
    memset(&f, 0, sizeof(f));
    f.struct_size = (uint32_t)sizeof(f);
    f.tick = g_facade_ctx->facade_tick;
    f.hid = s;
    f.pointer.connected = 0u;
    f.cms_active = g_facade_ctx->facade_cms;
    f.pad_connected = (s && s->connected) ? 1u : 0u;
    f.window_focus = g_facade_ctx->facade_focus;
    (void)ui_update(g_facade_ctx, st, &f);
}

void ui_render(const ui_state *st, const cp_state *drone, const fc_osd_frame *osd) {
    ui_frame_in f;
    rr_draw_list *dl;
    ui_result r;
    if (!g_facade_ctx || !st)
        return;
    memset(&f, 0, sizeof(f));
    f.struct_size = (uint32_t)sizeof(f);
    f.tick = g_facade_ctx->facade_tick;
    f.drone = drone;
    f.osd = osd;
    f.cms_active = g_facade_ctx->facade_cms;
    f.flags = UI_FRAME_DRAW_HINTS | (osd ? UI_FRAME_OSD_VISIBLE : 0u);
    r = ui_build(g_facade_ctx, st, &f);
    if (r != UI_OK)
        return;
    dl = rr_draw_list_begin(RR_PASS_UI);
    if (!dl) {
        ui_set_error(g_facade_ctx, "draw list busy");
        return;
    }
    (void)ui_emit(g_facade_ctx, dl);
    rr_draw_list_end(dl);
}

ui_ctx *ui_facade_ctx(void) {
    return g_facade_ctx;
}
