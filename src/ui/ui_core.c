/* ui_core.c — context lifecycle, state/settings/config/theme, events, hashing. */
#include "ui_internal.h"

#include <stdlib.h>
#include <string.h>

/* ------------------------------------------------------------------ errors */

const char *ui_error_string(ui_result r) {
    switch (r) {
    case UI_OK:
        return "ok";
    case UI_ERR_INVALID:
        return "invalid argument";
    case UI_ERR_NOMEM:
        return "out of memory";
    case UI_ERR_STATE:
        return "invalid state";
    case UI_ERR_OVERFLOW:
        return "overflow";
    case UI_ERR_ASSET:
        return "missing asset";
    case UI_ERR_CONFIG:
        return "configuration error";
    case UI_ERR_BUSY:
        return "draw list busy";
    default:
        return "unknown error";
    }
}

const char *ui_last_error(const struct ui_ctx *ctx) {
    if (!ctx)
        return "";
    return ctx->last_error;
}

void ui_set_error(struct ui_ctx *ctx, const char *msg) {
    size_t n;
    if (!ctx)
        return;
    if (!msg) {
        ctx->last_error[0] = '\0';
        return;
    }
    n = strlen(msg);
    if (n >= sizeof(ctx->last_error))
        n = sizeof(ctx->last_error) - 1u;
    memcpy(ctx->last_error, msg, n);
    ctx->last_error[n] = '\0';
}

/* ------------------------------------------------------------------ screens */

static const ui_screen_info g_screen_info[UI_SCREEN_COUNT] = {
    {UI_SCREEN_MAIN, "main", 0u, 0u, 1u, 1u},
    {UI_SCREEN_LEVELS, "levels", 0u, 0u, 1u, 1u},
    {UI_SCREEN_GARAGE, "garage", 0u, 0u, 1u, 1u},
    {UI_SCREEN_FLIGHT, "flight", 0u, 1u, 0u, 0u},
    {UI_SCREEN_PAUSE, "pause", 0u, 1u, 1u, 1u},
    {UI_SCREEN_OSD_MENU, "osd_menu", 0u, 1u, 1u, 0u},
    {UI_SCREEN_RESULTS, "results", 0u, 0u, 1u, 1u},
    {UI_SCREEN_RECORDS, "records", 0u, 0u, 1u, 1u},
    {UI_SCREEN_SETTINGS, "settings", 0u, 0u, 1u, 1u},
    {UI_SCREEN_CALIBRATION, "calibration", 0u, 0u, 1u, 0u},
    {UI_SCREEN_BINDINGS, "bindings", 0u, 0u, 1u, 0u}};

const ui_screen_info *ui_screen_info_get(ui_screen s) {
    if ((int)s < 0 || (int)s >= (int)UI_SCREEN_COUNT)
        return NULL;
    return &g_screen_info[(int)s];
}

const char *ui_screen_id(ui_screen s) {
    const ui_screen_info *info = ui_screen_info_get(s);
    return info ? info->id : "unknown";
}

/* ------------------------------------------------------------------ events */

void ui_emit_event(ui_ctx *ctx, ui_event_type type, uint32_t a, uint32_t b, mt_tick_t tick) {
    ui_event *ev;
    uint32_t idx;
    if (!ctx)
        return;
    if (ctx->ev_count >= UI_MAX_EVENTS) {
        ctx->ev_head = (ctx->ev_head + 1u) % UI_MAX_EVENTS;
        ctx->ev_count = UI_MAX_EVENTS - 1u;
    }
    idx = (ctx->ev_head + ctx->ev_count) % UI_MAX_EVENTS;
    ev = &ctx->events[idx];
    ev->type = type;
    ev->a = a;
    ev->b = b;
    ev->tick = tick ? tick : ctx->now_tick;
    ctx->ev_count++;
}

uint32_t ui_poll_events(struct ui_ctx *ctx, ui_event *out, uint32_t cap) {
    uint32_t n = 0u;
    if (!ctx || !out || cap == 0u)
        return 0u;
    while (n < cap && ctx->ev_count > 0u) {
        out[n++] = ctx->events[ctx->ev_head];
        ctx->ev_head = (ctx->ev_head + 1u) % UI_MAX_EVENTS;
        ctx->ev_count--;
    }
    return n;
}

void ui_request(ui_ctx *ctx, ui_state *st, uint32_t bit, mt_tick_t tick) {
    if (!ctx || !st || bit == 0u)
        return;
    st->pending_request |= bit;
    ui_emit_event(ctx, UI_EVT_REQUEST, bit, 0u, tick);
}

void ui_request_noevent(ui_state *st, uint32_t bit) {
    if (st)
        st->pending_request |= bit;
}

/* ------------------------------------------------------------------ config */

ui_result ui_config_defaults(ui_config *out) {
    if (!out)
        return UI_ERR_INVALID;
    memset(out, 0, sizeof(*out));
    out->struct_size = (uint32_t)sizeof(*out);
    out->width = 1280u;
    out->height = 720u;
    out->lang = UI_LANG_RU;
    out->hud_scale_pct = 100u;
    out->safe_area_pct = 5u;
    out->flags = 0u;
    out->initial_screen = UI_SCREEN_MAIN;
    out->osd_alpha_permille = 800u;
    out->alloc = NULL;
    return UI_OK;
}

static void ui_cfg_err(char *err, size_t cap, const char *msg) {
    size_t n;
    if (!err || cap == 0u)
        return;
    n = strlen(msg);
    if (n >= cap)
        n = cap - 1u;
    memcpy(err, msg, n);
    err[n] = '\0';
}

ui_result ui_config_validate(const ui_config *cfg, char *err, size_t err_cap) {
    if (err && err_cap)
        err[0] = '\0';
    if (!cfg) {
        ui_cfg_err(err, err_cap, "ui_config is NULL");
        return UI_ERR_INVALID;
    }
    if (cfg->struct_size != (uint32_t)sizeof(ui_config)) {
        ui_cfg_err(err, err_cap, "ui_config.struct_size mismatch");
        return UI_ERR_INVALID;
    }
    if ((cfg->width != 0u && cfg->width < 320u) || (cfg->height != 0u && cfg->height < 180u) ||
        cfg->width > 8192u || cfg->height > 8192u) {
        ui_cfg_err(err, err_cap, "ui_config width/height out of range");
        return UI_ERR_CONFIG;
    }
    if ((int)cfg->lang < 0 || (int)cfg->lang >= (int)UI_LANG_COUNT) {
        ui_cfg_err(err, err_cap, "ui_config.lang unknown");
        return UI_ERR_INVALID;
    }
    if (cfg->hud_scale_pct != 0u && cfg->hud_scale_pct != 75u && cfg->hud_scale_pct != 100u &&
        cfg->hud_scale_pct != 125u) {
        ui_cfg_err(err, err_cap, "ui_config.hud_scale_pct must be 75/100/125");
        return UI_ERR_CONFIG;
    }
    if (cfg->safe_area_pct > 12u) {
        ui_cfg_err(err, err_cap, "ui_config.safe_area_pct > 12");
        return UI_ERR_CONFIG;
    }
    if (cfg->flags & ~(UI_CFG_NO_SAVE | UI_CFG_COMPACT | UI_CFG_STRICT_CMDS | UI_CFG_SHOW_FPS |
                       UI_CFG_NO_ANIM)) {
        ui_cfg_err(err, err_cap, "ui_config.flags unknown bits");
        return UI_ERR_CONFIG;
    }
    if ((int)cfg->initial_screen < 0 || (int)cfg->initial_screen >= (int)UI_SCREEN_COUNT) {
        ui_cfg_err(err, err_cap, "ui_config.initial_screen unknown");
        return UI_ERR_INVALID;
    }
    if (cfg->osd_alpha_permille > 1000u) {
        ui_cfg_err(err, err_cap, "ui_config.osd_alpha_permille > 1000");
        return UI_ERR_CONFIG;
    }
    if (cfg->alloc && (!cfg->alloc->alloc || !cfg->alloc->free)) {
        ui_cfg_err(err, err_cap, "ui_config.alloc callbacks incomplete");
        return UI_ERR_CONFIG;
    }
    return UI_OK;
}

/* ------------------------------------------------------------------ theme */

ui_result ui_theme_defaults(ui_theme *out) {
    if (!out)
        return UI_ERR_INVALID;
    memset(out, 0, sizeof(*out));
    out->struct_size = (uint32_t)sizeof(*out);
    out->panel_inset_px = 8.0f;
    out->font_size_px = 16;
    out->line_height_px = 22;
    out->icon_size_px = 16;
    out->small_font_px = 12;
    return UI_OK;
}

/* ------------------------------------------------------------------ alloc */

static void *ui_libc_alloc(void *ctx, size_t size, size_t align) {
    (void)ctx;
    (void)align;
    return malloc(size);
}

static void ui_libc_free(void *ctx, void *ptr) {
    (void)ctx;
    free(ptr);
}

/* ------------------------------------------------------------------ state */

uint16_t ui_focus_count_for(ui_screen s, uint8_t tab) {
    switch (s) {
    case UI_SCREEN_MAIN:
        return 3u;
    case UI_SCREEN_LEVELS:
        return 2u;
    case UI_SCREEN_GARAGE:
        return 3u;
    case UI_SCREEN_FLIGHT:
        return 0u;
    case UI_SCREEN_PAUSE:
        return 4u;
    case UI_SCREEN_OSD_MENU:
        return 0u;
    case UI_SCREEN_RESULTS:
        return 3u;
    case UI_SCREEN_RECORDS:
        return 2u;
    case UI_SCREEN_SETTINGS: {
        static const uint8_t rows[UI_MAX_TABS] = {5u, 24u, 19u, 9u, 2u, 7u};
        return (tab < UI_MAX_TABS) ? rows[tab] : rows[0];
    }
    case UI_SCREEN_CALIBRATION:
        return 4u;
    case UI_SCREEN_BINDINGS:
        return UI_BINDING_COUNT;
    default:
        return 0u;
    }
}

int ui_settings_row_count(int tab) {
    static const uint8_t rows[UI_MAX_TABS] = {5u, 24u, 19u, 9u, 2u, 7u};
    if (tab < 0 || tab >= (int)UI_MAX_TABS)
        return rows[0];
    return rows[tab];
}

uint16_t ui_screen_focus_count(const ui_state *st) {
    if (!st)
        return 0u;
    return ui_focus_count_for(st->screen, st->tab);
}

uint16_t ui_screen_visible_rows(const ui_state *st) {
    if (!st)
        return 9u;
    switch (st->screen) {
    case UI_SCREEN_MAIN:
        return 3u;
    case UI_SCREEN_LEVELS:
        return 2u;
    case UI_SCREEN_GARAGE:
        return 3u;
    case UI_SCREEN_FLIGHT:
        return 2u;
    case UI_SCREEN_PAUSE:
        return 5u;
    case UI_SCREEN_OSD_MENU:
        return 4u;
    case UI_SCREEN_RESULTS:
        return 4u;
    case UI_SCREEN_RECORDS:
        return 3u;
    case UI_SCREEN_SETTINGS:
        return UI_SETTINGS_VISIBLE_ROWS;
    case UI_SCREEN_CALIBRATION:
        return 6u;
    case UI_SCREEN_BINDINGS:
        return 8u;
    default:
        return 9u;
    }
}

void ui_state_sync_meta(const struct ui_ctx *ctx, ui_state *st) {
    uint16_t fc;
    uint16_t vr;
    uint8_t tc;
    if (!ctx || !st)
        return;
    switch (st->screen) {
    case UI_SCREEN_SETTINGS:
        tc = 6u;
        break;
    case UI_SCREEN_GARAGE:
        tc = 6u;
        break;
    case UI_SCREEN_RESULTS:
        tc = 3u;
        break;
    case UI_SCREEN_RECORDS:
        tc = 3u;
        break;
    default:
        tc = 1u;
        break;
    }
    st->tab_count = tc;
    if (st->tab >= tc)
        st->tab = (uint8_t)(tc - 1u);
    fc = ui_focus_count_for(st->screen, st->tab);
    st->focus_count = fc;
    if (fc == 0u)
        st->focus = 0u;
    else if (st->focus >= fc)
        st->focus = (uint16_t)(fc - 1u);
    vr = ui_screen_visible_rows(st);
    if (vr < 2u)
        vr = 2u;
    if (vr > UI_MAX_ROWS)
        vr = UI_MAX_ROWS;
    st->visible_rows = vr;
    if (fc <= vr)
        st->scroll = 0u;
    else {
        uint16_t max_scroll = (uint16_t)(fc - vr);
        if (st->scroll > max_scroll)
            st->scroll = max_scroll;
        if (st->focus < st->scroll)
            st->scroll = st->focus;
    }
    /* keep focus visible with a 2 row margin */
    if (fc > vr) {
        uint16_t f = st->focus;
        uint16_t sc = st->scroll;
        if (f < (uint16_t)(sc + 2u))
            sc = (f > 2u) ? (uint16_t)(f - 2u) : 0u;
        if (f + 2u >= (uint16_t)(sc + vr)) {
            uint16_t want = (uint16_t)(f + 3u - vr);
            uint16_t max_scroll = (uint16_t)(fc - vr);
            sc = (want > max_scroll) ? max_scroll : want;
        }
        st->scroll = sc;
    }
}

ui_result ui_state_init(ui_ctx *ctx, ui_state *st) {
    ui_screen scr;
    if (!ctx || !st)
        return UI_ERR_INVALID;
    memset(st, 0, sizeof(*st));
    scr = ctx->cfg.initial_screen;
    st->screen = scr;
    st->prev_screen = scr;
    st->level_id = 0u;
    st->drone_preset_id = 1u;
    st->osd_alpha = (float)ctx->cfg.osd_alpha_permille / 1000.0f;
    st->flags = (ctx->cfg.flags & UI_CFG_COMPACT) ? 0u : UI_STATE_FLAG_SHOW_HINTS;
    st->lang = (uint8_t)ctx->lang;
    st->stick_mode = ctx->settings.stick_mode;
    st->show_stick_indicators = ctx->settings.show_stick_indicators;
    st->state_rev = 1u;
    st->screen_enter_tick = ctx->now_tick;
    st->last_input_tick = ctx->now_tick;
    st->focus = 0u;
    ui_state_sync_meta(ctx, st);
    st->focus = 0u;
    ctx->boot_active = 0u;
    ctx->boot_until_tick = 0u;
    ctx->load_active = 0u;
    ctx->load_percent = 0u;
    ctx->load_stage = 0u;
    ui_tip_hide(ctx, 0u);
    return UI_OK;
}

ui_result ui_state_validate(const ui_state *st, char *err, size_t err_cap) {
    if (err && err_cap)
        err[0] = '\0';
    if (!st) {
        ui_cfg_err(err, err_cap, "ui_state is NULL");
        return UI_ERR_INVALID;
    }
    if ((int)st->screen < 0 || (int)st->screen >= (int)UI_SCREEN_COUNT) {
        ui_cfg_err(err, err_cap, "ui_state.screen unknown");
        return UI_ERR_INVALID;
    }
    if ((int)st->prev_screen < 0 || (int)st->prev_screen >= (int)UI_SCREEN_COUNT) {
        ui_cfg_err(err, err_cap, "ui_state.prev_screen unknown");
        return UI_ERR_INVALID;
    }
    if (st->focus_count > UI_MAX_ROWS) {
        ui_cfg_err(err, err_cap, "ui_state.focus_count > UI_MAX_ROWS");
        return UI_ERR_INVALID;
    }
    if (st->focus_count == 0u) {
        if (st->focus != 0u) {
            ui_cfg_err(err, err_cap, "ui_state.focus must be 0 when focus_count=0");
            return UI_ERR_INVALID;
        }
    } else if (st->focus >= st->focus_count) {
        ui_cfg_err(err, err_cap, "ui_state.focus >= focus_count");
        return UI_ERR_INVALID;
    }
    if (st->visible_rows < 2u || st->visible_rows > UI_MAX_ROWS) {
        ui_cfg_err(err, err_cap, "ui_state.visible_rows out of range (2..24)");
        return UI_ERR_INVALID;
    }
    if (st->tab_count > UI_MAX_TABS) {
        ui_cfg_err(err, err_cap, "ui_state.tab_count > UI_MAX_TABS");
        return UI_ERR_INVALID;
    }
    if (st->tab_count > 0u && st->tab >= st->tab_count) {
        ui_cfg_err(err, err_cap, "ui_state.tab >= tab_count");
        return UI_ERR_INVALID;
    }
    if ((int)st->modal > (int)UI_MODAL_ERROR_BANNER) {
        ui_cfg_err(err, err_cap, "ui_state.modal unknown");
        return UI_ERR_INVALID;
    }
    if ((int)st->modal_return >= (int)UI_SCREEN_COUNT) {
        ui_cfg_err(err, err_cap, "ui_state.modal_return unknown");
        return UI_ERR_INVALID;
    }
    if (st->dialog_choice > 1u) {
        ui_cfg_err(err, err_cap, "ui_state.dialog_choice must be 0/1");
        return UI_ERR_INVALID;
    }
    if (st->lang >= (uint8_t)UI_LANG_COUNT) {
        ui_cfg_err(err, err_cap, "ui_state.lang unknown");
        return UI_ERR_INVALID;
    }
    if (st->cms_active > 1u || st->dirty > 1u || st->pause_reason > 2u) {
        ui_cfg_err(err, err_cap, "ui_state boolean field out of range");
        return UI_ERR_INVALID;
    }
    if (!(st->osd_alpha >= 0.0f && st->osd_alpha <= 1.0f)) {
        ui_cfg_err(err, err_cap, "ui_state.osd_alpha out of 0..1");
        return UI_ERR_INVALID;
    }
    if (st->stick_mode > 3u) {
        ui_cfg_err(err, err_cap, "ui_state.stick_mode out of 0..3");
        return UI_ERR_INVALID;
    }
    if (st->show_stick_indicators > 1u || st->tip_visible > 1u || st->tip_reason > 2u) {
        ui_cfg_err(err, err_cap, "ui_state v2 flag field out of range");
        return UI_ERR_INVALID;
    }
    return UI_OK;
}

uint64_t ui_state_hash(const ui_state *st) {
    ui_xxh_state h;
    if (!st)
        return 0u;
    ui_xxh_init(&h, 0u);
    ui_hash_u32(&h, (uint32_t)st->screen);
    ui_hash_u32(&h, st->level_id);
    ui_hash_u32(&h, st->drone_preset_id);
    ui_hash_f32(&h, st->osd_alpha);
    ui_hash_u32(&h, st->flags);
    ui_hash_u32(&h, (uint32_t)st->prev_screen);
    ui_hash_u32(&h, st->focus);
    ui_hash_u32(&h, st->focus_count);
    ui_hash_u32(&h, st->scroll);
    ui_hash_u32(&h, st->visible_rows);
    ui_hash_u32(&h, st->tab);
    ui_hash_u32(&h, st->tab_count);
    ui_hash_u32(&h, st->modal);
    ui_hash_u32(&h, st->modal_return);
    ui_hash_u32(&h, st->dialog_choice);
    ui_hash_u32(&h, st->lang);
    ui_hash_u32(&h, st->cms_active);
    ui_hash_u32(&h, st->pause_reason);
    ui_hash_u32(&h, st->dirty);
    ui_hash_u32(&h, st->cms_hint_alpha);
    ui_hash_u32(&h, st->pending_request);
    ui_hash_u32(&h, st->level_cursor);
    ui_hash_u32(&h, st->preset_cursor);
    ui_hash_u32(&h, st->state_rev);
    ui_hash_u64(&h, st->screen_enter_tick);
    ui_hash_u64(&h, st->last_input_tick);
    /* append-only v2 (ADR-038) */
    ui_hash_u32(&h, st->hover_id);
    ui_hash_u32(&h, st->tip_id);
    ui_hash_u32(&h, st->tip_visible);
    ui_hash_u32(&h, st->tip_reason);
    ui_hash_u32(&h, st->stick_mode);
    ui_hash_u32(&h, st->show_stick_indicators);
    ui_hash_u32(&h, st->modal_text_lines);
    return ui_xxh_digest(&h);
}

/* ------------------------------------------------------------------ settings */

ui_result ui_settings_defaults(ui_settings *out) {
    if (!out)
        return UI_ERR_INVALID;
    memset(out, 0, sizeof(*out));
    out->struct_size = (uint32_t)sizeof(*out);
    out->lang = (uint8_t)UI_LANG_RU;
    out->units = 0u;
    out->hud_scale_pct = 100u;
    out->osd_alpha_pct = 80u;
    out->show_hints = 1u;
    out->show_fps = 0u;
    out->invert_stick_y = 0u;
    out->deadzone_permille = 150u;
    out->repeat_delay_ms = 400u;
    out->repeat_rate_ms = 90u;
    out->flags = 0u;
    out->stick_mode = 0u;
    out->show_stick_indicators = 1u;
    return UI_OK;
}

ui_result ui_settings_clamp(ui_settings *io) {
    if (!io)
        return UI_ERR_INVALID;
    if (io->struct_size != 0u && io->struct_size != (uint32_t)sizeof(ui_settings)) {
        return UI_ERR_INVALID;
    }
    io->struct_size = (uint32_t)sizeof(ui_settings);
    if (io->lang >= (uint8_t)UI_LANG_COUNT)
        io->lang = (uint8_t)UI_LANG_RU;
    if (io->units > 1u)
        io->units = 1u;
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
    io->show_hints = io->show_hints ? 1u : 0u;
    io->show_fps = io->show_fps ? 1u : 0u;
    io->invert_stick_y = io->invert_stick_y ? 1u : 0u;
    if (io->deadzone_permille < 50u)
        io->deadzone_permille = 50u;
    if (io->repeat_delay_ms < 100u)
        io->repeat_delay_ms = 100u;
    if (io->repeat_delay_ms > 1500u)
        io->repeat_delay_ms = 1500u;
    if (io->repeat_rate_ms < 40u)
        io->repeat_rate_ms = 40u;
    if (io->repeat_rate_ms > 300u)
        io->repeat_rate_ms = 300u;
    if (io->stick_mode > 3u)
        io->stick_mode = 3u;
    io->show_stick_indicators = io->show_stick_indicators ? 1u : 0u;
    return UI_OK;
}

ui_result ui_set_lang(ui_ctx *ctx, ui_state *st, ui_lang lang) {
    if (!ctx)
        return UI_ERR_INVALID;
    if ((int)lang < 0 || (int)lang >= (int)UI_LANG_COUNT)
        return UI_ERR_INVALID;
    if (ctx->lang != lang) {
        ctx->lang = lang;
        ctx->settings.lang = (uint8_t)lang;
    }
    if (st) {
        if (st->lang != (uint8_t)lang) {
            st->lang = (uint8_t)lang;
            st->state_rev++;
        }
        ui_emit_event(ctx, UI_EVT_LANG_CHANGED, (uint32_t)lang, 0u, ctx->now_tick);
    }
    return UI_OK;
}

ui_lang ui_get_lang(const ui_ctx *ctx) {
    return ctx ? ctx->lang : UI_LANG_RU;
}

ui_result ui_settings_apply(ui_ctx *ctx, ui_state *st, const ui_settings *s) {
    ui_settings ns;
    uint8_t old_lang, old_stick, old_ind;
    if (!ctx || !st || !s)
        return UI_ERR_INVALID;
    if (s->struct_size != (uint32_t)sizeof(ui_settings))
        return UI_ERR_INVALID;
    ns = *s;
    (void)ui_settings_clamp(&ns);
    old_lang = ctx->settings.lang;
    old_stick = ctx->settings.stick_mode;
    old_ind = ctx->settings.show_stick_indicators;
    ctx->settings = ns;
    ctx->lang = (ui_lang)ns.lang;
    ctx->deadzone = (float)ns.deadzone_permille / 1000.0f;
    ctx->repeat_delay_ms = ns.repeat_delay_ms;
    ctx->repeat_rate_ms = ns.repeat_rate_ms;
    ctx->invert_y = ns.invert_stick_y;
    st->lang = ns.lang;
    st->stick_mode = ns.stick_mode;
    st->show_stick_indicators = ns.show_stick_indicators;
    st->osd_alpha = (float)ns.osd_alpha_pct / 100.0f;
    if (ns.show_hints)
        st->flags |= UI_STATE_FLAG_SHOW_HINTS;
    else
        st->flags &= ~UI_STATE_FLAG_SHOW_HINTS;
    st->dirty = 1u;
    st->flags |= UI_STATE_FLAG_DIRTY;
    st->state_rev++;
    if (old_lang != ns.lang) {
        ui_emit_event(ctx, UI_EVT_LANG_CHANGED, ns.lang, 0u, ctx->now_tick);
    }
    if (old_stick != ns.stick_mode) {
        ui_emit_event(ctx, UI_EVT_STICK_MODE_CHANGED, ns.stick_mode, 0u, ctx->now_tick);
    }
    if (old_ind != ns.show_stick_indicators) {
        ui_emit_event(ctx, UI_EVT_STICK_INDICATORS_CHANGED, ns.show_stick_indicators, 0u,
                      ctx->now_tick);
    }
    return UI_OK;
}

static int ui_json_append(char *buf, size_t cap, size_t *pos, const char *s) {
    while (*s) {
        if (*pos + 1u < cap)
            buf[*pos] = *s;
        (*pos)++;
        s++;
    }
    return 0;
}

static int ui_json_key_int(char *buf, size_t cap, size_t *pos, const char *key, int32_t v,
                           int comma) {
    char nb[24];
    ui_json_append(buf, cap, pos, "\"");
    ui_json_append(buf, cap, pos, key);
    ui_json_append(buf, cap, pos, "\": ");
    (void)ui_fmt_int(nb, sizeof(nb), v);
    ui_json_append(buf, cap, pos, nb);
    if (comma)
        ui_json_append(buf, cap, pos, ",\n");
    else
        ui_json_append(buf, cap, pos, "\n");
    return 0;
}

ui_result ui_settings_export(const ui_settings *s, char *json, size_t cap, size_t *out_len) {
    ui_settings c;
    size_t pos = 0u;
    if (!s || !json || cap == 0u)
        return UI_ERR_INVALID;
    if (s->struct_size != (uint32_t)sizeof(ui_settings))
        return UI_ERR_INVALID;
    c = *s;
    (void)ui_settings_clamp(&c);
    ui_json_append(json, cap, &pos, "{\n");
    ui_json_key_int(json, cap, &pos, "format_version", 1, 1);
    ui_json_append(json, cap, &pos, "\"lang\": \"");
    ui_json_append(json, cap, &pos, c.lang == (uint8_t)UI_LANG_EN ? "en" : "ru");
    ui_json_append(json, cap, &pos, "\",\n");
    ui_json_key_int(json, cap, &pos, "units", (int32_t)c.units, 1);
    ui_json_key_int(json, cap, &pos, "hud_scale_pct", (int32_t)c.hud_scale_pct, 1);
    ui_json_key_int(json, cap, &pos, "osd_alpha_pct", (int32_t)c.osd_alpha_pct, 1);
    ui_json_key_int(json, cap, &pos, "show_hints", (int32_t)c.show_hints, 1);
    ui_json_key_int(json, cap, &pos, "show_fps", (int32_t)c.show_fps, 1);
    ui_json_key_int(json, cap, &pos, "invert_stick_y", (int32_t)c.invert_stick_y, 1);
    ui_json_key_int(json, cap, &pos, "deadzone_permille", (int32_t)c.deadzone_permille, 1);
    ui_json_key_int(json, cap, &pos, "repeat_delay_ms", (int32_t)c.repeat_delay_ms, 1);
    ui_json_key_int(json, cap, &pos, "repeat_rate_ms", (int32_t)c.repeat_rate_ms, 1);
    ui_json_key_int(json, cap, &pos, "flags", (int32_t)c.flags, 1);
    ui_json_key_int(json, cap, &pos, "stick_mode", (int32_t)c.stick_mode, 1);
    ui_json_key_int(json, cap, &pos, "show_stick_indicators", (int32_t)c.show_stick_indicators, 0);
    ui_json_append(json, cap, &pos, "}\n");
    if (out_len)
        *out_len = pos;
    if (pos + 1u > cap) {
        json[cap - 1u] = '\0';
        return UI_ERR_OVERFLOW;
    }
    json[pos] = '\0';
    return UI_OK;
}

/* ------------------------------------------------------------------ context */

ui_ctx *ui_create(const ui_config *cfg, const mt_alloc *alloc) {
    ui_config def;
    const ui_config *use = cfg;
    ui_ctx *ctx;
    mt_alloc a;
    uint32_t i;
    if (!cfg) {
        (void)ui_config_defaults(&def);
        use = &def;
    }
    if (ui_config_validate(use, NULL, 0u) != UI_OK)
        return NULL;
    if (alloc && (!alloc->alloc || !alloc->free))
        return NULL;
    if (alloc) {
        a = *alloc;
        ctx = (ui_ctx *)a.alloc(a.ctx, sizeof(ui_ctx), 16u);
    } else {
        memset(&a, 0, sizeof(a));
        a.alloc = ui_libc_alloc;
        a.free = ui_libc_free;
        ctx = (ui_ctx *)malloc(sizeof(ui_ctx));
    }
    if (!ctx)
        return NULL;
    memset(ctx, 0, sizeof(*ctx));
    ctx->cfg = *use;
    if (ctx->cfg.width == 0u)
        ctx->cfg.width = 1280u;
    if (ctx->cfg.height == 0u)
        ctx->cfg.height = 720u;
    if (ctx->cfg.hud_scale_pct == 0u)
        ctx->cfg.hud_scale_pct = 100u;
    if (ctx->cfg.safe_area_pct == 0u)
        ctx->cfg.safe_area_pct = 5u;
    if (alloc) {
        ctx->alloc = a;
        ctx->has_alloc = 1u;
    } else {
        ctx->alloc = a;
        ctx->has_alloc = 0u;
    }
    (void)ui_theme_defaults(&ctx->theme);
    (void)ui_settings_defaults(&ctx->settings);
    ctx->lang = ctx->cfg.lang;
    ctx->settings.lang = (uint8_t)ctx->lang;
    ctx->settings.osd_alpha_pct = (uint8_t)((ctx->cfg.osd_alpha_permille * 100u + 500u) / 1000u);
    ctx->deadzone = (float)ctx->settings.deadzone_permille / 1000.0f;
    ctx->repeat_delay_ms = ctx->settings.repeat_delay_ms;
    ctx->repeat_rate_ms = ctx->settings.repeat_rate_ms;
    ctx->invert_y = ctx->settings.invert_stick_y;
    ctx->frame_w = (int32_t)ctx->cfg.width;
    ctx->frame_h = (int32_t)ctx->cfg.height;
    ctx->scale = (float)ctx->frame_w / 1280.0f;
    {
        float sy = (float)ctx->frame_h / 720.0f;
        if (sy < ctx->scale)
            ctx->scale = sy;
        if (ctx->scale < 0.5f)
            ctx->scale = 0.5f;
    }
    ctx->off_x = ((float)ctx->frame_w - 1280.0f * ctx->scale) * 0.5f;
    ctx->off_y = ((float)ctx->frame_h - 720.0f * ctx->scale) * 0.5f;
    ctx->stats.struct_size = (uint32_t)sizeof(ui_build_stats);
    ctx->a11y_osd_readable = 1u;
    ctx->a11y_flicker_reduce = 1u;
    ctx->a11y_scanlines = 0u;
    ctx->a11y_crt = 0u;
    ctx->a11y_flashes = 1u;
    ui_gfx_defaults(&ctx->gfx);
    ctx->gfx_gpu_tier = UI_GPU_TIER_UNKNOWN;
    ctx->gfx_first_run = 0u;
    ctx->gfx_gpu_renderer[0] = '\0';
    ctx->bindings[0].aux = 0u;
    ctx->bindings[0].positions = 2u;
    ctx->bindings[0].lo = 1700u;
    ctx->bindings[0].hi = 2100u;
    ctx->bindings[0].set = 1u;
    ctx->bindings[1].aux = 1u;
    ctx->bindings[1].positions = 2u;
    ctx->bindings[1].lo = 1700u;
    ctx->bindings[1].hi = 2100u;
    ctx->bindings[1].set = 1u;
    ctx->bindings[2].aux = 2u;
    ctx->bindings[2].positions = 3u;
    ctx->bindings[2].lo = 1300u;
    ctx->bindings[2].hi = 1700u;
    ctx->bindings[2].set = 1u;
    ctx->bindings[3].aux = 3u;
    ctx->bindings[3].positions = 2u;
    ctx->bindings[3].lo = 1700u;
    ctx->bindings[3].hi = 2100u;
    ctx->bindings[3].set = 1u;
    ctx->bindings[4].aux = 4u;
    ctx->bindings[4].positions = 2u;
    ctx->bindings[4].lo = 1700u;
    ctx->bindings[4].hi = 2100u;
    ctx->bindings[4].set = 1u;
    ctx->bindings[5].aux = 5u;
    ctx->bindings[5].positions = 2u;
    ctx->bindings[5].lo = 1700u;
    ctx->bindings[5].hi = 2100u;
    ctx->bindings[5].set = 1u;
    ctx->bindings[6].aux = 6u;
    ctx->bindings[6].positions = 2u;
    ctx->bindings[6].lo = 1700u;
    ctx->bindings[6].hi = 2100u;
    ctx->bindings[6].set = 1u;
    ctx->bindings[7].aux = 0xFFu;
    ctx->bindings[7].positions = 2u;
    ctx->bindings[7].lo = 0u;
    ctx->bindings[7].hi = 0u;
    ctx->bindings[7].set = 0u;
    for (i = 0u; i < UI_BINDING_COUNT; i++) {
        ctx->bindings[i].source = 0u;
        ctx->bindings[i].index = (uint8_t)(4u + (i % 4u));
    }
    ctx->bind_rise_permille = (uint16_t)UI_BIND_RISE_PERMILLE_DEFAULT;
    ctx->bind_edit_field = 0u;
    ctx->trim_us = 1500;
    ctx->vtx_power_dbm = 27u;
    ctx->vtx_power_override = 0u;
    ctx->vtx_preset_dbm = 27u;
    ctx->drone_info_valid = 0u;
    ctx->drone_pid_valid = 0u;
    ctx->settings_parent = UI_SCREEN_MAIN;
    ctx->settings_saved = 0u;
    ctx->detect_conflict_aux = 0xFFu;
    ctx->detect_conflict_func = 0xFFu;
    ctx->detect_conflict_reason = 0u;
    for (i = 0u; i < UI_SCREEN_COUNT; i++)
        ctx->focus_retained[i] = 0u;
    ui_input_reset(ctx);
    return ctx;
}

void ui_destroy(ui_ctx *ctx) {
    if (!ctx)
        return;
    if (ctx->has_alloc && ctx->alloc.free)
        ctx->alloc.free(ctx->alloc.ctx, ctx);
    else
        free(ctx);
}

void ui_theme_set(ui_ctx *ctx, const ui_theme *theme) {
    if (!ctx || !theme)
        return;
    if (theme->struct_size != (uint32_t)sizeof(ui_theme))
        return;
    ctx->theme = *theme;
}

void ui_input_reset(ui_ctx *ctx) {
    if (!ctx)
        return;
    ctx->stick.nav_x = 0.0f;
    ctx->stick.nav_y = 0.0f;
    ctx->stick.aux = 0.0f;
    ctx->stick.confirm_held = 0u;
    ctx->stick.back_held = 0u;
    ctx->stick.switch_mask = 0u;
    ctx->switch_mask_full = 0u;
    ctx->raw_switch_mask = 0u;
    ctx->prev_confirm = 0u;
    ctx->prev_back = 0u;
    ctx->prev_buttons = 0u;
    ctx->pointer_connected = 0u;
    ctx->hover_id = 0u;
    ctx->last_hover_id = 0u;
    ctx->ptr_click_valid = 0u;
    ctx->sb_drag_active = 0u;
    {
        int i;
        for (i = 0; i < 4; i++) {
            ctx->nav_held[i] = 0u;
            ctx->nav_next_tick[i] = 0u;
        }
    }
    ctx->aux_held = 0u;
    ctx->aux_next_tick = 0u;
}
