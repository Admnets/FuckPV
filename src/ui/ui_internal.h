/* ui_internal.h — private definitions for the ui_layer module (T-074). */
#ifndef UI_INTERNAL_H
#define UI_INTERNAL_H

#include "mt_api/ui_layer.h"
#include "mt_api/render_retro.h"
#include "ui_font_data.h"
#include "ui_ext.h"
#include "ui_gfx.h"

#include <stdint.h>
#include <stddef.h>

#define UI_HIT_MAX 64u
#define UI_SCROLL_COUNT 4u
#define UI_DOUBLE_CLICK_TICKS (400u * MT_TICK_HZ / 1000u)
#define UI_DOUBLE_CLICK_DIST_PX 8
#define UI_TIP_TEXT_CAP 192u
#define UI_FULL_TEXT_CAP 192u
#define UI_BINDING_COUNT 8u
/* T-100 (HR-002-8j): bindings screen geometry/behaviour thresholds. */
#define UI_BIND_AUX_COUNT 12u
#define UI_BIND_AUX_VISIBLE 5u
#define UI_BIND_US_MIN 1000u
#define UI_BIND_US_MAX 2100u
#define UI_BIND_US_STEP 25u
#define UI_BIND_US_MIN_SPAN 50u
#define UI_BIND_RISE_PERMILLE_DEFAULT 150u
#define UI_BIND_AUX_X 784.0f
#define UI_BIND_AUX_Y 368.0f
#define UI_BIND_AUX_W 408.0f
#define UI_BIND_AUX_H 124.0f
#define UI_CAL_STEP_COUNT 6u
#define UI_CAL_EDGE_SPAN_FRAC 0.25f
#define UI_CAL_DIR_HOLD_LEVEL 0.70f
#define UI_CAL_DIR_RELEASE_LEVEL 0.25f
#define UI_CAL_DIR_HOLD_TICKS (250u * MT_TICK_HZ / 1000u)
#define UI_CAL_EDIT_ROWS 12u
#define UI_DETECT_HOLD_TICKS (300u * MT_TICK_HZ / 1000u)
#define UI_DETECT_TIMEOUT_TICKS (10u * MT_TICK_HZ)
#define UI_DETECT_PROGRESS_TICKS (4u * MT_TICK_HZ)
#define UI_BOOT_TICKS (400u * MT_TICK_HZ / 1000u)
#define UI_SWITCH_CONFIRM_IDX 4u
#define UI_SWITCH_BACK_IDX 5u

/* focus-visible list rows per screen/tab */
#define UI_SETTINGS_VISIBLE_ROWS 7u

/* palette (Phosphor / night-crt-osd); packed RR RGBA8 little-endian (R|G<<8|B<<16|A<<24) */
#define UI_RGBA(r, g, b, a)                                                                        \
    ((uint32_t)((uint32_t)(r) | ((uint32_t)(g) << 8) | ((uint32_t)(b) << 16) |                     \
                ((uint32_t)(a) << 24)))
#define UI_COL_BG UI_RGBA(0x05, 0x0a, 0x0c, 0xff)
#define UI_COL_BG2 UI_RGBA(0x08, 0x12, 0x15, 0xff)
#define UI_COL_PANEL UI_RGBA(0x0c, 0x1b, 0x1f, 0xff)
#define UI_COL_PANEL2 UI_RGBA(0x0f, 0x2e, 0x2c, 0xff)
#define UI_COL_LINE UI_RGBA(0x16, 0x36, 0x3c, 0xff)
#define UI_COL_LINE2 UI_RGBA(0x2b, 0x6a, 0x6e, 0xff)
#define UI_COL_HI UI_RGBA(0xd8, 0xf4, 0xec, 0xff)
#define UI_COL_DIM UI_RGBA(0x6e, 0x9a, 0x94, 0xff)
#define UI_COL_OK UI_RGBA(0x35, 0xe2, 0x9a, 0xff)
#define UI_COL_AMBER UI_RGBA(0xff, 0xc2, 0x4d, 0xff)
#define UI_COL_CYAN UI_RGBA(0x4b, 0xe0, 0xff, 0xff)
#define UI_COL_ERR UI_RGBA(0xff, 0x5a, 0x36, 0xff)
#define UI_COL_WARN UI_RGBA(0xff, 0xd2, 0x3f, 0xff)
#define UI_COL_WHITE UI_RGBA(0xff, 0xff, 0xff, 0xff)
#define UI_COL_BLACK UI_RGBA(0x00, 0x00, 0x00, 0xff)
#define UI_COL_VEIL UI_RGBA(0x05, 0x0a, 0x0c, 0xb8)
#define UI_COL_HINTBAR UI_RGBA(0x08, 0x12, 0x15, 0xe0)
#define UI_COL_HUDPLATE UI_RGBA(0x05, 0x0a, 0x0c, 0xd6)
#define UI_COL_OSD_FRAME UI_RGBA(0x05, 0x0a, 0x0c, 0x48)

typedef enum {
    UI_HIT_ROW = 0,
    UI_HIT_BUTTON,
    UI_HIT_TAB,
    UI_HIT_TIP,
    UI_HIT_ACTION,
    UI_HIT_ARROW,
    UI_HIT_SCROLL
} ui_hit_kind;

/* T-085: scrollbar containers (ui_hit.row for UI_HIT_SCROLL). */
#define UI_SCROLL_SETTINGS 1u
#define UI_SCROLL_LICENSES 2u
#define UI_SCROLL_BINDINGS_AUX 3u

typedef struct {
    int arrows;   /* 1 = value row with <- / -> zones */
    int action;   /* 1 = action row (right arrow / confirm) */
    int disabled; /* 1 = read-only/inactive */
    const char *tip_key;
} ui_row_meta;

typedef struct {
    uint32_t id;
    uint16_t kind;
    uint16_t row;
    int16_t aux;
    uint16_t focus_row;
    float x, y, w, h; /* virtual canvas px */
    uint32_t tip_id;
    uint8_t has_tip;
    uint8_t ellipsis;
    uint8_t full_is_key;
    uint8_t reserved;
    char tip_text[UI_TIP_TEXT_CAP];
    char full_text[UI_FULL_TEXT_CAP];
} ui_hit;

typedef struct {
    uint8_t aux;       /* 0..11 AUX channel, 0xFF = unassigned */
    uint8_t positions; /* 2/3 */
    uint16_t lo;
    uint16_t hi;
    uint8_t set;
    uint8_t reserved;
    uint8_t source; /* T-100: HID switch source (0 axis, 1 button) */
    uint8_t index;  /* T-100: axis 0..7 / button 0..31 */
} ui_binding;

struct ui_ctx {
    ui_config cfg;
    ui_theme theme;
    mt_alloc alloc;
    uint8_t has_alloc;
    char last_error[UI_ERROR_CAP];

    ui_lang lang;
    ui_settings settings;

    mt_tick_t now_tick;
    uint8_t debug_overlay;
    uint8_t boot_active;
    mt_tick_t boot_until_tick;
    /* T-149: реальный прогресс загрузки уровня (UI-local, не в ui_state_hash). */
    uint8_t load_active;
    uint8_t load_percent;
    uint8_t load_stage;

    /* input state */
    ui_stick_state stick;
    float deadzone;
    uint16_t repeat_delay_ms;
    uint16_t repeat_rate_ms;
    uint8_t invert_y;
    uint32_t raw_switch_mask;
    uint8_t prev_confirm;
    uint8_t prev_back;
    uint32_t switch_mask_full;
    uint8_t nav_held[4]; /* up, down, left, right */
    mt_tick_t nav_next_tick[4];
    uint8_t aux_held;
    mt_tick_t aux_next_tick;
    uint8_t pointer_connected;
    uint8_t prev_buttons;
    uint32_t last_hover_id;
    float hid_ch[4];
    uint8_t hid_connected;

    /* T-097: pointer double-click state (PP2) and scrollbar drag (8e). */
    uint8_t ptr_click_valid;
    uint32_t ptr_click_id;
    mt_tick_t ptr_click_tick;
    int32_t ptr_click_x, ptr_click_y;
    uint8_t sb_drag_active;
    uint8_t sb_drag_id;
    float sb_drag_grab;
    float sb_top[UI_SCROLL_COUNT];
    float sb_track_h[UI_SCROLL_COUNT];
    float sb_thumb_h[UI_SCROLL_COUNT];

    /* retained focus per screen */
    uint16_t focus_retained[UI_SCREEN_COUNT];
    uint8_t focus_valid[UI_SCREEN_COUNT];

    /* events */
    ui_event events[UI_MAX_EVENTS];
    uint32_t ev_head;
    uint32_t ev_count;

    /* frame build */
    rr_draw_cmd cmds[UI_MAX_CMDS];
    char text[UI_MAX_TEXT_BYTES];
    uint32_t cmd_count;
    uint32_t text_used;
    uint32_t dropped;
    ui_build_stats stats;
    uint8_t built;
    int32_t frame_w, frame_h;
    float scale;
    float off_x, off_y;

    /* hits & tooltip */
    ui_hit hits[UI_HIT_MAX];
    uint32_t hit_count;
    uint32_t hover_id;
    uint32_t tip_id;
    uint8_t tip_visible;
    uint8_t tip_reason;
    char tip_text[UI_TIP_TEXT_CAP];
    uint32_t tip_anchor_id;
    float tip_anchor_x, tip_anchor_y, tip_anchor_w, tip_anchor_h;
    float tip_base_x, tip_base_y;
    float tip_start_mx, tip_start_my;
    int32_t tip_mouse_x, tip_mouse_y;
    uint8_t tip_sticky;
    uint8_t tip_suppressed;

    /* calibration wizard */
    uint8_t cal_running;
    uint8_t cal_step;
    uint8_t cal_status[UI_CAL_STEP_COUNT];
    uint8_t cal_timeout;
    mt_tick_t cal_step_tick;
    hid_calibration cal;
    hid_raw_sample cal_last_raw;
    uint8_t cal_have_raw;
    hid_profile cal_profile;
    uint8_t cal_have_profile;
    uint8_t cal_capture_mask;
    uint8_t cal_edge_seen[HID_MAX_AXES];
    int32_t cal_edge_min[HID_MAX_AXES];
    int32_t cal_edge_max[HID_MAX_AXES];
    uint8_t cal_map_src[4];
    int8_t cal_map_sign[4];
    uint8_t cal_dir_done;
    uint8_t cal_dir_need_release;
    uint8_t cal_dir_cand_axis;
    int8_t cal_dir_cand_sign;
    mt_tick_t cal_dir_cand_tick;
    float cal_dir_cand_val;
    uint8_t cal_edit_row;
    uint8_t cal_profile_dirty;
    mt_tick_t cal_last_raw_tick;
    int16_t cal_drift_permille;
    uint8_t cal_prev_step_emit;
    char hid_device_name[96];
    uint8_t hid_name_resolved;
    uint8_t hid_name_backend;
    /* T-144: статус калибровки активного устройства (UI-local, не в ui_state_hash). */
    uint8_t hid_cal_state;
    uint8_t hid_center_warn;
    uint8_t hid_cal_shared;
    char hid_cal_label[96];
    char hid_cal_key[192];
    /* T-145: статус подключения hot-plug пульта (UI-local, не в ui_state_hash). */
    uint8_t hid_link_state;
    char hid_link_label[96];

    /* bindings / auto-detect */
    ui_binding bindings[UI_BINDING_COUNT];
    uint8_t detect_active;
    uint8_t detect_func;
    uint8_t detect_timeout;
    uint8_t detect_conflict;
    uint32_t detect_prev_switches;
    uint8_t detect_sw_index;
    uint8_t detect_dir;
    uint8_t detect_seen;
    mt_tick_t detect_start_tick;
    mt_tick_t detect_change_tick;
    uint8_t detect_hold_started;
    mt_tick_t detect_hold_tick;
    uint8_t detect_pending_aux;
    uint8_t detect_pending_lo_pos;
    uint8_t detect_pending_hi_pos;

    /* T-100: HR-002-8j bindings — live AUX values, rise detection, range editor. */
    uint8_t bind_aux_scroll;
    uint8_t bind_aux_connected;
    uint8_t bind_dirty;
    uint8_t bind_edit_field; /* 0 = min, 1 = max */
    uint16_t bind_rise_permille;
    float bind_aux_val[UI_BIND_AUX_COUNT];
    float bind_prev_val[UI_BIND_AUX_COUNT];
    float bind_candidate_lo;
    float bind_candidate_hi;
    uint8_t bind_candidate_source;
    uint8_t bind_candidate_index;

    /* flight / results */
    mt_tick_t flight_start_tick;
    uint8_t has_result;
    mt_tick_t last_flight_ticks;

    /* misc settings screen helpers */
    uint8_t a11y_osd_readable;
    uint8_t a11y_flicker_reduce;
    uint8_t a11y_scanlines;
    uint8_t a11y_crt;
    uint8_t a11y_flashes;
    uint8_t licenses_scroll;

    /* T-102: Betaflight Configurator hot-connect state/notice (UI-local; no public
     * contract change, not part of ui_state_hash). */
    uint8_t bf_bridge_available;
    uint8_t bf_bridge_running;
    uint8_t bf_bridge_error;  /* 0 none, 1 port busy, 2 general */
    uint8_t bf_bridge_notice; /* ui_bf_notice */
    uint16_t bf_bridge_port;
    mt_tick_t bf_bridge_notice_until;
    uint32_t bf_bridge_state_rev;

    /* T-114: полные графические настройки/пресет/Custom (UI-local; зеркало
     * settings_graphics.json через ui_gfx_get/set). */
    ui_gfx_settings gfx;
    uint8_t gfx_gpu_tier;
    uint8_t gfx_first_run;
    char gfx_gpu_renderer[96];
    int16_t trim_us;

    /* T-098: VTX power override + read-only drone/preset/Betaflight info. */
    uint8_t vtx_power_dbm;
    uint8_t vtx_power_override;
    uint8_t vtx_preset_dbm;
    char drone_antenna[32];
    char drone_frequency[32];
    char drone_mass_tw[48];
    char drone_pid_rates[64];
    uint8_t drone_info_valid;
    uint8_t drone_pid_valid;

    /* T-085: return to the same settings tab/focus after sub-screens. */
    ui_screen settings_parent;
    uint8_t settings_saved;
    uint8_t settings_tab;
    uint16_t settings_focus;
    uint16_t settings_scroll;

    /* T-085: binding conflict details (AUX channel and reason). */
    uint8_t detect_conflict_aux;
    uint8_t detect_conflict_func;
    uint8_t detect_conflict_reason; /* 0 none, 1 channel busy, 2 channel unknown */

    /* baseline facade */
    mt_tick_t facade_tick;
    uint8_t facade_cms;
    uint8_t facade_focus;
};

/* ---------------------------------------------------------------- helpers */

void ui_set_error(struct ui_ctx *ctx, const char *msg);
void ui_emit_event(struct ui_ctx *ctx, ui_event_type type, uint32_t a, uint32_t b, mt_tick_t tick);
void ui_request(struct ui_ctx *ctx, ui_state *st, uint32_t bit, mt_tick_t tick);
void ui_request_noevent(ui_state *st, uint32_t bit);

/* canonical hash (xxHash64 streaming, same algorithm as core_math mt_xxh64) */
typedef struct {
    uint64_t v1, v2, v3, v4;
    uint64_t total_len;
    uint8_t mem[32];
    uint32_t memsize;
    uint64_t seed;
} ui_xxh_state;

void ui_xxh_init(ui_xxh_state *s, uint64_t seed);
void ui_xxh_update(ui_xxh_state *s, const void *data, size_t len);
uint64_t ui_xxh_digest(ui_xxh_state *s);
void ui_hash_u32(ui_xxh_state *s, uint32_t v);
void ui_hash_u64(ui_xxh_state *s, uint64_t v);
void ui_hash_f32(ui_xxh_state *s, float v);

/* text helpers */
const ui_font_strike_data *ui_font_strike(int strike_index);
int ui_strike_index(float scale, int small);
int ui_glyph_lookup(int strike_index, uint32_t cp);
uint32_t ui_utf8_decode(const char *s, size_t len, size_t *pos);
uint32_t ui_text_advance_phys(int strike_index, const char *utf8, size_t bytes);
void ui_utf8_copy_trunc(int strike_index, const char *src, char *dst, size_t cap, float max_phys,
                        uint8_t *out_truncated);
const char *ui_str_tr(const struct ui_ctx *ctx, const char *key);

/* state helpers */
uint16_t ui_screen_focus_count(const ui_state *st);
uint16_t ui_screen_visible_rows(const ui_state *st);
void ui_state_sync_meta(const struct ui_ctx *ctx, ui_state *st);
void ui_focus_set(struct ui_ctx *ctx, ui_state *st, uint16_t new_focus, mt_tick_t tick);
void ui_focus_move(struct ui_ctx *ctx, ui_state *st, int delta, mt_tick_t tick);
void ui_focus_page(struct ui_ctx *ctx, ui_state *st, int dir, mt_tick_t tick);
uint16_t ui_focus_count_for(ui_screen s, uint8_t tab);
void ui_tab_set(struct ui_ctx *ctx, ui_state *st, uint8_t new_tab, mt_tick_t tick);
void ui_modal_content_info(ui_modal m, const char **title_key, const char **body_key,
                           const char **hint_key);
uint32_t ui_modal_line_count(const struct ui_ctx *ctx, ui_state *st);

/* calibration / bindings / tips input helpers */
void ui_calibration_enter(struct ui_ctx *ctx, ui_state *st, mt_tick_t tick);
void ui_calibration_advance(struct ui_ctx *ctx, ui_state *st, int dir, mt_tick_t tick);
void ui_calibration_next(struct ui_ctx *ctx, ui_state *st, mt_tick_t tick);
void ui_calibration_retry(struct ui_ctx *ctx, ui_state *st, mt_tick_t tick);
void ui_calibration_cancel(struct ui_ctx *ctx, ui_state *st, mt_tick_t tick);
void ui_bindings_enter(struct ui_ctx *ctx, ui_state *st, mt_tick_t tick);
void ui_bindings_start_detect(struct ui_ctx *ctx, ui_state *st, mt_tick_t tick);
void ui_bindings_cancel_detect(struct ui_ctx *ctx, ui_state *st, mt_tick_t tick);
void ui_bindings_confirm(struct ui_ctx *ctx, ui_state *st, mt_tick_t tick);
void ui_bindings_clear(struct ui_ctx *ctx, ui_state *st, mt_tick_t tick);
void ui_bindings_adjust_range(struct ui_ctx *ctx, ui_state *st, uint8_t func, int field, int dir,
                              mt_tick_t tick);
void ui_bindings_set_rise_threshold_permille(struct ui_ctx *ctx, uint16_t permille);
uint16_t ui_bindings_get_rise_threshold_permille(const struct ui_ctx *ctx);
void ui_tip_hide(struct ui_ctx *ctx, uint8_t reason);
void ui_tip_show(struct ui_ctx *ctx, const ui_hit *hit, uint8_t reason, mt_tick_t tick);
void ui_tips_refresh_focus(struct ui_ctx *ctx, const ui_state *st, mt_tick_t tick);
void ui_pointer_click_hit(struct ui_ctx *ctx, ui_state *st, const ui_hit *hit, uint8_t double_click,
                          mt_tick_t tick);

/* drawing (ui_draw.c) */
void ui_draw_frame(struct ui_ctx *ctx, const ui_state *st, const ui_frame_in *in);
void ui_draw_boot(struct ui_ctx *ctx, const ui_state *st, const ui_frame_in *in);

/* settings helpers */
ui_result ui_settings_set_and_apply(struct ui_ctx *ctx, ui_state *st, ui_settings *s,
                                    mt_tick_t tick);
void ui_settings_step(struct ui_ctx *ctx, ui_state *st, uint16_t row, int dir, mt_tick_t tick);
void ui_settings_activate(struct ui_ctx *ctx, ui_state *st, uint16_t row, mt_tick_t tick);

/* calibration/bindings frame update (ui_calib.c) */
void ui_calibration_update(struct ui_ctx *ctx, ui_state *st, const ui_input_frame *in,
                           mt_tick_t tick);
void ui_hid_name_refresh(struct ui_ctx *ctx, mt_tick_t tick);
int ui_cal_next_dir(const struct ui_ctx *ctx);
int ui_cal_profile_get(const struct ui_ctx *ctx, hid_profile *out);
void ui_cal_edit_adjust(struct ui_ctx *ctx, ui_state *st, int edit_row, int dir, mt_tick_t tick);
void ui_cal_profile_reset(struct ui_ctx *ctx, ui_state *st, mt_tick_t tick);
void ui_bindings_update(struct ui_ctx *ctx, ui_state *st, const ui_input_frame *in, mt_tick_t tick);

/* key handling (ui_keys.c) */
ui_result ui_handle_key_press(struct ui_ctx *ctx, ui_state *st, ui_key key, uint8_t repeat,
                              uint8_t source, mt_tick_t tick);
void ui_wheel_step(struct ui_ctx *ctx, ui_state *st, int dir, mt_tick_t tick);
const char *ui_preset_name_key(uint32_t preset_id);
const char *ui_preset_sub_key(uint32_t preset_id);
const char *ui_preset_meta_key(uint32_t preset_id);
void ui_tab_menu_labels(int menu, const char **keys, int *count);

/* shortcuts to current settings row labels/values */
int ui_settings_row_count(int tab);
const char *ui_settings_row_title_key(int tab, uint16_t row);
void ui_settings_row_get(const struct ui_ctx *ctx, const ui_state *st, int tab, uint16_t row,
                         char *buf, size_t cap, ui_row_meta *meta);
int ui_settings_row_is_action(const struct ui_ctx *ctx, const ui_state *st, int tab, uint16_t row);
void ui_settings_apply_action(struct ui_ctx *ctx, ui_state *st, uint16_t row, mt_tick_t tick);
void ui_wheel_scroll(struct ui_ctx *ctx, ui_state *st, int dir, mt_tick_t tick);
void ui_scroll_action(struct ui_ctx *ctx, ui_state *st, uint8_t scroll_id, int dir, int page,
                      uint8_t from_track, mt_tick_t tick);
void ui_scroll_set(struct ui_ctx *ctx, ui_state *st, uint8_t scroll_id, int scroll, mt_tick_t tick);
int ui_text_wrap_lines(const struct ui_ctx *ctx, const char *text, float maxwv, int small);

#endif
