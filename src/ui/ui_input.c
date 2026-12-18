/* ui_input.c — focus/modal/tips/pointer, ui_update, screen transitions. */
#include "ui_internal.h"
#include "mt_api/core_math.h"

#include <string.h>

/* ------------------------------------------------------------------ helpers */

void ui_focus_set(struct ui_ctx *ctx, ui_state *st, uint16_t new_focus, mt_tick_t tick) {
    uint16_t old;
    if (!ctx || !st)
        return;
    if (st->focus_count == 0u)
        return;
    if (new_focus >= st->focus_count)
        new_focus = (uint16_t)(st->focus_count - 1u);
    old = st->focus;
    if (old == new_focus)
        return;
    st->focus = new_focus;
    st->state_rev++;
    st->last_input_tick = tick;
    ctx->focus_retained[st->screen] = new_focus;
    ctx->focus_valid[st->screen] = 1u;
    ui_state_sync_meta(ctx, st);
    ui_emit_event(ctx, UI_EVT_FOCUS_MOVED, old, new_focus, tick);
    ctx->tip_suppressed = 0u;
    ui_tips_refresh_focus(ctx, st, tick);
}

void ui_focus_move(struct ui_ctx *ctx, ui_state *st, int delta, mt_tick_t tick) {
    uint16_t old;
    if (!ctx || !st || st->focus_count == 0u || delta == 0)
        return;
    old = st->focus;
    {
        int n = (int)st->focus + delta;
        int fc = (int)st->focus_count;
        while (n < 0)
            n += fc;
        while (n >= fc)
            n -= fc;
        if (n != (int)old)
            ui_focus_set(ctx, st, (uint16_t)n, tick);
    }
}

void ui_focus_page(struct ui_ctx *ctx, ui_state *st, int dir, mt_tick_t tick) {
    int step;
    int n;
    if (!ctx || !st || st->focus_count == 0u)
        return;
    step = (int)st->visible_rows - 1;
    if (step < 1)
        step = 1;
    n = (int)st->focus + dir * step;
    if (n < 0)
        n = 0;
    if (n >= (int)st->focus_count)
        n = (int)st->focus_count - 1;
    if (n != (int)st->focus)
        ui_focus_set(ctx, st, (uint16_t)n, tick);
}

void ui_tab_set(struct ui_ctx *ctx, ui_state *st, uint8_t new_tab, mt_tick_t tick) {
    uint8_t old;
    if (!ctx || !st || st->tab_count == 0u)
        return;
    if (new_tab >= st->tab_count)
        return;
    old = st->tab;
    if (old == new_tab)
        return;
    st->tab = new_tab;
    st->focus = 0u;
    st->scroll = 0u;
    st->state_rev++;
    st->last_input_tick = tick;
    ui_state_sync_meta(ctx, st);
    ui_emit_event(ctx, UI_EVT_TAB_CHANGED, old, new_tab, tick);
    ctx->tip_suppressed = 0u;
    ui_tips_refresh_focus(ctx, st, tick);
}

void ui_wheel_step(struct ui_ctx *ctx, ui_state *st, int dir, mt_tick_t tick) {
    if (!ctx || !st || dir == 0)
        return;
    if (st->screen == UI_SCREEN_SETTINGS && st->tab == 5) {
        int ns = (int)ctx->licenses_scroll + dir;
        if (ns < 0)
            ns = 0;
        if (ns > 15)
            ns = 15;
        if (ns != (int)ctx->licenses_scroll) {
            ctx->licenses_scroll = (uint8_t)ns;
            st->state_rev++;
            ui_emit_event(ctx, UI_EVT_VALUE_CHANGED, 0x1504u, (uint32_t)ns, tick);
        }
        return;
    }
    ui_focus_move(ctx, st, dir, tick);
}

/* ------------------------------------------------------------------ modal */

void ui_modal_content_info(ui_modal m, const char **title_key, const char **body_key,
                           const char **hint_key) {
    const char *t = "";
    const char *b = "";
    const char *h = "";
    switch (m) {
    case UI_MODAL_CONFIRM_RESTART:
        t = "modal.restart";
        b = "modal.restart_body";
        h = "modal.restart_hint";
        break;
    case UI_MODAL_CONFIRM_EXIT_FLIGHT:
        t = "modal.exit";
        b = "modal.exit_body";
        h = "modal.exit_hint";
        break;
    case UI_MODAL_CONFIRM_DELETE_PRESET:
        t = "modal.delete";
        b = "modal.delete_body";
        h = "modal.delete_hint";
        break;
    case UI_MODAL_CONFIRM_QUIT_APP:
        t = "modal.quit";
        b = "modal.quit_body";
        h = "modal.quit_hint";
        break;
    case UI_MODAL_ERROR_BANNER:
        t = "modal.error_banner";
        b = "";
        h = "modal.banner_note";
        break;
    default:
        break;
    }
    if (title_key)
        *title_key = t;
    if (body_key)
        *body_key = b;
    if (hint_key)
        *hint_key = h;
}

static int ui_wrap_line_count(struct ui_ctx *ctx, const char *text, float width_virtual,
                              int small) {
    int strike = ui_strike_index(ctx ? ctx->scale : 1.0f, small);
    float max_phys = width_virtual * (ctx ? ctx->scale : 1.0f);
    size_t len, pos = 0u;
    uint32_t line_w = 0u;
    uint32_t space_adv = 0u;
    int lines = 1;
    int has_line = 0;
    uint32_t spacing = (uint32_t)ui_font_strike(strike)->letter_spacing_px;
    uint32_t adv_space = 4u;
    {
        int gi = ui_glyph_lookup(strike, 32u);
        if (gi >= 0)
            adv_space = (uint32_t)ui_font_strike(strike)->advance[gi];
    }
    (void)space_adv;
    if (!text || text[0] == '\0')
        return 0;
    len = strlen(text);
    while (pos < len) {
        size_t start = pos;
        uint32_t cp;
        uint32_t word_w = 0u;
        uint32_t ng = 0u;
        uint32_t prev_adv = 0u;
        int is_space = (text[pos] == ' ');
        if (is_space) {
            while (pos < len && text[pos] == ' ')
                pos++;
            if (has_line)
                line_w += adv_space + (ng ? spacing : 0u);
            continue;
        }
        while (pos < len && text[pos] != ' ') {
            cp = ui_utf8_decode(text, len, &pos);
            {
                int gi = ui_glyph_lookup(strike, cp);
                uint32_t adv = (gi >= 0) ? (uint32_t)ui_font_strike(strike)->advance[gi] : 4u;
                if (ng > 0u)
                    word_w += spacing;
                word_w += adv;
                ng++;
            }
            (void)prev_adv;
        }
        (void)start;
        if (has_line && (float)(line_w + adv_space + spacing + word_w) > max_phys) {
            lines++;
            line_w = word_w;
        } else {
            if (has_line)
                line_w += adv_space + spacing;
            line_w += word_w;
            has_line = 1;
        }
        if ((float)line_w > max_phys) {
            /* long word: count extra wrapped lines approximately */
            while ((float)line_w > max_phys) {
                lines++;
                line_w -= (uint32_t)(max_phys > 1.0f ? max_phys : 1.0f);
            }
        }
    }
    return lines;
}

uint32_t ui_modal_line_count(const struct ui_ctx *ctx, ui_state *st) {
    const char *tk, *bk, *hk;
    int n = 0;
    if (!ctx || !st || st->modal == (uint8_t)UI_MODAL_NONE)
        return 0u;
    if (st->modal == (uint8_t)UI_MODAL_ERROR_BANNER)
        return 1u;
    ui_modal_content_info((ui_modal)st->modal, &tk, &bk, &hk);
    n += 1; /* title */
    n += ui_wrap_line_count((struct ui_ctx *)ctx, ui_tr(ctx, bk), 500.0f, 0);
    n += ui_wrap_line_count((struct ui_ctx *)ctx, ui_tr(ctx, hk), 500.0f, 1);
    if (n < 0)
        n = 0;
    if (n > 255)
        n = 255;
    return (uint32_t)n;
}

ui_result ui_open_modal(ui_ctx *ctx, ui_state *st, ui_modal m, mt_tick_t tick) {
    const ui_screen_info *info;
    if (!ctx || !st)
        return UI_ERR_INVALID;
    if ((int)m <= (int)UI_MODAL_NONE || (int)m > (int)UI_MODAL_ERROR_BANNER)
        return UI_ERR_INVALID;
    if (st->modal != (uint8_t)UI_MODAL_NONE)
        return UI_ERR_STATE;
    info = ui_screen_info_get(st->screen);
    if (m != UI_MODAL_ERROR_BANNER && (!info || !info->accepts_modal))
        return UI_ERR_STATE;
    st->modal = (uint8_t)m;
    st->modal_return = (uint8_t)st->screen;
    st->dialog_choice = 0u;
    if (m == UI_MODAL_ERROR_BANNER) {
        st->flags &= ~UI_STATE_FLAG_MODAL_OPEN;
    } else {
        st->flags |= UI_STATE_FLAG_MODAL_OPEN;
    }
    st->state_rev++;
    st->last_input_tick = tick;
    st->modal_text_lines = (uint8_t)ui_modal_line_count(ctx, st);
    ctx->tip_suppressed = 1u;
    ui_tip_hide(ctx, 0u);
    ui_emit_event(ctx, (m == UI_MODAL_ERROR_BANNER) ? UI_EVT_MODAL_OPEN : UI_EVT_MODAL_OPEN,
                  (uint32_t)m, 0u, tick);
    return UI_OK;
}

ui_result ui_close_modal(ui_ctx *ctx, ui_state *st, uint8_t confirm, mt_tick_t tick) {
    ui_modal m;
    if (!ctx || !st)
        return UI_ERR_INVALID;
    if (st->modal == (uint8_t)UI_MODAL_NONE)
        return UI_ERR_STATE;
    m = (ui_modal)st->modal;
    st->modal = (uint8_t)UI_MODAL_NONE;
    st->flags &= ~UI_STATE_FLAG_MODAL_OPEN;
    st->dialog_choice = confirm ? 1u : 0u;
    st->modal_text_lines = 0u;
    st->state_rev++;
    st->last_input_tick = tick;
    ui_emit_event(ctx, UI_EVT_MODAL_CLOSE, (uint32_t)m, confirm ? 1u : 0u, tick);
    ctx->tip_suppressed = 0u;
    if (!confirm)
        return UI_OK;
    switch (m) {
    case UI_MODAL_CONFIRM_RESTART:
        ui_request(ctx, st, UI_REQ_RESTART_FLIGHT, tick);
        ui_emit_event(ctx, UI_EVT_RESTART, 0u, st->drone_preset_id, tick);
        if (st->screen == UI_SCREEN_PAUSE) {
            ctx->boot_active = 1u;
            ctx->boot_until_tick = tick + UI_BOOT_TICKS;
            (void)ui_go(ctx, st, UI_SCREEN_FLIGHT, tick);
        }
        break;
    case UI_MODAL_CONFIRM_EXIT_FLIGHT:
        ui_request(ctx, st, UI_REQ_EXIT_FLIGHT, tick);
        ui_emit_event(ctx, UI_EVT_EXIT_FLIGHT, st->level_id, 0u, tick);
        if (ctx->has_result && ctx->last_flight_ticks > 0u) {
            (void)ui_go(ctx, st, UI_SCREEN_RESULTS, tick);
        } else {
            (void)ui_go(ctx, st, UI_SCREEN_MAIN, tick);
        }
        break;
    case UI_MODAL_CONFIRM_DELETE_PRESET:
        ui_request(ctx, st, UI_REQ_DELETE_PRESET, tick);
        break;
    case UI_MODAL_CONFIRM_QUIT_APP:
        ui_request(ctx, st, UI_REQ_QUIT_APP, tick);
        break;
    default:
        break;
    }
    return UI_OK;
}

/* ------------------------------------------------------------------ screen go */

ui_result ui_go(ui_ctx *ctx, ui_state *st, ui_screen screen, mt_tick_t tick) {
    ui_screen from;
    const ui_screen_info *info;
    if (!ctx || !st)
        return UI_ERR_INVALID;
    if ((int)screen < 0 || (int)screen >= (int)UI_SCREEN_COUNT)
        return UI_ERR_INVALID;
    from = st->screen;
    if (from == screen) {
        ui_state_sync_meta(ctx, st);
        return UI_OK;
    }
    ctx->focus_retained[from] = st->focus;
    ctx->focus_valid[from] = 1u;
    st->prev_screen = from;
    st->screen = screen;
    st->modal = (uint8_t)UI_MODAL_NONE;
    st->flags &= ~UI_STATE_FLAG_MODAL_OPEN;
    st->modal_text_lines = 0u;
    st->tab = 0u;
    st->scroll = 0u;
    st->focus =
        (ctx->focus_valid[screen] && ctx->focus_retained[screen] < ui_focus_count_for(screen, 0u))
            ? ctx->focus_retained[screen]
            : 0u;
    st->state_rev++;
    st->screen_enter_tick = tick;
    st->last_input_tick = tick;
    if (screen == UI_SCREEN_FLIGHT)
        st->flags |= UI_STATE_FLAG_IN_FLIGHT;
    else
        st->flags &= ~UI_STATE_FLAG_IN_FLIGHT;
    if (screen == UI_SCREEN_FLIGHT)
        ctx->flight_start_tick = tick;
    ui_state_sync_meta(ctx, st);
    ctx->tip_suppressed = 0u;
    ui_tip_hide(ctx, 0u);
    ui_input_reset(ctx);
    info = ui_screen_info_get(screen);
    (void)info;
    if (screen == UI_SCREEN_CALIBRATION)
        ui_calibration_enter(ctx, st, tick);
    if (screen == UI_SCREEN_BINDINGS)
        ui_bindings_enter(ctx, st, tick);
    ui_emit_event(ctx, UI_EVT_SCREEN_CHANGED, (uint32_t)from, (uint32_t)screen, tick);
    return UI_OK;
}

/* ------------------------------------------------------------------ tips */

void ui_tip_hide(struct ui_ctx *ctx, uint8_t reason) {
    if (!ctx)
        return;
    if (ctx->tip_visible) {
        ui_emit_event(ctx, UI_EVT_TIP_CLOSE, ctx->tip_id, ctx->tip_reason, ctx->now_tick);
    }
    (void)reason;
    ctx->tip_visible = 0u;
    ctx->tip_id = 0u;
    ctx->tip_text[0] = '\0';
    ctx->tip_anchor_id = 0u;
}

void ui_tip_show(struct ui_ctx *ctx, const ui_hit *hit, uint8_t reason, mt_tick_t tick) {
    uint32_t id;
    const char *text;
    if (!ctx || !hit)
        return;
    text = hit->has_tip ? hit->tip_text : (hit->ellipsis ? hit->full_text : "");
    if (!text || text[0] == '\0')
        return;
    id = hit->tip_id ? hit->tip_id : (hit->id ? hit->id : 0xFFFFu);
    if (ctx->tip_visible && ctx->tip_id == id && ctx->tip_reason == reason)
        return;
    if (ctx->tip_visible) {
        ui_emit_event(ctx, UI_EVT_TIP_CLOSE, ctx->tip_id, ctx->tip_reason, tick);
    }
    ctx->tip_visible = 1u;
    ctx->tip_id = id;
    ctx->tip_reason = reason;
    {
        size_t n = strlen(text);
        if (n >= sizeof(ctx->tip_text))
            n = sizeof(ctx->tip_text) - 1u;
        memcpy(ctx->tip_text, text, n);
        ctx->tip_text[n] = '\0';
    }
    ctx->tip_anchor_id = hit->id;
    ctx->tip_anchor_x = hit->x;
    ctx->tip_anchor_y = hit->y;
    ctx->tip_anchor_w = hit->w;
    ctx->tip_anchor_h = hit->h;
    ctx->tip_mouse_x = 0;
    ctx->tip_mouse_y = 0;
    if (ctx->pointer_connected) {
        /* base position is the pointer at open time for hover (follows mouse) */
        ctx->tip_base_x = (float)ctx->tip_mouse_x;
        ctx->tip_base_y = (float)ctx->tip_mouse_y + 18.0f;
        ctx->tip_start_mx = (float)ctx->tip_mouse_x;
        ctx->tip_start_my = (float)ctx->tip_mouse_y;
    } else {
        ctx->tip_base_x = hit->x;
        ctx->tip_base_y = hit->y + hit->h + 6.0f;
        ctx->tip_start_mx = 0.0f;
        ctx->tip_start_my = 0.0f;
    }
    ctx->tip_sticky = (reason == 1u) ? 1u : 0u;
    ctx->tip_suppressed = 0u;
    ui_emit_event(ctx, UI_EVT_TIP_OPEN, id, reason, tick);
}

void ui_tips_refresh_focus(struct ui_ctx *ctx, const ui_state *st, mt_tick_t tick) {
    const ui_hit *found = NULL;
    uint32_t i;
    if (!ctx || !st)
        return;
    if (ctx->tip_suppressed)
        return;
    if (ctx->pointer_connected && ctx->hover_id != 0u)
        return;
    for (i = 0u; i < ctx->hit_count; i++) {
        const ui_hit *h = &ctx->hits[i];
        if ((h->kind == UI_HIT_ROW || h->kind == UI_HIT_BUTTON || h->kind == UI_HIT_ACTION) &&
            h->focus_row == st->focus && (h->has_tip || h->ellipsis)) {
            found = h;
            break;
        }
    }
    if (found) {
        ui_tip_show(ctx, found, 1u, tick);
    } else if (ctx->tip_visible && ctx->tip_reason == 1u) {
        ui_tip_hide(ctx, 1u);
    }
}

/* ------------------------------------------------------------------ pointer */

static const ui_hit *ui_hit_at(const ui_ctx *ctx, float x, float y) {
    uint32_t i;
    for (i = ctx->hit_count; i > 0u; i--) {
        const ui_hit *h = &ctx->hits[i - 1u];
        if (x >= h->x && x < h->x + h->w && y >= h->y && y < h->y + h->h)
            return h;
    }
    return NULL;
}

void ui_pointer_click_hit(struct ui_ctx *ctx, ui_state *st, const ui_hit *hit, mt_tick_t tick) {
    if (!ctx || !st || !hit)
        return;
    if (st->modal != (uint8_t)UI_MODAL_NONE && st->modal != (uint8_t)UI_MODAL_ERROR_BANNER) {
        if (hit->kind == UI_HIT_BUTTON) {
            st->dialog_choice = (uint8_t)(hit->row ? 1u : 0u);
            (void)ui_close_modal(ctx, st, st->dialog_choice, tick);
        }
        return;
    }
    if (hit->kind == UI_HIT_TIP) {
        if (ctx->tip_visible && ctx->tip_anchor_id == hit->id)
            ui_tip_hide(ctx, 0u);
        else
            ui_tip_show(ctx, hit, 2u, tick);
        return;
    }
    if (hit->kind == UI_HIT_TAB) {
        if (hit->aux >= 0)
            ui_tab_set(ctx, st, (uint8_t)hit->aux, tick);
        return;
    }
    if (hit->focus_row < st->focus_count) {
        ui_focus_set(ctx, st, hit->focus_row, tick);
    }
    if (hit->kind == UI_HIT_ROW || hit->kind == UI_HIT_BUTTON || hit->kind == UI_HIT_ACTION) {
        (void)ui_handle_key_press(ctx, st, UI_KEY_CONFIRM, 0u, UI_SRC_POINTER, tick);
    }
}

static void ui_pointer_process(ui_ctx *ctx, ui_state *st, const ui_pointer *p, mt_tick_t tick) {
    const ui_hit *hit = NULL;
    uint8_t left_rise, right_rise, left_fall;
    if (!ctx || !st || !p)
        return;
    if (!p->connected) {
        ctx->pointer_connected = 0u;
        if (ctx->tip_visible && ctx->tip_reason == 0u)
            ui_tip_hide(ctx, 0u);
        st->hover_id = 0u;
        ctx->prev_buttons = p->buttons;
        return;
    }
    ctx->pointer_connected = 1u;
    ctx->tip_mouse_x = p->x_px;
    ctx->tip_mouse_y = p->y_px;
    hit = ui_hit_at(ctx, (float)p->x_px, (float)p->y_px);
    if (hit) {
        uint32_t new_hover = hit->id;
        st->hover_id = new_hover;
        if (new_hover != ctx->last_hover_id) {
            ctx->tip_suppressed = 0u;
            if (hit->has_tip || hit->ellipsis)
                ui_tip_show(ctx, hit, 0u, tick);
            else if (ctx->tip_visible && ctx->tip_reason == 0u)
                ui_tip_hide(ctx, 0u);
            ctx->last_hover_id = new_hover;
        } else if ((hit->has_tip || hit->ellipsis) && !ctx->tip_visible && !ctx->tip_suppressed) {
            ui_tip_show(ctx, hit, 0u, tick);
        }
    } else {
        if (ctx->last_hover_id != 0u) {
            ctx->last_hover_id = 0u;
            ctx->tip_suppressed = 0u;
            if (ctx->tip_visible && ctx->tip_reason == 0u)
                ui_tip_hide(ctx, 0u);
            if (!ctx->tip_visible && ctx->pointer_connected)
                ui_tips_refresh_focus(ctx, st, tick);
        }
        st->hover_id = 0u;
    }
    left_rise = (uint8_t)((p->buttons & 1u) && !(ctx->prev_buttons & 1u));
    right_rise = (uint8_t)((p->buttons & 2u) && !(ctx->prev_buttons & 2u));
    left_fall = (uint8_t)(!(p->buttons & 1u) && (ctx->prev_buttons & 1u));
    if (left_rise && hit)
        ui_pointer_click_hit(ctx, st, hit, tick);
    if (right_rise)
        (void)ui_handle_key_press(ctx, st, UI_KEY_BACK, 0u, UI_SRC_POINTER, tick);
    if (p->wheel != 0)
        ui_wheel_step(ctx, st, p->wheel > 0 ? 1 : -1, tick);
    (void)left_fall;
    ctx->prev_buttons = p->buttons;
}

/* ------------------------------------------------------------------ sticks */

static float ui_apply_deadzone(float v, float dz) {
    float a, t;
    if (!(v == v))
        return 0.0f;
    if (v > 1.0f)
        v = 1.0f;
    if (v < -1.0f)
        v = -1.0f;
    a = v < 0.0f ? -v : v;
    if (a <= dz)
        return 0.0f;
    if (dz >= 0.99f)
        return v > 0.0f ? 1.0f : -1.0f;
    t = (a - dz) / (1.0f - dz);
    t = t * t * t;
    return v > 0.0f ? t : -t;
}

static void ui_stick_aux_action(struct ui_ctx *ctx, ui_state *st, int dir, mt_tick_t tick) {
    if (!ctx || !st || dir == 0)
        return;
    if (st->modal != (uint8_t)UI_MODAL_NONE && st->modal != (uint8_t)UI_MODAL_ERROR_BANNER) {
        uint8_t old = st->dialog_choice;
        st->dialog_choice = st->dialog_choice ? 0u : 1u;
        if (old != st->dialog_choice) {
            st->state_rev++;
            ui_emit_event(ctx, UI_EVT_FOCUS_MOVED, old, st->dialog_choice, tick);
        }
        return;
    }
    switch (st->screen) {
    case UI_SCREEN_SETTINGS:
        ui_settings_step(ctx, st, st->focus, dir, tick);
        break;
    case UI_SCREEN_LEVELS: {
        int n = (int)st->preset_cursor + dir;
        if (n < 0)
            n = 2;
        if (n > 2)
            n = 0;
        st->preset_cursor = (uint32_t)n;
        st->state_rev++;
        ui_emit_event(ctx, UI_EVT_VALUE_CHANGED, 0x2101u, (uint32_t)n, tick);
        break;
    }
    case UI_SCREEN_CALIBRATION:
        if (ctx->cal_running && ctx->cal_step == 4u) {
            ui_settings s = ctx->settings;
            int n = (int)s.deadzone_permille + dir * 5;
            if (n < 50)
                n = 50;
            if (n > 400)
                n = 400;
            s.deadzone_permille = (uint8_t)n;
            (void)ui_settings_set_and_apply(ctx, st, &s, tick);
            ui_emit_event(ctx, UI_EVT_CALIBRATION_CAPTURE, 4u, (uint32_t)n, tick);
        }
        break;
    default:
        break;
    }
}

static void ui_sticks_process(ui_ctx *ctx, ui_state *st, const ui_input_frame *in, mt_tick_t tick,
                              mt_tick_t dt) {
    uint16_t delay_ticks;
    uint16_t rate_ticks;
    int up, down, left, right, aux_active, aux_dir;
    ui_key dir_keys[4] = {UI_KEY_UP, UI_KEY_DOWN, UI_KEY_LEFT, UI_KEY_RIGHT};
    int active[4];
    int i;
    uint32_t raw = 0u;
    (void)dt;
    if (!in || !in->hid) {
        ctx->stick.nav_x = 0.0f;
        ctx->stick.nav_y = 0.0f;
        ctx->stick.aux = 0.0f;
        for (i = 0; i < 4; i++)
            ctx->nav_held[i] = 0u;
        ctx->aux_held = 0u;
        return;
    }
    if (!in->hid->connected) {
        ctx->stick.nav_x = 0.0f;
        ctx->stick.nav_y = 0.0f;
        ctx->stick.aux = 0.0f;
        for (i = 0; i < 4; i++)
            ctx->nav_held[i] = 0u;
        ctx->aux_held = 0u;
        return;
    }
    ctx->stick.nav_x = ui_apply_deadzone(in->hid->ch[0], ctx->deadzone);
    ctx->stick.nav_y = ui_apply_deadzone(in->hid->ch[1], ctx->deadzone);
    if (ctx->invert_y)
        ctx->stick.nav_y = -ctx->stick.nav_y;
    ctx->stick.aux = ui_apply_deadzone(in->hid->ch[3], ctx->deadzone);
    raw = in->hid->switches;
    if (raw != ctx->raw_switch_mask) {
        ctx->raw_switch_mask = raw;
        ctx->stick.last_change_tick = tick;
    } else if (ctx->switch_mask_full != raw) {
        if (tick >= ctx->stick.last_change_tick &&
            tick - ctx->stick.last_change_tick >= (30u * MT_TICK_HZ / 1000u)) {
            ctx->switch_mask_full = raw;
            ctx->stick.switch_mask = (uint8_t)(raw & 0xFFu);
            ctx->stick.last_change_tick = tick;
        }
    }
    {
        const ui_screen_info *info = ui_screen_info_get(st->screen);
        int ui_owns = info ? info->owns_sticks : 0;
        int modal =
            (st->modal != (uint8_t)UI_MODAL_NONE && st->modal != (uint8_t)UI_MODAL_ERROR_BANNER);
        if (st->cms_active || (!ui_owns && !modal) || st->screen == UI_SCREEN_CALIBRATION ||
            st->screen == UI_SCREEN_BINDINGS) {
            for (i = 0; i < 4; i++)
                ctx->nav_held[i] = 0u;
            ctx->aux_held = 0u;
            ctx->stick.confirm_held = 0u;
            ctx->stick.back_held = 0u;
            return;
        }
        delay_ticks = (uint16_t)((uint32_t)ctx->repeat_delay_ms * MT_TICK_HZ / 1000u);
        rate_ticks = (uint16_t)((uint32_t)ctx->repeat_rate_ms * MT_TICK_HZ / 1000u);
        if (rate_ticks == 0u)
            rate_ticks = 1u;
        up = ctx->stick.nav_y > 0.45f;
        down = ctx->stick.nav_y < -0.45f;
        left = ctx->stick.nav_x < -0.45f;
        right = ctx->stick.nav_x > 0.45f;
        active[0] = up;
        active[1] = down;
        active[2] = left;
        active[3] = right;
        for (i = 0; i < 4; i++) {
            if (active[i]) {
                if (!ctx->nav_held[i]) {
                    ctx->nav_held[i] = 1u;
                    ctx->nav_next_tick[i] = tick + delay_ticks;
                    (void)ui_handle_key_press(ctx, st, dir_keys[i], 0u, UI_SRC_STICK, tick);
                } else if (tick >= ctx->nav_next_tick[i]) {
                    ctx->nav_next_tick[i] = tick + rate_ticks;
                    (void)ui_handle_key_press(ctx, st, dir_keys[i], 1u, UI_SRC_STICK, tick);
                }
            } else {
                ctx->nav_held[i] = 0u;
            }
        }
        aux_active = ctx->stick.aux > 0.45f || ctx->stick.aux < -0.45f;
        aux_dir = ctx->stick.aux > 0.0f ? 1 : -1;
        if (aux_active) {
            if (!ctx->aux_held) {
                ctx->aux_held = 1u;
                ctx->aux_next_tick = tick + delay_ticks;
                ui_stick_aux_action(ctx, st, aux_dir, tick);
            } else if (tick >= ctx->aux_next_tick) {
                ctx->aux_next_tick = tick + rate_ticks;
                ui_stick_aux_action(ctx, st, aux_dir, tick);
            }
        } else {
            ctx->aux_held = 0u;
        }
        {
            uint32_t sm = ctx->switch_mask_full;
            uint8_t cpos = (uint8_t)((sm >> (UI_SWITCH_CONFIRM_IDX * 2u)) & 3u);
            uint8_t bpos = (uint8_t)((sm >> (UI_SWITCH_BACK_IDX * 2u)) & 3u);
            uint8_t ch = (uint8_t)(cpos >= 1u ? 1u : 0u);
            uint8_t bh = (uint8_t)(bpos >= 1u ? 1u : 0u);
            ctx->stick.confirm_held = ch;
            ctx->stick.back_held = bh;
            if (ch && !ctx->prev_confirm) {
                (void)ui_handle_key_press(ctx, st, UI_KEY_CONFIRM, 0u, UI_SRC_STICK, tick);
            }
            if (bh && !ctx->prev_back) {
                (void)ui_handle_key_press(ctx, st, UI_KEY_BACK, 0u, UI_SRC_STICK, tick);
            }
            ctx->prev_confirm = ch;
            ctx->prev_back = bh;
        }
    }
}

/* ------------------------------------------------------------------ update */

ui_result ui_update(ui_ctx *ctx, ui_state *st, const ui_input_frame *in) {
    mt_tick_t tick;
    mt_tick_t dt;
    if (!ctx || !st || !in)
        return UI_ERR_INVALID;
    if (in->struct_size != (uint32_t)sizeof(ui_input_frame))
        return UI_ERR_INVALID;
    tick = in->tick;
    dt = (tick >= ctx->now_tick) ? (tick - ctx->now_tick) : 0u;
    ctx->now_tick = tick;
    if (ctx->boot_active && tick >= ctx->boot_until_tick)
        ctx->boot_active = 0u;

    /* CMS state */
    if (in->cms_active != st->cms_active) {
        st->cms_active = in->cms_active ? 1u : 0u;
        if (st->cms_active)
            st->flags |= UI_STATE_FLAG_CMS_ACTIVE;
        else
            st->flags &= ~UI_STATE_FLAG_CMS_ACTIVE;
        st->state_rev++;
        ui_input_reset(ctx);
        ui_emit_event(ctx, UI_EVT_VALUE_CHANGED, 0xC0C5u, st->cms_active, tick);
    }
    {
        uint16_t target = st->cms_active ? 255u : 0u;
        if (ctx->cfg.flags & UI_CFG_NO_ANIM)
            st->cms_hint_alpha = target;
        else if (dt > 0u) {
            uint32_t step = (uint32_t)((dt * 255u) / (250u * MT_TICK_HZ / 1000u));
            if (step == 0u)
                step = 1u;
            if (st->cms_hint_alpha < target) {
                if (st->cms_hint_alpha + step >= target)
                    st->cms_hint_alpha = target;
                else
                    st->cms_hint_alpha = (uint16_t)(st->cms_hint_alpha + step);
            } else if (st->cms_hint_alpha > target) {
                if (st->cms_hint_alpha <= step || st->cms_hint_alpha - step <= target)
                    st->cms_hint_alpha = target;
                else
                    st->cms_hint_alpha = (uint16_t)(st->cms_hint_alpha - step);
            }
        }
    }
    /* pad connected */
    if (in->pad_connected)
        st->flags |= UI_STATE_FLAG_PAD_CONNECTED;
    else
        st->flags &= ~UI_STATE_FLAG_PAD_CONNECTED;
    /* window focus auto-pause in flight */
    if (!in->window_focus && st->screen == UI_SCREEN_FLIGHT && !st->cms_active &&
        st->modal == (uint8_t)UI_MODAL_NONE) {
        st->pause_reason = 1u;
        ui_request(ctx, st, UI_REQ_TOGGLE_PAUSE, tick);
        ui_emit_event(ctx, UI_EVT_PAUSE, 1u, 0u, tick);
        (void)ui_go(ctx, st, UI_SCREEN_PAUSE, tick);
        st->pause_reason = 1u;
        st->state_rev++;
    }

    /* snapshot HID channels for rendering */
    if (in->hid && in->hid->connected) {
        ctx->hid_connected = 1u;
        ctx->hid_ch[0] = in->hid->ch[0];
        ctx->hid_ch[1] = in->hid->ch[1];
        ctx->hid_ch[2] = in->hid->ch[2];
        ctx->hid_ch[3] = in->hid->ch[3];
    } else {
        ctx->hid_connected = 0u;
        ctx->hid_ch[0] = ctx->hid_ch[1] = ctx->hid_ch[2] = ctx->hid_ch[3] = 0.0f;
    }
    /* pointer */
    ui_pointer_process(ctx, st, &in->pointer, tick);

    /* calibration / bindings polling */
    if (st->screen == UI_SCREEN_CALIBRATION)
        ui_calibration_update(ctx, st, in, tick);
    if (st->screen == UI_SCREEN_BINDINGS)
        ui_bindings_update(ctx, st, in, tick);

    /* sticks / switches */
    ui_sticks_process(ctx, st, in, tick, dt);

    /* modal line count */
    if (st->modal != (uint8_t)UI_MODAL_NONE) {
        st->modal_text_lines = (uint8_t)ui_modal_line_count(ctx, st);
    } else {
        st->modal_text_lines = 0u;
    }
    /* publish retained state */
    st->stick_mode = ctx->settings.stick_mode;
    st->show_stick_indicators = ctx->settings.show_stick_indicators;
    st->hover_id = st->hover_id;
    st->tip_id = ctx->tip_id;
    st->tip_visible = ctx->tip_visible;
    st->tip_reason = ctx->tip_reason;
    st->lang = (uint8_t)ctx->lang;
    ui_state_sync_meta(ctx, st);
    return UI_OK;
}

/* ------------------------------------------------------------------ nav API */

ui_result ui_input_nav(ui_ctx *ctx, ui_state *st, ui_key key, uint8_t pressed, mt_tick_t tick) {
    int idx = -1;
    mt_tick_t delay_ticks, rate_ticks;
    if (!ctx || !st)
        return UI_ERR_INVALID;
    if ((int)key < 0 || (int)key >= (int)UI_KEY_COUNT)
        return UI_ERR_INVALID;
    if (key == UI_KEY_UP)
        idx = 0;
    else if (key == UI_KEY_DOWN)
        idx = 1;
    else if (key == UI_KEY_LEFT)
        idx = 2;
    else if (key == UI_KEY_RIGHT)
        idx = 3;
    if (!pressed) {
        if (idx >= 0)
            ctx->nav_held[idx] = 0u;
        else if (key == UI_KEY_CONFIRM) {
            ctx->stick.confirm_held = 0u;
        } else if (key == UI_KEY_BACK) {
            ctx->stick.back_held = 0u;
        }
        return UI_OK;
    }
    if (idx >= 0) {
        delay_ticks = (uint16_t)((uint32_t)ctx->repeat_delay_ms * MT_TICK_HZ / 1000u);
        rate_ticks = (uint16_t)((uint32_t)ctx->repeat_rate_ms * MT_TICK_HZ / 1000u);
        if (rate_ticks == 0u)
            rate_ticks = 1u;
        if (!ctx->nav_held[idx]) {
            ctx->nav_held[idx] = 1u;
            ctx->nav_next_tick[idx] = tick + delay_ticks;
            return ui_handle_key_press(ctx, st, key, 0u, UI_SRC_STICK, tick);
        }
        if (tick >= ctx->nav_next_tick[idx]) {
            ctx->nav_next_tick[idx] = tick + rate_ticks;
            return ui_handle_key_press(ctx, st, key, 1u, UI_SRC_STICK, tick);
        }
        return UI_OK;
    }
    return ui_handle_key_press(ctx, st, key, 0u, UI_SRC_API, tick);
}
