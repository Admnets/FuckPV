/* test_ui_layer.c — unit/contract/golden tests for ui_layer (T-074).
 * Links ui_layer with no GL: mock rr_draw_list + platform_hid stubs.
 */
#include "ui_internal.h"
#include "mt_api/ui_layer.h"
#include "mt_api/core_math.h"
#include "mt_api/platform_hid.h"
#include "mt_api/render_retro.h"
#include "ui_ext.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int checks = 0;
static int fails = 0;

#define CHECK(cond, msg)                                                                           \
    do {                                                                                           \
        checks++;                                                                                  \
        if (!(cond)) {                                                                             \
            printf("FAIL: %s (%s:%d)\n", msg, __FILE__, __LINE__);                                 \
            fails++;                                                                               \
        }                                                                                          \
    } while (0)

#define CHECK_EQ_U(a, b, msg)                                                                      \
    do {                                                                                           \
        unsigned long long _a = (unsigned long long)(a);                                           \
        unsigned long long _b = (unsigned long long)(b);                                           \
        checks++;                                                                                  \
        if (_a != _b) {                                                                            \
            printf("FAIL: %s got=%llu want=%llu (%s:%d)\n", msg, _a, _b, __FILE__, __LINE__);      \
            fails++;                                                                               \
        }                                                                                          \
    } while (0)

/* ------------------------------------------------------------ mock rr_draw_list */

struct rr_draw_list {
    uint32_t count;
    uint32_t text_used;
    uint32_t overflow;
    uint32_t last_text_off;
    uint32_t last_text_len;
    uint32_t cap_used;
    char text_buf[RR_MAX_TEXT_BYTES + 1];
    uint32_t rec_count;
    rr_draw_cmd rec[RR_MAX_DRAW_CMDS];
    char raw_text[RR_MAX_TEXT_BYTES + 1];
};

static struct rr_draw_list g_dl;

struct rr_draw_list *rr_draw_list_begin(rr_pass pass) {
    (void)pass;
    memset(&g_dl, 0, sizeof(g_dl));
    return &g_dl;
}

mt_status rr_draw_list_push(struct rr_draw_list *dl, const rr_draw_cmd *cmd) {
    if (!dl || !cmd)
        return (mt_status)RR_ERR_INVALID;
    if (cmd->struct_size != (uint32_t)sizeof(rr_draw_cmd))
        return (mt_status)RR_ERR_INVALID;
    if (cmd->kind > (uint32_t)RR_CMD_GLYPH)
        return (mt_status)RR_ERR_INVALID;
    if (dl->count >= RR_MAX_DRAW_CMDS) {
        dl->overflow++;
        return (mt_status)RR_ERR_BUDGET;
    }
    if (dl->rec_count < RR_MAX_DRAW_CMDS)
        dl->rec[dl->rec_count++] = *cmd;
    dl->count++;
    return (mt_status)RR_OK;
}

uint32_t rr_draw_list_text(struct rr_draw_list *dl, const char *utf8, size_t len) {
    uint32_t off;
    if (!dl)
        return 0u;
    if (len > (size_t)(RR_MAX_TEXT_BYTES - dl->text_used)) {
        dl->overflow++;
        return 0u;
    }
    off = dl->text_used;
    if (len > 0u && utf8) {
        dl->text_used += (uint32_t)len;
        if (off + (uint32_t)len <= RR_MAX_TEXT_BYTES) {
            memcpy(dl->raw_text + off, utf8, len);
            dl->raw_text[off + (uint32_t)len] = '\0';
        }
        if (dl->cap_used + (uint32_t)len + 1u < (uint32_t)sizeof(dl->text_buf)) {
            memcpy(dl->text_buf + dl->cap_used, utf8, len);
            dl->cap_used += (uint32_t)len;
            dl->text_buf[dl->cap_used++] = '\n';
            dl->text_buf[dl->cap_used] = '\0';
        }
    }
    dl->last_text_off = off;
    dl->last_text_len = (uint32_t)len;
    return off;
}

void rr_draw_list_end(struct rr_draw_list *dl) {
    (void)dl;
}

/* ------------------------------------------------------------ platform_hid stubs */

static hid_profile g_profile;
static int g_profile_present = 1;
static int g_finish_rc = 0;
static int g_raw_count = 0;
static hid_raw_sample g_raws[32];
static uint32_t g_eval_switches = 0u;
static uint32_t g_calib_begin_calls = 0;
static uint32_t g_calib_update_calls = 0;
static uint32_t g_calib_center_calls = 0;
static uint32_t g_calib_finish_calls = 0;
static uint32_t g_set_profile_calls = 0;
static int g_set_profile_rc = 0;
static hid_profile g_last_set_profile;
static hid_status g_hid_status;
static hid_device_info g_hid_dev;
static int g_hid_dev_count = 1;
static int g_hid_enumerate_calls = 0;

void hid_get_status(hid_status *out) {
    if (out)
        *out = g_hid_status;
    g_hid_status.event_flags = 0u;
}

int hid_enumerate(hid_device_info *out, int cap) {
    int n;
    g_hid_enumerate_calls++;
    if (!out || cap <= 0)
        return g_hid_dev_count;
    n = g_hid_dev_count < cap ? g_hid_dev_count : cap;
    if (n > 0)
        memcpy(out, &g_hid_dev, (size_t)n * sizeof(hid_device_info));
    return n;
}

int hid_poll_raw(hid_raw_sample *out, int cap) {
    int n = g_raw_count;
    if (n > cap)
        n = cap;
    if (n > 0 && out)
        memcpy(out, g_raws, (size_t)n * sizeof(hid_raw_sample));
    g_raw_count = 0;
    return n;
}
void hid_calibration_begin(hid_calibration *c) {
    g_calib_begin_calls++;
    if (c)
        memset(c, 0, sizeof(*c));
}
void hid_calibration_update(hid_calibration *c, const hid_raw_sample *r) {
    int i;
    int count;
    if (!c || !r)
        return;
    if (r->flags & HID_RAW_FLAG_DISCONNECT)
        return;
    count = (int)r->axis_count;
    if (count > (int)HID_MAX_AXES)
        count = (int)HID_MAX_AXES;
    if (c->samples == 0u) {
        c->axis_count = (uint8_t)count;
        for (i = 0; i < count; i++) {
            c->min[i] = r->axis_raw[i];
            c->max[i] = r->axis_raw[i];
        }
    } else {
        if (count > (int)c->axis_count)
            count = (int)c->axis_count;
        for (i = 0; i < count; i++) {
            if (r->axis_raw[i] < c->min[i])
                c->min[i] = r->axis_raw[i];
            if (r->axis_raw[i] > c->max[i])
                c->max[i] = r->axis_raw[i];
        }
    }
    c->samples++;
    g_calib_update_calls++;
}
void hid_calibration_capture_center(hid_calibration *c, const hid_raw_sample *r) {
    int i;
    int count;
    if (!c || !r)
        return;
    if (r->flags & HID_RAW_FLAG_DISCONNECT)
        return;
    count = (int)r->axis_count;
    if (count > (int)HID_MAX_AXES)
        count = (int)HID_MAX_AXES;
    if (c->axis_count == 0u)
        c->axis_count = (uint8_t)count;
    if (count > (int)c->axis_count)
        count = (int)c->axis_count;
    for (i = 0; i < count; i++)
        c->center[i] = r->axis_raw[i];
    c->has_center = 1u;
    g_calib_center_calls++;
}
static float stub_norm_axis(int32_t raw, int32_t lmin, int32_t lmax) {
    float x;
    int64_t den = (int64_t)lmax - (int64_t)lmin;
    if (den <= 0)
        return 0.0f;
    x = ((float)((int64_t)raw - (int64_t)lmin) / (float)den) * 2.0f - 1.0f;
    if (x < -1.0f)
        x = -1.0f;
    if (x > 1.0f)
        x = 1.0f;
    return x;
}
int hid_calibration_finish(const hid_calibration *c, const hid_report_layout *layout,
                           hid_profile *p) {
    int cidx;
    int used = 0;
    g_calib_finish_calls++;
    if (g_finish_rc < 0)
        return g_finish_rc;
    if (!c || !layout || !p)
        return -(int)MT_ERR_INVALID;
    if (c->samples == 0u || !c->has_center || c->axis_count == 0u)
        return -(int)MT_ERR_CONFIG;
    if (layout->axis_count == 0u || layout->axis_count > HID_MAX_AXES)
        return -(int)MT_ERR_CONFIG;
    for (cidx = 0; cidx < (int)HID_MAX_CHANNELS; cidx++) {
        int axis = (int)p->src_axis[cidx];
        const hid_axis_field *a;
        if (axis == 0xFF)
            continue;
        if (axis < 0 || axis >= (int)HID_MAX_AXES)
            return -(int)MT_ERR_CONFIG;
        if (axis >= (int)layout->axis_count || axis >= (int)c->axis_count)
            return -(int)MT_ERR_CONFIG;
        a = &layout->axis[axis];
        if (a->logical_max <= a->logical_min)
            return -(int)MT_ERR_CONFIG;
        if (c->max[axis] <= c->min[axis])
            return -(int)MT_ERR_CONFIG;
        if (c->center[axis] < c->min[axis] || c->center[axis] > c->max[axis])
            return -(int)MT_ERR_CONFIG;
        p->min[cidx] = stub_norm_axis(c->min[axis], a->logical_min, a->logical_max);
        p->max[cidx] = stub_norm_axis(c->max[axis], a->logical_min, a->logical_max);
        p->center[cidx] = stub_norm_axis(c->center[axis], a->logical_min, a->logical_max);
        used++;
    }
    if (used == 0)
        return -(int)MT_ERR_CONFIG;
    return 0;
}
int hid_set_profile(const hid_profile *p) {
    g_set_profile_calls++;
    if (g_set_profile_rc < 0)
        return g_set_profile_rc;
    if (!p)
        return -(int)MT_ERR_INVALID;
    g_last_set_profile = *p;
    if (g_profile_present)
        g_profile = *p;
    return 0;
}
const hid_profile *hid_get_profile(void) {
    return g_profile_present ? &g_profile : NULL;
}
uint32_t hid_eval_switches(const hid_profile *p, const float axes_norm[HID_MAX_AXES],
                           uint32_t buttons) {
    (void)p;
    (void)axes_norm;
    (void)buttons;
    return g_eval_switches;
}

/* ------------------------------------------------------------ helpers */

static uint32_t g_alloc_count = 0;
static uint32_t g_free_count = 0;

static void *test_alloc(void *ctx, size_t size, size_t align) {
    (void)ctx;
    (void)align;
    g_alloc_count++;
    return malloc(size);
}
static void test_free(void *ctx, void *ptr) {
    (void)ctx;
    g_free_count++;
    free(ptr);
}

static void reset_stubs(void) {
    memset(&g_profile, 0, sizeof(g_profile));
    g_profile_present = 1;
    g_finish_rc = 0;
    memset(&g_hid_status, 0, sizeof(g_hid_status));
    g_hid_status.struct_size = (uint32_t)sizeof(g_hid_status);
    g_hid_status.connected = 1u;
    g_hid_status.backend = (uint8_t)HID_BACKEND_HIDAPI;
    g_hid_status.flags = HID_STATUS_HAS_SAMPLE;
    memset(&g_hid_dev, 0, sizeof(g_hid_dev));
    g_hid_dev.vendor_id = 0x1209u;
    g_hid_dev.product_id = 0x4F54u;
    g_hid_dev.usage_page = 1u;
    g_hid_dev.usage = 5u;
    g_hid_dev.backend = (uint8_t)HID_BACKEND_HIDAPI;
    snprintf(g_hid_dev.product, sizeof(g_hid_dev.product), "%s", "Test Radio");
    g_hid_dev_count = 1;
    g_hid_enumerate_calls = 0;
    g_raw_count = 0;
    memset(g_raws, 0, sizeof(g_raws));
    g_eval_switches = 0u;
    g_calib_begin_calls = 0;
    g_calib_update_calls = 0;
    g_calib_center_calls = 0;
    g_calib_finish_calls = 0;
    g_set_profile_calls = 0;
    g_set_profile_rc = 0;
    memset(&g_last_set_profile, 0, sizeof(g_last_set_profile));
}

static mt_alloc test_allocator(void) {
    mt_alloc a;
    a.alloc = test_alloc;
    a.free = test_free;
    a.ctx = NULL;
    return a;
}

static void make_input(ui_input_frame *f, mt_tick_t tick) {
    memset(f, 0, sizeof(*f));
    f->struct_size = (uint32_t)sizeof(*f);
    f->tick = tick;
    f->window_focus = 1u;
}

static void send_key(ui_ctx *ctx, ui_state *st, ui_key k, uint8_t pressed, mt_tick_t tick) {
    ui_key_event ev;
    memset(&ev, 0, sizeof(ev));
    ev.struct_size = (uint32_t)sizeof(ev);
    ev.key = k;
    ev.pressed = pressed;
    ev.source = UI_SRC_API;
    ev.tick = tick;
    (void)ui_input_key(ctx, st, &ev);
}

static void tap_key(ui_ctx *ctx, ui_state *st, ui_key k, mt_tick_t tick) {
    send_key(ctx, st, k, 1u, tick);
    send_key(ctx, st, k, 0u, tick);
}

static void update_tick(ui_ctx *ctx, ui_state *st, mt_tick_t tick) {
    ui_input_frame f;
    make_input(&f, tick);
    (void)ui_update(ctx, st, &f);
}

static void push_cal_raw(int32_t a0, int32_t a1, int32_t a2, int32_t a3) {
    hid_raw_sample *r;
    if (g_raw_count >= (int)(sizeof(g_raws) / sizeof(g_raws[0])))
        return;
    r = &g_raws[g_raw_count++];
    memset(r, 0, sizeof(*r));
    r->axis_count = 4u;
    r->axis_raw[0] = a0;
    r->axis_raw[1] = a1;
    r->axis_raw[2] = a2;
    r->axis_raw[3] = a3;
}

static void cal_update(ui_ctx *ctx, ui_state *st, mt_tick_t tick, float c0, float c1, float c2,
                       float c3) {
    mt_input_sample hid;
    ui_input_frame f;
    memset(&hid, 0, sizeof(hid));
    hid.connected = 1u;
    hid.ch[0] = c0;
    hid.ch[1] = c1;
    hid.ch[2] = c2;
    hid.ch[3] = c3;
    make_input(&f, tick);
    f.hid = &hid;
    (void)ui_update(ctx, st, &f);
}

static void setup_cal_profile(void) {
    uint32_t i;
    memset(&g_profile, 0, sizeof(g_profile));
    g_profile.struct_size = (uint32_t)sizeof(g_profile);
    g_profile.format_version = 1u;
    g_profile.channel_count = 4u;
    g_profile.layout.axis_count = 4u;
    for (i = 0u; i < HID_MAX_CHANNELS; i++)
        g_profile.src_axis[i] = 0xFFu;
    for (i = 0u; i < 4u; i++) {
        g_profile.layout.axis[i].usage = (uint16_t)(0x30u + i);
        g_profile.layout.axis[i].bit_size = 16u;
        g_profile.layout.axis[i].logical_min = 0;
        g_profile.layout.axis[i].logical_max = 2047;
        g_profile.src_axis[i] = (uint8_t)i;
        g_profile.rate[i] = 1.0f;
    }
    g_profile_present = 1;
}

static void push_bind_raw8(const int32_t axes[8], uint32_t buttons) {
    hid_raw_sample *r;
    int i;
    if (g_raw_count >= (int)(sizeof(g_raws) / sizeof(g_raws[0])))
        return;
    r = &g_raws[g_raw_count++];
    memset(r, 0, sizeof(*r));
    r->axis_count = 8u;
    for (i = 0; i < 8; i++)
        r->axis_raw[i] = axes ? axes[i] : 1024;
    r->buttons = buttons;
    r->button_count = 32u;
    r->report_len = 19u;
}

static void bind_tick(ui_ctx *ctx, ui_state *st, mt_tick_t tick, const int32_t axes[8],
                      uint32_t buttons) {
    ui_input_frame f;
    push_bind_raw8(axes, buttons);
    make_input(&f, tick);
    (void)ui_update(ctx, st, &f);
}

static void setup_bind_profile(void) {
    int i;
    memset(&g_profile, 0, sizeof(g_profile));
    g_profile.struct_size = (uint32_t)sizeof(g_profile);
    g_profile.format_version = 1u;
    g_profile.channel_count = 8u;
    g_profile.layout.axis_count = 8u;
    for (i = 0; i < 8; i++) {
        g_profile.layout.axis[i].usage = (uint16_t)(0x30 + i);
        g_profile.layout.axis[i].bit_size = 16u;
        g_profile.layout.axis[i].logical_min = 0;
        g_profile.layout.axis[i].logical_max = 2047;
    }
    for (i = 0; i < 16; i++)
        g_profile.src_axis[i] = 0xFFu;
    for (i = 0; i < 4; i++) {
        g_profile.src_axis[i] = (uint8_t)i;
        g_profile.rate[i] = 1.0f;
    }
    g_profile.switch_count = 3u;
    snprintf(g_profile.switches[0].name, sizeof(g_profile.switches[0].name), "%s", "arm");
    g_profile.switches[0].source = 0u;
    g_profile.switches[0].index = 4u;
    g_profile.switches[0].positions = 2u;
    g_profile.switches[0].aux_channel = 0u;
    g_profile.switches[0].threshold_milli[0] = -350;
    g_profile.switches[0].threshold_milli[1] = 350;
    snprintf(g_profile.switches[1].name, sizeof(g_profile.switches[1].name), "%s", "mode");
    g_profile.switches[1].source = 0u;
    g_profile.switches[1].index = 5u;
    g_profile.switches[1].positions = 3u;
    g_profile.switches[1].aux_channel = 1u;
    g_profile.switches[1].threshold_milli[0] = -350;
    g_profile.switches[1].threshold_milli[1] = 350;
    snprintf(g_profile.switches[2].name, sizeof(g_profile.switches[2].name), "%s", "beeper");
    g_profile.switches[2].source = 0u;
    g_profile.switches[2].index = 6u;
    g_profile.switches[2].positions = 2u;
    g_profile.switches[2].aux_channel = 2u;
    g_profile.switches[2].threshold_milli[0] = -350;
    g_profile.switches[2].threshold_milli[1] = 350;
    g_profile_present = 1;
}

static const ui_hit *find_hit(const ui_ctx *ctx, uint32_t id) {
    uint32_t i;
    if (!ctx)
        return NULL;
    for (i = 0u; i < ctx->hit_count; i++) {
        if (ctx->hits[i].id == id)
            return &ctx->hits[i];
    }
    return NULL;
}

static void click_virtual(ui_ctx *ctx, ui_state *st, int x, int y, mt_tick_t tick) {
    ui_input_frame f;
    make_input(&f, tick);
    f.pointer.connected = 1u;
    f.pointer.x_px = x;
    f.pointer.y_px = y;
    f.pointer.buttons = 1u;
    (void)ui_update(ctx, st, &f);
    make_input(&f, tick + 1);
    f.pointer.connected = 1u;
    f.pointer.x_px = x;
    f.pointer.y_px = y;
    f.pointer.buttons = 0u;
    (void)ui_update(ctx, st, &f);
}

static const hid_switch_cfg *find_sw(const hid_profile *p, const char *name) {
    int i;
    if (!p || !name)
        return NULL;
    for (i = 0; i < (int)p->switch_count && i < (int)HID_MAX_SWITCHES; i++) {
        if (strcmp(p->switches[i].name, name) == 0)
            return &p->switches[i];
    }
    return NULL;
}

static int count_white_markers(const struct rr_draw_list *dl) {
    uint32_t i;
    int n = 0;
    for (i = 0u; i < dl->rec_count; i++) {
        const rr_draw_cmd *c = &dl->rec[i];
        if (c->kind == (uint32_t)RR_CMD_QUAD && c->color == UI_COL_WHITE && c->rect[2] > 2.0f &&
            c->rect[2] < 4.0f && c->rect[3] > 16.5f && c->rect[3] < 22.0f)
            n++;
    }
    return n;
}

static uint32_t poll_events(ui_ctx *ctx, ui_event *out, uint32_t cap) {
    return ui_poll_events(ctx, out, cap);
}

static int events_contains(ui_event *ev, uint32_t n, ui_event_type t, uint32_t a) {
    uint32_t i;
    for (i = 0u; i < n; i++) {
        if (ev[i].type == t && (a == 0xFFFFFFFFu || ev[i].a == a))
            return 1;
    }
    return 0;
}

static int events_contains_ab(ui_event *ev, uint32_t n, ui_event_type t, uint32_t a, uint32_t b) {
    uint32_t i;
    for (i = 0u; i < n; i++) {
        if (ev[i].type == t && ev[i].a == a && ev[i].b == b)
            return 1;
    }
    return 0;
}

static void make_frame(ui_frame_in *f, mt_tick_t tick, int32_t w, int32_t h) {
    memset(f, 0, sizeof(*f));
    f->struct_size = (uint32_t)sizeof(*f);
    f->tick = tick;
    f->width = w;
    f->height = h;
    f->flags = UI_FRAME_DRAW_HINTS;
    f->units_aviation = 0u;
    f->perf_fps = 60u;
    f->perf_cpu_us = 350u;
}

static ui_ctx *new_ctx_with_defaults(ui_state *st) {
    ui_config cfg;
    ui_ctx *ctx;
    (void)ui_config_defaults(&cfg);
    ctx = ui_create(&cfg, NULL);
    if (ctx && st)
        (void)ui_state_init(ctx, st);
    return ctx;
}

/* ------------------------------------------------------------ tests */

static void test_header_contract(void) {
    CHECK(UI_LAYER_API_VERSION == 2u, "UI_LAYER_API_VERSION == 2");
    CHECK(UI_SCREEN_CALIBRATION == 9, "UI_SCREEN_CALIBRATION == 9");
    CHECK(UI_SCREEN_BINDINGS == 10, "UI_SCREEN_BINDINGS == 10");
    CHECK(UI_SCREEN_COUNT == 11, "UI_SCREEN_COUNT == 11");
    CHECK(UI_MAX_CMDS == 2048u, "UI_MAX_CMDS == 2048");
    CHECK(UI_MAX_TEXT_BYTES == 8192u, "UI_MAX_TEXT_BYTES == 8192");
    CHECK(UI_REQ_CALIBRATION_BEGIN == (1u << 16), "UI_REQ_CALIBRATION_BEGIN bit");
    CHECK(UI_REQ_SAVE_HID_PROFILE == (1u << 19), "UI_REQ_SAVE_HID_PROFILE bit");
    CHECK(strcmp(ui_screen_id(UI_SCREEN_CALIBRATION), "calibration") == 0, "screen id calibration");
    CHECK(strcmp(ui_screen_id(UI_SCREEN_BINDINGS), "bindings") == 0, "screen id bindings");
    CHECK(ui_screen_info_get(UI_SCREEN_FLIGHT) != NULL, "screen info flight");
    CHECK(ui_screen_info_get(UI_SCREEN_FLIGHT)->owns_sticks == 0u, "flight owns_sticks=0");
    CHECK(ui_screen_info_get(UI_SCREEN_MAIN)->owns_sticks == 1u, "main owns_sticks=1");
    CHECK(ui_screen_info_get((ui_screen)99) == NULL, "invalid screen info NULL");
}

static void test_errors_config_theme(void) {
    ui_config cfg;
    ui_theme th;
    char err[128];
    CHECK(strcmp(ui_error_string(UI_OK), "ok") == 0, "error string ok");
    CHECK(ui_error_string(UI_ERR_BUSY) != NULL, "error string busy");
    CHECK(strcmp(ui_last_error(NULL), "") == 0, "last_error NULL");
    CHECK(ui_config_defaults(NULL) == UI_ERR_INVALID, "config_defaults NULL");
    CHECK(ui_config_defaults(&cfg) == UI_OK, "config_defaults OK");
    CHECK(cfg.width == 1280u && cfg.height == 720u, "config default 1280x720");
    CHECK(cfg.lang == UI_LANG_RU && cfg.hud_scale_pct == 100u, "config default lang/hud");
    CHECK(cfg.safe_area_pct == 5u && cfg.osd_alpha_permille == 800u, "config default safe/osd");
    CHECK(ui_config_validate(&cfg, err, sizeof(err)) == UI_OK, "config validate default");
    cfg.struct_size = 1u;
    CHECK(ui_config_validate(&cfg, err, sizeof(err)) == UI_ERR_INVALID, "config bad size");
    CHECK(err[0] != '\0', "config err set");
    (void)ui_config_defaults(&cfg);
    cfg.width = 100u;
    CHECK(ui_config_validate(&cfg, err, sizeof(err)) == UI_ERR_CONFIG, "config bad width");
    (void)ui_config_defaults(&cfg);
    cfg.hud_scale_pct = 60u;
    CHECK(ui_config_validate(&cfg, err, sizeof(err)) == UI_ERR_CONFIG, "config bad hud scale");
    (void)ui_config_defaults(&cfg);
    cfg.lang = (ui_lang)7;
    CHECK(ui_config_validate(&cfg, err, sizeof(err)) == UI_ERR_INVALID, "config bad lang");
    CHECK(ui_config_validate(NULL, err, sizeof(err)) == UI_ERR_INVALID, "config NULL");

    CHECK(ui_theme_defaults(NULL) == UI_ERR_INVALID, "theme_defaults NULL");
    CHECK(ui_theme_defaults(&th) == UI_OK, "theme_defaults OK");
    CHECK(th.struct_size == (uint32_t)sizeof(ui_theme), "theme struct_size");
    CHECK(th.panel_inset_px == 8.0f && th.font_size_px == 16, "theme defaults");
    CHECK(th.font_atlas_xs == 0u && th.font_atlas_3x == 0u, "theme atlas ids default 0");
}

static void test_formatting_and_tr(void) {
    char b[64];
    CHECK(ui_fmt_int(b, sizeof(b), -12345) == 6 && strcmp(b, "-12345") == 0, "fmt_int negative");
    CHECK(ui_fmt_int(b, sizeof(b), 0) == 1 && strcmp(b, "0") == 0, "fmt_int zero");
    CHECK(ui_fmt_fixed(b, sizeof(b), 3.14159f, 2) == 4 && strcmp(b, "3.14") == 0, "fmt_fixed 3.14");
    CHECK(ui_fmt_fixed(b, sizeof(b), -0.05f, 1) == 4 && strcmp(b, "-0.1") == 0, "fmt_fixed round");
    CHECK(ui_fmt_time(b, sizeof(b), 0u, 1u) == 8 && strcmp(b, "0:00.000") == 0, "fmt_time zero");
    CHECK(ui_fmt_time(b, sizeof(b), 8000u * 83u + 4000u, 1u) == 8 && strcmp(b, "1:23.500") == 0,
          "fmt_time 1:23.500");
    CHECK(ui_fmt_time(b, sizeof(b), 8000u * 83u, 0u) == 4 && strcmp(b, "1:23") == 0,
          "fmt_time no ms");
    CHECK(ui_fmt_speed(b, sizeof(b), 10.0f, 0u) == 8 && strcmp(b, "10.0 m/s") == 0,
          "fmt_speed metric");
    CHECK(ui_fmt_speed(b, sizeof(b), 10.0f, 1u) == 9 && strcmp(b, "36.0 km/h") == 0,
          "fmt_speed aviation");
    CHECK(ui_fmt_mass(b, sizeof(b), 534.74f) == 7 && strcmp(b, "534.7 g") == 0, "fmt_mass");
    CHECK(ui_fmt_cells(b, sizeof(b), 6u) == 2 && strcmp(b, "6S") == 0, "fmt_cells");
    CHECK(ui_fmt_int(NULL, 0, 5) == 0, "fmt null buffer");
    CHECK(strcmp(ui_tr_static(UI_LANG_RU, "menu.flight"), "ПОЛЁТ") == 0, "tr RU menu.flight");
    CHECK(strcmp(ui_tr_static(UI_LANG_EN, "menu.flight"), "FLY") == 0, "tr EN menu.flight");
    CHECK(strcmp(ui_tr_static(UI_LANG_RU, "unknown.key"), "unknown.key") == 0, "tr fallback key");
    CHECK(strcmp(ui_tr_static(UI_LANG_EN, "cal.center_drift_tip"),
                 "Center drift after calibration. Norm ≤ 3 %; if larger, retry step 2.") == 0,
          "tr EN calibration tip");
}

static void test_state_settings(void) {
    ui_config cfg;
    ui_ctx *ctx;
    ui_state st;
    char err[128];
    uint64_t h1, h2;
    char json[1024];
    size_t jl = 0;
    (void)ui_config_defaults(&cfg);
    ctx = ui_create(&cfg, NULL);
    CHECK(ctx != NULL, "ctx create");
    CHECK(ui_state_init(ctx, &st) == UI_OK, "state_init");
    CHECK(st.screen == UI_SCREEN_MAIN && st.focus == 0u, "state initial main focus0");
    CHECK(st.focus_count == 3u && st.visible_rows >= 2u, "state main focus_count/visible");
    CHECK(st.show_stick_indicators == 1u && st.stick_mode == 0u,
          "state v2 defaults stick indicators ON mode2");
    CHECK(ui_state_validate(&st, err, sizeof(err)) == UI_OK, "state valid");
    h1 = ui_state_hash(&st);
    h2 = ui_state_hash(&st);
    CHECK(h1 == h2 && h1 != 0u, "state hash deterministic");
    st.tip_visible = 1u;
    CHECK(ui_state_hash(&st) != h1, "state hash includes v2 tip fields");
    st.tip_visible = 0u;
    st.stick_mode = 2u;
    CHECK(ui_state_hash(&st) != h1, "state hash includes stick_mode");
    st.stick_mode = 0u;
    st.focus = 99u;
    CHECK(ui_state_validate(&st, err, sizeof(err)) == UI_ERR_INVALID, "state invalid focus");
    st.focus = 0u;
    st.visible_rows = 1u;
    CHECK(ui_state_validate(&st, err, sizeof(err)) == UI_ERR_INVALID, "state invalid visible_rows");
    st.visible_rows = 9u;
    st.screen = (ui_screen)42;
    CHECK(ui_state_validate(&st, err, sizeof(err)) == UI_ERR_INVALID, "state invalid screen");
    st.screen = UI_SCREEN_MAIN;
    CHECK(ui_state_validate(NULL, err, sizeof(err)) == UI_ERR_INVALID, "state NULL");

    {
        ui_settings s, d;
        CHECK(ui_settings_defaults(&d) == UI_OK, "settings defaults");
        CHECK(d.lang == 0u && d.hud_scale_pct == 100u && d.osd_alpha_pct == 80u, "settings values");
        CHECK(d.deadzone_permille == 150u && d.repeat_delay_ms == 400u && d.repeat_rate_ms == 90u,
              "settings input defaults");
        CHECK(d.stick_mode == 0u && d.show_stick_indicators == 1u, "settings v2 defaults");
        s = d;
        s.hud_scale_pct = 99u;
        s.osd_alpha_pct = 150u;
        s.deadzone_permille = 10u;
        s.repeat_delay_ms = 9999u;
        s.repeat_rate_ms = 1u;
        s.stick_mode = 9u;
        CHECK(ui_settings_clamp(&s) == UI_OK, "settings clamp");
        CHECK(s.hud_scale_pct == 100u, "clamp hud");
        CHECK(s.osd_alpha_pct == 100u, "clamp osd");
        CHECK(s.deadzone_permille == 50u, "clamp deadzone");
        CHECK(s.repeat_delay_ms == 1500u && s.repeat_rate_ms == 40u, "clamp repeat");
        CHECK(s.stick_mode == 3u, "clamp stick_mode");
        s.show_stick_indicators = 2u;
        (void)ui_settings_clamp(&s);
        CHECK(s.show_stick_indicators == 1u, "clamp indicators bool");
        CHECK(ui_settings_export(&d, json, sizeof(json), &jl) == UI_OK, "settings export");
        CHECK(jl > 0u && strstr(json, "\"stick_mode\": 0") != NULL, "export stick_mode");
        CHECK(strstr(json, "\"show_stick_indicators\": 1") != NULL, "export indicators");
        CHECK(strstr(json, "\"lang\": \"ru\"") != NULL, "export lang");
        CHECK(ui_settings_export(&d, json, 16u, &jl) == UI_ERR_OVERFLOW, "export overflow");
    }
    ui_destroy(ctx);
}

static void test_navigation_and_modals(void) {
    ui_state st;
    ui_ctx *ctx = new_ctx_with_defaults(&st);
    ui_event ev[64];
    uint32_t n;
    (void)poll_events(ctx, ev, 64);
    /* MAIN -> LEVELS */
    tap_key(ctx, &st, UI_KEY_CONFIRM, 100);
    CHECK(st.screen == UI_SCREEN_LEVELS, "MAIN confirm -> LEVELS");
    n = poll_events(ctx, ev, 64);
    CHECK(events_contains(ev, n, UI_EVT_SCREEN_CHANGED, UI_SCREEN_MAIN),
          "SCREEN_CHANGED from MAIN");
    CHECK(st.focus_count == 2u, "LEVELS focus_count 2");
    /* preset cursor (Q/E or TAB_NEXT/TAB_PREV); RIGHT is the start action (HR-001-20) */
    tap_key(ctx, &st, UI_KEY_TAB_NEXT, 110);
    CHECK(st.preset_cursor == 1u, "LEVELS preset cursor next");
    tap_key(ctx, &st, UI_KEY_TAB_PREV, 120);
    CHECK(st.preset_cursor == 0u, "LEVELS preset cursor prev");
    tap_key(ctx, &st, UI_KEY_TAB_NEXT, 130);
    /* start flight by right arrow (action) */
    tap_key(ctx, &st, UI_KEY_RIGHT, 140);
    CHECK(st.screen == UI_SCREEN_FLIGHT, "LEVELS confirm -> FLIGHT");
    CHECK((st.pending_request & UI_REQ_LOAD_LEVEL) != 0u, "request LOAD_LEVEL");
    CHECK((st.pending_request & UI_REQ_START_FLIGHT) != 0u, "request START_FLIGHT");
    CHECK(st.drone_preset_id == 1u, "started preset id 1");
    n = poll_events(ctx, ev, 64);
    CHECK(events_contains(ev, n, UI_EVT_START_FLIGHT, 0u), "START_FLIGHT event");
    st.pending_request = 0u;
    /* skip boot via key */
    tap_key(ctx, &st, UI_KEY_CONFIRM, 150);
    /* pause */
    tap_key(ctx, &st, UI_KEY_PAUSE, 160);
    CHECK(st.screen == UI_SCREEN_PAUSE, "FLIGHT pause -> PAUSE");
    CHECK((st.pending_request & UI_REQ_TOGGLE_PAUSE) != 0u, "request TOGGLE_PAUSE");
    st.pending_request = 0u;
    /* exit row is focus 3 */
    tap_key(ctx, &st, UI_KEY_DOWN, 170);
    tap_key(ctx, &st, UI_KEY_DOWN, 180);
    tap_key(ctx, &st, UI_KEY_DOWN, 190);
    CHECK(st.focus == 3u, "PAUSE focus exit row=3");
    tap_key(ctx, &st, UI_KEY_CONFIRM, 200);
    CHECK(st.modal == (uint8_t)UI_MODAL_CONFIRM_EXIT_FLIGHT, "open exit modal");
    CHECK((st.flags & UI_STATE_FLAG_MODAL_OPEN) != 0u, "modal open flag");
    CHECK(st.dialog_choice == 0u, "modal default focus Cancel");
    CHECK(st.modal_text_lines > 0u, "modal_text_lines set");
    /* Esc cancels modal */
    tap_key(ctx, &st, UI_KEY_BACK, 210);
    CHECK(st.modal == 0u && st.screen == UI_SCREEN_PAUSE, "modal cancel keeps screen");
    n = poll_events(ctx, ev, 64);
    CHECK(events_contains(ev, n, UI_EVT_MODAL_CLOSE, UI_MODAL_CONFIRM_EXIT_FLIGHT),
          "MODAL_CLOSE event");
    /* reopen and confirm */
    tap_key(ctx, &st, UI_KEY_CONFIRM, 220);
    CHECK(st.modal == (uint8_t)UI_MODAL_CONFIRM_EXIT_FLIGHT, "reopen exit modal");
    tap_key(ctx, &st, UI_KEY_RIGHT, 230);
    CHECK(st.dialog_choice == 1u, "modal choice toggled");
    tap_key(ctx, &st, UI_KEY_CONFIRM, 240);
    CHECK(st.modal == 0u, "modal closed confirm");
    CHECK((st.pending_request & UI_REQ_EXIT_FLIGHT) != 0u, "request EXIT_FLIGHT");
    CHECK(st.screen == UI_SCREEN_MAIN, "exit without result -> MAIN");
    st.pending_request = 0u;
    /* MAIN Esc -> quit modal, confirm quit */
    tap_key(ctx, &st, UI_KEY_BACK, 250);
    CHECK(st.modal == (uint8_t)UI_MODAL_CONFIRM_QUIT_APP, "MAIN Esc -> quit modal");
    tap_key(ctx, &st, UI_KEY_RIGHT, 260);
    tap_key(ctx, &st, UI_KEY_CONFIRM, 270);
    CHECK((st.pending_request & UI_REQ_QUIT_APP) != 0u, "request QUIT_APP");
    st.pending_request = 0u;
    /* error banner is non-blocking */
    tap_key(ctx, &st, UI_KEY_BACK, 280); /* opens quit modal again, cancel */
    tap_key(ctx, &st, UI_KEY_BACK, 285);
    CHECK(st.modal == 0u, "quit modal cancelled");
    CHECK(ui_open_modal(ctx, &st, UI_MODAL_ERROR_BANNER, 290) == UI_OK, "open error banner");
    CHECK((st.flags & UI_STATE_FLAG_MODAL_OPEN) == 0u, "error banner not modal-open flag");
    tap_key(ctx, &st, UI_KEY_DOWN, 300);
    CHECK(st.focus > 0u, "focus usable under error banner");
    tap_key(ctx, &st, UI_KEY_BACK, 310);
    CHECK(st.modal == 0u, "error banner closed by Esc");
    /* modal rejected in FLIGHT */
    (void)ui_go(ctx, &st, UI_SCREEN_FLIGHT, 320);
    CHECK(ui_open_modal(ctx, &st, UI_MODAL_CONFIRM_RESTART, 330) == UI_ERR_STATE,
          "modal rejected in FLIGHT");
    ui_destroy(ctx);
}

static void test_settings_navigation(void) {
    ui_state st;
    ui_ctx *ctx = new_ctx_with_defaults(&st);
    ui_event ev[64];
    uint32_t n;
    /* MAIN -> SETTINGS */
    tap_key(ctx, &st, UI_KEY_DOWN, 100);
    tap_key(ctx, &st, UI_KEY_CONFIRM, 110);
    CHECK(st.screen == UI_SCREEN_SETTINGS, "open settings");
    CHECK(st.tab == 0u && st.tab_count == 6u, "settings 6 tabs");
    (void)poll_events(ctx, ev, 64);
    tap_key(ctx, &st, UI_KEY_TAB_NEXT, 120);
    CHECK(st.tab == 1u, "settings tab next");
    n = poll_events(ctx, ev, 64);
    CHECK(events_contains(ev, n, UI_EVT_TAB_CHANGED, 0u), "TAB_CHANGED event");
    tap_key(ctx, &st, UI_KEY_TAB_PREV, 130);
    CHECK(st.tab == 0u, "settings tab prev");
    /* lang toggle on row 0 */
    tap_key(ctx, &st, UI_KEY_RIGHT, 140);
    CHECK(ctx != NULL && ui_get_lang(ctx) == UI_LANG_EN, "settings lang -> EN");
    n = poll_events(ctx, ev, 64);
    CHECK(events_contains(ev, n, UI_EVT_LANG_CHANGED, UI_LANG_EN), "LANG_CHANGED event");
    tap_key(ctx, &st, UI_KEY_RIGHT, 150);
    CHECK(ui_get_lang(ctx) == UI_LANG_RU, "settings lang -> RU");
    /* units / hints */
    tap_key(ctx, &st, UI_KEY_DOWN, 160);
    tap_key(ctx, &st, UI_KEY_RIGHT, 170);
    CHECK((st.flags & UI_STATE_FLAG_DIRTY) != 0u, "dirty flag set");
    tap_key(ctx, &st, UI_KEY_DOWN, 180);
    tap_key(ctx, &st, UI_KEY_RIGHT, 190);
    {
        uint32_t i2;
        int found = 0;
        n = poll_events(ctx, ev, 64);
        for (i2 = 0u; i2 < n; i2++) {
            if (ev[i2].type == UI_EVT_VALUE_CHANGED && ev[i2].a == 0x1002u)
                found = 1;
        }
        CHECK(found, "hints step event");
    }
    /* INPUT tab: stick mode + indicators */
    tap_key(ctx, &st, UI_KEY_TAB_NEXT, 200);
    tap_key(ctx, &st, UI_KEY_TAB_NEXT, 210);
    CHECK(st.tab == 2u, "tab INPUT");
    tap_key(ctx, &st, UI_KEY_DOWN, 220);
    CHECK(st.focus == 1u, "focus stick mode row");
    tap_key(ctx, &st, UI_KEY_RIGHT, 230);
    CHECK(st.stick_mode == 1u, "stick_mode -> Mode1");
    n = poll_events(ctx, ev, 64);
    CHECK(events_contains(ev, n, UI_EVT_STICK_MODE_CHANGED, 1u), "STICK_MODE_CHANGED event");
    /* deadzone row 4 */
    tap_key(ctx, &st, UI_KEY_DOWN, 240);
    tap_key(ctx, &st, UI_KEY_DOWN, 250);
    tap_key(ctx, &st, UI_KEY_DOWN, 260);
    CHECK(st.focus == 4u, "focus deadzone row");
    (void)poll_events(ctx, ev, 64);
    tap_key(ctx, &st, UI_KEY_RIGHT, 270);
    n = poll_events(ctx, ev, 64);
    CHECK(events_contains(ev, n, UI_EVT_VALUE_CHANGED, 0x1204u), "deadzone stepped +5 event");
    tap_key(ctx, &st, UI_KEY_LEFT, 280);
    n = poll_events(ctx, ev, 64);
    CHECK(events_contains(ev, n, UI_EVT_VALUE_CHANGED, 0x1204u), "deadzone stepped -5 event");
    /* T-114: stick indicators live on INTERFACE row 4 (5 rows); A11Y has 2 rows. */
    tap_key(ctx, &st, UI_KEY_TAB_PREV, 285);
    tap_key(ctx, &st, UI_KEY_TAB_PREV, 286);
    CHECK(st.tab == 0u, "back to UI tab");
    CHECK(st.focus_count == 5u, "UI tab 5 rows");
    {
        int i;
        for (i = 0; i < 4; i++)
            tap_key(ctx, &st, UI_KEY_DOWN, 287 + (mt_tick_t)i * 4);
    }
    CHECK(st.focus == 4u, "UI focus stick indicators row");
    (void)poll_events(ctx, ev, 64);
    tap_key(ctx, &st, UI_KEY_RIGHT, 380);
    CHECK(st.show_stick_indicators == 0u, "stick indicators OFF");
    n = poll_events(ctx, ev, 64);
    CHECK(events_contains(ev, n, UI_EVT_STICK_INDICATORS_CHANGED, 0u),
          "STICK_INDICATORS_CHANGED event");
    tap_key(ctx, &st, UI_KEY_TAB_NEXT, 385);
    tap_key(ctx, &st, UI_KEY_TAB_NEXT, 386);
    tap_key(ctx, &st, UI_KEY_TAB_NEXT, 387);
    tap_key(ctx, &st, UI_KEY_TAB_NEXT, 388);
    CHECK(st.tab == 4u && st.focus_count == 2u, "A11Y tab has 2 rows (no duplicates)");
    /* Esc back saves and returns to MAIN */
    st.pending_request = 0u;
    tap_key(ctx, &st, UI_KEY_BACK, 400);
    CHECK(st.screen == UI_SCREEN_MAIN, "settings Esc -> MAIN");
    CHECK((st.pending_request & UI_REQ_SAVE_SETTINGS) != 0u, "request SAVE_SETTINGS");
    CHECK((st.flags & UI_STATE_FLAG_DIRTY) == 0u, "dirty cleared on save");
    ui_destroy(ctx);
}

static int text_line_after(const char *label, char *out, size_t cap) {
    const char *p = g_dl.text_buf;
    size_t ll = strlen(label);
    if (!out || cap == 0u)
        return 0;
    while (p && *p) {
        const char *nl = strchr(p, '\n');
        size_t len = nl ? (size_t)(nl - p) : strlen(p);
        if (len == ll && memcmp(p, label, len) == 0) {
            if (!nl)
                return 0;
            p = nl + 1;
            nl = strchr(p, '\n');
            len = nl ? (size_t)(nl - p) : strlen(p);
            if (len >= cap)
                len = cap - 1u;
            memcpy(out, p, len);
            out[len] = '\0';
            return 1;
        }
        if (!nl)
            break;
        p = nl + 1;
    }
    return 0;
}

static long text_line_index(const char *label) {
    const char *p = g_dl.text_buf;
    size_t ll = strlen(label);
    long idx = 0;
    while (p && *p) {
        const char *nl = strchr(p, '\n');
        size_t len = nl ? (size_t)(nl - p) : strlen(p);
        if (len == ll && memcmp(p, label, len) == 0)
            return idx;
        idx++;
        if (!nl)
            break;
        p = nl + 1;
    }
    return -1;
}

static void cal_feed(ui_ctx *ctx, ui_state *st, mt_tick_t *t, int32_t a0, int32_t a1, int32_t a2,
                     int32_t a3) {
    push_cal_raw(a0, a1, a2, a3);
    cal_update(ctx, st, *t, 0.0f, 0.0f, 0.0f, 0.0f);
    *t += 10;
}

static void cal_feed_hold(ui_ctx *ctx, ui_state *st, mt_tick_t *t, int32_t a0, int32_t a1,
                          int32_t a2, int32_t a3) {
    mt_tick_t hold = (mt_tick_t)((MT_TICK_HZ * 250u) / 1000u) + 100u;
    cal_feed(ctx, st, t, a0, a1, a2, a3);
    *t += hold;
    cal_feed(ctx, st, t, a0, a1, a2, a3);
    cal_feed(ctx, st, t, 1024, 1024, 1024, 1024);
}

static void cal_wizard_to_step5(ui_ctx *ctx, ui_state *st, mt_tick_t *t) {
    tap_key(ctx, st, UI_KEY_CONFIRM, *t);
    *t += 10;
    cal_feed(ctx, st, t, 1024, 1024, 1024, 1024);
    tap_key(ctx, st, UI_KEY_CONFIRM, *t);
    *t += 10;
    cal_feed(ctx, st, t, 0, 2047, 0, 2047);
    cal_feed(ctx, st, t, 2047, 0, 2047, 0);
    tap_key(ctx, st, UI_KEY_CONFIRM, *t);
    *t += 10;
    cal_feed_hold(ctx, st, t, 2047, 1024, 1024, 1024);
    cal_feed_hold(ctx, st, t, 1024, 2047, 1024, 1024);
    cal_feed_hold(ctx, st, t, 1024, 1024, 2047, 1024);
    cal_feed_hold(ctx, st, t, 1024, 1024, 1024, 2047);
    tap_key(ctx, st, UI_KEY_CONFIRM, *t);
    *t += 10;
    tap_key(ctx, st, UI_KEY_CONFIRM, *t);
    *t += 10;
}

static void test_calibration_wizard(void) {
    ui_state st;
    ui_ctx *ctx;
    ui_event ev[128];
    uint32_t n;
    mt_tick_t t = 1000;
    reset_stubs();
    setup_cal_profile();
    ctx = new_ctx_with_defaults(&st);
    /* settings -> INPUT -> calibration action (row 2) */
    tap_key(ctx, &st, UI_KEY_DOWN, t);
    t += 10;
    tap_key(ctx, &st, UI_KEY_CONFIRM, t);
    t += 10;
    tap_key(ctx, &st, UI_KEY_TAB_NEXT, t);
    t += 10;
    tap_key(ctx, &st, UI_KEY_TAB_NEXT, t);
    t += 10;
    CHECK(st.screen == UI_SCREEN_SETTINGS && st.tab == 2u, "settings input tab");
    tap_key(ctx, &st, UI_KEY_DOWN, t);
    t += 10;
    tap_key(ctx, &st, UI_KEY_DOWN, t);
    t += 10;
    CHECK(st.focus == 2u, "focus calibration action row");
    (void)poll_events(ctx, ev, 128);
    tap_key(ctx, &st, UI_KEY_CONFIRM, t);
    t += 10;
    CHECK(st.screen == UI_SCREEN_CALIBRATION, "calibration screen opened");
    CHECK((st.pending_request & UI_REQ_CALIBRATION_BEGIN) != 0u, "request CALIBRATION_BEGIN");
    st.pending_request = 0u;
    n = poll_events(ctx, ev, 128);
    CHECK(events_contains_ab(ev, n, UI_EVT_CALIBRATION_STEP, 0u, 0u), "calibration step 0 event");
    CHECK_EQ_U(g_calib_begin_calls, 1u, "hid_calibration_begin once on enter");
    CHECK(st.focus_count == 4u, "calibration 4 buttons");
    /* step 0 -> 1 */
    tap_key(ctx, &st, UI_KEY_CONFIRM, t);
    t += 10;
    n = poll_events(ctx, ev, 128);
    CHECK(events_contains_ab(ev, n, UI_EVT_CALIBRATION_STEP, 0u, 1u), "step 0 done event");
    CHECK(events_contains_ab(ev, n, UI_EVT_CALIBRATION_STEP, 1u, 0u), "step 1 start event");
    CHECK_EQ_U(g_calib_begin_calls, 1u, "begin not called on 0->1");
    /* step 1 center */
    cal_feed(ctx, &st, &t, 1024, 1024, 1024, 1024);
    CHECK(g_calib_update_calls >= 1u, "calibration update fed at step 1");
    tap_key(ctx, &st, UI_KEY_CONFIRM, t);
    t += 10;
    n = poll_events(ctx, ev, 128);
    CHECK(events_contains_ab(ev, n, UI_EVT_CALIBRATION_STEP, 1u, 1u), "step 1 done event");
    CHECK(events_contains_ab(ev, n, UI_EVT_CALIBRATION_CAPTURE, 0u, 4u), "capture center event");
    CHECK(events_contains_ab(ev, n, UI_EVT_CALIBRATION_STEP, 2u, 0u), "step 2 start event");
    CHECK_EQ_U(g_calib_center_calls, 1u, "capture_center called once");
    /* step 2 extremes: both corners cover all 4 physical axes */
    cal_feed(ctx, &st, &t, 0, 2047, 0, 2047);
    cal_feed(ctx, &st, &t, 2047, 0, 2047, 0);
    n = poll_events(ctx, ev, 128);
    CHECK(events_contains_ab(ev, n, UI_EVT_CALIBRATION_CAPTURE, 1u, 4u), "extremes capture event");
    CHECK(events_contains_ab(ev, n, UI_EVT_CALIBRATION_STEP, 2u, 1u), "step 2 auto done");
    /* T-099 (8i3): no step timeout at all */
    t += 60u * MT_TICK_HZ;
    update_tick(ctx, &st, t);
    t += 10;
    n = poll_events(ctx, ev, 128);
    CHECK(!events_contains_ab(ev, n, UI_EVT_CALIBRATION_STEP, 2u, 2u),
          "no step timeout error after 60 s");
    tap_key(ctx, &st, UI_KEY_CONFIRM, t);
    t += 10;
    n = poll_events(ctx, ev, 128);
    CHECK(events_contains_ab(ev, n, UI_EVT_CALIBRATION_STEP, 3u, 0u), "step 3 start event");
    CHECK_EQ_U(g_calib_begin_calls, 1u, "begin not called on 2->3");
    {
        ui_frame_in cfi;
        make_frame(&cfi, t, 1280, 720);
        CHECK(ui_build(ctx, &st, &cfi) == UI_OK, "build calibration directions");
        (void)rr_draw_list_begin(RR_PASS_UI);
        CHECK(ui_emit(ctx, &g_dl) == UI_OK, "emit calibration directions");
        rr_draw_list_end(&g_dl);
        CHECK(strstr(g_dl.text_buf, "Потяните крен вправо") != NULL,
              "calibration step 3 asks roll right");
    }
    /* T-099 (8i2/8i2-a/Q5): edge capture by hold; arbitrary axis/direction mapping.
     * roll right -> physical axis 2 high; hold is required (no capture at 1500 ticks). */
    cal_feed(ctx, &st, &t, 1024, 1024, 2047, 1024);
    t += 1400;
    cal_feed(ctx, &st, &t, 1024, 1024, 2047, 1024);
    n = poll_events(ctx, ev, 128);
    CHECK(!events_contains_ab(ev, n, UI_EVT_CALIBRATION_CAPTURE, 0u, 1u),
          "no capture before hold threshold");
    t += (mt_tick_t)((MT_TICK_HZ * 250u) / 1000u);
    cal_feed(ctx, &st, &t, 1024, 1024, 2047, 1024);
    n = poll_events(ctx, ev, 128);
    CHECK(events_contains_ab(ev, n, UI_EVT_CALIBRATION_CAPTURE, 0u, 1u),
          "roll right captured on arbitrary axis by hold");
    CHECK(!events_contains_ab(ev, n, UI_EVT_CALIBRATION_STEP, 3u, 1u),
          "step 3 not done after roll only");
    /* release center clears need_release */
    cal_feed(ctx, &st, &t, 1024, 1024, 1024, 1024);
    /* duplicate axis for another direction is rejected */
    cal_feed_hold(ctx, &st, &t, 1024, 1024, 2047, 1024);
    n = poll_events(ctx, ev, 128);
    CHECK(!events_contains_ab(ev, n, UI_EVT_CALIBRATION_CAPTURE, 1u, 2u),
          "same physical axis rejected for another direction");
    /* pitch up -> physical axis 0 low => invert */
    cal_feed_hold(ctx, &st, &t, 0, 1024, 1024, 1024);
    n = poll_events(ctx, ev, 128);
    CHECK(events_contains_ab(ev, n, UI_EVT_CALIBRATION_CAPTURE, 1u, 2u),
          "pitch up captured by hold (inverted axis)");
    /* throttle up -> physical axis 1 high */
    cal_feed_hold(ctx, &st, &t, 1024, 2047, 1024, 1024);
    n = poll_events(ctx, ev, 128);
    CHECK(events_contains_ab(ev, n, UI_EVT_CALIBRATION_CAPTURE, 2u, 3u),
          "throttle up captured by hold on axis 1");
    CHECK(!events_contains_ab(ev, n, UI_EVT_CALIBRATION_STEP, 3u, 1u),
          "step 3 not done after 3 axes");
    /* yaw right -> physical axis 3 low => invert */
    cal_feed_hold(ctx, &st, &t, 1024, 1024, 1024, 0);
    n = poll_events(ctx, ev, 128);
    CHECK(events_contains_ab(ev, n, UI_EVT_CALIBRATION_CAPTURE, 3u, 4u),
          "yaw right captured by hold (inverted axis)");
    CHECK(events_contains_ab(ev, n, UI_EVT_CALIBRATION_STEP, 3u, 1u), "step 3 auto done");
    tap_key(ctx, &st, UI_KEY_CONFIRM, t);
    t += 10;
    n = poll_events(ctx, ev, 128);
    CHECK(events_contains_ab(ev, n, UI_EVT_CALIBRATION_STEP, 4u, 0u), "step 4 start event");
    /* T-099 (8i4/Q10): step 4 per-axis deadzone/trim/invert editing */
    tap_key(ctx, &st, UI_KEY_RIGHT, t);
    t += 10;
    tap_key(ctx, &st, UI_KEY_DOWN, t);
    t += 10;
    tap_key(ctx, &st, UI_KEY_RIGHT, t);
    t += 10;
    tap_key(ctx, &st, UI_KEY_DOWN, t);
    t += 10;
    tap_key(ctx, &st, UI_KEY_RIGHT, t);
    t += 10;
    n = poll_events(ctx, ev, 128);
    CHECK(events_contains_ab(ev, n, UI_EVT_VALUE_CHANGED, 0x8400u, 1u), "step 4 dz edit event");
    CHECK(events_contains_ab(ev, n, UI_EVT_VALUE_CHANGED, 0x8401u, 1u), "step 4 trim edit event");
    CHECK(events_contains_ab(ev, n, UI_EVT_VALUE_CHANGED, 0x8402u, 1u), "step 4 inv edit event");
    tap_key(ctx, &st, UI_KEY_CONFIRM, t);
    t += 10;
    n = poll_events(ctx, ev, 128);
    CHECK(events_contains_ab(ev, n, UI_EVT_CALIBRATION_STEP, 5u, 0u), "step 5 start event");
    CHECK_EQ_U(g_calib_begin_calls, 1u, "begin still once after steps");
    /* step 5 finish/save */
    st.pending_request = 0u;
    (void)poll_events(ctx, ev, 128);
    tap_key(ctx, &st, UI_KEY_CONFIRM, t);
    t += 10;
    CHECK((st.pending_request & UI_REQ_CALIBRATION_SAVE) != 0u, "request CALIBRATION_SAVE");
    CHECK((st.pending_request & UI_REQ_SAVE_HID_PROFILE) != 0u, "request SAVE_HID_PROFILE");
    CHECK(st.screen == UI_SCREEN_SETTINGS, "calibration returns to settings");
    n = poll_events(ctx, ev, 128);
    CHECK(events_contains_ab(ev, n, UI_EVT_CALIBRATION_STEP, 5u, 1u), "step 5 done event");
    CHECK(events_contains_ab(ev, n, UI_EVT_CALIBRATION_COMPLETED, 0u, 0u),
          "calibration completed ok");
    CHECK_EQ_U(g_calib_begin_calls, 1u, "begin once for whole calibration");
    CHECK_EQ_U(g_calib_finish_calls, 1u, "finish called once");
    CHECK_EQ_U(g_set_profile_calls, 1u, "calibrated profile applied");
    CHECK(g_last_set_profile.layout.axis_count == 4u, "calibrated profile keeps layout");
    CHECK(g_last_set_profile.src_axis[0] == 2u && g_last_set_profile.invert[0] == 1u,
          "roll mapped to axis 2 + inversion edit");
    CHECK(g_last_set_profile.src_axis[1] == 0u && g_last_set_profile.invert[1] == 1u,
          "pitch mapped to axis 0 (low = positive)");
    CHECK(g_last_set_profile.src_axis[2] == 1u && g_last_set_profile.invert[2] == 0u,
          "throttle mapped to axis 1");
    CHECK(g_last_set_profile.src_axis[3] == 3u && g_last_set_profile.invert[3] == 1u,
          "yaw mapped to axis 3 (low = positive)");
    CHECK(g_last_set_profile.deadband[0] > 0.009f && g_last_set_profile.deadband[0] < 0.011f,
          "roll deadzone edited per axis");
    CHECK(g_last_set_profile.trim[0] > 0.009f && g_last_set_profile.trim[0] < 0.011f,
          "roll trim edited per axis");
    {
        int ch;
        for (ch = 0; ch < 4; ch++) {
            CHECK(g_last_set_profile.min[ch] <= -0.999f && g_last_set_profile.max[ch] >= 0.999f,
                  "calibrated min/max applied (all axes)");
            CHECK(g_last_set_profile.center[ch] > -0.01f && g_last_set_profile.center[ch] < 0.01f,
                  "calibrated center applied (all axes)");
        }
    }
    /* error path: finish error -> stay on wizard, no save, retry */
    g_finish_rc = -(int)MT_ERR_CONFIG;
    (void)ui_go(ctx, &st, UI_SCREEN_CALIBRATION, t);
    t += 10;
    CHECK_EQ_U(g_calib_begin_calls, 2u, "begin once per new session");
    (void)poll_events(ctx, ev, 128);
    cal_wizard_to_step5(ctx, &st, &t);
    st.pending_request = 0u;
    (void)poll_events(ctx, ev, 128);
    tap_key(ctx, &st, UI_KEY_CONFIRM, t);
    t += 10;
    n = poll_events(ctx, ev, 128);
    CHECK(events_contains_ab(ev, n, UI_EVT_CALIBRATION_STEP, 5u, 2u), "finish error event");
    CHECK(events_contains_ab(ev, n, UI_EVT_CALIBRATION_COMPLETED, 2u, 0u),
          "calibration completed error");
    CHECK(st.screen == UI_SCREEN_CALIBRATION, "finish error stays on wizard");
    CHECK((st.pending_request & UI_REQ_CALIBRATION_SAVE) == 0u, "no save on finish error");
    CHECK_EQ_U(g_calib_begin_calls, 2u, "begin not called on finish error");
    CHECK_EQ_U(g_set_profile_calls, 1u, "profile not applied on finish error");
    g_finish_rc = 0;
    tap_key(ctx, &st, UI_KEY_DOWN, t);
    t += 10;
    tap_key(ctx, &st, UI_KEY_DOWN, t);
    t += 10;
    CHECK(st.focus == 2u, "focus retry button");
    (void)poll_events(ctx, ev, 128);
    tap_key(ctx, &st, UI_KEY_CONFIRM, t);
    t += 10;
    n = poll_events(ctx, ev, 128);
    CHECK(events_contains_ab(ev, n, UI_EVT_CALIBRATION_STEP, 5u, 0u), "retry resets step 5");
    CHECK_EQ_U(g_calib_begin_calls, 2u, "retry does not call begin");
    tap_key(ctx, &st, UI_KEY_UP, t);
    t += 10;
    tap_key(ctx, &st, UI_KEY_UP, t);
    t += 10;
    CHECK(st.focus == 0u, "focus next button");
    st.pending_request = 0u;
    (void)poll_events(ctx, ev, 128);
    tap_key(ctx, &st, UI_KEY_CONFIRM, t);
    t += 10;
    CHECK((st.pending_request & UI_REQ_CALIBRATION_SAVE) != 0u, "save after retry");
    CHECK(st.screen == UI_SCREEN_SETTINGS, "returns to settings after retry");
    n = poll_events(ctx, ev, 128);
    CHECK(events_contains_ab(ev, n, UI_EVT_CALIBRATION_COMPLETED, 0u, 0u),
          "completed ok after retry");
    CHECK_EQ_U(g_calib_begin_calls, 2u, "begin still once after retry");
    CHECK_EQ_U(g_set_profile_calls, 2u, "profile applied after retry");
    /* cancel path */
    (void)ui_go(ctx, &st, UI_SCREEN_CALIBRATION, t);
    t += 10;
    CHECK_EQ_U(g_calib_begin_calls, 3u, "begin once per new session (cancel)");
    st.pending_request = 0u;
    (void)poll_events(ctx, ev, 128);
    tap_key(ctx, &st, UI_KEY_BACK, t);
    t += 10;
    CHECK((st.pending_request & UI_REQ_CALIBRATION_CANCEL) != 0u, "request CALIBRATION_CANCEL");
    CHECK(st.screen == UI_SCREEN_SETTINGS, "cancel returns to settings");
    n = poll_events(ctx, ev, 128);
    CHECK(events_contains_ab(ev, n, UI_EVT_CALIBRATION_COMPLETED, 1u, 0u),
          "calibration completed cancel");
    CHECK_EQ_U(g_calib_begin_calls, 3u, "cancel does not call begin");
    ui_destroy(ctx);
}

static void test_t099_bars_order_and_calibrated_live(void) {
    ui_state st;
    ui_ctx *ctx;
    ui_frame_in fi;
    mt_tick_t t = 1000;
    char val[64];
    long ithr, iyaw;
    reset_stubs();
    setup_cal_profile();
    ctx = new_ctx_with_defaults(&st);
    (void)ui_go(ctx, &st, UI_SCREEN_CALIBRATION, t);
    t += 10;
    tap_key(ctx, &st, UI_KEY_CONFIRM, t); /* step 0 -> 1 */
    t += 10;
    /* raw center offset from logical center: before capture linear norm != 0 */
    cal_feed(ctx, &st, &t, 1200, 1200, 1200, 1200);
    tap_key(ctx, &st, UI_KEY_CONFIRM, t); /* capture center, 1 -> 2 */
    t += 10;
    /* 8i5: live bars immediately central after "set center" */
    make_frame(&fi, t, 1280, 720);
    CHECK(ui_build(ctx, &st, &fi) == UI_OK, "build calibration after center");
    (void)rr_draw_list_begin(RR_PASS_UI);
    CHECK(ui_emit(ctx, &g_dl) == UI_OK, "emit calibration after center");
    rr_draw_list_end(&g_dl);
    CHECK(text_line_after("THR", val, sizeof(val)) && strcmp(val, "1500") == 0,
          "THR bar centered after set center");
    CHECK(text_line_after("YAW", val, sizeof(val)) && strcmp(val, "1500") == 0,
          "YAW bar centered after set center");
    CHECK(text_line_after("ROLL", val, sizeof(val)) && strcmp(val, "1500") == 0,
          "ROLL bar centered after set center");
    CHECK(text_line_after("PITCH", val, sizeof(val)) && strcmp(val, "1500") == 0,
          "PITCH bar centered after set center");
    ithr = text_line_index("THR");
    iyaw = text_line_index("YAW");
    CHECK(ithr >= 0 && iyaw >= 0 && ithr < iyaw, "8i1: THR bar is above YAW bar");
    /* 8i1: moving physical throttle axis (axis 2) moves THR, not YAW */
    cal_feed(ctx, &st, &t, 1200, 1200, 2047, 1200);
    make_frame(&fi, t, 1280, 720);
    (void)ui_build(ctx, &st, &fi);
    (void)rr_draw_list_begin(RR_PASS_UI);
    (void)ui_emit(ctx, &g_dl);
    rr_draw_list_end(&g_dl);
    CHECK(text_line_after("THR", val, sizeof(val)) && strcmp(val, "2000") == 0,
          "THR bar moves with throttle axis");
    CHECK(text_line_after("YAW", val, sizeof(val)) && strcmp(val, "1500") == 0,
          "YAW bar stays centered when throttle moves");
    /* moving physical yaw axis (axis 3) moves YAW bar, not THR */
    cal_feed(ctx, &st, &t, 1200, 1200, 1200, 2047);
    make_frame(&fi, t, 1280, 720);
    (void)ui_build(ctx, &st, &fi);
    (void)rr_draw_list_begin(RR_PASS_UI);
    (void)ui_emit(ctx, &g_dl);
    rr_draw_list_end(&g_dl);
    CHECK(text_line_after("YAW", val, sizeof(val)) && strcmp(val, "2000") == 0,
          "YAW bar moves with yaw axis");
    CHECK(text_line_after("THR", val, sizeof(val)) && strcmp(val, "1500") == 0,
          "THR bar stays centered when yaw moves");
    ui_destroy(ctx);
    /* inversion checkbox effect visible in live bars (yaw channel inverted) */
    reset_stubs();
    setup_cal_profile();
    g_profile.invert[3] = 1u;
    CHECK(hid_set_profile(&g_profile) == 0, "apply invert to active profile");
    ctx = new_ctx_with_defaults(&st);
    (void)ui_go(ctx, &st, UI_SCREEN_CALIBRATION, t);
    t += 10;
    tap_key(ctx, &st, UI_KEY_CONFIRM, t);
    t += 10;
    cal_feed(ctx, &st, &t, 1200, 1200, 1200, 1200);
    tap_key(ctx, &st, UI_KEY_CONFIRM, t);
    t += 10;
    cal_feed(ctx, &st, &t, 1200, 1200, 1200, 2047);
    make_frame(&fi, t, 1280, 720);
    (void)ui_build(ctx, &st, &fi);
    (void)rr_draw_list_begin(RR_PASS_UI);
    (void)ui_emit(ctx, &g_dl);
    rr_draw_list_end(&g_dl);
    CHECK(text_line_after("YAW", val, sizeof(val)) && strcmp(val, "1000") == 0,
          "YAW bar reflects inversion");
    ui_destroy(ctx);
}

static void test_t099_settings_per_axis(void) {
    ui_state st;
    ui_ctx *ctx;
    ui_event ev[64];
    uint32_t n;
    mt_tick_t t = 1000;
    reset_stubs();
    setup_cal_profile();
    ctx = new_ctx_with_defaults(&st);
    (void)ui_go(ctx, &st, UI_SCREEN_SETTINGS, t);
    tap_key(ctx, &st, UI_KEY_TAB_NEXT, t + 10);
    tap_key(ctx, &st, UI_KEY_TAB_NEXT, t + 20);
    CHECK(st.tab == 2u && st.focus_count == 19u, "INPUT tab has 19 rows (no invert stick Y)");
    (void)poll_events(ctx, ev, 64);
    /* row 4: deadzone roll */
    tap_key(ctx, &st, UI_KEY_DOWN, t + 30);
    tap_key(ctx, &st, UI_KEY_DOWN, t + 40);
    tap_key(ctx, &st, UI_KEY_DOWN, t + 50);
    tap_key(ctx, &st, UI_KEY_DOWN, t + 60);
    CHECK(st.focus == 4u, "focus row 4 (deadzone roll)");
    tap_key(ctx, &st, UI_KEY_RIGHT, t + 70);
    CHECK(g_profile.deadband[0] > 0.009f && g_profile.deadband[0] < 0.011f, "roll deadzone +1%");
    CHECK(g_profile.deadband[1] < 0.001f && g_profile.deadband[3] < 0.001f,
          "other axes deadzone unchanged");
    n = poll_events(ctx, ev, 64);
    CHECK(events_contains(ev, n, UI_EVT_VALUE_CHANGED, 0x1204u), "deadzone roll event");
    tap_key(ctx, &st, UI_KEY_DOWN, t + 80);
    tap_key(ctx, &st, UI_KEY_RIGHT, t + 90);
    CHECK(g_profile.deadband[1] > 0.009f, "pitch deadzone separate");
    /* trim roll: rows 8..11 */
    tap_key(ctx, &st, UI_KEY_DOWN, t + 100);
    tap_key(ctx, &st, UI_KEY_DOWN, t + 110);
    tap_key(ctx, &st, UI_KEY_DOWN, t + 120);
    CHECK(st.focus == 8u, "focus row 8 (trim roll)");
    tap_key(ctx, &st, UI_KEY_RIGHT, t + 130);
    CHECK(g_profile.trim[0] > 0.009f && g_profile.trim[0] < 0.011f, "roll trim +1%");
    CHECK(g_profile.trim[1] < 0.001f, "pitch trim unchanged");
    n = poll_events(ctx, ev, 64);
    CHECK(events_contains(ev, n, UI_EVT_VALUE_CHANGED, 0x1208u), "trim roll event");
    tap_key(ctx, &st, UI_KEY_LEFT, t + 140);
    CHECK(g_profile.trim[0] > -0.001f && g_profile.trim[0] < 0.001f, "roll trim back to 0");
    /* inversion roll: rows 12..15 */
    tap_key(ctx, &st, UI_KEY_DOWN, t + 150);
    tap_key(ctx, &st, UI_KEY_DOWN, t + 160);
    tap_key(ctx, &st, UI_KEY_DOWN, t + 170);
    tap_key(ctx, &st, UI_KEY_DOWN, t + 180);
    CHECK(st.focus == 12u, "focus row 12 (invert roll)");
    tap_key(ctx, &st, UI_KEY_RIGHT, t + 190);
    CHECK(g_profile.invert[0] == 1u && g_profile.invert[1] == 0u, "roll inversion separate");
    n = poll_events(ctx, ev, 64);
    CHECK(events_contains(ev, n, UI_EVT_VALUE_CHANGED, 0x120Cu), "invert roll event");
    tap_key(ctx, &st, UI_KEY_RIGHT, t + 200);
    CHECK(g_profile.invert[0] == 0u, "roll inversion toggles off");
    /* reset calibration action row 16 */
    g_profile.deadband[0] = 0.2f;
    g_profile.trim[1] = 0.1f;
    g_profile.invert[2] = 1u;
    g_profile.min[0] = -0.5f;
    g_profile.max[0] = 0.5f;
    g_profile.center[0] = 0.1f;
    {
        int k;
        for (k = 0; k < 4; k++)
            tap_key(ctx, &st, UI_KEY_DOWN, t + 210 + (mt_tick_t)k * 10);
    }
    CHECK(st.focus == 16u, "focus row 16 (reset calibration)");
    st.pending_request = 0u;
    (void)poll_events(ctx, ev, 64);
    tap_key(ctx, &st, UI_KEY_CONFIRM, t + 260);
    CHECK((st.pending_request & (UI_REQ_CALIBRATION_SAVE | UI_REQ_SAVE_HID_PROFILE)) ==
              (UI_REQ_CALIBRATION_SAVE | UI_REQ_SAVE_HID_PROFILE),
          "reset calibration requests save");
    CHECK(g_profile.deadband[0] < 0.001f && g_profile.deadband[1] < 0.001f &&
              g_profile.trim[0] < 0.001f && g_profile.trim[1] < 0.001f,
          "reset calibration clears deadzone/trim");
    CHECK(g_profile.invert[0] == 0u && g_profile.invert[1] == 0u && g_profile.invert[2] == 0u &&
              g_profile.invert[3] == 0u,
          "reset calibration clears inv");
    CHECK(g_profile.min[0] == 0.0f && g_profile.max[0] == 0.0f && g_profile.center[0] == 0.0f,
          "reset calibration clears min/center/max");
    CHECK(g_profile.src_axis[0] == 0u && g_profile.src_axis[1] == 1u &&
              g_profile.src_axis[2] == 2u && g_profile.src_axis[3] == 3u,
          "reset calibration restores default axis mapping");
    n = poll_events(ctx, ev, 64);
    CHECK(events_contains(ev, n, UI_EVT_VALUE_CHANGED, 0x1216u), "reset calibration event");
    /* settings changes save calibration profile on exit */
    st.pending_request = 0u;
    tap_key(ctx, &st, UI_KEY_BACK, t + 300);
    CHECK((st.pending_request & UI_REQ_SAVE_SETTINGS) != 0u, "settings exit requests UI save");
    CHECK((st.pending_request & UI_REQ_SAVE_HID_PROFILE) == 0u,
          "no HID save request after clean reset save");
    /* dirty calibration edit triggers HID profile save on exit */
    (void)ui_go(ctx, &st, UI_SCREEN_SETTINGS, t + 310);
    tap_key(ctx, &st, UI_KEY_TAB_NEXT, t + 320);
    tap_key(ctx, &st, UI_KEY_TAB_NEXT, t + 330);
    tap_key(ctx, &st, UI_KEY_DOWN, t + 340);
    tap_key(ctx, &st, UI_KEY_DOWN, t + 350);
    tap_key(ctx, &st, UI_KEY_DOWN, t + 360);
    tap_key(ctx, &st, UI_KEY_DOWN, t + 370);
    tap_key(ctx, &st, UI_KEY_RIGHT, t + 380);
    st.pending_request = 0u;
    tap_key(ctx, &st, UI_KEY_BACK, t + 390);
    CHECK((st.pending_request & UI_REQ_SAVE_HID_PROFILE) != 0u,
          "dirty per-axis calibration requests HID/calibration save on exit");
    ui_destroy(ctx);
}

static void test_bindings_screen(void) {
    ui_state st;
    ui_ctx *ctx = new_ctx_with_defaults(&st);
    ui_event ev[128];
    uint32_t n;
    ui_input_frame f;
    mt_input_sample hid;
    mt_tick_t t = 5000;
    (void)ui_go(ctx, &st, UI_SCREEN_BINDINGS, t);
    t += 10;
    CHECK(st.screen == UI_SCREEN_BINDINGS && st.focus_count == 8u, "bindings screen 8 functions");
    CHECK(st.focus == 0u, "bindings initial focus ARM");
    /* select FREE AUX row 7 */
    tap_key(ctx, &st, UI_KEY_UP, t);
    t += 10;
    CHECK(st.focus == 7u, "bindings focus wraps to 7");
    (void)poll_events(ctx, ev, 128);
    tap_key(ctx, &st, UI_KEY_CONFIRM, t);
    t += 10;
    n = poll_events(ctx, ev, 128);
    CHECK(events_contains(ev, n, UI_EVT_VALUE_CHANGED, 0x2000u + 7u), "detect started event");
    /* baseline switches=0 */
    memset(&hid, 0, sizeof(hid));
    hid.connected = 1u;
    hid.switches = 0u;
    make_input(&f, t);
    f.hid = &hid;
    (void)ui_update(ctx, &st, &f);
    t += 20;
    /* toggle switch 0 to top (position 2) */
    hid.switches = 2u;
    make_input(&f, t);
    f.hid = &hid;
    (void)ui_update(ctx, &st, &f);
    t += 30;
    /* hold 0.3 s */
    make_input(&f, t + 2500);
    f.hid = &hid;
    (void)ui_update(ctx, &st, &f);
    t += 2600;
    n = poll_events(ctx, ev, 128);
    /* channel 4 (fallback 4+switch) conflicts with BEEPER binding */
    {
        int conflict = 0;
        uint32_t i;
        for (i = 0u; i < n; i++) {
            if (ev[i].type == UI_EVT_VALUE_CHANGED && ev[i].a == 0x2000u + 7u && ev[i].b == 5u)
                conflict = 1;
        }
        CHECK(conflict, "binding conflict detected");
        /* HR-001-17: conflict shows AUX channel + owner + reason and a confirm button */
        {
            ui_frame_in bfi;
            make_frame(&bfi, t, 1280, 720);
            CHECK(ui_build(ctx, &st, &bfi) == UI_OK, "build bindings conflict");
            (void)rr_draw_list_begin(RR_PASS_UI);
            CHECK(ui_emit(ctx, &g_dl) == UI_OK, "emit bindings conflict");
            rr_draw_list_end(&g_dl);
            CHECK(strstr(g_dl.text_buf, "AUX 5") != NULL, "conflict shows AUX channel");
            CHECK(strstr(g_dl.text_buf, "\xd0\xb7\xd0\xb0\xd0\xbd\xd1\x8f\xd1\x82") != NULL,
                  "conflict shows busy reason (RU)");
            CHECK(strstr(g_dl.text_buf, "\xd0\x9f\xd0\x9e\xd0\x94\xd0\xa2\xd0\x92\xd0\x95"
                                        "\xd0\xa0\xd0\x94\xd0\x98\xd0\xa2\xd0\xac") != NULL,
                  "conflict confirm-replace button drawn");
        }
    }
    tap_key(ctx, &st, UI_KEY_CONFIRM, t);
    t += 10;
    n = poll_events(ctx, ev, 128);
    CHECK(events_contains(ev, n, UI_EVT_VALUE_CHANGED, 0x2000u + 7u),
          "binding applied after confirm");
    /* clear binding with Del */
    tap_key(ctx, &st, UI_KEY_DELETE, t);
    t += 10;
    n = poll_events(ctx, ev, 128);
    {
        int cleared = 0;
        uint32_t i;
        for (i = 0u; i < n; i++) {
            if (ev[i].type == UI_EVT_VALUE_CHANGED && ev[i].a == 0x2000u + 7u && ev[i].b == 3u)
                cleared = 1;
        }
        CHECK(cleared, "binding cleared event");
    }
    /* timeout 10 s */
    tap_key(ctx, &st, UI_KEY_CONFIRM, t);
    t += 10;
    (void)poll_events(ctx, ev, 128);
    memset(&hid, 0, sizeof(hid));
    hid.connected = 1u;
    hid.switches = 0u;
    make_input(&f, t);
    f.hid = &hid;
    (void)ui_update(ctx, &st, &f);
    make_input(&f, t + 10u * MT_TICK_HZ + 100u);
    f.hid = &hid;
    (void)ui_update(ctx, &st, &f);
    n = poll_events(ctx, ev, 128);
    {
        int timeout = 0;
        uint32_t i;
        for (i = 0u; i < n; i++) {
            if (ev[i].type == UI_EVT_VALUE_CHANGED && ev[i].a == 0x2000u + 7u && ev[i].b == 4u)
                timeout = 1;
        }
        CHECK(timeout, "binding timeout event");
    }
    tap_key(ctx, &st, UI_KEY_BACK, t + 20);
    ui_destroy(ctx);
}

static void test_tips_and_pointer(void) {
    ui_state st;
    ui_ctx *ctx = new_ctx_with_defaults(&st);
    ui_event ev[64];
    uint32_t n;
    ui_frame_in fi;
    ui_input_frame inp;
    /* settings INPUT tab via keys, build first to register hits */
    (void)ui_go(ctx, &st, UI_SCREEN_SETTINGS, 90);
    tap_key(ctx, &st, UI_KEY_TAB_NEXT, 92);
    tap_key(ctx, &st, UI_KEY_TAB_NEXT, 94);
    CHECK(st.tab == 2u, "tips test INPUT tab");
    make_frame(&fi, 100, 1280, 720);
    CHECK(ui_build(ctx, &st, &fi) == UI_OK, "build settings input");
    (void)poll_events(ctx, ev, 64);
    /* focus row 4 deadzone via down */
    tap_key(ctx, &st, UI_KEY_DOWN, 110);
    tap_key(ctx, &st, UI_KEY_DOWN, 120);
    tap_key(ctx, &st, UI_KEY_DOWN, 130);
    tap_key(ctx, &st, UI_KEY_DOWN, 140);
    CHECK(st.focus == 4u, "focus deadzone row");
    n = poll_events(ctx, ev, 64);
    CHECK(events_contains(ev, n, UI_EVT_TIP_OPEN, 0xFFFFFFFFu), "focus tip open event");
    update_tick(ctx, &st, 150);
    CHECK(st.tip_visible == 1u && st.tip_reason == 1u, "focus tip visible reason=1");
    CHECK(st.tip_id != 0u, "tip_id set");
    /* Esc closes tooltip and suppresses it */
    tap_key(ctx, &st, UI_KEY_BACK, 160);
    update_tick(ctx, &st, 170);
    CHECK(st.tip_visible == 0u, "Esc closes tooltip");
    n = poll_events(ctx, ev, 64);
    CHECK(events_contains(ev, n, UI_EVT_TIP_CLOSE, 0xFFFFFFFFu), "tip close event");
    /* rebuild hits and hover the deadzone row: row hover only, no tip (HR-001-11/21) */
    make_frame(&fi, 180, 1280, 720);
    CHECK(ui_build(ctx, &st, &fi) == UI_OK, "rebuild settings input");
    (void)poll_events(ctx, ev, 64);
    make_input(&inp, 190);
    inp.pointer.connected = 1u;
    inp.pointer.x_px = 200;
    inp.pointer.y_px = 340;
    (void)ui_update(ctx, &st, &inp);
    CHECK(st.hover_id != 0u, "pointer hover row id");
    CHECK(st.tip_visible == 0u, "row hover does not open ? tooltip");
    /* find the ? square inside row 4 and verify tooltip opens only strictly inside it */
    {
        int tip_x = -1;
        int x;
        mt_tick_t tt = 200;
        for (x = 120; x <= 500; x += 2) {
            make_input(&inp, tt++);
            inp.pointer.connected = 1u;
            inp.pointer.x_px = x;
            inp.pointer.y_px = 340;
            (void)ui_update(ctx, &st, &inp);
            if (st.tip_visible == 1u && st.tip_reason == 0u) {
                tip_x = x;
                break;
            }
        }
        CHECK(tip_x >= 0, "hover ? square opens tooltip");
        if (tip_x >= 0) {
            CHECK(st.tip_id != 0u, "hover tip id set");
            n = poll_events(ctx, ev, 64);
            CHECK(events_contains(ev, n, UI_EVT_TIP_OPEN, 0xFFFFFFFFu), "hover tip open event");
            /* leaving the square hides the tip while row stays hovered */
            make_input(&inp, tt + 5);
            inp.pointer.connected = 1u;
            inp.pointer.x_px = 120;
            inp.pointer.y_px = 340;
            (void)ui_update(ctx, &st, &inp);
            CHECK(st.tip_visible == 0u && st.hover_id != 0u, "leave ? square hides hover tip");
        }
    }
    /* leave row -> hover id cleared */
    make_input(&inp, 260);
    inp.pointer.connected = 1u;
    inp.pointer.x_px = 1200;
    inp.pointer.y_px = 700;
    (void)ui_update(ctx, &st, &inp);
    CHECK(st.tip_visible == 0u && st.hover_id == 0u, "hover leave clears hover_id");
    (void)poll_events(ctx, ev, 64);
    /* click on row selects only; value changes only by arrow clicks (HR-001-07) */
    make_input(&inp, 270);
    inp.pointer.connected = 1u;
    inp.pointer.x_px = 200;
    inp.pointer.y_px = 340;
    inp.pointer.buttons = 1u;
    (void)ui_update(ctx, &st, &inp);
    n = poll_events(ctx, ev, 64);
    CHECK(!events_contains(ev, n, UI_EVT_VALUE_CHANGED, 0x1204u),
          "click row does not change value");
    make_input(&inp, 271);
    inp.pointer.connected = 1u;
    inp.pointer.x_px = 200;
    inp.pointer.y_px = 340;
    inp.pointer.buttons = 0u;
    (void)ui_update(ctx, &st, &inp);
    (void)poll_events(ctx, ev, 64);
    /* right arrow zone of row 4: x = 92+600-32 .. +28, y = 322..366 */
    make_input(&inp, 272);
    inp.pointer.connected = 1u;
    inp.pointer.x_px = 670;
    inp.pointer.y_px = 340;
    inp.pointer.buttons = 1u;
    (void)ui_update(ctx, &st, &inp);
    n = poll_events(ctx, ev, 64);
    CHECK(events_contains_ab(ev, n, UI_EVT_VALUE_CHANGED, 0x1204u, 1u),
          "click right arrow increments value");
    make_input(&inp, 273);
    inp.pointer.connected = 1u;
    inp.pointer.x_px = 670;
    inp.pointer.y_px = 340;
    inp.pointer.buttons = 0u;
    (void)ui_update(ctx, &st, &inp);
    (void)poll_events(ctx, ev, 64);
    /* left arrow zone: x = 92+290 .. +28 */
    make_input(&inp, 274);
    inp.pointer.connected = 1u;
    inp.pointer.x_px = 400;
    inp.pointer.y_px = 340;
    inp.pointer.buttons = 1u;
    (void)ui_update(ctx, &st, &inp);
    n = poll_events(ctx, ev, 64);
    CHECK(events_contains_ab(ev, n, UI_EVT_VALUE_CHANGED, 0x1204u, (uint32_t)-1),
          "click left arrow decrements value");
    ui_destroy(ctx);
}

static void test_sticks_and_switches(void) {
    ui_state st;
    ui_ctx *ctx = new_ctx_with_defaults(&st);
    ui_event ev[64];
    uint32_t n;
    ui_input_frame f;
    mt_input_sample hid;
    reset_stubs();
    memset(&hid, 0, sizeof(hid));
    hid.connected = 1u;
    /* below deadzone -> nothing */
    hid.ch[1] = 0.10f;
    make_input(&f, 1000);
    f.hid = &hid;
    (void)ui_update(ctx, &st, &f);
    CHECK(st.focus == 0u, "stick below deadzone ignored");
    /* mid stick cubic curve below threshold */
    hid.ch[1] = 0.50f;
    make_input(&f, 1100);
    f.hid = &hid;
    (void)ui_update(ctx, &st, &f);
    CHECK(st.focus == 0u, "stick cubic curve no move at 0.5");
    /* full up: focus moves 0 -> 2 (wrap) */
    hid.ch[1] = 1.0f;
    make_input(&f, 2000);
    f.hid = &hid;
    (void)ui_update(ctx, &st, &f);
    CHECK(st.focus == 2u, "stick up moves focus (wrap)");
    /* hold repeat after delay 400 ms */
    make_input(&f, 2000 + 3000);
    f.hid = &hid;
    (void)ui_update(ctx, &st, &f);
    CHECK(st.focus == 2u, "no repeat before delay");
    make_input(&f, 2000 + 400u * 8u);
    f.hid = &hid;
    (void)ui_update(ctx, &st, &f);
    CHECK(st.focus == 1u, "repeat after delay");
    /* release */
    hid.ch[1] = 0.0f;
    make_input(&f, 6000);
    f.hid = &hid;
    (void)ui_update(ctx, &st, &f);
    CHECK(st.focus == 1u, "focus stays after release");
    /* switch confirm debounce: switch index 4 pos 2 */
    tap_key(ctx, &st, UI_KEY_UP, 6100);   /* focus back to 0 */
    tap_key(ctx, &st, UI_KEY_DOWN, 6110); /* focus 1 SETTINGS */
    CHECK(st.focus == 1u, "focus settings row");
    hid.switches = (2u << (4u * 2u));
    make_input(&f, 6200);
    f.hid = &hid;
    (void)ui_update(ctx, &st, &f);
    make_input(&f, 6300);
    f.hid = &hid; /* 100 ticks < 240 debounce */
    (void)ui_update(ctx, &st, &f);
    CHECK(st.screen == UI_SCREEN_MAIN, "switch not committed before debounce");
    make_input(&f, 6200 + 240u);
    f.hid = &hid;
    (void)ui_update(ctx, &st, &f);
    CHECK(st.screen == UI_SCREEN_SETTINGS, "switch confirm activates row after debounce");
    /* back switch index 5 */
    hid.switches = (2u << (5u * 2u));
    make_input(&f, 6600);
    f.hid = &hid;
    (void)ui_update(ctx, &st, &f);
    make_input(&f, 6900);
    f.hid = &hid;
    (void)ui_update(ctx, &st, &f);
    CHECK(st.screen == UI_SCREEN_MAIN, "switch back returns MAIN");
    /* invert stick Y */
    {
        ui_settings s;
        (void)ui_settings_defaults(&s);
        s.invert_stick_y = 1u;
        (void)ui_settings_apply(ctx, &st, &s);
    }
    hid.switches = 0u;
    hid.ch[1] = 0.0f;
    make_input(&f, 7000);
    f.hid = &hid;
    (void)ui_update(ctx, &st, &f); /* release */
    hid.ch[1] = 1.0f;
    make_input(&f, 8000);
    f.hid = &hid;
    (void)ui_update(ctx, &st, &f);
    CHECK(st.focus == 1u || st.focus == 2u, "invert Y moves focus down");
    n = poll_events(ctx, ev, 64);
    (void)n;
    ui_destroy(ctx);
}

static void test_build_all_screens_and_golden(void) {
    ui_state st;
    ui_ctx *ctx = new_ctx_with_defaults(&st);
    ui_frame_in fi;
    ui_build_stats stats;
    const ui_screen screens[] = {UI_SCREEN_MAIN,        UI_SCREEN_LEVELS,  UI_SCREEN_GARAGE,
                                 UI_SCREEN_FLIGHT,      UI_SCREEN_PAUSE,   UI_SCREEN_OSD_MENU,
                                 UI_SCREEN_RESULTS,     UI_SCREEN_RECORDS, UI_SCREEN_SETTINGS,
                                 UI_SCREEN_CALIBRATION, UI_SCREEN_BINDINGS};
    int i;
    fc_osd_frame osd;
    memset(&osd, 0, sizeof(osd));
    osd.cols = 30;
    osd.rows = 16;
    osd.seq = 7;
    for (i = 0; i < (int)(sizeof(screens) / sizeof(screens[0])); i++) {
        mt_tick_t kt = 1000;
        ui_state_init(ctx, &st);
        (void)ui_go(ctx, &st, screens[i], kt);
        if (screens[i] == UI_SCREEN_PAUSE)
            tap_key(ctx, &st, UI_KEY_DOWN, kt += 10);
        if (screens[i] == UI_SCREEN_SETTINGS) {
            tap_key(ctx, &st, UI_KEY_TAB_NEXT, kt += 10);
            tap_key(ctx, &st, UI_KEY_TAB_NEXT, kt += 10);
            for (int k = 0; k < 4; k++)
                tap_key(ctx, &st, UI_KEY_DOWN, kt += 10);
        }
        make_frame(&fi, 2000, 1280, 720);
        fi.osd = &osd;
        CHECK(ui_build(ctx, &st, &fi) == UI_OK, "build screen ok");
        ui_build_stats_get(ctx, &stats);
        CHECK(stats.cmds > 0u && stats.cmds <= UI_MAX_CMDS, "screen cmds within budget");
        CHECK(stats.dropped == 0u, "no dropped commands");
        CHECK(stats.texts > 0u && stats.quads > 0u, "screen has text/quads");
        CHECK(stats.text_bytes <= UI_MAX_TEXT_BYTES, "text bytes within limit");
        CHECK(stats.hash != 0u, "screen hash nonzero");
        if (i == 0)
            CHECK(stats.screen == (uint32_t)UI_SCREEN_MAIN, "stats screen MAIN");
        if (i == 3)
            CHECK(stats.screen == (uint32_t)UI_SCREEN_FLIGHT, "stats screen FLIGHT");
    }
    /* screen sizes/scale */
    ui_state_init(ctx, &st);
    make_frame(&fi, 3000, 640, 360);
    fi.osd = NULL;
    CHECK(ui_build(ctx, &st, &fi) == UI_OK, "build 640x360");
    CHECK(ui_ui_scale(ctx) == 0.5f, "scale 0.5 at 640x360");
    {
        float vx = 0.0f, vy = 0.0f;
        ui_map_to_virtual(ctx, 320, 180, &vx, &vy);
        CHECK(vx > 639.0f && vx < 641.0f && vy > 359.0f && vy < 361.0f, "map_to_virtual center");
    }
    {
        ui_config cfg;
        ui_ctx *c2;
        (void)ui_config_defaults(&cfg);
        cfg.width = 1920;
        cfg.height = 1080;
        c2 = ui_create(&cfg, NULL);
        CHECK(c2 != NULL && ui_ui_scale(c2) == 1.5f, "scale 1.5 at 1920");
        ui_destroy(c2);
    }
    /* golden hashes (record mode if 0) */
    {
        static const uint64_t g_main = 0xae53aeae368ab21aULL, g_set_input = 0xfc0244bcc31365a6ULL,
                              g_flight = 0xb598f51b34bb5c97ULL, g_cal = 0x12a23ee2393df1a1ULL,
                              g_bind = 0xec6720fa4ad8f336ULL, g_modal = 0xd5ad499059fa2296ULL,
                              g_640 = 0x66ebbbced466c6a9ULL;
        ui_state_init(ctx, &st);
        make_frame(&fi, 1000, 1280, 720);
        (void)ui_build(ctx, &st, &fi);
        ui_build_stats_get(ctx, &stats);
        if (g_main == 0)
            printf("GOLDEN main=0x%016llx\n", (unsigned long long)stats.hash);
        else
            CHECK(stats.hash == g_main, "golden MAIN 1280 hash");
        /* settings input */
        ui_state_init(ctx, &st);
        (void)ui_go(ctx, &st, UI_SCREEN_SETTINGS, 1000);
        tap_key(ctx, &st, UI_KEY_TAB_NEXT, 1002);
        tap_key(ctx, &st, UI_KEY_TAB_NEXT, 1004);
        tap_key(ctx, &st, UI_KEY_DOWN, 1006);
        tap_key(ctx, &st, UI_KEY_DOWN, 1008);
        tap_key(ctx, &st, UI_KEY_DOWN, 1010);
        tap_key(ctx, &st, UI_KEY_DOWN, 1012);
        make_frame(&fi, 1020, 1280, 720);
        (void)ui_build(ctx, &st, &fi);
        ui_build_stats_get(ctx, &stats);
        if (g_set_input == 0)
            printf("GOLDEN set_input=0x%016llx\n", (unsigned long long)stats.hash);
        else
            CHECK(stats.hash == g_set_input, "golden SETTINGS_INPUT hash");
        /* flight HUD */
        ui_state_init(ctx, &st);
        (void)ui_go(ctx, &st, UI_SCREEN_FLIGHT, 1000);
        st.level_id = 0u;
        st.drone_preset_id = 1u;
        make_frame(&fi, 1000, 1280, 720);
        fi.osd = &osd;
        (void)ui_build(ctx, &st, &fi);
        ui_build_stats_get(ctx, &stats);
        if (g_flight == 0)
            printf("GOLDEN flight=0x%016llx\n", (unsigned long long)stats.hash);
        else
            CHECK(stats.hash == g_flight, "golden FLIGHT hash");
        /* calibration */
        ui_state_init(ctx, &st);
        (void)ui_go(ctx, &st, UI_SCREEN_CALIBRATION, 1000);
        make_frame(&fi, 1000, 1280, 720);
        fi.osd = NULL;
        (void)ui_build(ctx, &st, &fi);
        ui_build_stats_get(ctx, &stats);
        if (g_cal == 0)
            printf("GOLDEN cal=0x%016llx\n", (unsigned long long)stats.hash);
        else
            CHECK(stats.hash == g_cal, "golden CALIBRATION hash");
        /* bindings */
        ui_state_init(ctx, &st);
        (void)ui_go(ctx, &st, UI_SCREEN_BINDINGS, 1000);
        make_frame(&fi, 1000, 1280, 720);
        (void)ui_build(ctx, &st, &fi);
        ui_build_stats_get(ctx, &stats);
        if (g_bind == 0)
            printf("GOLDEN bind=0x%016llx\n", (unsigned long long)stats.hash);
        else
            CHECK(stats.hash == g_bind, "golden BINDINGS hash");
        /* modal */
        ui_state_init(ctx, &st);
        (void)ui_open_modal(ctx, &st, UI_MODAL_CONFIRM_QUIT_APP, 1000);
        make_frame(&fi, 1000, 1280, 720);
        (void)ui_build(ctx, &st, &fi);
        ui_build_stats_get(ctx, &stats);
        if (g_modal == 0)
            printf("GOLDEN modal=0x%016llx\n", (unsigned long long)stats.hash);
        else
            CHECK(stats.hash == g_modal, "golden MODAL hash");
        /* 640 main */
        ui_state_init(ctx, &st);
        make_frame(&fi, 1000, 640, 360);
        (void)ui_build(ctx, &st, &fi);
        ui_build_stats_get(ctx, &stats);
        if (g_640 == 0)
            printf("GOLDEN main640=0x%016llx\n", (unsigned long long)stats.hash);
        else
            CHECK(stats.hash == g_640, "golden MAIN 640 hash");
    }
    /* determinism: build twice identical */
    {
        ui_build_stats a, b;
        ui_state_init(ctx, &st);
        make_frame(&fi, 1000, 1280, 720);
        (void)ui_build(ctx, &st, &fi);
        ui_build_stats_get(ctx, &a);
        (void)ui_build(ctx, &st, &fi);
        ui_build_stats_get(ctx, &b);
        CHECK(a.hash == b.hash && a.cmds == b.cmds, "build deterministic x2");
    }
    ui_destroy(ctx);
}

static void test_overlays_and_sticks_build(void) {
    ui_state st;
    ui_ctx *ctx = new_ctx_with_defaults(&st);
    ui_frame_in fi;
    ui_build_stats s1, s2;
    ui_input_frame inp;
    mt_input_sample hid;
    /* stick indicators toggle changes FLIGHT hash */
    ui_state_init(ctx, &st);
    (void)ui_go(ctx, &st, UI_SCREEN_FLIGHT, 1000);
    memset(&hid, 0, sizeof(hid));
    hid.connected = 1u;
    hid.ch[0] = 0.4f;
    hid.ch[1] = -0.3f;
    hid.ch[2] = 0.7f;
    hid.ch[3] = 0.1f;
    make_input(&inp, 1100);
    inp.hid = &hid;
    (void)ui_update(ctx, &st, &inp);
    make_frame(&fi, 1100, 1280, 720);
    (void)ui_build(ctx, &st, &fi);
    ui_build_stats_get(ctx, &s1);
    CHECK(st.show_stick_indicators == 1u, "indicators on by default");
    {
        ui_settings s;
        (void)ui_settings_defaults(&s);
        s.show_stick_indicators = 0u;
        (void)ui_settings_apply(ctx, &st, &s);
    }
    (void)ui_build(ctx, &st, &fi);
    ui_build_stats_get(ctx, &s2);
    CHECK(s1.hash != s2.hash, "stick indicators layer changes FLIGHT frame");
    /* mode change changes indicator layout hash */
    {
        ui_settings s;
        (void)ui_settings_defaults(&s);
        s.stick_mode = 1u;
        (void)ui_settings_apply(ctx, &st, &s);
    }
    (void)ui_build(ctx, &st, &fi);
    ui_build_stats_get(ctx, &s2);
    CHECK(s1.hash != s2.hash || s1.cmds > 0u, "stick mode affects frame (sanity)");
    /* stick_mode field published */
    update_tick(ctx, &st, 1200);
    CHECK(st.stick_mode == 1u, "state.stick_mode published");
    /* debug overlay adds commands */
    {
        uint32_t base_cmds;
        ui_state_init(ctx, &st);
        make_frame(&fi, 1000, 1280, 720);
        (void)ui_build(ctx, &st, &fi);
        ui_build_stats_get(ctx, &s1);
        base_cmds = s1.cmds;
        fi.flags |= UI_FRAME_DEBUG_STATS;
        (void)ui_build(ctx, &st, &fi);
        ui_build_stats_get(ctx, &s2);
        CHECK(s2.cmds > base_cmds, "debug overlay adds commands");
        /* boot overlay draws when entering flight through LEVELS within boot window */
        ui_state_init(ctx, &st);
        tap_key(ctx, &st, UI_KEY_CONFIRM, 2000); /* MAIN -> LEVELS */
        tap_key(ctx, &st, UI_KEY_CONFIRM, 2010); /* LEVELS -> FLIGHT (boot) */
        CHECK(st.screen == UI_SCREEN_FLIGHT, "boot test entered FLIGHT");
        make_frame(&fi, 2100, 1280, 720);
        fi.osd = NULL;
        (void)ui_build(ctx, &st, &fi);
        ui_build_stats_get(ctx, &s1);
        CHECK(s1.cmds > 0u, "boot screen builds");
        tap_key(ctx, &st, UI_KEY_CONFIRM, 2200); /* skip boot */
        make_frame(&fi, 2300, 1280, 720);
        (void)ui_build(ctx, &st, &fi);
        ui_build_stats_get(ctx, &s2);
        CHECK(s1.hash != s2.hash, "boot differs from HUD");
    }
    ui_destroy(ctx);
}

static void test_emit_and_facade(void) {
    ui_state st;
    ui_ctx *ctx = new_ctx_with_defaults(&st);
    ui_frame_in fi;
    ui_build_stats stats;
    rr_draw_list *dl;
    ui_result r;
    make_frame(&fi, 1000, 1280, 720);
    CHECK(ui_emit(ctx, NULL) == UI_ERR_INVALID, "emit NULL list invalid");
    CHECK(ui_emit(ctx, &g_dl) == UI_ERR_STATE, "emit before build -> STATE");
    CHECK(ui_build(ctx, &st, &fi) == UI_OK, "build for emit");
    ui_build_stats_get(ctx, &stats);
    dl = rr_draw_list_begin(RR_PASS_UI);
    CHECK(dl != NULL, "mock dl begin");
    r = ui_emit(ctx, dl);
    CHECK(r == UI_OK, "emit OK");
    CHECK_EQ_U(g_dl.count, stats.cmds, "emitted commands == stats.cmds");
    CHECK_EQ_U(g_dl.text_used, stats.text_bytes, "emitted text bytes == stats.text_bytes");
    CHECK(g_dl.overflow == 0u, "no rr list overflow");
    rr_draw_list_end(dl);
    /* render_frame */
    dl = rr_draw_list_begin(RR_PASS_UI);
    r = ui_render_frame(ctx, &st, &fi, dl);
    CHECK(r == UI_OK, "render_frame OK");
    CHECK_EQ_U(g_dl.count, stats.cmds, "render_frame command count");
    rr_draw_list_end(dl);
    CHECK(ui_render_frame(ctx, &st, &fi, NULL) == UI_ERR_INVALID, "render_frame NULL list");
    ui_destroy(ctx);

    /* facade */
    {
        ui_config cfg;
        (void)ui_config_defaults(&cfg);
        CHECK(ui_init(&cfg) == 0, "ui_init OK");
        CHECK(ui_facade_ctx() != NULL, "facade ctx non-null");
        ui_shutdown();
        CHECK(ui_facade_ctx() == NULL, "facade ctx null after shutdown");
        CHECK(ui_init(&cfg) == 0, "ui_init again OK");
        {
            ui_state fs;
            mt_input_sample smp;
            memset(&smp, 0, sizeof(smp));
            smp.connected = 1u;
            (void)ui_state_init(ui_facade_ctx(), &fs);
            ui_facade_tick(500, 0, 1);
            ui_input(&smp, &fs);
            ui_render(&fs, NULL, NULL);
            CHECK(g_dl.count > 0u, "facade ui_render emitted commands");
        }
        ui_shutdown();
    }
}

static void test_pressure_and_alloc(void) {
    ui_config cfg;
    ui_state st;
    ui_ctx *ctx;
    ui_frame_in fi;
    ui_build_stats st1;
    mt_alloc a = test_allocator();
    uint32_t alloc_before;
    (void)ui_config_defaults(&cfg);
    ctx = ui_create(&cfg, &a);
    CHECK(ctx != NULL, "ctx with custom alloc");
    CHECK(g_alloc_count == 1u, "one alloc for ctx");
    CHECK(ui_state_init(ctx, &st) == UI_OK, "state_init alloc ctx");
    alloc_before = g_alloc_count;
    make_frame(&fi, 1000, 1280, 720);
    CHECK(ui_build(ctx, &st, &fi) == UI_OK, "build no alloc");
    {
        ui_input_frame inp;
        ui_input_frame in2;
        make_input(&inp, 1000);
        (void)ui_update(ctx, &st, &inp);
        make_input(&in2, 1000);
        memcpy(&st, &st, 0);
        (void)ui_update(ctx, &st, &in2);
    }
    tap_key(ctx, &st, UI_KEY_DOWN, 1010);
    ui_build_stats_get(ctx, &st1);
    CHECK(st1.cmds > 0u, "stats after build");
    CHECK_EQ_U(g_alloc_count, alloc_before, "0 allocations in update/input/build");
    /* pressure non-strict: drops and returns OK */
    CHECK(ui_test_pressure(ctx, UI_MAX_CMDS) == UI_OK, "pressure non-strict OK");
    ui_build_stats_get(ctx, &st1);
    CHECK(st1.dropped > 0u, "pressure dropped > 0");
    CHECK(ui_test_pending_cmds(ctx) == UI_MAX_CMDS, "pending cmds capped at UI_MAX_CMDS");
    /* strict: returns overflow */
    cfg.flags = UI_CFG_STRICT_CMDS;
    {
        ui_ctx *c2 = ui_create(&cfg, NULL);
        ui_state s2;
        CHECK(c2 != NULL, "strict ctx");
        (void)ui_state_init(c2, &s2);
        (void)ui_build(c2, &s2, &fi);
        CHECK(ui_test_pressure(c2, UI_MAX_CMDS) == UI_ERR_OVERFLOW, "pressure strict overflow");
        ui_destroy(c2);
    }
    CHECK_EQ_U(g_alloc_count, alloc_before, "still 0 hot-path allocations");
    ui_destroy(ctx);
    CHECK(g_alloc_count == g_free_count, "alloc/free balanced");
}

static void test_t098_gfx_drone_settings(void) {
    ui_state st;
    ui_ctx *ctx = new_ctx_with_defaults(&st);
    ui_event ev[256];
    ui_build_stats s1, s2;
    ui_frame_in fi;
    ui_gfx_settings g, gd;
    ui_vtx_settings vx;
    ui_drone_info di, di2;
    char val[160];
    ui_row_meta meta;
    uint32_t n;
    int i;
    int w = 0, h = 0;
    uint8_t idx = 0;

    ui_gfx_defaults(&gd);
    ui_gfx_get(ctx, &g);
    CHECK(memcmp(&g, &gd, sizeof(g)) == 0, "T-114: gfx defaults in ctx = Performance");
    CHECK(g.preset == 0u && g.internal_scale_pct == 25u && g.vis_mode == 3u,
          "T-114: defaults Performance/25%/contrast_presharp");
    CHECK(ui_gfx_resolution_get(1, &w, &h) && w == 1600 && h == 900,
          "T-114: resolution get 1600x900");
    CHECK(ui_gfx_resolution_find(1920, 1080, &idx) && idx == 2u, "T-114: resolution find");
    CHECK(ui_gfx_quality_scale_pct(0) == 75 && ui_gfx_quality_scale_pct(1) == 100 &&
              ui_gfx_quality_scale_pct(2) == 125,
          "T-114: legacy quality scale 75/100/125");
    CHECK(ui_gfx_window_mode_parse("borderless", &idx) && idx == 1u &&
              ui_gfx_window_mode_parse("full", &idx) && idx == 2u,
          "T-114: window mode parse");
    CHECK(ui_gfx_quality_parse("high", &idx) && idx == 2u &&
              ui_gfx_vis_mode_parse("contrast_presharp", &idx) && idx == 3u,
          "T-114: quality/vis parse");
    CHECK(strcmp(ui_gfx_window_mode_name(1), "borderless") == 0 &&
              strcmp(ui_gfx_quality_name(0), "low") == 0 &&
              strcmp(ui_gfx_preset_name(7), "custom") == 0,
          "T-114: mode/quality/preset names");
    CHECK(ui_gfx_preset_parse("ultra", &idx) && idx == 5u && ui_gfx_preset_parse("custom", &idx) &&
              idx == 7u,
          "T-114: preset parse");

    memset(&di, 0, sizeof(di));
    snprintf(di.antenna, sizeof(di.antenna), "%s", "RHCP 2 dBi");
    snprintf(di.frequency, sizeof(di.frequency), "%s", "5800 MHz");
    snprintf(di.mass_tw, sizeof(di.mass_tw), "%s", "600 g · 9.3");
    snprintf(di.pid_rates, sizeof(di.pid_rates), "%s", "45/80/40,47/84/46,45/80/0;7/7/7;67/67/67");
    di.vtx_preset_dbm = 27u;
    di.has_info = 1u;
    di.pid_valid = 1u;
    ui_drone_info_set(ctx, &di);
    ui_drone_info_get(ctx, &di2);
    CHECK(strcmp(di2.antenna, di.antenna) == 0 && strcmp(di2.frequency, di.frequency) == 0 &&
              strcmp(di2.mass_tw, di.mass_tw) == 0 && strcmp(di2.pid_rates, di.pid_rates) == 0 &&
              di2.vtx_preset_dbm == 27u && di2.pid_valid == 1u,
          "T-114: drone info roundtrip");
    ui_vtx_get(ctx, &vx);
    CHECK(vx.vtx_power_dbm == 27u && vx.vtx_power_override == 0u, "T-114: vtx default from preset");
    ui_vtx_defaults(&vx);
    vx.vtx_power_dbm = 23u;
    vx.vtx_power_override = 1u;
    ui_vtx_set(ctx, &vx);
    ui_vtx_get(ctx, &vx);
    CHECK(vx.vtx_power_dbm == 23u && vx.vtx_power_override == 1u, "T-114: vtx override set");
    ui_vtx_defaults(&vx);
    ui_vtx_set(ctx, &vx);
    ui_vtx_get(ctx, &vx);
    CHECK(vx.vtx_power_dbm == 27u && vx.vtx_power_override == 0u,
          "T-114: vtx override reset -> preset");

    /* UI tab: 5 rows (lang/units/hints/fps/indicators). */
    tap_key(ctx, &st, UI_KEY_DOWN, 5);
    tap_key(ctx, &st, UI_KEY_CONFIRM, 6);
    CHECK(st.screen == UI_SCREEN_SETTINGS && st.tab == 0u, "T-114: open settings UI tab");
    CHECK(st.focus_count == 5u, "T-114: UI tab 5 rows");
    for (i = 0; i < 4; i++)
        tap_key(ctx, &st, UI_KEY_DOWN, 10 + (mt_tick_t)i * 3);
    CHECK(st.focus == 4u, "T-114: interface focus row 4");
    CHECK(strcmp(ui_settings_row_title_key(0, 4), "set.stick_indicators") == 0,
          "T-114: interface row 4 is stick indicators");
    (void)poll_events(ctx, ev, 256);
    tap_key(ctx, &st, UI_KEY_RIGHT, 40);
    CHECK(st.show_stick_indicators == 0u, "T-114: stick indicators toggled off");
    n = poll_events(ctx, ev, 256);
    CHECK(events_contains(ev, n, UI_EVT_VALUE_CHANGED, 0x1004u) &&
              events_contains(ev, n, UI_EVT_STICK_INDICATORS_CHANGED, 0u),
          "T-114: stick indicators events");

    /* INPUT tab: T-099 19 rows (unchanged). */
    tap_key(ctx, &st, UI_KEY_TAB_NEXT, 50);
    tap_key(ctx, &st, UI_KEY_TAB_NEXT, 52);
    CHECK(st.tab == 2u && st.focus_count == 19u, "T-114: input tab 19 rows");
    CHECK(strcmp(ui_settings_row_title_key(2, 18), "set.repeat_rate") == 0,
          "T-114: input last row");
    for (i = 0; i < 19; i++) {
        const char *tk = ui_settings_row_title_key(2, (uint16_t)i);
        CHECK(strcmp(tk, "set.invert_stick_y") != 0, "T-114: input has no invert_stick_y row");
    }

    /* GFX tab: 24 rows, 7 presets + Custom, thin settings, reset. */
    tap_key(ctx, &st, UI_KEY_TAB_PREV, 56);
    CHECK(st.tab == 1u && st.focus == 0u && st.focus_count == 24u, "T-114: gfx tab 24 rows");
    for (i = 0; i < 24; i++)
        CHECK(ui_settings_row_title_key(1, (uint16_t)i)[0] != '\0', "T-114: gfx row title");
    ui_settings_row_get(ctx, &st, 1, 0, val, sizeof(val), &meta);
    CHECK(strstr(val, "ПРОИЗВОДИТЕЛЬНОСТЬ") != NULL && meta.arrows != 0,
          "T-114: gfx row0 shows Performance");
    (void)poll_events(ctx, ev, 256);
    tap_key(ctx, &st, UI_KEY_RIGHT, 60);
    n = poll_events(ctx, ev, 256);
    CHECK(events_contains(ev, n, UI_EVT_VALUE_CHANGED, 0x1100u), "T-114: preset step event");
    ui_gfx_get(ctx, &g);
    CHECK(g.preset == 1u && g.internal_scale_pct == 30u && g.post_effects == 5u &&
              (st.flags & UI_STATE_FLAG_DIRTY) != 0u,
          "T-114: preset Competitive applied + dirty");
    ui_settings_row_get(ctx, &st, 1, 0, val, sizeof(val), &meta);
    CHECK(strstr(val, "СОРЕВНОВАТЕЛЬНЫЙ") != NULL, "T-114: row0 shows Competitive");

    tap_key(ctx, &st, UI_KEY_DOWN, 64);
    tap_key(ctx, &st, UI_KEY_DOWN, 66);
    CHECK(st.focus == 2u, "T-114: gfx scale row");
    tap_key(ctx, &st, UI_KEY_RIGHT, 68);
    ui_gfx_get(ctx, &g);
    CHECK(g.internal_scale_pct == 35u && g.preset == UI_GFX_PRESET_CUSTOM && g.base_preset == 1u,
          "T-114: edit scale -> Custom base competitive");
    ui_settings_row_get(ctx, &st, 1, 0, val, sizeof(val), &meta);
    CHECK(strstr(val, "ПОЛЬЗОВАТЕЛЬСКИЙ") != NULL, "T-114: row0 indicates Custom");

    tap_key(ctx, &st, UI_KEY_UP, 72);
    CHECK(st.focus == 1u, "T-114: reset row");
    ui_settings_row_get(ctx, &st, 1, 1, val, sizeof(val), &meta);
    CHECK(meta.action != 0 && meta.arrows == 0, "T-114: reset is action row");
    (void)poll_events(ctx, ev, 256);
    tap_key(ctx, &st, UI_KEY_CONFIRM, 76);
    n = poll_events(ctx, ev, 256);
    CHECK(events_contains(ev, n, UI_EVT_VALUE_CHANGED, 0x1101u), "T-114: reset event");
    ui_gfx_get(ctx, &g);
    CHECK(g.preset == 1u && g.base_preset == 1u && g.internal_scale_pct == 30u,
          "T-114: reset to preset restores Competitive");

    /* Thin settings (independent window/res/vsync do not make Custom). */
    ui_settings_step(ctx, &st, 16, 1, 80);
    ui_gfx_get(ctx, &g);
    CHECK(g.window_mode == 1u && g.preset == 1u, "T-114: window_mode independent");
    ui_settings_step(ctx, &st, 17, 1, 81);
    ui_gfx_get(ctx, &g);
    CHECK(g.resolution_idx == 1u && g.preset == 1u, "T-114: resolution independent");
    ui_settings_step(ctx, &st, 18, 1, 82);
    ui_gfx_get(ctx, &g);
    CHECK(g.vsync == 0u && g.preset == 1u, "T-114: vsync independent");
    ui_settings_step(ctx, &st, 19, 1, 83);
    ui_gfx_get(ctx, &g);
    CHECK(g.hud == 0u && g.preset == UI_GFX_PRESET_CUSTOM && g.base_preset == 1u,
          "T-114: HUD off -> Custom");
    ui_settings_step(ctx, &st, 20, 1, 84);
    ui_settings_step(ctx, &st, 21, 1, 85);
    ui_settings_step(ctx, &st, 22, 1, 86);
    ui_settings_step(ctx, &st, 23, 1, 87);
    ui_gfx_get(ctx, &g);
    CHECK(g.osd == 0u && g.osd_readable == 0u && g.hud_scale_pct == 125u && g.osd_alpha_pct == 85u,
          "T-114: OSD/readable/HUD scale/OSD alpha applied");
    ui_settings_step(ctx, &st, 13, 1, 88);
    ui_gfx_get(ctx, &g);
    CHECK(g.vis_mode == 0u, "T-114: visibility mode cycles to off");
    ui_settings_step(ctx, &st, 14, 1, 89);
    ui_settings_step(ctx, &st, 15, -1, 90);
    ui_gfx_get(ctx, &g);
    CHECK(g.vis_contrast > 1.55f && g.vis_contrast < 1.65f && g.vis_presharp > 0.85f &&
              g.vis_presharp < 0.95f,
          "T-114: visibility strengths step 0.1");
    ui_settings_step(ctx, &st, 8, 1, 91);
    ui_gfx_get(ctx, &g);
    CHECK((g.post_effects & UI_GFX_POST_FX_CRT) != 0u && g.quality == 2u,
          "T-114: CRT toggle enables HIGH quality for scanlines");
    n = poll_events(ctx, ev, 256);
    CHECK(events_contains(ev, n, UI_EVT_VALUE_CHANGED, 0x1108u), "T-114: CRT row event");
    ui_settings_step(ctx, &st, 4, 1, 92);
    ui_gfx_get(ctx, &g);
    CHECK((g.post_passes & UI_GFX_POST_PASS_OPTICS) == 0u, "T-114: post pass optics toggle");
    ui_settings_step(ctx, &st, 3, 1, 93);
    ui_gfx_get(ctx, &g);
    CHECK(g.post_enabled == 0u, "T-114: post master toggle");

    /* DRONE tab: camera profile editable (T-114) + VTX power. */
    tap_key(ctx, &st, UI_KEY_TAB_NEXT, 100);
    tap_key(ctx, &st, UI_KEY_TAB_NEXT, 102);
    CHECK(st.tab == 3u && st.focus == 0u, "T-114: drone tab focus 0");
    (void)poll_events(ctx, ev, 256);
    tap_key(ctx, &st, UI_KEY_DOWN, 104);
    CHECK(st.focus == 1u, "T-114: drone camera row");
    ui_settings_row_get(ctx, &st, 3, 1, val, sizeof(val), &meta);
    CHECK(meta.arrows != 0 && meta.disabled == 0, "T-114: camera profile editable");
    tap_key(ctx, &st, UI_KEY_RIGHT, 106);
    ui_gfx_get(ctx, &g);
    CHECK(g.camera_profile == 1u, "T-114: camera profile -> P2");
    n = poll_events(ctx, ev, 256);
    CHECK(events_contains(ev, n, UI_EVT_VALUE_CHANGED, 0x1301u), "T-114: camera event");
    tap_key(ctx, &st, UI_KEY_DOWN, 108);
    CHECK(st.focus == 2u, "T-114: drone vtx power row");
    ui_settings_row_get(ctx, &st, 3, 2, val, sizeof(val), &meta);
    CHECK(strstr(val, "27 dBm") != NULL && meta.arrows != 0 && meta.disabled == 0,
          "T-114: vtx power editable value");
    (void)poll_events(ctx, ev, 256);
    tap_key(ctx, &st, UI_KEY_RIGHT, 110);
    ui_vtx_get(ctx, &vx);
    CHECK(vx.vtx_power_dbm == 30u && vx.vtx_power_override == 1u, "T-114: vtx power 27 -> 30 dBm");
    n = poll_events(ctx, ev, 256);
    CHECK(events_contains(ev, n, UI_EVT_VALUE_CHANGED, 0x1302u), "T-114: vtx value event");
    ui_settings_row_get(ctx, &st, 3, 3, val, sizeof(val), &meta);
    CHECK(strstr(val, "RHCP 2 dBi") != NULL && meta.disabled != 0, "T-114: antenna read-only");
    ui_settings_row_get(ctx, &st, 3, 4, val, sizeof(val), &meta);
    CHECK(strstr(val, "5800 MHz") != NULL && meta.disabled != 0, "T-114: frequency read-only");
    ui_settings_row_get(ctx, &st, 3, 5, val, sizeof(val), &meta);
    CHECK(strstr(val, "600 g") != NULL && strstr(val, "9.3") != NULL && meta.disabled != 0,
          "T-114: mass/T-W read-only");
    ui_settings_row_get(ctx, &st, 3, 6, val, sizeof(val), &meta);
    CHECK(strstr(val, "45/80/40") != NULL && strstr(val, "67/67/67") != NULL && meta.disabled != 0,
          "T-114: Betaflight PID/rates read-only text");
    ui_settings_row_get(ctx, &st, 3, 7, val, sizeof(val), &meta);
    CHECK(meta.disabled != 0 && strstr(val, "POST-MVP") != NULL, "T-114: garage post-MVP");

    /* A11Y tab: 2 rows (flicker reduce / flashes), no duplicated OSD/CRT. */
    tap_key(ctx, &st, UI_KEY_TAB_NEXT, 116);
    CHECK(st.tab == 4u && st.focus_count == 2u, "T-114: A11Y tab 2 rows");
    CHECK(strcmp(ui_settings_row_title_key(4, 0), "set.flicker") == 0 &&
              strcmp(ui_settings_row_title_key(4, 1), "set.flashes") == 0,
          "T-114: A11Y rows flicker/flashes");
    ui_settings_step(ctx, &st, 0, 1, 118);
    ui_settings_step(ctx, &st, 1, 1, 119);
    CHECK(ctx->a11y_flicker_reduce == 0u && ctx->a11y_flashes == 0u, "T-114: a11y toggles");

    /* SYS reset restores UI + graphics (Performance) + a11y + VTX defaults. */
    {
        ui_settings s;
        (void)ui_settings_defaults(&s);
        s.show_fps = 1u;
        s.stick_mode = 1u;
        (void)ui_settings_apply(ctx, &st, &s);
        tap_key(ctx, &st, UI_KEY_TAB_NEXT, 120);
        CHECK(st.tab == 5u, "T-114: system tab");
        for (i = 0; i < 5; i++)
            tap_key(ctx, &st, UI_KEY_DOWN, 122 + (mt_tick_t)i * 3);
        CHECK(st.focus == 5u, "T-114: reset row focus");
        (void)poll_events(ctx, ev, 256);
        tap_key(ctx, &st, UI_KEY_CONFIRM, 140);
        n = poll_events(ctx, ev, 256);
        CHECK(events_contains(ev, n, UI_EVT_VALUE_CHANGED, 0x1505u), "T-114: reset event");
        ui_gfx_get(ctx, &g);
        CHECK(memcmp(&g, &gd, sizeof(g)) == 0, "T-114: reset restores gfx Performance defaults");
        ui_vtx_get(ctx, &vx);
        CHECK(vx.vtx_power_override == 0u && vx.vtx_power_dbm == 27u,
              "T-114: reset restores VTX preset power");
        CHECK(st.stick_mode == 0u && st.show_stick_indicators == 1u &&
                  ctx->settings.show_fps == 0u && ui_get_lang(ctx) == UI_LANG_RU &&
                  ctx->a11y_flicker_reduce == 1u && ctx->a11y_flashes == 1u,
              "T-114: reset restores UI/a11y defaults");
    }

    /* FLIGHT: show_fps/HUD/HUD-scale affect emitted UI. */
    ui_state_init(ctx, &st);
    (void)ui_go(ctx, &st, UI_SCREEN_FLIGHT, 200);
    make_frame(&fi, 200, 1280, 720);
    CHECK(ui_build(ctx, &st, &fi) == UI_OK, "T-114: build flight default");
    (void)rr_draw_list_begin(RR_PASS_UI);
    CHECK(ui_emit(ctx, &g_dl) == UI_OK, "T-114: emit flight default");
    rr_draw_list_end(&g_dl);
    CHECK(strstr(g_dl.text_buf, " FPS") == NULL, "T-114: FPS hidden when show_fps=0");
    ui_build_stats_get(ctx, &s1);
    {
        ui_settings s;
        (void)ui_settings_defaults(&s);
        s.show_fps = 1u;
        (void)ui_settings_apply(ctx, &st, &s);
    }
    CHECK(ui_build(ctx, &st, &fi) == UI_OK, "T-114: build flight FPS on");
    (void)rr_draw_list_begin(RR_PASS_UI);
    CHECK(ui_emit(ctx, &g_dl) == UI_OK, "T-114: emit flight FPS on");
    rr_draw_list_end(&g_dl);
    CHECK(strstr(g_dl.text_buf, " FPS") != NULL, "T-114: FPS shown when show_fps=1");
    ui_gfx_get(ctx, &g);
    g.hud = 0u;
    ui_gfx_set(ctx, &g);
    CHECK(ui_build(ctx, &st, &fi) == UI_OK, "T-114: build flight HUD off");
    (void)rr_draw_list_begin(RR_PASS_UI);
    CHECK(ui_emit(ctx, &g_dl) == UI_OK, "T-114: emit flight HUD off");
    rr_draw_list_end(&g_dl);
    ui_build_stats_get(ctx, &s2);
    CHECK(s2.cmds < s1.cmds, "T-114: HUD off reduces UI commands");
    CHECK(strstr(g_dl.text_buf, " FPS") == NULL, "T-114: HUD off hides FPS");
    /* HUD scale 125 % changes HUD geometry (top bar/stickbox). */
    ui_gfx_get(ctx, &g);
    g.hud = 1u;
    g.hud_scale_pct = 100u;
    ui_gfx_set(ctx, &g);
    CHECK(ui_build(ctx, &st, &fi) == UI_OK, "T-114: build flight hud 100");
    (void)rr_draw_list_begin(RR_PASS_UI);
    CHECK(ui_emit(ctx, &g_dl) == UI_OK, "T-114: emit flight hud 100");
    rr_draw_list_end(&g_dl);
    ui_build_stats_get(ctx, &s1);
    g.hud_scale_pct = 125u;
    ui_gfx_set(ctx, &g);
    CHECK(ui_build(ctx, &st, &fi) == UI_OK, "T-114: build flight hud 125");
    (void)rr_draw_list_begin(RR_PASS_UI);
    CHECK(ui_emit(ctx, &g_dl) == UI_OK, "T-114: emit flight hud 125");
    rr_draw_list_end(&g_dl);
    ui_build_stats_get(ctx, &s2);
    CHECK(s1.hash != s2.hash, "T-114: HUD scale 125 changes layout");
    ui_destroy(ctx);
}

static void test_garage_and_presets(void) {
    ui_part_frame frames[1];
    ui_part_motor motors[1];
    ui_part_prop props[1];
    ui_part_battery bats[1];
    ui_part_esc escs[1];
    ui_part_camera cams[1];
    ui_part_vtx vtxs[1];
    ui_part_antenna ants[1];
    ui_parts_catalog cat;
    ui_garage_assembly a;
    ui_garage_metrics m;
    ui_garage_report rep;
    ui_drone_preset p, p2;
    const char *json;
    char js[1024], err[128];
    size_t jl = 0;
    const char *sample = "{\n"
                         "  \"format_version\": 1,\n"
                         "  \"kind\": \"drone_preset\",\n"
                         "  \"id\": \"freestyle_5_6s_51466\",\n"
                         "  \"name\": \"5 Freestyle 6S\",\n"
                         "  \"frame\": \"apex_5_truex\",\n"
                         "  \"motor\": \"motor_2306_1750\",\n"
                         "  \"prop\": \"prop_51466\",\n"
                         "  \"battery\": \"battery_lipo_6s_1300\",\n"
                         "  \"esc\": \"esc_45a_6s\",\n"
                         "  \"camera\": \"cam_caddx_ratel2\",\n"
                         "  \"vtx\": \"vtx_500mw\",\n"
                         "  \"antenna\": \"ant_lollipop_rhcp\",\n"
                         "  \"level_hint\": 1,\n"
                         "  \"flags\": [\"builtin\"],\n"
                         "  \"comment\": \"example\"\n"
                         "}\n";
    memset(frames, 0, sizeof(frames));
    memset(motors, 0, sizeof(motors));
    memset(props, 0, sizeof(props));
    memset(bats, 0, sizeof(bats));
    memset(escs, 0, sizeof(escs));
    memset(cams, 0, sizeof(cams));
    memset(vtxs, 0, sizeof(vtxs));
    memset(ants, 0, sizeof(ants));
    strcpy(frames[0].id, "apex_5_truex");
    frames[0].size_in = 5.0f;
    frames[0].max_prop_in = 5.1f;
    frames[0].mass_g = 118.0f;
    frames[0].mount_mm_x10 = 305;
    frames[0].stack_mm_x10 = 200;
    frames[0].arm_count = 4;
    strcpy(motors[0].id, "motor_2306_1750");
    motors[0].kv = 1750;
    motors[0].r_phase_ohm = 0.075f;
    motors[0].l_phase_h = 15.0e-6f;
    motors[0].mass_g = 32.0f;
    motors[0].max_current_a = 45.0f;
    motors[0].max_power_w = 700.0f;
    motors[0].i0_a = 1.4f;
    motors[0].peak_eff_pct = 80.0f;
    motors[0].r_th_k_per_w = 2.2f;
    motors[0].pole_pairs = 7;
    motors[0].max_cells = 6;
    motors[0].stator_mm = 23;
    motors[0].stator_h_mm = 6;
    strcpy(props[0].id, "prop_51466");
    props[0].diameter_in = 5.1f;
    props[0].pitch_in = 4.6f;
    props[0].mass_g = 4.1f;
    props[0].ct_static = 0.182f;
    props[0].cp_static = 0.123f;
    props[0].blades = 3;
    strcpy(bats[0].id, "battery_lipo_6s_1300");
    bats[0].chemistry = UI_BATT_LIPO;
    bats[0].cells_series = 6;
    bats[0].cells_parallel = 1;
    bats[0].cap_mah = 1300;
    bats[0].c_rate_max = 100;
    bats[0].c_rate_burst = 150;
    bats[0].mass_g = 205.0f;
    bats[0].r_pack_mohm = 30.0f;
    bats[0].r_th_cell_k_per_w = 1.2f;
    strcpy(escs[0].id, "esc_45a_6s");
    escs[0].max_cells = 6;
    escs[0].continuous_a = 45;
    escs[0].burst_a = 65;
    escs[0].mass_g = 12.0f;
    escs[0].mount_mm_x10 = 305;
    strcpy(cams[0].id, "cam_caddx_ratel2");
    cams[0].mass_g = 8.0f;
    strcpy(vtxs[0].id, "vtx_500mw");
    vtxs[0].mass_g = 8.0f;
    vtxs[0].power_mw = 500;
    vtxs[0].min_cells = 1;
    vtxs[0].max_cells = 8;
    strcpy(ants[0].id, "ant_lollipop_rhcp");
    ants[0].mass_g = 4.0f;
    ants[0].gain_dbi = 2.0f;
    memset(&cat, 0, sizeof(cat));
    cat.struct_size = (uint32_t)sizeof(cat);
    cat.frames = frames;
    cat.frame_count = 1;
    cat.motors = motors;
    cat.motor_count = 1;
    cat.props = props;
    cat.prop_count = 1;
    cat.batteries = bats;
    cat.battery_count = 1;
    cat.escs = escs;
    cat.esc_count = 1;
    cat.cameras = cams;
    cat.camera_count = 1;
    cat.vtxs = vtxs;
    cat.vtx_count = 1;
    cat.antennas = ants;
    cat.antenna_count = 1;
    memset(&a, 0, sizeof(a));
    a.struct_size = (uint32_t)sizeof(a);
    a.frame = a.motor = a.prop = a.battery = a.esc = a.camera = a.vtx = a.antenna = 0;
    strcpy(a.name, "5 Freestyle");
    CHECK(ui_garage_eval(&cat, &a, &m, &rep) == UI_OK, "garage eval OK");
    CHECK(rep.can_fly == 1u, "garage can_fly");
    CHECK(m.check_errors == 0u, "garage check_errors 0");
    CHECK(m.check_warnings >= 1u, "garage has warnings (crate/motor load)");
    CHECK(m.auw_g > 530.0f && m.auw_g < 540.0f, "garage auw ~534.7 g");
    CHECK(m.t_w > 11.0f && m.t_w < 11.6f, "garage T/W ~11.3");
    CHECK(m.peak_current_a > 125.0f && m.peak_current_a < 135.0f, "garage peak current ~130 A");
    CHECK(m.est_flight_mixed_min > 2.8f && m.est_flight_mixed_min < 3.2f,
          "garage mixed time ~3 min");
    CHECK(m.disk_loading_g_cm2 > 0.95f && m.disk_loading_g_cm2 < 1.1f, "garage disk loading ~1.01");
    CHECK(m.prop_tip_speed_m_s > 190.0f && m.prop_tip_speed_m_s < 205.0f, "garage tip speed ~197");
    CHECK(rep.issue_count >= 2u, "garage issues recorded");
    /* determinism */
    {
        ui_garage_metrics m2;
        ui_garage_report r2;
        CHECK(ui_garage_eval(&cat, &a, &m2, &r2) == UI_OK, "garage eval x2");
        CHECK(memcmp(&m, &m2, sizeof(m)) == 0 && memcmp(&rep, &r2, sizeof(rep)) == 0,
              "garage eval deterministic");
    }
    /* broken: missing part */
    {
        ui_garage_assembly ab = a;
        ab.prop = UI_PART_NONE;
        ui_garage_metrics mb;
        ui_garage_report rb;
        CHECK(ui_garage_eval(&cat, &ab, &mb, &rb) == UI_OK, "missing part eval OK");
        CHECK(rb.can_fly == 0u && mb.check_errors == 1u, "missing part ERROR");
        CHECK(rb.issue_count >= 1u && rb.issues[0].check == UI_CHK_PART_MISSING,
              "PART_MISSING issue");
    }
    /* broken: prop too big */
    {
        ui_part_frame big = frames[0];
        big.max_prop_in = 4.0f;
        ui_parts_catalog c2 = cat;
        ui_garage_metrics mb;
        ui_garage_report rb;
        c2.frames = &big;
        CHECK(ui_garage_eval(&c2, &a, &mb, &rb) == UI_OK, "oversize prop eval");
        CHECK(rb.can_fly == 0u && mb.check_errors >= 1u, "oversize prop ERROR");
    }
    /* broken: battery over ESC voltage */
    {
        ui_part_esc small_esc = escs[0];
        small_esc.max_cells = 4;
        ui_parts_catalog c2 = cat;
        ui_garage_metrics mb;
        ui_garage_report rb;
        c2.escs = &small_esc;
        CHECK(ui_garage_eval(&c2, &a, &mb, &rb) == UI_OK, "esc voltage eval");
        CHECK(rb.can_fly == 0u, "esc voltage can_fly=0");
    }
    /* resolve / from_preset roundtrip */
    {
        memset(&p, 0, sizeof(p));
        p.struct_size = (uint32_t)sizeof(p);
        strcpy(p.id, "test_preset");
        strcpy(p.name, "Test Preset");
        CHECK(ui_garage_resolve(&cat, &a, &p) == UI_OK, "resolve indices -> ids");
        CHECK(strcmp(p.frame, "apex_5_truex") == 0 && strcmp(p.motor, "motor_2306_1750") == 0,
              "resolve part ids");
        CHECK(strcmp(p.name, "5 Freestyle") == 0, "resolve copies assembly name");
        {
            ui_garage_assembly a2;
            memset(&a2, 0, sizeof(a2));
            a2.struct_size = (uint32_t)sizeof(a2);
            CHECK(ui_garage_from_preset(&cat, &p, &a2) == UI_OK, "from_preset OK");
            CHECK(a2.frame == 0u && a2.motor == 0u && a2.prop == 0u && a2.battery == 0u &&
                      a2.esc == 0u && a2.camera == 0u && a2.vtx == 0u && a2.antenna == 0u,
                  "from_preset indices");
            CHECK(strcmp(a2.name, "5 Freestyle") == 0, "from_preset name");
        }
    }
    /* preset JSON parse/write */
    memset(&p2, 0, sizeof(p2));
    CHECK(ui_preset_parse_json(sample, strlen(sample), &p2, err, sizeof(err)) == UI_OK,
          "preset parse sample");
    CHECK(strcmp(p2.id, "freestyle_5_6s_51466") == 0, "preset parse id");
    CHECK(strcmp(p2.name, "5 Freestyle 6S") == 0, "preset parse name");
    CHECK(strcmp(p2.frame, "apex_5_truex") == 0, "preset parse frame");
    CHECK(strcmp(p2.antenna, "ant_lollipop_rhcp") == 0, "preset parse antenna");
    CHECK(p2.level_hint == 1u, "preset parse level_hint");
    CHECK((p2.flags & UI_PRESET_BUILTIN) != 0u, "preset parse flags builtin");
    CHECK(ui_preset_write_json(&p2, js, sizeof(js), &jl) == UI_OK && jl > 0u, "preset write OK");
    {
        ui_drone_preset p3;
        memset(&p3, 0, sizeof(p3));
        CHECK(ui_preset_parse_json(js, jl, &p3, err, sizeof(err)) == UI_OK,
              "preset roundtrip parse");
        CHECK(strcmp(p2.id, p3.id) == 0 && strcmp(p2.name, p3.name) == 0 &&
                  strcmp(p2.frame, p3.frame) == 0 && strcmp(p2.motor, p3.motor) == 0 &&
                  strcmp(p2.prop, p3.prop) == 0 && strcmp(p2.battery, p3.battery) == 0 &&
                  strcmp(p2.esc, p3.esc) == 0 && strcmp(p2.camera, p3.camera) == 0 &&
                  strcmp(p2.vtx, p3.vtx) == 0 && strcmp(p2.antenna, p3.antenna) == 0 &&
                  p2.level_hint == p3.level_hint && p2.flags == p3.flags,
              "preset roundtrip fields");
    }
    CHECK(ui_preset_parse_json("{bad", 4, &p2, err, sizeof(err)) == UI_ERR_CONFIG,
          "preset parse bad JSON");
    CHECK(ui_preset_parse_json(sample, strlen(sample), NULL, err, sizeof(err)) == UI_ERR_INVALID,
          "preset parse NULL");
    CHECK(ui_preset_write_json(&p2, js, 10u, &jl) == UI_ERR_OVERFLOW, "preset write overflow");
    /* to cp_desc */
    {
        cp_desc cp;
        char cerr[128];
        memset(&cp, 0, sizeof(cp));
        CHECK(ui_garage_to_cp_desc(&cat, &a, &cp, cerr, sizeof(cerr)) == UI_OK, "to_cp_desc OK");
        CHECK(cp.struct_size == (uint32_t)sizeof(cp_desc), "cp_desc struct_size");
        CHECK(cp.abi_version == CP_API_VERSION, "cp_desc abi");
        CHECK(cp.body.dry_mass_kg > 0.32f && cp.body.dry_mass_kg < 0.34f, "cp_desc dry mass");
        CHECK(cp.body.battery_mass_kg > 0.20f && cp.body.battery_mass_kg < 0.21f,
              "cp_desc battery mass");
        CHECK(cp.body.spin_dir[0] == 1.0f && cp.body.spin_dir[1] == -1.0f &&
                  cp.body.spin_dir[2] == 1.0f && cp.body.spin_dir[3] == -1.0f,
              "cp_desc spin dirs");
        CHECK(cp.powertrain.battery.cells_series == 6u, "cp_desc cells 6S");
        CHECK(cp.powertrain.motor[0].kv == 1750.0f, "cp_desc motor kv");
        {
            ui_garage_assembly ab = a;
            ab.prop = UI_PART_NONE;
            CHECK(ui_garage_to_cp_desc(&cat, &ab, &cp, cerr, sizeof(cerr)) == UI_ERR_INVALID,
                  "to_cp_desc rejects non-airworthy");
            CHECK(cerr[0] != '\0', "to_cp_desc err message");
        }
    }
    json = NULL;
    (void)json;
}

static void test_device_name_display(void) {
    ui_state st;
    ui_ctx *ctx;
    ui_input_frame inp;
    ui_frame_in fi;
    mt_tick_t t = 9000;
    reset_stubs();
    setup_cal_profile();
    ctx = new_ctx_with_defaults(&st);
    (void)ui_go(ctx, &st, UI_SCREEN_SETTINGS, t);
    t += 10;
    st.tab = 2u;
    make_input(&inp, t);
    inp.pad_connected = 1u;
    (void)ui_update(ctx, &st, &inp);
    make_frame(&fi, t, 1280, 720);
    CHECK(ui_build(ctx, &st, &fi) == UI_OK, "build settings input device name");
    (void)rr_draw_list_begin(RR_PASS_UI);
    CHECK(ui_emit(ctx, &g_dl) == UI_OK, "emit settings device name");
    rr_draw_list_end(&g_dl);
    CHECK(strstr(g_dl.text_buf, "Test Radio (1209:4F54)") != NULL,
          "Input device shows product and VID:PID");
    snprintf(g_hid_dev.product, sizeof(g_hid_dev.product), "%s", "Radiomaster Pocket");
    t += 10u;
    g_hid_status.connected = 0u;
    g_hid_status.event_flags = HID_EVT_DETACHED;
    make_input(&inp, t);
    (void)ui_update(ctx, &st, &inp);
    t += 10u;
    g_hid_status.connected = 1u;
    g_hid_status.event_flags = HID_EVT_ATTACHED;
    make_input(&inp, t);
    inp.pad_connected = 1u;
    (void)ui_update(ctx, &st, &inp);
    make_frame(&fi, t, 1280, 720);
    CHECK(ui_build(ctx, &st, &fi) == UI_OK, "build settings radio name");
    (void)rr_draw_list_begin(RR_PASS_UI);
    CHECK(ui_emit(ctx, &g_dl) == UI_OK, "emit settings radio name");
    rr_draw_list_end(&g_dl);
    CHECK(strstr(g_dl.text_buf, "Radiomaster Pocket (1209:4F54)") != NULL,
          "Input device shows Radiomaster Pocket");
    (void)ui_go(ctx, &st, UI_SCREEN_CALIBRATION, t);
    t += 10;
    make_input(&inp, t);
    inp.pad_connected = 1u;
    (void)ui_update(ctx, &st, &inp);
    make_frame(&fi, t, 1280, 720);
    CHECK(ui_build(ctx, &st, &fi) == UI_OK, "build calibration device name");
    (void)rr_draw_list_begin(RR_PASS_UI);
    CHECK(ui_emit(ctx, &g_dl) == UI_OK, "emit calibration device name");
    rr_draw_list_end(&g_dl);
    CHECK(strstr(g_dl.text_buf, "Radiomaster Pocket (1209:4F54)") != NULL,
          "Calibration shows device name");
    g_hid_dev.product[0] = '\0';
    t += 10u;
    g_hid_status.connected = 0u;
    g_hid_status.event_flags = HID_EVT_DETACHED;
    make_input(&inp, t);
    (void)ui_update(ctx, &st, &inp);
    t += 10u;
    g_hid_status.connected = 1u;
    g_hid_status.event_flags = HID_EVT_ATTACHED;
    make_input(&inp, t);
    inp.pad_connected = 1u;
    (void)ui_update(ctx, &st, &inp);
    make_frame(&fi, t, 1280, 720);
    CHECK(ui_build(ctx, &st, &fi) == UI_OK, "build settings vid pid fallback");
    (void)rr_draw_list_begin(RR_PASS_UI);
    CHECK(ui_emit(ctx, &g_dl) == UI_OK, "emit settings vid pid fallback");
    rr_draw_list_end(&g_dl);
    CHECK(strstr(g_dl.text_buf, "HID (1209:4F54)") != NULL, "device name falls back to VID:PID");
    ui_destroy(ctx);
}

static void test_hid_name_not_periodic(void) {
    ui_state st;
    ui_ctx *ctx;
    ui_input_frame inp;
    mt_tick_t t = 5000;
    int f;
    reset_stubs();
    setup_cal_profile();
    ctx = new_ctx_with_defaults(&st);
    for (f = 0; f < 600; f++) {
        t += 133;
        make_input(&inp, t);
        inp.pad_connected = 1u;
        (void)ui_update(ctx, &st, &inp);
    }
    CHECK(g_hid_enumerate_calls == 1,
          "T-093: HID device name enumerated once per connection, not periodically");
    g_hid_status.connected = 0u;
    make_input(&inp, t + 1u);
    (void)ui_update(ctx, &st, &inp);
    g_hid_status.connected = 1u;
    make_input(&inp, t + 2u);
    inp.pad_connected = 1u;
    (void)ui_update(ctx, &st, &inp);
    CHECK(g_hid_enumerate_calls == 1,
          "T-093: transient failsafe does not re-enumerate the HID device list");
    g_hid_status.connected = 0u;
    g_hid_status.event_flags = HID_EVT_DETACHED;
    make_input(&inp, t + 3u);
    (void)ui_update(ctx, &st, &inp);
    g_hid_status.connected = 1u;
    g_hid_status.event_flags = HID_EVT_ATTACHED;
    make_input(&inp, t + 4u);
    inp.pad_connected = 1u;
    (void)ui_update(ctx, &st, &inp);
    CHECK(g_hid_enumerate_calls == 2, "T-093: HID device name refreshes once on real reconnect");
    ui_destroy(ctx);
}

static void test_hr001_ui_fixes(void) {
    ui_state st;
    ui_ctx *ctx = new_ctx_with_defaults(&st);
    ui_event ev[128];
    ui_build_stats s1, s2;
    uint32_t n;
    ui_input_frame inp;
    ui_frame_in fi;
    int i;

    /* HR-001-08: GFX tab actually switches values and marks dirty. */
    (void)ui_go(ctx, &st, UI_SCREEN_SETTINGS, 100);
    tap_key(ctx, &st, UI_KEY_TAB_NEXT, 102);
    CHECK(st.tab == 1u, "GFX tab selected");
    make_frame(&fi, 104, 1280, 720);
    CHECK(ui_build(ctx, &st, &fi) == UI_OK, "build GFX tab");
    (void)rr_draw_list_begin(RR_PASS_UI);
    CHECK(ui_emit(ctx, &g_dl) == UI_OK, "emit GFX initial");
    rr_draw_list_end(&g_dl);
    CHECK(strstr(g_dl.text_buf,
                 "\xd0\x9f\xd0\xa0\xd0\x9e\xd0\x98\xd0\x97\xd0\x92\xd0\x9e\xd0\x94\xd0\x98\xd0\xa2"
                 "\xd0\x95\xd0\x9b\xd0\xac\xd0\x9d\xd0\x9e\xd0\xa1\xd0\xa2\xd0\xac") != NULL,
          "GFX initial preset Performance");
    (void)poll_events(ctx, ev, 128);
    tap_key(ctx, &st, UI_KEY_RIGHT, 106);
    n = poll_events(ctx, ev, 128);
    CHECK(events_contains(ev, n, UI_EVT_VALUE_CHANGED, 0x1100u), "GFX preset step event");
    CHECK((st.flags & UI_STATE_FLAG_DIRTY) != 0u, "GFX change sets dirty");
    make_frame(&fi, 108, 1280, 720);
    CHECK(ui_build(ctx, &st, &fi) == UI_OK, "build GFX res step");
    (void)rr_draw_list_begin(RR_PASS_UI);
    CHECK(ui_emit(ctx, &g_dl) == UI_OK, "emit GFX res step");
    rr_draw_list_end(&g_dl);
    CHECK(strstr(g_dl.text_buf,
                 "\xd0\xa1\xd0\x9e\xd0\xa0\xd0\x95\xd0\x92\xd0\x9d\xd0\x9e\xd0\x92\xd0\x90\xd0\xa2"
                 "\xd0\x95\xd0\x9b\xd0\xac\xd0\x9d\xd0\xab\xd0\x99") != NULL,
          "GFX preset changes to Competitive");
    tap_key(ctx, &st, UI_KEY_DOWN, 110);
    CHECK(st.focus == 1u, "GFX focus reset row");
    tap_key(ctx, &st, UI_KEY_RIGHT, 112);
    n = poll_events(ctx, ev, 128);
    CHECK(events_contains(ev, n, UI_EVT_VALUE_CHANGED, 0x1101u), "GFX reset action event");
    tap_key(ctx, &st, UI_KEY_RIGHT, 113);
    /* RIGHT arrow performs action rows (HR-001-20) and return keeps same tab/focus
     * (HR-001-16). */
    ui_state_init(ctx, &st);
    (void)ui_go(ctx, &st, UI_SCREEN_SETTINGS, 120);
    tap_key(ctx, &st, UI_KEY_TAB_NEXT, 122);
    tap_key(ctx, &st, UI_KEY_TAB_NEXT, 124);
    tap_key(ctx, &st, UI_KEY_DOWN, 126);
    tap_key(ctx, &st, UI_KEY_DOWN, 128);
    CHECK(st.tab == 2u && st.focus == 2u, "INPUT calibration row focused");
    st.pending_request = 0u;
    tap_key(ctx, &st, UI_KEY_RIGHT, 130);
    CHECK(st.screen == UI_SCREEN_CALIBRATION, "RIGHT opens calibration action");
    CHECK((st.pending_request & UI_REQ_CALIBRATION_BEGIN) != 0u, "RIGHT requests calibration");
    st.pending_request = 0u;
    tap_key(ctx, &st, UI_KEY_BACK, 132);
    CHECK(st.screen == UI_SCREEN_SETTINGS, "calibration cancel returns to settings");
    CHECK(st.tab == 2u && st.focus == 2u, "return keeps INPUT tab/calibration focus");
    tap_key(ctx, &st, UI_KEY_DOWN, 134);
    CHECK(st.focus == 3u, "focus bindings row");
    tap_key(ctx, &st, UI_KEY_RIGHT, 136);
    CHECK(st.screen == UI_SCREEN_BINDINGS, "RIGHT opens bindings action");
    tap_key(ctx, &st, UI_KEY_BACK, 138);
    CHECK(st.screen == UI_SCREEN_SETTINGS, "bindings back returns to settings");
    CHECK(st.tab == 2u && st.focus == 3u, "return keeps INPUT tab/bindings focus");
    tap_key(ctx, &st, UI_KEY_BACK, 140);
    CHECK(st.screen == UI_SCREEN_MAIN, "Esc from settings leaves to MAIN (no trap)");
    st.pending_request = 0u;

    /* HR-001-09/19: wheel scrolls the pane under the cursor and is not inverted;
     * HR-001-12: licenses scroll is clamped to its window bounds. */
    (void)ui_go(ctx, &st, UI_SCREEN_SETTINGS, 200);
    tap_key(ctx, &st, UI_KEY_TAB_NEXT, 202);
    CHECK(st.tab == 1u, "scroll test GFX tab");
    make_frame(&fi, 204, 1280, 720);
    CHECK(ui_build(ctx, &st, &fi) == UI_OK, "build settings for wheel");
    for (i = 0; i < 3; i++)
        tap_key(ctx, &st, UI_KEY_DOWN, 206 + (mt_tick_t)i * 2);
    CHECK(st.focus == 3u, "focus row 3 before wheel");
    make_input(&inp, 215);
    inp.pointer.connected = 1u;
    inp.pointer.x_px = 300;
    inp.pointer.y_px = 200;
    inp.pointer.wheel = 1; /* wheel up -> focus moves up (not inverted) */
    (void)ui_update(ctx, &st, &inp);
    CHECK(st.focus == 2u, "wheel up scrolls settings up");
    inp.pointer.wheel = -1;
    inp.tick = 216;
    (void)ui_update(ctx, &st, &inp);
    CHECK(st.focus == 3u, "wheel down scrolls settings down");
    /* wheel over licences pane scrolls licences, not settings focus */
    tap_key(ctx, &st, UI_KEY_TAB_NEXT, 220);
    tap_key(ctx, &st, UI_KEY_TAB_NEXT, 222);
    tap_key(ctx, &st, UI_KEY_TAB_NEXT, 224);
    tap_key(ctx, &st, UI_KEY_TAB_NEXT, 226);
    CHECK(st.tab == 5u, "SYS tab");
    make_frame(&fi, 228, 1280, 720);
    CHECK(ui_build(ctx, &st, &fi) == UI_OK, "build SYS tab");
    (void)rr_draw_list_begin(RR_PASS_UI);
    CHECK(ui_emit(ctx, &g_dl) == UI_OK, "emit SYS tab");
    rr_draw_list_end(&g_dl);
    CHECK(strstr(g_dl.text_buf, "IBM Plex Sans") != NULL,
          "licences list names the actual UI font IBM Plex Sans");
    CHECK(strstr(g_dl.text_buf, "JetBrains") == NULL, "licences list has no unused JetBrains Mono");
    CHECK(strstr(g_dl.text_buf, "SDL3") != NULL, "licences list names SDL3 dependency");
    CHECK(strstr(g_dl.text_buf, "GPL-3.0-or-later") != NULL,
          "licences list shows GPL-3.0-or-later");
    (void)poll_events(ctx, ev, 128);
    make_input(&inp, 230);
    inp.pointer.connected = 1u;
    inp.pointer.x_px = 900;
    inp.pointer.y_px = 250;
    inp.pointer.wheel = -1;
    (void)ui_update(ctx, &st, &inp);
    inp.tick = 231;
    (void)ui_update(ctx, &st, &inp);
    inp.tick = 232;
    (void)ui_update(ctx, &st, &inp); /* clamped at max 2 */
    n = poll_events(ctx, ev, 128);
    CHECK(events_contains_ab(ev, n, UI_EVT_VALUE_CHANGED, 0x1504u, 2u),
          "licenses wheel reaches scroll 2");
    CHECK(st.focus == 0u, "licenses wheel does not move settings focus");
    make_frame(&fi, 234, 1280, 720);
    CHECK(ui_build(ctx, &st, &fi) == UI_OK, "build SYS tab scrolled");
    (void)rr_draw_list_begin(RR_PASS_UI);
    CHECK(ui_emit(ctx, &g_dl) == UI_OK, "emit SYS tab scrolled");
    rr_draw_list_end(&g_dl);
    CHECK(strstr(g_dl.text_buf, "UI_API v2") != NULL, "licenses last line visible at scroll 2");
    /* scrollbar down-arrow click inside its bounds moves focus; outside does nothing */
    tap_key(ctx, &st, UI_KEY_TAB_PREV, 236);
    tap_key(ctx, &st, UI_KEY_TAB_PREV, 238);
    tap_key(ctx, &st, UI_KEY_TAB_PREV, 240);
    tap_key(ctx, &st, UI_KEY_TAB_PREV, 242);
    CHECK(st.tab == 1u && st.focus == 0u, "back to GFX list focus 0");
    make_frame(&fi, 244, 1280, 720);
    CHECK(ui_build(ctx, &st, &fi) == UI_OK, "build GFX list for scrollbar");
    make_input(&inp, 246);
    inp.pointer.connected = 1u;
    inp.pointer.x_px = 705;
    inp.pointer.y_px = 448; /* down arrow inside 700..716 x 438..454 */
    inp.pointer.buttons = 1u;
    (void)ui_update(ctx, &st, &inp);
    CHECK(st.focus == 1u, "scrollbar down arrow moves focus");
    inp.tick = 247;
    inp.pointer.buttons = 0u;
    (void)ui_update(ctx, &st, &inp);
    inp.tick = 248;
    inp.pointer.x_px = 705;
    inp.pointer.y_px = 500; /* below settings panel/scrollbar */
    inp.pointer.buttons = 1u;
    (void)ui_update(ctx, &st, &inp);
    CHECK(st.focus == 1u, "click outside scrollbar does not scroll");
    inp.pointer.buttons = 0u;

    /* HR-001-21: hover visuals/id on interactive elements (MAIN rows). */
    ui_state_init(ctx, &st);
    make_input(&inp, 298);
    inp.pointer.connected = 0u;
    (void)ui_update(ctx, &st, &inp);
    make_frame(&fi, 300, 1280, 720);
    CHECK(ui_build(ctx, &st, &fi) == UI_OK, "build MAIN without pointer");
    ui_build_stats_get(ctx, &s1);
    make_input(&inp, 302);
    inp.pointer.connected = 1u;
    inp.pointer.x_px = 200;
    inp.pointer.y_px = 220; /* MAIN row 1 (y=202..242, x=92..596), not focused */
    (void)ui_update(ctx, &st, &inp);
    CHECK(st.hover_id != 0u, "pointer hover sets hover_id on MAIN row");
    make_frame(&fi, 304, 1280, 720);
    CHECK(ui_build(ctx, &st, &fi) == UI_OK, "build MAIN hovered row");
    ui_build_stats_get(ctx, &s2);
    CHECK(s1.hash != s2.hash, "hover changes MAIN frame visuals");
    /* leave -> hover cleared, hash back to base */
    inp.tick = 306;
    inp.pointer.x_px = 1200;
    inp.pointer.y_px = 700;
    (void)ui_update(ctx, &st, &inp);
    CHECK(st.hover_id == 0u, "hover cleared on leave");
    make_frame(&fi, 308, 1280, 720);
    CHECK(ui_build(ctx, &st, &fi) == UI_OK, "build MAIN after leave");
    ui_build_stats_get(ctx, &s2);
    CHECK(s1.hash == s2.hash, "hover leave restores base visuals");

    /* HR-001-05/06: flight HUD has compact strips, armed/THR text, no OSD stub text. */
    ui_state_init(ctx, &st);
    (void)ui_go(ctx, &st, UI_SCREEN_FLIGHT, 400);
    {
        mt_input_sample hid;
        memset(&hid, 0, sizeof(hid));
        hid.connected = 1u;
        hid.ch[2] = 0.25f;
        make_input(&inp, 402);
        inp.hid = &hid;
        (void)ui_update(ctx, &st, &inp);
    }
    make_frame(&fi, 404, 1280, 720);
    CHECK(ui_build(ctx, &st, &fi) == UI_OK, "build FLIGHT HUD");
    (void)rr_draw_list_begin(RR_PASS_UI);
    CHECK(ui_emit(ctx, &g_dl) == UI_OK, "emit FLIGHT HUD");
    rr_draw_list_end(&g_dl);
    CHECK(strstr(g_dl.text_buf, "THR:") == NULL, "T-097 8k: flight HUD has no THR caption");
    CHECK(strstr(g_dl.text_buf, "OSD 30\xc3\x97"
                                "16") == NULL,
          "flight OSD stub text removed");
    CHECK(strstr(g_dl.text_buf, "DISARMED") == NULL && strstr(g_dl.text_buf, "ARMED") == NULL,
          "T-097 8k: flight HUD has no armed/disarmed caption");

    /* HR-001-04 (T-090 / AUDIT-009 A-001): pause modal buttons must be emitted
     * ABOVE the modal veil/panel (not on UI_LAYER_CONTENT under the panel), and
     * focus/hover must change the emitted button commands. */
    (void)ui_go(ctx, &st, UI_SCREEN_PAUSE, 500);
    CHECK(ui_open_modal(ctx, &st, UI_MODAL_CONFIRM_EXIT_FLIGHT, 502) == UI_OK,
          "open exit modal from pause");
    make_frame(&fi, 504, 1280, 720);
    CHECK(ui_build(ctx, &st, &fi) == UI_OK, "build pause modal");
    (void)rr_draw_list_begin(RR_PASS_UI);
    CHECK(ui_emit(ctx, &g_dl) == UI_OK, "emit pause modal");
    rr_draw_list_end(&g_dl);
    CHECK(strstr(g_dl.text_buf, "\xd0\x9e\xd0\xa2\xd0\x9c\xd0\x95\xd0\x9d\xd0\x90") != NULL ||
              strstr(g_dl.text_buf, "CANCEL") != NULL,
          "modal cancel button visible");
    {
        const uint32_t col_amber = 0xff4dc2ffu;  /* UI_COL_AMBER */
        const uint32_t col_bg2 = 0xff151208u;    /* UI_COL_BG2 */
        const uint32_t col_panel2 = 0xff2c2e0fu; /* UI_COL_PANEL2 */
        uint32_t veil_layer = 0, panel_layer = 0;
        int veil_ok = 0, panel_ok = 0;
        int cancel_text_ok = 0, ok_text_ok = 0;
        uint32_t cancel_text_layer = 0, ok_text_layer = 0;
        int cancel_bg_ok = 0, ok_bg_ok = 0;
        uint32_t cancel_bg_layer = 0, ok_bg_layer = 0;
        uint32_t cancel_bg_color = 0, ok_bg_color = 0;
        float cancel_x = 0.0f, cancel_y = 0.0f, ok_x = 0.0f;
        uint32_t i;
        for (i = 0; i < g_dl.rec_count; i++) {
            const rr_draw_cmd *c = &g_dl.rec[i];
            if (c->kind == (uint32_t)RR_CMD_QUAD) {
                if (c->rect[0] <= 1.0f && c->rect[1] <= 1.0f && c->rect[2] >= 1279.0f &&
                    c->rect[3] >= 719.0f) {
                    veil_layer = c->layer;
                    veil_ok = 1;
                }
                if (c->rect[2] > 559.0f && c->rect[2] < 561.0f && c->rect[3] > 100.0f &&
                    c->layer > veil_layer) {
                    panel_layer = c->layer;
                    panel_ok = 1;
                }
                if (c->rect[3] > 41.0f && c->rect[3] < 43.0f && c->rect[2] > 255.0f &&
                    c->rect[2] < 257.0f) {
                    if (c->rect[0] < 500.0f) {
                        cancel_x = c->rect[0];
                        cancel_y = c->rect[1];
                        cancel_bg_color = c->color;
                        cancel_bg_layer = c->layer;
                        cancel_bg_ok = 1;
                    } else {
                        ok_x = c->rect[0];
                        ok_bg_color = c->color;
                        ok_bg_layer = c->layer;
                        ok_bg_ok = 1;
                    }
                }
            }
        }
        CHECK(veil_ok, "modal veil quad emitted");
        CHECK(panel_ok && panel_layer > veil_layer, "modal panel emitted above veil");
        for (i = 0; i < g_dl.rec_count; i++) {
            const rr_draw_cmd *c = &g_dl.rec[i];
            const char *txt;
            if (c->kind != (uint32_t)RR_CMD_TEXT || c->text_len == 0u)
                continue;
            if (c->text_offset + c->text_len > RR_MAX_TEXT_BYTES)
                continue;
            txt = g_dl.raw_text + c->text_offset;
            {
                static const char cancel_ru[] = "\xd0\x9e\xd0\xa2\xd0\x9c\xd0\x95\xd0\x9d"
                                                "\xd0\x90";
                static const char ok_ru[] = "\xd0\x94\xd0\x90, \xd0\x92\xd0\xab\xd0\x99"
                                            "\xd0\xa2\xd0\x98";
                if (strlen(cancel_ru) == (size_t)c->text_len &&
                    !strncmp(txt, cancel_ru, strlen(cancel_ru))) {
                    cancel_text_ok = 1;
                    cancel_text_layer = c->layer;
                } else if (strlen(ok_ru) == (size_t)c->text_len &&
                           !strncmp(txt, ok_ru, strlen(ok_ru))) {
                    ok_text_ok = 1;
                    ok_text_layer = c->layer;
                } else if (strlen("YES, EXIT") == (size_t)c->text_len &&
                           !strncmp(txt, "YES, EXIT", strlen("YES, EXIT"))) {
                    ok_text_ok = 1;
                    ok_text_layer = c->layer;
                } else if (strlen("CANCEL") == (size_t)c->text_len &&
                           !strncmp(txt, "CANCEL", strlen("CANCEL"))) {
                    cancel_text_ok = 1;
                    cancel_text_layer = c->layer;
                }
            }
        }
        CHECK(cancel_text_ok && cancel_text_layer > panel_layer,
              "modal CANCEL text layer above modal panel");
        CHECK(ok_text_ok && ok_text_layer > panel_layer, "modal OK text layer above modal panel");
        CHECK(cancel_bg_ok && cancel_bg_layer > panel_layer,
              "modal CANCEL button bg layer above modal panel");
        CHECK(ok_bg_ok && ok_bg_layer > panel_layer, "modal OK button bg layer above modal panel");
        CHECK(cancel_bg_color == col_amber && ok_bg_color == col_bg2,
              "modal default focus highlights CANCEL button");
        CHECK(panel_ok && cancel_text_layer == panel_layer + 3u,
              "modal button text drawn on UI_LAYER_MODAL+3");

        /* Focus moves to OK: emitted button colours swap and frame hash changes. */
        ui_build_stats_get(ctx, &s1);
        tap_key(ctx, &st, UI_KEY_RIGHT, 506);
        CHECK(st.dialog_choice == 1u, "modal focus moved to OK");
        make_frame(&fi, 508, 1280, 720);
        CHECK(ui_build(ctx, &st, &fi) == UI_OK, "build pause modal focused OK");
        (void)rr_draw_list_begin(RR_PASS_UI);
        CHECK(ui_emit(ctx, &g_dl) == UI_OK, "emit pause modal focused OK");
        rr_draw_list_end(&g_dl);
        ui_build_stats_get(ctx, &s2);
        CHECK(s2.hash != s1.hash, "modal focus change changes emitted frame");
        {
            uint32_t nv_ok = 0, nv_bg = 0;
            int nv_okb = 0, nv_bgb = 0;
            uint32_t i2;
            for (i2 = 0; i2 < g_dl.rec_count; i2++) {
                const rr_draw_cmd *c = &g_dl.rec[i2];
                if (c->kind == (uint32_t)RR_CMD_QUAD && c->rect[3] > 41.0f && c->rect[3] < 43.0f &&
                    c->rect[2] > 255.0f && c->rect[2] < 257.0f) {
                    if (c->rect[0] < 500.0f) {
                        nv_bg = c->color;
                        nv_bgb = 1;
                    } else {
                        nv_ok = c->color;
                        nv_okb = 1;
                    }
                }
            }
            CHECK(nv_okb && nv_bgb, "modal buttons emitted after focus change");
            CHECK(nv_okb && nv_ok == col_amber && nv_bgb && nv_bg == col_bg2,
                  "modal OK button highlighted after focus change");
        }

        /* Hover over the unfocused CANCEL button changes its emitted bg. */
        make_frame(&fi, 510, 1280, 720);
        CHECK(ui_build(ctx, &st, &fi) == UI_OK, "build pause modal before hover");
        {
            uint32_t hover_bg = ~col_bg2;
            int hover_bg_ok = 0, hover_layer_ok = 0;
            make_input(&inp, 512);
            inp.pointer.connected = 1u;
            inp.pointer.x_px = (int32_t)(cancel_x + 100.0f);
            inp.pointer.y_px = (int32_t)(cancel_y + 21.0f);
            (void)ui_update(ctx, &st, &inp);
            make_frame(&fi, 514, 1280, 720);
            CHECK(ui_build(ctx, &st, &fi) == UI_OK, "build pause modal hovered");
            (void)rr_draw_list_begin(RR_PASS_UI);
            CHECK(ui_emit(ctx, &g_dl) == UI_OK, "emit pause modal hovered");
            rr_draw_list_end(&g_dl);
            {
                uint32_t i3;
                for (i3 = 0; i3 < g_dl.rec_count; i3++) {
                    const rr_draw_cmd *c = &g_dl.rec[i3];
                    if (c->kind == (uint32_t)RR_CMD_QUAD && c->rect[3] > 41.0f &&
                        c->rect[3] < 43.0f && c->rect[2] > 255.0f && c->rect[2] < 257.0f &&
                        c->rect[0] < 500.0f) {
                        hover_bg = c->color;
                        hover_bg_ok = 1;
                        hover_layer_ok = c->layer > panel_layer;
                    }
                }
            }
            CHECK(hover_bg_ok && hover_layer_ok, "hovered CANCEL button emitted above panel");
            CHECK(hover_bg_ok && hover_bg == col_panel2,
                  "hover changes unfocused modal CANCEL button bg");
        }
        (void)ok_x;
    }
    ui_destroy(ctx);
}

/* T-086 (HR-001-01): клик по карточке уровня/пресета и клавиатурное
 * перемещение только выбирают; старт полёта — отдельное явное действие. */
/* T-097 test helpers: inspect emitted commands. */
static int t097_text_is(const rr_draw_cmd *c, const char *s) {
    size_t n = strlen(s);
    if (c->kind != (uint32_t)RR_CMD_TEXT || (size_t)c->text_len != n)
        return 0;
    if (c->text_offset + c->text_len > RR_MAX_TEXT_BYTES)
        return 0;
    return memcmp(g_dl.raw_text + c->text_offset, s, n) == 0;
}

static int t097_text_color_at(const char *s, float y, uint32_t *out_color) {
    uint32_t i;
    int found = 0;
    for (i = 0; i < g_dl.rec_count; i++) {
        const rr_draw_cmd *c = &g_dl.rec[i];
        if (t097_text_is(c, s) && (y < 0.0f || (c->rect[1] > y - 1.0f && c->rect[1] < y + 1.0f))) {
            if (out_color)
                *out_color = c->color;
            found = 1;
        }
    }
    return found;
}

static int t097_has_quad(float x, float y, float w, float h, uint32_t color) {
    uint32_t i;
    for (i = 0; i < g_dl.rec_count; i++) {
        const rr_draw_cmd *c = &g_dl.rec[i];
        if (c->kind != (uint32_t)RR_CMD_QUAD)
            continue;
        if (c->color != color)
            continue;
        if (c->rect[0] > x - 1.5f && c->rect[0] < x + 1.5f && c->rect[1] > y - 1.5f &&
            c->rect[1] < y + 1.5f && c->rect[2] > w - 1.5f && c->rect[2] < w + 1.5f &&
            c->rect[3] > h - 1.5f && c->rect[3] < h + 1.5f)
            return 1;
    }
    return 0;
}

static int t097_has_quad_in_band(float y0, float y1, float h0, float h1, uint32_t color) {
    uint32_t i;
    for (i = 0; i < g_dl.rec_count; i++) {
        const rr_draw_cmd *c = &g_dl.rec[i];
        if (c->kind != (uint32_t)RR_CMD_QUAD || c->color != color)
            continue;
        if (c->rect[1] >= y0 && c->rect[1] <= y1 && c->rect[3] >= h0 && c->rect[3] <= h1)
            return 1;
    }
    return 0;
}

static void test_t097_ui_layout_interaction(void) {
    const uint32_t col_bg = 0xff0c0a05u;    /* UI_COL_BG */
    const uint32_t col_hi = 0xffecf4d8u;    /* UI_COL_HI */
    const uint32_t col_dim = 0xff949a6eu;   /* UI_COL_DIM */
    const uint32_t col_amber = 0xff4dc2ffu; /* UI_COL_AMBER */
    const uint32_t col_cyan = 0xffffe04bu;  /* UI_COL_CYAN */
    const uint32_t col_bg2 = 0xff151208u;   /* UI_COL_BG2 */
    ui_state st;
    ui_ctx *ctx = new_ctx_with_defaults(&st);
    ui_frame_in fi;
    ui_input_frame inp;
    ui_build_stats s1, s2;
    ui_event ev[128];
    uint32_t n;
    int i;

    /* 8b: no opaque/dark OSD placeholder rectangle on FLIGHT. */
    {
        mt_input_sample hid;
        memset(&hid, 0, sizeof(hid));
        hid.connected = 1u;
        (void)ui_go(ctx, &st, UI_SCREEN_FLIGHT, 1000);
        make_input(&inp, 1002);
        inp.hid = &hid;
        (void)ui_update(ctx, &st, &inp);
        make_frame(&fi, 1004, 1280, 720);
        CHECK(ui_build(ctx, &st, &fi) == UI_OK, "T-097 8b build FLIGHT");
        (void)rr_draw_list_begin(RR_PASS_UI);
        CHECK(ui_emit(ctx, &g_dl) == UI_OK, "T-097 8b emit FLIGHT");
        rr_draw_list_end(&g_dl);
        {
            int osd_rect = 0;
            uint32_t k;
            for (k = 0; k < g_dl.rec_count; k++) {
                const rr_draw_cmd *c = &g_dl.rec[k];
                if (c->kind == (uint32_t)RR_CMD_QUAD && c->rect[2] > 800.0f &&
                    c->rect[2] < 1000.0f && c->rect[3] > 500.0f && c->rect[3] < 600.0f)
                    osd_rect = 1;
            }
            CHECK(!osd_rect, "T-097 8b: OSD placeholder rectangle removed");
        }
    }

    /* 8k: stick crosses have no captions/THR/armed text, no left-side ticks and no
     * arm/disarm colour change. */
    {
        mt_input_sample hid;
        memset(&hid, 0, sizeof(hid));
        hid.connected = 1u;
        hid.ch[2] = 0.25f;
        (void)ui_go(ctx, &st, UI_SCREEN_FLIGHT, 2000);
        make_input(&inp, 2002);
        inp.hid = &hid;
        (void)ui_update(ctx, &st, &inp);
        make_frame(&fi, 2004, 1280, 720);
        CHECK(ui_build(ctx, &st, &fi) == UI_OK, "T-097 8k build FLIGHT");
        (void)rr_draw_list_begin(RR_PASS_UI);
        CHECK(ui_emit(ctx, &g_dl) == UI_OK, "T-097 8k emit FLIGHT");
        rr_draw_list_end(&g_dl);
        CHECK(strstr(g_dl.text_buf, "THR:") == NULL, "T-097 8k: no THR % caption");
        CHECK(strstr(g_dl.text_buf, "ARMED") == NULL && strstr(g_dl.text_buf, "DISARMED") == NULL,
              "T-097 8k: no ARMED/DISARMED captions");
        CHECK(strstr(g_dl.text_buf, "ГАЗ") == NULL && strstr(g_dl.text_buf, "КРЕН") == NULL &&
                  strstr(g_dl.text_buf, "THR/YAW") == NULL,
              "T-097 8k: no L/R stick captions");
        CHECK(!t097_has_quad(166.0f, 530.0f, 10.0f, 2.0f, 0xff6e6a2bu),
              "T-097 8k: no upper left tick inside stick cross");
        CHECK(!t097_has_quad(166.0f, 561.0f, 10.0f, 2.0f, 0xff6e6a2bu),
              "T-097 8k: no middle left tick inside stick cross");
        CHECK(!t097_has_quad(166.0f, 592.0f, 10.0f, 2.0f, 0xff6e6a2bu),
              "T-097 8k: no lower left tick inside stick cross");
        CHECK(t097_has_quad(160.0f, 520.0f, 84.0f, 2.0f, col_cyan),
              "T-097 8k: stick cross border uses fixed colour");
        ui_build_stats_get(ctx, &s1);
        {
            cp_state drone;
            memset(&drone, 0, sizeof(drone));
            drone.motor_cmd_applied[0] = 0.6f;
            drone.motor_cmd_applied[1] = 0.6f;
            drone.motor_cmd_applied[2] = 0.6f;
            drone.motor_cmd_applied[3] = 0.6f;
            make_frame(&fi, 2004, 1280, 720);
            fi.drone = &drone;
            CHECK(ui_build(ctx, &st, &fi) == UI_OK, "T-097 8k build armed FLIGHT");
            ui_build_stats_get(ctx, &s2);
            CHECK(s1.hash == s2.hash, "T-097 8k: armed state does not change stick colour");
        }
    }

    /* 8c: INPUT rows no longer leak hover to SETTINGS tabs (id collision fixed). */
    {
        ui_state_init(ctx, &st);
        (void)ui_go(ctx, &st, UI_SCREEN_SETTINGS, 3000);
        tap_key(ctx, &st, UI_KEY_TAB_NEXT, 3002);
        tap_key(ctx, &st, UI_KEY_TAB_NEXT, 3004);
        make_frame(&fi, 3010, 1280, 720);
        CHECK(ui_build(ctx, &st, &fi) == UI_OK, "T-097 8c build INPUT");
        for (i = 0; i < 5; i++) {
            int leaked = 0;
            make_input(&inp, (mt_tick_t)(3020 + i * 4));
            inp.pointer.connected = 1u;
            inp.pointer.x_px = 200;
            inp.pointer.y_px = 146 + i * 44 + 10;
            (void)ui_update(ctx, &st, &inp);
            CHECK(st.hover_id != 0u, "T-097 8c: INPUT row sets hover_id");
            make_frame(&fi, (mt_tick_t)(3021 + i * 4), 1280, 720);
            CHECK(ui_build(ctx, &st, &fi) == UI_OK, "T-097 8c build INPUT hover");
            (void)rr_draw_list_begin(RR_PASS_UI);
            CHECK(ui_emit(ctx, &g_dl) == UI_OK, "T-097 8c emit INPUT hover");
            rr_draw_list_end(&g_dl);
            if (t097_has_quad_in_band(44.0f, 44.0f, 28.0f, 28.0f, col_bg2))
                leaked = 1;
            CHECK(!leaked, "T-097 8c: INPUT row hover does not highlight tabs");
        }
        /* hovering a tab itself still highlights it */
        make_input(&inp, 3060);
        inp.pointer.connected = 1u;
        inp.pointer.x_px = 260;
        inp.pointer.y_px = 55;
        (void)ui_update(ctx, &st, &inp);
        CHECK(st.hover_id != 0u, "T-097 8c: tab hover sets hover_id");
        make_frame(&fi, 3062, 1280, 720);
        CHECK(ui_build(ctx, &st, &fi) == UI_OK, "T-097 8c build tab hover");
        (void)rr_draw_list_begin(RR_PASS_UI);
        CHECK(ui_emit(ctx, &g_dl) == UI_OK, "T-097 8c emit tab hover");
        rr_draw_list_end(&g_dl);
        CHECK(t097_has_quad_in_band(44.0f, 44.0f, 28.0f, 28.0f, col_bg2),
              "T-097 8c: tab hover visuals still work");
        /* moving just below the tabs clears hover (bounds check, 8h) */
        make_input(&inp, 3064);
        inp.pointer.connected = 1u;
        inp.pointer.x_px = 260;
        inp.pointer.y_px = 80;
        (void)ui_update(ctx, &st, &inp);
        CHECK(st.hover_id == 0u, "T-097 8h: tab hit zone ends below tab row");
    }

    /* 8d: settings footer is wrapped in full instead of clipped with ellipsis. */
    {
        ui_state_init(ctx, &st);
        (void)ui_go(ctx, &st, UI_SCREEN_SETTINGS, 3500);
        for (i = 0; i < 5; i++)
            tap_key(ctx, &st, UI_KEY_TAB_NEXT, (mt_tick_t)(3502 + i * 2));
        CHECK(st.tab == 5u, "T-097 8d SYS tab selected");
        make_frame(&fi, 3520, 1280, 720);
        CHECK(ui_build(ctx, &st, &fi) == UI_OK, "T-097 8d build SYS");
        (void)rr_draw_list_begin(RR_PASS_UI);
        CHECK(ui_emit(ctx, &g_dl) == UI_OK, "T-097 8d emit SYS");
        rr_draw_list_end(&g_dl);
        CHECK(strstr(g_dl.text_buf, "Настройки сохраняются на выходе") != NULL,
              "T-097 8d: footer start present");
        CHECK(strstr(g_dl.text_buf, "OFL 1.1.") != NULL,
              "T-097 8d: footer tail rendered (not clipped with ellipsis)");
    }

    /* 8e: scrollbar track click maps accurately and drags; thumb can be grabbed. */
    {
        ui_state_init(ctx, &st);
        (void)ui_go(ctx, &st, UI_SCREEN_SETTINGS, 4000);
        tap_key(ctx, &st, UI_KEY_TAB_NEXT, 4002);
        CHECK(st.tab == 1u, "T-097 8e GFX tab");
        make_frame(&fi, 4004, 1280, 720);
        CHECK(ui_build(ctx, &st, &fi) == UI_OK, "T-097 8e build GFX scrollbar");
        /* track click near bottom: x=705, y=420 (below thumb at scroll 0, above arrow) */
        make_input(&inp, 4010);
        inp.pointer.connected = 1u;
        inp.pointer.x_px = 705;
        inp.pointer.y_px = 420;
        inp.pointer.buttons = 1u;
        (void)ui_update(ctx, &st, &inp);
        CHECK(st.scroll == 17u, "T-097 8e: track click jumps to max scroll");
        CHECK(st.focus == 19u, "T-097 8e: scroll maps to visible focus");
        /* drag upwards while held: y=300 -> middle scroll (ceil(0.5*17)=9) */
        make_input(&inp, 4011);
        inp.pointer.connected = 1u;
        inp.pointer.x_px = 705;
        inp.pointer.y_px = 300;
        inp.pointer.buttons = 1u;
        (void)ui_update(ctx, &st, &inp);
        CHECK(st.scroll == 9u, "T-097 8e: drag moves scrollbar to middle");
        /* y=180 (near top) -> scroll 0 */
        make_input(&inp, 4012);
        inp.pointer.connected = 1u;
        inp.pointer.x_px = 705;
        inp.pointer.y_px = 180;
        inp.pointer.buttons = 1u;
        (void)ui_update(ctx, &st, &inp);
        CHECK(st.scroll == 0u, "T-097 8e: drag moves scrollbar to top");
        /* release */
        make_input(&inp, 4013);
        inp.pointer.connected = 1u;
        inp.pointer.x_px = 705;
        inp.pointer.y_px = 180;
        inp.pointer.buttons = 0u;
        (void)ui_update(ctx, &st, &inp);
        /* rebuild and grab the thumb itself at the top, drag to bottom */
        make_frame(&fi, 4014, 1280, 720);
        CHECK(ui_build(ctx, &st, &fi) == UI_OK, "T-097 8e build after drag");
        make_input(&inp, 4020);
        inp.pointer.connected = 1u;
        inp.pointer.x_px = 705;
        inp.pointer.y_px = 202; /* thumb centre at scroll 0 (162..242) */
        inp.pointer.buttons = 1u;
        (void)ui_update(ctx, &st, &inp);
        CHECK(st.scroll == 0u, "T-097 8e: thumb press keeps position");
        make_input(&inp, 4021);
        inp.pointer.connected = 1u;
        inp.pointer.x_px = 705;
        inp.pointer.y_px = 400;
        inp.pointer.buttons = 1u;
        (void)ui_update(ctx, &st, &inp);
        CHECK(st.scroll == 17u, "T-097 8e: thumb drag reaches bottom");
        make_input(&inp, 4022);
        inp.pointer.connected = 1u;
        inp.pointer.x_px = 705;
        inp.pointer.y_px = 400;
        inp.pointer.buttons = 0u;
        (void)ui_update(ctx, &st, &inp);
        /* hover over scrollbar thumb sets hover_id (cursor pointer, 8h) */
        make_frame(&fi, 4024, 1280, 720);
        CHECK(ui_build(ctx, &st, &fi) == UI_OK, "T-097 8e build hover thumb");
        make_input(&inp, 4026);
        inp.pointer.connected = 1u;
        inp.pointer.x_px = 705;
        inp.pointer.y_px = 420;
        (void)ui_update(ctx, &st, &inp);
        CHECK(st.hover_id != 0u, "T-097 8e/8h: scrollbar thumb hover id");
    }

    /* 8f: focused amber row keeps dark arrows on hover; unfocused row hovers amber. */
    {
        ui_destroy(ctx);
        ctx = new_ctx_with_defaults(&st);
        (void)ui_go(ctx, &st, UI_SCREEN_SETTINGS, 5000);
        CHECK(st.focus == 0u, "T-097 8f: settings row 0 focused by default");
        make_frame(&fi, 5002, 1280, 720);
        CHECK(ui_build(ctx, &st, &fi) == UI_OK, "T-097 8f build UI tab");
        /* hover right arrow of focused row 0 (x=660..688, y=146..190) */
        make_input(&inp, 5004);
        inp.pointer.connected = 1u;
        inp.pointer.x_px = 674;
        inp.pointer.y_px = 168;
        (void)ui_update(ctx, &st, &inp);
        CHECK(st.hover_id != 0u, "T-097 8f hover arrow hit");
        make_frame(&fi, 5006, 1280, 720);
        CHECK(ui_build(ctx, &st, &fi) == UI_OK, "T-097 8f build hover row0");
        (void)rr_draw_list_begin(RR_PASS_UI);
        CHECK(ui_emit(ctx, &g_dl) == UI_OK, "T-097 8f emit hover row0");
        rr_draw_list_end(&g_dl);
        {
            uint32_t c = 0;
            CHECK(t097_text_color_at("→", 146.0f + 13.0f, &c),
                  "T-097 8f: focused right arrow emitted");
            CHECK(c == col_bg, "T-097 8f: focused arrow stays dark on hover");
        }
        /* unfocused row 1 arrow hovers amber */
        make_input(&inp, 5010);
        inp.pointer.connected = 1u;
        inp.pointer.x_px = 674;
        inp.pointer.y_px = 146 + 44 + 22;
        (void)ui_update(ctx, &st, &inp);
        make_frame(&fi, 5012, 1280, 720);
        CHECK(ui_build(ctx, &st, &fi) == UI_OK, "T-097 8f build hover row1");
        (void)rr_draw_list_begin(RR_PASS_UI);
        CHECK(ui_emit(ctx, &g_dl) == UI_OK, "T-097 8f emit hover row1");
        rr_draw_list_end(&g_dl);
        {
            uint32_t c = 0;
            CHECK(t097_text_color_at("→", 146.0f + 44.0f + 13.0f, &c),
                  "T-097 8f: unfocused right arrow emitted");
            CHECK(c == col_amber, "T-097 8f: unfocused arrow hover stays amber");
        }
    }

    /* 8g: keyboard fallback shown in disabled (dim) colour; HID pad in normal HI. */
    {
        ui_state_init(ctx, &st);
        make_frame(&fi, 6000, 1280, 720);
        CHECK(ui_build(ctx, &st, &fi) == UI_OK, "T-097 8g build MAIN");
        (void)rr_draw_list_begin(RR_PASS_UI);
        CHECK(ui_emit(ctx, &g_dl) == UI_OK, "T-097 8g emit MAIN");
        rr_draw_list_end(&g_dl);
        {
            uint32_t c = 0;
            CHECK(t097_text_color_at("КЛАВИАТУРА", -1.0f, &c), "T-097 8g: keyboard label emitted");
            CHECK(c == col_dim, "T-097 8g: keyboard label uses disabled colour");
        }
        st.flags |= UI_STATE_FLAG_PAD_CONNECTED;
        make_frame(&fi, 6002, 1280, 720);
        CHECK(ui_build(ctx, &st, &fi) == UI_OK, "T-097 8g build MAIN pad");
        (void)rr_draw_list_begin(RR_PASS_UI);
        CHECK(ui_emit(ctx, &g_dl) == UI_OK, "T-097 8g emit MAIN pad");
        rr_draw_list_end(&g_dl);
        {
            uint32_t c = 0;
            CHECK(t097_text_color_at("HID-ПУЛЬТ", -1.0f, &c), "T-097 8g: HID label emitted");
            CHECK(c == col_hi, "T-097 8g: HID label uses normal colour");
        }
        /* settings INPUT device row also dims for keyboard when not focused */
        ui_state_init(ctx, &st);
        (void)ui_go(ctx, &st, UI_SCREEN_SETTINGS, 6010);
        tap_key(ctx, &st, UI_KEY_TAB_NEXT, 6012);
        tap_key(ctx, &st, UI_KEY_TAB_NEXT, 6014);
        tap_key(ctx, &st, UI_KEY_DOWN, 6016);
        make_frame(&fi, 6018, 1280, 720);
        CHECK(ui_build(ctx, &st, &fi) == UI_OK, "T-097 8g build INPUT");
        (void)rr_draw_list_begin(RR_PASS_UI);
        CHECK(ui_emit(ctx, &g_dl) == UI_OK, "T-097 8g emit INPUT");
        rr_draw_list_end(&g_dl);
        {
            uint32_t c = 0;
            CHECK(t097_text_color_at("КЛАВИАТУРА", -1.0f, &c),
                  "T-097 8g: settings keyboard label emitted");
            CHECK(c == col_dim, "T-097 8g: settings keyboard label dimmed");
        }
    }

    /* 8h: pointer cursor signal (hover_id) covers clickable hits and modal bounds. */
    {
        ui_state_init(ctx, &st);
        make_frame(&fi, 6500, 1280, 720);
        CHECK(ui_build(ctx, &st, &fi) == UI_OK, "T-097 8h build MAIN");
        make_input(&inp, 6502);
        inp.pointer.connected = 1u;
        inp.pointer.x_px = 200;
        inp.pointer.y_px = 220;
        (void)ui_update(ctx, &st, &inp);
        CHECK(st.hover_id != 0u, "T-097 8h: MAIN clickable row has pointer cursor id");
        make_input(&inp, 6504);
        inp.pointer.connected = 1u;
        inp.pointer.x_px = 1200;
        inp.pointer.y_px = 700;
        (void)ui_update(ctx, &st, &inp);
        CHECK(st.hover_id == 0u, "T-097 8h: non-clickable area resets pointer cursor");
        /* modal: veil is not clickable, button is */
        (void)ui_open_modal(ctx, &st, UI_MODAL_CONFIRM_QUIT_APP, 6510);
        make_frame(&fi, 6512, 1280, 720);
        CHECK(ui_build(ctx, &st, &fi) == UI_OK, "T-097 8h build modal");
        make_input(&inp, 6514);
        inp.pointer.connected = 1u;
        inp.pointer.x_px = 100;
        inp.pointer.y_px = 100;
        (void)ui_update(ctx, &st, &inp);
        CHECK(st.hover_id == 0u, "T-097 8h: modal veil has no pointer cursor");
        /* modal buttons: find via emitted hit geometry from code: w=560, h>=160 centred */
        {
            float bx = (1280.0f - 560.0f) * 0.5f + 18.0f + 100.0f;
            float by = (720.0f - 160.0f) * 0.5f + 160.0f - 16.0f - 42.0f + 20.0f;
            make_input(&inp, 6516);
            inp.pointer.connected = 1u;
            inp.pointer.x_px = (int32_t)bx;
            inp.pointer.y_px = (int32_t)by;
            (void)ui_update(ctx, &st, &inp);
            CHECK(st.hover_id != 0u, "T-097 8h: modal button has pointer cursor id");
        }
        (void)ui_close_modal(ctx, &st, 0u, 6520);
    }

    /* PP1: no "SELECTED" plate, wrapped preset text, reduced card height. */
    {
        ui_state_init(ctx, &st);
        (void)ui_go(ctx, &st, UI_SCREEN_LEVELS, 7000);
        make_frame(&fi, 7002, 1280, 720);
        CHECK(ui_build(ctx, &st, &fi) == UI_OK, "T-097 PP1 build LEVELS");
        (void)rr_draw_list_begin(RR_PASS_UI);
        CHECK(ui_emit(ctx, &g_dl) == UI_OK, "T-097 PP1 emit LEVELS");
        rr_draw_list_end(&g_dl);
        CHECK(strstr(g_dl.text_buf, "ВЫБРАНО") == NULL && strstr(g_dl.text_buf, "SELECTED") == NULL,
              "T-097 PP1: selected preset plate removed");
        CHECK(strstr(g_dl.text_buf, "\xE2\x80\xA6") == NULL, "T-097 PP1/8d: no ellipsis on LEVELS");
        CHECK(strstr(g_dl.text_buf, "2807 1300KV") != NULL &&
                  strstr(g_dl.text_buf, "P45B") != NULL &&
                  strstr(g_dl.text_buf, "7\xC3\x97"
                                        "4\xC3\x97"
                                        "3") != NULL,
              "T-097 PP1: full 7\" preset spec is visible");
        CHECK(strstr(g_dl.text_buf, "\xE2\x89\x88"
                                    "5.2") != NULL &&
                  strstr(g_dl.text_buf, "30 \xD0\xB4\xD0\x91\xD0\xBC") != NULL,
              "T-097 PP1: full 7\" preset meta is visible");
        {
            int card_h_found = 0;
            float card_h = 0.0f;
            uint32_t k;
            for (k = 0; k < g_dl.rec_count; k++) {
                const rr_draw_cmd *c = &g_dl.rec[k];
                if (c->kind != (uint32_t)RR_CMD_QUAD)
                    continue;
                if (c->rect[0] > 83.0f && c->rect[0] < 85.0f && c->rect[1] > 149.0f &&
                    c->rect[1] < 151.0f && c->rect[2] > 0.5f && c->rect[2] < 3.5f &&
                    c->rect[3] > 60.0f && c->rect[3] < 125.0f) {
                    card_h = c->rect[3];
                    card_h_found = 1;
                    break;
                }
            }
            CHECK(card_h_found && card_h < 122.0f, "T-097 PP1: preset card height reduced");
        }
    }

    /* PP2: single click selects level, double click starts flight. */
    {
        ui_state_init(ctx, &st);
        tap_key(ctx, &st, UI_KEY_CONFIRM, 8000); /* MAIN -> LEVELS */
        make_frame(&fi, 8002, 1280, 720);
        CHECK(ui_build(ctx, &st, &fi) == UI_OK, "T-097 PP2 build LEVELS");
        (void)poll_events(ctx, ev, 128);
        st.pending_request = 0u;
        /* first click selects level 1 only */
        make_input(&inp, 8010);
        inp.pointer.connected = 1u;
        inp.pointer.x_px = 700;
        inp.pointer.y_px = 400;
        inp.pointer.buttons = 1u;
        (void)ui_update(ctx, &st, &inp);
        CHECK(st.focus == 1u, "T-097 PP2: single click selects level");
        CHECK(st.screen == UI_SCREEN_LEVELS && st.pending_request == 0u,
              "T-097 PP2: single click does not start flight");
        make_input(&inp, 8011);
        inp.pointer.connected = 1u;
        inp.pointer.x_px = 700;
        inp.pointer.y_px = 400;
        inp.pointer.buttons = 0u;
        (void)ui_update(ctx, &st, &inp);
        /* slow second click (> 400 ms) is not a double click */
        make_input(&inp, 12000);
        inp.pointer.connected = 1u;
        inp.pointer.x_px = 700;
        inp.pointer.y_px = 400;
        inp.pointer.buttons = 1u;
        (void)ui_update(ctx, &st, &inp);
        CHECK(st.screen == UI_SCREEN_LEVELS && st.pending_request == 0u,
              "T-097 PP2: slow second click does not start flight");
        make_input(&inp, 12001);
        inp.pointer.connected = 1u;
        inp.pointer.x_px = 700;
        inp.pointer.y_px = 400;
        inp.pointer.buttons = 0u;
        (void)ui_update(ctx, &st, &inp);
        /* double-click on preset card only selects it */
        make_input(&inp, 12500);
        inp.pointer.connected = 1u;
        inp.pointer.x_px = 200;
        inp.pointer.y_px = 320;
        inp.pointer.buttons = 1u;
        (void)ui_update(ctx, &st, &inp);
        make_input(&inp, 12501);
        inp.pointer.connected = 1u;
        inp.pointer.x_px = 200;
        inp.pointer.y_px = 320;
        inp.pointer.buttons = 0u;
        (void)ui_update(ctx, &st, &inp);
        make_input(&inp, 12550);
        inp.pointer.connected = 1u;
        inp.pointer.x_px = 200;
        inp.pointer.y_px = 320;
        inp.pointer.buttons = 1u;
        (void)ui_update(ctx, &st, &inp);
        make_input(&inp, 12551);
        inp.pointer.connected = 1u;
        inp.pointer.x_px = 200;
        inp.pointer.y_px = 320;
        inp.pointer.buttons = 0u;
        (void)ui_update(ctx, &st, &inp);
        CHECK(st.screen == UI_SCREEN_LEVELS && st.preset_cursor == 1u,
              "T-097 PP2: double-click preset selects only");
        /* double-click on level 1 starts flight with that level */
        make_input(&inp, 13000);
        inp.pointer.connected = 1u;
        inp.pointer.x_px = 700;
        inp.pointer.y_px = 400;
        inp.pointer.buttons = 1u;
        (void)ui_update(ctx, &st, &inp);
        make_input(&inp, 13001);
        inp.pointer.connected = 1u;
        inp.pointer.x_px = 700;
        inp.pointer.y_px = 400;
        inp.pointer.buttons = 0u;
        (void)ui_update(ctx, &st, &inp);
        CHECK(st.screen == UI_SCREEN_LEVELS, "T-097 PP2: first click of pair selects");
        make_input(&inp, 13100);
        inp.pointer.connected = 1u;
        inp.pointer.x_px = 700;
        inp.pointer.y_px = 400;
        inp.pointer.buttons = 1u;
        (void)ui_update(ctx, &st, &inp);
        CHECK(st.screen == UI_SCREEN_FLIGHT, "T-097 PP2: double click starts flight");
        CHECK((st.pending_request & (UI_REQ_LOAD_LEVEL | UI_REQ_START_FLIGHT)) ==
                  (UI_REQ_LOAD_LEVEL | UI_REQ_START_FLIGHT),
              "T-097 PP2: double click emits LOAD_LEVEL|START_FLIGHT");
        CHECK(st.level_id == 1u && st.drone_preset_id == 1u,
              "T-097 PP2: double click uses selected level/preset");
        n = poll_events(ctx, ev, 128);
        CHECK(events_contains_ab(ev, n, UI_EVT_START_FLIGHT, 1u, 1u),
              "T-097 PP2: START_FLIGHT event emitted");
    }
    (void)col_dim;
    ui_destroy(ctx);
}

static void test_hr001_levels_selection(void) {
    ui_state st;
    ui_ctx *ctx = new_ctx_with_defaults(&st);
    ui_frame_in fi;
    ui_input_frame inp;
    ui_event ev[64];
    (void)poll_events(ctx, ev, 64);
    tap_key(ctx, &st, UI_KEY_CONFIRM, 100); /* MAIN -> LEVELS */
    CHECK(st.screen == UI_SCREEN_LEVELS, "HR-001-01: MAIN confirm -> LEVELS");
    make_frame(&fi, 110, 1280, 720);
    CHECK(ui_build(ctx, &st, &fi) == UI_OK, "HR-001-01: build LEVELS");
    (void)poll_events(ctx, ev, 64);
    st.pending_request = 0u;

    /* клик по карточке пресета 1 (y 286..408): только выбор пресета */
    make_input(&inp, 120);
    inp.pointer.connected = 1u;
    inp.pointer.x_px = 200;
    inp.pointer.y_px = 320;
    inp.pointer.buttons = 1u;
    (void)ui_update(ctx, &st, &inp);
    CHECK(st.preset_cursor == 1u, "HR-001-01: click preset card selects preset");
    CHECK(st.screen == UI_SCREEN_LEVELS, "HR-001-01: click preset card stays LEVELS");
    CHECK(st.pending_request == 0u, "HR-001-01: click preset card no request");
    make_input(&inp, 121);
    inp.pointer.connected = 1u;
    inp.pointer.x_px = 200;
    inp.pointer.y_px = 320;
    inp.pointer.buttons = 0u;
    (void)ui_update(ctx, &st, &inp);
    make_frame(&fi, 122, 1280, 720);
    CHECK(ui_build(ctx, &st, &fi) == UI_OK, "HR-001-01: rebuild after preset click");

    /* клик по карточке уровня 1 (y 340..510): только фокус */
    make_input(&inp, 130);
    inp.pointer.connected = 1u;
    inp.pointer.x_px = 700;
    inp.pointer.y_px = 400;
    inp.pointer.buttons = 1u;
    (void)ui_update(ctx, &st, &inp);
    CHECK(st.focus == 1u, "HR-001-01: click level card selects level");
    CHECK(st.screen == UI_SCREEN_LEVELS, "HR-001-01: click level card stays LEVELS");
    CHECK(st.pending_request == 0u, "HR-001-01: click level card no request");
    make_input(&inp, 131);
    inp.pointer.connected = 1u;
    inp.pointer.x_px = 700;
    inp.pointer.y_px = 400;
    inp.pointer.buttons = 0u;
    (void)ui_update(ctx, &st, &inp);
    make_frame(&fi, 132, 1280, 720);
    CHECK(ui_build(ctx, &st, &fi) == UI_OK, "HR-001-01: rebuild after level click");

    /* клик по карточке уровня 0 и пресета 2 */
    make_input(&inp, 140);
    inp.pointer.connected = 1u;
    inp.pointer.x_px = 700;
    inp.pointer.y_px = 200;
    inp.pointer.buttons = 1u;
    (void)ui_update(ctx, &st, &inp);
    CHECK(st.focus == 0u && st.screen == UI_SCREEN_LEVELS && st.pending_request == 0u,
          "HR-001-01: click level 0 selects only");
    make_input(&inp, 141);
    inp.pointer.connected = 1u;
    inp.pointer.x_px = 700;
    inp.pointer.y_px = 200;
    inp.pointer.buttons = 0u;
    (void)ui_update(ctx, &st, &inp);
    make_frame(&fi, 142, 1280, 720);
    CHECK(ui_build(ctx, &st, &fi) == UI_OK, "HR-001-01: rebuild before preset2 click");
    make_input(&inp, 150);
    inp.pointer.connected = 1u;
    inp.pointer.x_px = 200;
    inp.pointer.y_px = 400;
    inp.pointer.buttons = 1u;
    (void)ui_update(ctx, &st, &inp);
    CHECK(st.preset_cursor == 2u && st.screen == UI_SCREEN_LEVELS && st.pending_request == 0u,
          "HR-001-01: click preset 2 selects only");
    make_input(&inp, 151);
    inp.pointer.connected = 1u;
    inp.pointer.x_px = 200;
    inp.pointer.y_px = 400;
    inp.pointer.buttons = 0u;
    (void)ui_update(ctx, &st, &inp);

    /* клавиатурное перемещение/смена пресета не стартует полёт */
    tap_key(ctx, &st, UI_KEY_DOWN, 160);
    CHECK(st.focus == 1u && st.screen == UI_SCREEN_LEVELS && st.pending_request == 0u,
          "HR-001-01: keyboard DOWN selects level only");
    tap_key(ctx, &st, UI_KEY_UP, 170);
    CHECK(st.focus == 0u, "HR-001-01: keyboard UP moves focus");
    tap_key(ctx, &st, UI_KEY_LEFT, 180);
    CHECK(st.preset_cursor == 1u, "HR-001-01: keyboard LEFT changes preset");
    tap_key(ctx, &st, UI_KEY_TAB_NEXT, 190);
    CHECK(st.preset_cursor == 2u, "HR-001-01: keyboard TAB_NEXT changes preset");
    CHECK(st.screen == UI_SCREEN_LEVELS && st.pending_request == 0u,
          "HR-001-01: keyboard selection stays LEVELS, no request");

    /* явное действие: клик по кнопке «В ПОЛЁТ» выбранной карточки */
    make_frame(&fi, 200, 1280, 720);
    CHECK(ui_build(ctx, &st, &fi) == UI_OK, "HR-001-01: rebuild before start action");
    make_input(&inp, 201);
    inp.pointer.connected = 1u;
    inp.pointer.x_px = 1050;
    inp.pointer.y_px = 170;
    inp.pointer.buttons = 0u;
    (void)ui_update(ctx, &st, &inp);
    make_input(&inp, 202);
    inp.pointer.connected = 1u;
    inp.pointer.x_px = 1050;
    inp.pointer.y_px = 170;
    inp.pointer.buttons = 1u;
    (void)ui_update(ctx, &st, &inp);
    CHECK(st.screen == UI_SCREEN_FLIGHT, "HR-001-01: explicit start action -> FLIGHT");
    CHECK((st.pending_request & (UI_REQ_LOAD_LEVEL | UI_REQ_START_FLIGHT)) ==
              (UI_REQ_LOAD_LEVEL | UI_REQ_START_FLIGHT),
          "HR-001-01: explicit start emits LOAD_LEVEL|START_FLIGHT");
    CHECK(st.level_id == 0u && st.drone_preset_id == 2u,
          "HR-001-01: start uses selected level/preset");
    st.pending_request = 0u;
    ui_destroy(ctx);

    /* явное подтверждение Enter тоже стартует полёт */
    ctx = new_ctx_with_defaults(&st);
    (void)poll_events(ctx, ev, 64);
    tap_key(ctx, &st, UI_KEY_CONFIRM, 300); /* MAIN -> LEVELS */
    tap_key(ctx, &st, UI_KEY_DOWN, 310);
    tap_key(ctx, &st, UI_KEY_TAB_PREV, 320);
    CHECK(st.screen == UI_SCREEN_LEVELS && st.pending_request == 0u,
          "HR-001-01: keyboard select before Enter stays LEVELS");
    tap_key(ctx, &st, UI_KEY_CONFIRM, 330);
    CHECK(st.screen == UI_SCREEN_FLIGHT, "HR-001-01: Enter confirm -> FLIGHT");
    CHECK((st.pending_request & (UI_REQ_LOAD_LEVEL | UI_REQ_START_FLIGHT)) ==
              (UI_REQ_LOAD_LEVEL | UI_REQ_START_FLIGHT),
          "HR-001-01: Enter emits LOAD_LEVEL|START_FLIGHT");
    st.pending_request = 0u;
    ui_destroy(ctx);
}

static void test_t102_bf_bridge_ui(void) {
    ui_state st;
    ui_ctx *ctx;
    ui_frame_in fi;
    ui_input_frame inp;
    ui_event ev[64];
    uint32_t n;
    uint64_t h0;
    mt_tick_t t = 100;
    int i;
    reset_stubs();
    ctx = new_ctx_with_defaults(&st);
    /* MAIN -> SETTINGS (DOWN, CONFIRM) -> вкладка DRONE (3×TAB_NEXT) -> строка 8. */
    tap_key(ctx, &st, UI_KEY_DOWN, t);
    tap_key(ctx, &st, UI_KEY_CONFIRM, t + 5);
    t += 10;
    for (i = 0; i < 3; i++) {
        tap_key(ctx, &st, UI_KEY_TAB_NEXT, t);
        t += 10;
    }
    CHECK(st.screen == UI_SCREEN_SETTINGS && st.tab == 3u, "T-102: DRONE/VTX tab");
    for (i = 0; i < 8; i++) {
        tap_key(ctx, &st, UI_KEY_DOWN, t);
        t += 5;
    }
    CHECK(st.focus == 8u, "T-102: Betaflight Configurator row 8 focus");
    CHECK(st.scroll >= 2u, "T-102: DRONE tab scrolled to row 8");
    (void)poll_events(ctx, ev, 64);
    st.pending_request = 0u;

    /* cleanroom/недоступно: строка disabled и явно помечена. */
    h0 = ui_state_hash(&st);
    ui_bf_bridge_set_state(ctx, 0u, 0u, UI_BF_ERR_NONE, 5761u, UI_BF_NOTICE_NONE);
    CHECK(ui_state_hash(&st) == h0, "T-102: bridge state is not part of ui_state_hash");
    make_input(&inp, t);
    (void)ui_update(ctx, &st, &inp);
    make_frame(&fi, t, 1280, 720);
    CHECK(ui_build(ctx, &st, &fi) == UI_OK, "T-102: build DRONE (unavailable)");
    (void)rr_draw_list_begin(RR_PASS_UI);
    CHECK(ui_emit(ctx, &g_dl) == UI_OK, "T-102: emit DRONE (unavailable)");
    rr_draw_list_end(&g_dl);
    CHECK(strstr(g_dl.text_buf, "ТОЛЬКО BETAFLIGHT") != NULL,
          "T-102: unavailable row marked BETAFLIGHT ONLY");
    CHECK(strstr(g_dl.text_buf, "НЕДОСТУПНО (CLEANROOM)") != NULL,
          "T-102: unavailable status text");
    CHECK(strstr(g_dl.text_buf, "ПОДКЛЮЧИТЬ") == NULL, "T-102: unavailable has no connect action");
    tap_key(ctx, &st, UI_KEY_CONFIRM, t + 1);
    n = poll_events(ctx, ev, 64);
    CHECK(!events_contains(ev, n, UI_EVT_VALUE_CHANGED, 0x1308u),
          "T-102: disabled row emits no toggle event");
    CHECK(st.pending_request == 0u, "T-102: no pending_request on disabled row");
    CHECK(st.screen == UI_SCREEN_SETTINGS, "T-102: stays on settings");

    /* betaflight, остановлен: «ПОДКЛЮЧИТЬ», CONFIRM -> событие 0x1308. */
    h0 = ui_state_hash(&st);
    ui_bf_bridge_set_state(ctx, 1u, 0u, UI_BF_ERR_NONE, 5761u, UI_BF_NOTICE_NONE);
    CHECK(ui_state_hash(&st) == h0, "T-102: state hash unchanged on bridge update");
    t += 5;
    make_input(&inp, t);
    (void)ui_update(ctx, &st, &inp);
    make_frame(&fi, t, 1280, 720);
    CHECK(ui_build(ctx, &st, &fi) == UI_OK, "T-102: build DRONE (stopped)");
    (void)rr_draw_list_begin(RR_PASS_UI);
    CHECK(ui_emit(ctx, &g_dl) == UI_OK, "T-102: emit DRONE (stopped)");
    rr_draw_list_end(&g_dl);
    CHECK(strstr(g_dl.text_buf, "ПОДКЛЮЧИТЬ") != NULL, "T-102: connect button label");
    CHECK(strstr(g_dl.text_buf, "ОТКЛЮЧЕНО") != NULL, "T-102: stopped status");
    CHECK(strstr(g_dl.text_buf, "127.0.0.1:5761") != NULL, "T-102: port 5761 shown");
    (void)poll_events(ctx, ev, 64);
    st.pending_request = 0u;
    tap_key(ctx, &st, UI_KEY_CONFIRM, t + 2);
    n = poll_events(ctx, ev, 64);
    CHECK(events_contains_ab(ev, n, UI_EVT_VALUE_CHANGED, 0x1308u, 0u),
          "T-102: CONFIRM emits toggle event (running=0)");
    CHECK(st.pending_request == 0u, "T-102: ui_layer.h contract untouched");

    /* запущен + уведомление об успехе; состояние и тост видны в UI. */
    ui_bf_bridge_set_state(ctx, 1u, 1u, UI_BF_ERR_NONE, 5761u, UI_BF_NOTICE_STARTED);
    t += 10;
    make_input(&inp, t);
    (void)ui_update(ctx, &st, &inp);
    make_frame(&fi, t, 1280, 720);
    CHECK(ui_build(ctx, &st, &fi) == UI_OK, "T-102: build DRONE (running)");
    (void)rr_draw_list_begin(RR_PASS_UI);
    CHECK(ui_emit(ctx, &g_dl) == UI_OK, "T-102: emit DRONE (running)");
    rr_draw_list_end(&g_dl);
    CHECK(strstr(g_dl.text_buf, "ОТКЛЮЧИТЬ") != NULL, "T-102: disconnect button label");
    CHECK(strstr(g_dl.text_buf, "ОЖИДАНИЕ CONFIGURATOR") != NULL, "T-102: running status text");
    CHECK(strstr(g_dl.text_buf, "МОСТ ЗАПУЩЕН") != NULL, "T-102: started notice visible");
    tap_key(ctx, &st, UI_KEY_CONFIRM, t + 2);
    n = poll_events(ctx, ev, 64);
    CHECK(events_contains_ab(ev, n, UI_EVT_VALUE_CHANGED, 0x1308u, 1u),
          "T-102: CONFIRM emits toggle event (running=1)");

    /* уведомление исчезает через UI_TOAST_TICKS. */
    t += (mt_tick_t)UI_TOAST_TICKS + 10u;
    make_input(&inp, t);
    (void)ui_update(ctx, &st, &inp);
    make_frame(&fi, t, 1280, 720);
    CHECK(ui_build(ctx, &st, &fi) == UI_OK, "T-102: build DRONE (notice expired)");
    (void)rr_draw_list_begin(RR_PASS_UI);
    CHECK(ui_emit(ctx, &g_dl) == UI_OK, "T-102: emit DRONE (notice expired)");
    rr_draw_list_end(&g_dl);
    CHECK(strstr(g_dl.text_buf, "МОСТ ЗАПУЩЕН") == NULL, "T-102: toast expires");

    /* ошибка «порт занят» + уведомление об ошибке. */
    ui_bf_bridge_set_state(ctx, 1u, 0u, UI_BF_ERR_PORT_BUSY, 5761u, UI_BF_NOTICE_ERR_BUSY);
    t += 10;
    make_input(&inp, t);
    (void)ui_update(ctx, &st, &inp);
    make_frame(&fi, t, 1280, 720);
    CHECK(ui_build(ctx, &st, &fi) == UI_OK, "T-102: build DRONE (busy)");
    (void)rr_draw_list_begin(RR_PASS_UI);
    CHECK(ui_emit(ctx, &g_dl) == UI_OK, "T-102: emit DRONE (busy)");
    rr_draw_list_end(&g_dl);
    CHECK(strstr(g_dl.text_buf, "ПОРТ ЗАНЯТ") != NULL, "T-102: busy error status");
    CHECK(strstr(g_dl.text_buf, "ОШИБКА") != NULL, "T-102: error label");
    CHECK(strstr(g_dl.text_buf, "ОШИБКА: ПОРТ ЗАНЯТ") != NULL, "T-102: busy error notice");
    CHECK(strstr(g_dl.text_buf, "ПОДКЛЮЧИТЬ") != NULL, "T-102: connect button after error");

    /* уведомление при остановке и при недоступности. */
    ui_bf_bridge_set_state(ctx, 1u, 0u, UI_BF_ERR_NONE, 5761u, UI_BF_NOTICE_STOPPED);
    t += 10;
    make_input(&inp, t);
    (void)ui_update(ctx, &st, &inp);
    make_frame(&fi, t, 1280, 720);
    CHECK(ui_build(ctx, &st, &fi) == UI_OK, "T-102: build DRONE (stopped notice)");
    (void)rr_draw_list_begin(RR_PASS_UI);
    CHECK(ui_emit(ctx, &g_dl) == UI_OK, "T-102: emit DRONE (stopped notice)");
    rr_draw_list_end(&g_dl);
    CHECK(strstr(g_dl.text_buf, "МОСТ ОСТАНОВЛЕН") != NULL, "T-102: stopped notice");
    ui_bf_bridge_set_state(ctx, 0u, 0u, UI_BF_ERR_NONE, 5761u, UI_BF_NOTICE_ERR_UNAVAILABLE);
    t += 10;
    make_input(&inp, t);
    (void)ui_update(ctx, &st, &inp);
    make_frame(&fi, t, 1280, 720);
    CHECK(ui_build(ctx, &st, &fi) == UI_OK, "T-102: build DRONE (unavail notice)");
    (void)rr_draw_list_begin(RR_PASS_UI);
    CHECK(ui_emit(ctx, &g_dl) == UI_OK, "T-102: emit DRONE (unavail notice)");
    rr_draw_list_end(&g_dl);
    CHECK(strstr(g_dl.text_buf, "НЕДОСТУПНО: НУЖНА BETAFLIGHT-СБОРКА") != NULL,
          "T-102: unavailable notice");
    CHECK(strstr(g_dl.text_buf, "ТОЛЬКО BETAFLIGHT") != NULL,
          "T-102: unavailable row still marked");
    ui_destroy(ctx);
}

/* T-100 (HR-002-8j1): привязка по фронту меньшее->большее, порог ~15%. */
static void test_t100_bindings_rise_algorithm(void) {
    ui_state st;
    ui_ctx *ctx;
    ui_event ev[128];
    uint32_t n;
    mt_tick_t t = 2000;
    int32_t base[8] = {1024, 1024, 1024, 1024, 0, 2047, 0, 0};
    int32_t cur[8];
    const hid_switch_cfg *sw;
    reset_stubs();
    setup_bind_profile();
    ctx = new_ctx_with_defaults(&st);
    (void)ui_go(ctx, &st, UI_SCREEN_BINDINGS, t);
    t += 10;
    CHECK(st.focus == 0u, "T-100: bindings focus ARM");
    CHECK(ctx->bindings[0].set == 1u && ctx->bindings[0].aux == 0u,
          "T-100: arm switch loaded from profile");
    CHECK(ctx->bindings[2].set == 1u && ctx->bindings[2].aux == 1u &&
              ctx->bindings[2].positions == 3u,
          "T-100: 3-pos mode switch loaded from profile");
    CHECK(ctx->bindings[7].set == 0u, "T-100: free aux unset from profile");
    tap_key(ctx, &st, UI_KEY_UP, t);
    t += 10;
    CHECK(st.focus == 7u, "T-100: select FREE AUX row");
    tap_key(ctx, &st, UI_KEY_CONFIRM, t);
    t += 10;
    (void)poll_events(ctx, ev, 128);
    /* baseline: AUX2 (axis5) high; AUX1/AUX3/AUX4 low */
    bind_tick(ctx, &st, t, base, 0);
    t += 133;
    CHECK(ctx->bind_aux_connected == 1u && ctx->detect_seen == 1u, "T-100: baseline captured");
    /* descending AUX2 high -> low: must not bind */
    memcpy(cur, base, sizeof(cur));
    cur[5] = 0;
    bind_tick(ctx, &st, t, cur, 0);
    t += 133;
    CHECK(ctx->detect_hold_started == 0u, "T-100: descending edge ignored");
    bind_tick(ctx, &st, t + 2500, cur, 0);
    t += 2650;
    CHECK(ctx->bindings[7].set == 0u && ctx->detect_conflict == 0u,
          "T-100: descending edge does not bind");
    n = poll_events(ctx, ev, 128);
    CHECK(!events_contains_ab(ev, n, UI_EVT_VALUE_CHANGED, 0x2000u + 7u, 5u),
          "T-100: no conflict on descending edge");
    /* rising AUX4 (axis7) low -> high */
    memcpy(cur, base, sizeof(cur));
    cur[5] = 0;
    cur[7] = 2047;
    bind_tick(ctx, &st, t, cur, 0);
    t += 133;
    CHECK(ctx->detect_hold_started == 1u && ctx->detect_pending_aux == 3u,
          "T-100: rising edge on AUX4 detected");
    bind_tick(ctx, &st, t, cur, 0);
    t += 133;
    bind_tick(ctx, &st, t + UI_DETECT_HOLD_TICKS, cur, 0);
    t += (mt_tick_t)UI_DETECT_HOLD_TICKS + 100;
    CHECK(ctx->bindings[7].set == 1u && ctx->bindings[7].aux == 3u,
          "T-100: FREE AUX bound to AUX4");
    CHECK(ctx->bindings[7].lo == 1700u && ctx->bindings[7].hi == 2100u,
          "T-100: default range for high edge (1700-2100)");
    CHECK(g_set_profile_calls >= 1u, "T-100: binding applied to HID profile");
    sw = find_sw(&g_last_set_profile, "free_aux");
    CHECK(sw != NULL && sw->aux_channel == 3u, "T-100: profile has free_aux on AUX4");
    CHECK((st.pending_request & UI_REQ_SAVE_HID_PROFILE) != 0u,
          "T-100: SAVE_HID_PROFILE requested");
    n = poll_events(ctx, ev, 128);
    CHECK(events_contains_ab(ev, n, UI_EVT_VALUE_CHANGED, 0x2000u + 7u, 3u),
          "T-100: binding applied event");
    /* emulate active profile updated by hid_set_profile */
    g_profile = g_last_set_profile;
    /* threshold 25%: a 20% 6-position step must not trigger */
    tap_key(ctx, &st, UI_KEY_DOWN, t);
    t += 10;
    tap_key(ctx, &st, UI_KEY_DOWN, t);
    t += 10;
    CHECK(st.focus == 1u, "T-100: select PREARM row");
    tap_key(ctx, &st, UI_KEY_CONFIRM, t);
    t += 10;
    (void)poll_events(ctx, ev, 128);
    ui_bindings_set_rise_threshold_permille(ctx, 250u);
    CHECK(ui_bindings_get_rise_threshold_permille(ctx) == 250u,
          "T-100: rise threshold configurable");
    memcpy(cur, base, sizeof(cur));
    cur[5] = 0;
    cur[7] = 0;
    bind_tick(ctx, &st, t, cur, 0);
    t += 133;
    cur[5] = 410; /* ~20% of full 0..2047 range */
    bind_tick(ctx, &st, t, cur, 0);
    t += 133;
    CHECK(ctx->detect_hold_started == 0u && ctx->detect_pending_aux == 0xFFu,
          "T-100: 20% rise rejected at 25% threshold");
    ui_bindings_set_rise_threshold_permille(ctx, 150u);
    CHECK(ui_bindings_get_rise_threshold_permille(ctx) == 150u, "T-100: threshold back to 15%");
    cur[5] = 0;
    bind_tick(ctx, &st, t, cur, 0);
    t += 133;
    cur[5] = 308; /* ~15.05% of full range */
    bind_tick(ctx, &st, t, cur, 0);
    t += 133;
    CHECK(ctx->detect_hold_started == 1u && ctx->detect_pending_aux == 1u,
          "T-100: 15% rise accepted at 15% threshold (AUX2)");
    ui_bindings_cancel_detect(ctx, &st, t);
    t += 134;
    /* 14.6% rise rejected at 15%, accepted at 14% */
    tap_key(ctx, &st, UI_KEY_CONFIRM, t);
    t += 10;
    memcpy(cur, base, sizeof(cur));
    cur[5] = 0;
    cur[7] = 0;
    bind_tick(ctx, &st, t, cur, 0);
    t += 133;
    cur[5] = 300;
    bind_tick(ctx, &st, t, cur, 0);
    t += 133;
    CHECK(ctx->detect_hold_started == 0u, "T-100: 14.6% rise rejected at 15%");
    ui_bindings_set_rise_threshold_permille(ctx, 140u);
    cur[5] = 0;
    bind_tick(ctx, &st, t, cur, 0);
    t += 133;
    cur[5] = 300;
    bind_tick(ctx, &st, t, cur, 0);
    t += 133;
    CHECK(ctx->detect_hold_started == 1u && ctx->detect_pending_aux == 1u,
          "T-100: 14.6% rise accepted at 14% threshold");
    ui_bindings_cancel_detect(ctx, &st, t);
    t += 134;
    /* button source on another channel (AUX11 = button 0) */
    if (g_profile.switch_count < HID_MAX_SWITCHES) {
        hid_switch_cfg *bsw = &g_profile.switches[g_profile.switch_count++];
        memset(bsw, 0, sizeof(*bsw));
        snprintf(bsw->name, sizeof(bsw->name), "%s", "prearm");
        bsw->source = 1u;
        bsw->index = 0u;
        bsw->positions = 2u;
        bsw->aux_channel = 10u;
        bsw->threshold_milli[0] = 0;
        bsw->threshold_milli[1] = 0;
    }
    tap_key(ctx, &st, UI_KEY_CONFIRM, t);
    t += 10;
    (void)poll_events(ctx, ev, 128);
    memset(cur, 0, sizeof(cur));
    bind_tick(ctx, &st, t, cur, 0u);
    t += 133;
    bind_tick(ctx, &st, t, cur, 1u);
    t += 133;
    CHECK(ctx->detect_hold_started == 1u && ctx->detect_pending_aux == 10u,
          "T-100: button rising edge on AUX11 detected");
    bind_tick(ctx, &st, t, cur, 1u);
    t += 133;
    bind_tick(ctx, &st, t + UI_DETECT_HOLD_TICKS, cur, 1u);
    CHECK(ctx->bindings[1].set == 1u && ctx->bindings[1].aux == 10u &&
              ctx->bindings[1].source == 1u && ctx->bindings[1].index == 0u,
          "T-100: PREARM bound from button switch to AUX11");
    ui_destroy(ctx);
}

/* T-100 (HR-002-8j2): кнопка «Отмена» в конфликте занятого канала. */
static void test_t100_bindings_cancel_button(void) {
    ui_state st;
    ui_ctx *ctx;
    ui_event ev[128];
    uint32_t n;
    mt_tick_t t = 3000;
    int32_t cur[8] = {1024, 1024, 1024, 1024, 0, 0, 0, 0};
    ui_frame_in bfi;
    const ui_hit *hit;
    reset_stubs();
    setup_bind_profile();
    ctx = new_ctx_with_defaults(&st);
    (void)ui_go(ctx, &st, UI_SCREEN_BINDINGS, t);
    t += 10;
    tap_key(ctx, &st, UI_KEY_UP, t);
    t += 10;
    tap_key(ctx, &st, UI_KEY_CONFIRM, t);
    t += 10;
    (void)poll_events(ctx, ev, 128);
    bind_tick(ctx, &st, t, cur, 0);
    t += 133;
    cur[4] = 2047; /* AUX1 busy with ARM */
    bind_tick(ctx, &st, t, cur, 0);
    t += 133;
    bind_tick(ctx, &st, t, cur, 0);
    t += 133;
    bind_tick(ctx, &st, t + UI_DETECT_HOLD_TICKS, cur, 0);
    t += (mt_tick_t)UI_DETECT_HOLD_TICKS + 100;
    CHECK(ctx->detect_conflict == 1u && ctx->detect_conflict_aux == 0u &&
              ctx->detect_conflict_reason == 1u,
          "T-100: busy channel conflict raised");
    make_frame(&bfi, t, 1280, 720);
    CHECK(ui_build(ctx, &st, &bfi) == UI_OK, "T-100: build conflict frame");
    (void)rr_draw_list_begin(RR_PASS_UI);
    CHECK(ui_emit(ctx, &g_dl) == UI_OK, "T-100: emit conflict frame");
    rr_draw_list_end(&g_dl);
    CHECK(strstr(g_dl.text_buf, "ПОДТВЕРДИТЬ ЗАМЕНУ") != NULL,
          "T-100: confirm replace button drawn");
    CHECK(strstr(g_dl.text_buf, "ОТМЕНА") != NULL, "T-100: cancel button drawn");
    hit = find_hit(ctx, 0x9201u);
    CHECK(hit != NULL && hit->kind == UI_HIT_ACTION && hit->aux == 1,
          "T-100: cancel button hit zone");
    n = poll_events(ctx, ev, 128);
    (void)n;
    if (hit) {
        click_virtual(ctx, &st, (int)(hit->x + hit->w * 0.5f), (int)(hit->y + hit->h * 0.5f),
                      t + 10);
        t += 20;
    }
    CHECK(ctx->detect_conflict == 0u, "T-100: cancel clears conflict");
    CHECK(ctx->bindings[7].set == 0u, "T-100: cancel keeps FREE AUX unbound");
    CHECK(ctx->bindings[0].set == 1u && ctx->bindings[0].aux == 0u,
          "T-100: cancel keeps ARM bound");
    CHECK(g_set_profile_calls == 0u, "T-100: cancel does not modify HID profile");
    n = poll_events(ctx, ev, 128);
    CHECK(events_contains_ab(ev, n, UI_EVT_VALUE_CHANGED, 0x2000u + 7u, 2u),
          "T-100: cancel event emitted");
    ui_destroy(ctx);
}

/* T-100 (HR-002-8j3): AUX1..AUX12 в окне со скроллом, белая полоска значения. */
static void test_t100_bindings_aux_bars_scroll(void) {
    ui_state st;
    ui_ctx *ctx;
    mt_tick_t t = 4000;
    ui_frame_in fi;
    int32_t cur[8] = {1024, 1024, 1024, 1024, 0, 0, 0, 2047};
    int i;
    int scroll_hits = 0;
    const ui_hit *hit;
    uint32_t k;
    reset_stubs();
    setup_bind_profile();
    ctx = new_ctx_with_defaults(&st);
    (void)ui_go(ctx, &st, UI_SCREEN_BINDINGS, t);
    t += 10;
    make_frame(&fi, t, 1280, 720);
    CHECK(ui_build(ctx, &st, &fi) == UI_OK, "T-100: build bindings default");
    (void)rr_draw_list_begin(RR_PASS_UI);
    CHECK(ui_emit(ctx, &g_dl) == UI_OK, "T-100: emit bindings default");
    rr_draw_list_end(&g_dl);
    CHECK(strstr(g_dl.text_buf, "AUX1\n") != NULL || strstr(g_dl.text_buf, "AUX1") != NULL,
          "T-100: AUX1 bar drawn");
    CHECK(strstr(g_dl.text_buf, "AUX5") != NULL, "T-100: AUX5 bar drawn in window");
    CHECK(strstr(g_dl.text_buf, "AUX12") == NULL, "T-100: AUX12 hidden before scroll");
    CHECK(count_white_markers(&g_dl) == 0, "T-100: no live marker before HID sample");
    for (k = 0u; k < ctx->hit_count; k++) {
        if (ctx->hits[k].kind == UI_HIT_SCROLL &&
            ctx->hits[k].row == (uint16_t)UI_SCROLL_BINDINGS_AUX)
            scroll_hits++;
    }
    CHECK(scroll_hits == 4, "T-100: AUX window scrollbar hit zones");
    CHECK(ctx->bind_aux_scroll == 0u, "T-100: initial AUX scroll 0");
    /* live value on AUX4 (axis7 high -> +1) */
    bind_tick(ctx, &st, t, cur, 0);
    t += 20;
    make_frame(&fi, t, 1280, 720);
    CHECK(ui_build(ctx, &st, &fi) == UI_OK, "T-100: build bindings with live value");
    (void)rr_draw_list_begin(RR_PASS_UI);
    CHECK(ui_emit(ctx, &g_dl) == UI_OK, "T-100: emit bindings with live value");
    rr_draw_list_end(&g_dl);
    CHECK(count_white_markers(&g_dl) >= 1, "T-100: white channel value marker drawn");
    {
        int found_protrude = 0;
        uint32_t r;
        for (r = 0u; r < g_dl.rec_count; r++) {
            const rr_draw_cmd *c = &g_dl.rec[r];
            if (c->kind == (uint32_t)RR_CMD_QUAD && c->color == UI_COL_WHITE &&
                c->rect[3] > 19.0f && c->rect[3] < 21.0f && c->rect[2] > 2.0f &&
                c->rect[2] < 4.0f) {
                if (c->rect[0] > 1060.0f && c->rect[0] < 1085.0f)
                    found_protrude = 1;
            }
        }
        CHECK(found_protrude, "T-100: white marker at AUX4 right edge, protrudes 2px");
    }
    /* wheel inside AUX window scrolls down */
    {
        ui_input_frame inp;
        make_input(&inp, t);
        inp.pointer.connected = 1u;
        inp.pointer.x_px = 900;
        inp.pointer.y_px = 420;
        inp.pointer.wheel = -1;
        (void)ui_update(ctx, &st, &inp);
        t += 10;
        CHECK(ctx->bind_aux_scroll == 1u, "T-100: wheel inside AUX window scrolls");
    }
    /* arrow click in scrollbar scrolls */
    make_frame(&fi, t, 1280, 720);
    CHECK(ui_build(ctx, &st, &fi) == UI_OK, "T-100: rebuild for scrollbar");
    hit = NULL;
    for (k = 0u; k < ctx->hit_count; k++) {
        if (ctx->hits[k].kind == UI_HIT_SCROLL &&
            ctx->hits[k].row == (uint16_t)UI_SCROLL_BINDINGS_AUX && ctx->hits[k].aux == 1)
            hit = &ctx->hits[k];
    }
    CHECK(hit != NULL, "T-100: scrollbar down arrow hit");
    if (hit) {
        click_virtual(ctx, &st, (int)(hit->x + hit->w * 0.5f), (int)(hit->y + hit->h * 0.5f),
                      t + 10);
        t += 20;
        CHECK(ctx->bind_aux_scroll == 2u, "T-100: scrollbar arrow step");
    }
    /* bounds: max scroll = 12 - 5 = 7, min = 0 */
    for (i = 0; i < 20; i++)
        ui_scroll_action(ctx, &st, UI_SCROLL_BINDINGS_AUX, 1, 1, 0u, t);
    CHECK(ctx->bind_aux_scroll == 7u, "T-100: AUX scroll clamps at max (AUX12)");
    make_frame(&fi, t, 1280, 720);
    CHECK(ui_build(ctx, &st, &fi) == UI_OK, "T-100: build scrolled AUX list");
    (void)rr_draw_list_begin(RR_PASS_UI);
    CHECK(ui_emit(ctx, &g_dl) == UI_OK, "T-100: emit scrolled AUX list");
    rr_draw_list_end(&g_dl);
    CHECK(strstr(g_dl.text_buf, "AUX12") != NULL, "T-100: AUX12 visible after scroll");
    CHECK(strstr(g_dl.text_buf, "AUX8") != NULL, "T-100: AUX8 visible at max scroll");
    CHECK(strstr(g_dl.text_buf, "AUX1\n") == NULL, "T-100: AUX1 hidden at max scroll");
    for (i = 0; i < 20; i++)
        ui_scroll_action(ctx, &st, UI_SCROLL_BINDINGS_AUX, -1, 1, 0u, t);
    CHECK(ctx->bind_aux_scroll == 0u, "T-100: AUX scroll clamps at min (0)");
    ui_destroy(ctx);
}

/* T-100 (HR-002-8j4): редактирование МИН/МАКС стрелками, границы, сохранение. */
static void test_t100_bindings_range_editor(void) {
    ui_state st;
    ui_ctx *ctx;
    ui_event ev[128];
    uint32_t n;
    mt_tick_t t = 5000;
    ui_frame_in fi;
    const ui_hit *hit;
    int i;
    hid_profile saved;
    ui_ctx *ctx2;
    ui_state st2;
    reset_stubs();
    setup_bind_profile();
    ctx = new_ctx_with_defaults(&st);
    (void)ui_go(ctx, &st, UI_SCREEN_BINDINGS, t);
    t += 10;
    CHECK(ctx->bindings[0].set == 1u && ctx->bindings[0].lo == 1358u &&
              ctx->bindings[0].hi == 1743u,
          "T-100: ARM range loaded from profile thresholds");
    make_frame(&fi, t, 1280, 720);
    CHECK(ui_build(ctx, &st, &fi) == UI_OK, "T-100: build range editor");
    hit = find_hit(ctx, 0x9310u);
    CHECK(hit != NULL && hit->kind == UI_HIT_ARROW && hit->row == 0u && hit->aux == -1,
          "T-100: min left arrow hit");
    hit = find_hit(ctx, 0x9311u);
    CHECK(hit != NULL && hit->row == 0u && hit->aux == 1, "T-100: min right arrow hit");
    hit = find_hit(ctx, 0x9313u);
    CHECK(hit != NULL && hit->row == 1u && hit->aux == 1, "T-100: max right arrow hit");
    hit = find_hit(ctx, 0x9311u);
    if (hit) {
        click_virtual(ctx, &st, (int)(hit->x + hit->w * 0.5f), (int)(hit->y + hit->h * 0.5f),
                      t + 10);
        t += 20;
    }
    CHECK(ctx->bindings[0].lo == 1383u, "T-100: min arrow increments by 25 us");
    CHECK(g_set_profile_calls >= 1u, "T-100: range edit applied to profile");
    CHECK((st.pending_request & UI_REQ_SAVE_HID_PROFILE) != 0u,
          "T-100: range edit requests profile save");
    {
        const hid_switch_cfg *sw = find_sw(&g_last_set_profile, "arm");
        CHECK(sw != NULL && sw->threshold_milli[0] != -350,
              "T-100: profile threshold updated after min edit");
    }
    /* keyboard: min left back, clamp at 1000 */
    tap_key(ctx, &st, UI_KEY_LEFT, t);
    t += 10;
    CHECK(ctx->bindings[0].lo == 1358u, "T-100: keyboard LEFT decrements min");
    for (i = 0; i < 200; i++)
        tap_key(ctx, &st, UI_KEY_LEFT, t + (mt_tick_t)i);
    t += 210;
    CHECK(ctx->bindings[0].lo == 1000u, "T-100: min clamps at 1000");
    tap_key(ctx, &st, UI_KEY_LEFT, t);
    t += 10;
    CHECK(ctx->bindings[0].lo == 1000u, "T-100: min stays at lower bound");
    /* switch to max with Q/E */
    tap_key(ctx, &st, UI_KEY_TAB_NEXT, t);
    t += 10;
    CHECK(ctx->bind_edit_field == 1u, "T-100: Q/E toggles MIN/MAX field");
    for (i = 0; i < 30; i++)
        tap_key(ctx, &st, UI_KEY_RIGHT, t + (mt_tick_t)i);
    t += 40;
    CHECK(ctx->bindings[0].hi == 2100u, "T-100: max clamps at 2100");
    for (i = 0; i < 60; i++)
        tap_key(ctx, &st, UI_KEY_LEFT, t + (mt_tick_t)i);
    t += 70;
    CHECK(ctx->bindings[0].hi == 1050u, "T-100: max clamps at min + span (1050)");
    tap_key(ctx, &st, UI_KEY_LEFT, t);
    t += 10;
    CHECK(ctx->bindings[0].hi == 1050u, "T-100: max stays at lower bound");
    tap_key(ctx, &st, UI_KEY_RIGHT, t);
    t += 10;
    CHECK(ctx->bindings[0].hi == 1075u, "T-100: max increments by 25 us");
    /* edit min cannot exceed max - span */
    tap_key(ctx, &st, UI_KEY_TAB_NEXT, t);
    t += 10;
    CHECK(ctx->bind_edit_field == 0u, "T-100: toggle back to MIN");
    for (i = 0; i < 60; i++)
        tap_key(ctx, &st, UI_KEY_RIGHT, t + (mt_tick_t)i);
    t += 70;
    CHECK(ctx->bindings[0].lo == 1025u, "T-100: min clamps at max - span (1025)");
    /* pointer: max right arrow */
    make_frame(&fi, t, 1280, 720);
    CHECK(ui_build(ctx, &st, &fi) == UI_OK, "T-100: rebuild after keyboard edits");
    hit = find_hit(ctx, 0x9313u);
    if (hit) {
        click_virtual(ctx, &st, (int)(hit->x + hit->w * 0.5f), (int)(hit->y + hit->h * 0.5f),
                      t + 10);
        t += 20;
    }
    CHECK(ctx->bindings[0].hi == 1100u, "T-100: pointer max arrow increments");
    n = poll_events(ctx, ev, 128);
    CHECK(events_contains(ev, n, UI_EVT_VALUE_CHANGED, 0x2300u),
          "T-100: range change event emitted");
    saved = g_last_set_profile;
    /* reload from saved active profile */
    g_profile = saved;
    ctx2 = new_ctx_with_defaults(&st2);
    (void)ui_go(ctx2, &st2, UI_SCREEN_BINDINGS, t + 100);
    CHECK(ctx2->bindings[0].set == 1u && ctx2->bindings[0].lo == 1025u &&
              ctx2->bindings[0].hi == 1100u,
          "T-100: edited range restored from HID profile");
    ui_destroy(ctx2);
    /* clear -> switch aux becomes 0xFF, arrows hidden */
    tap_key(ctx, &st, UI_KEY_DELETE, t);
    t += 10;
    CHECK(ctx->bindings[0].set == 0u && ctx->bindings[0].aux == 0xFFu,
          "T-100: clear resets binding");
    {
        const hid_switch_cfg *sw = find_sw(&g_last_set_profile, "arm");
        CHECK(sw != NULL && sw->aux_channel == 0xFFu, "T-100: clear disables profile switch");
    }
    make_frame(&fi, t, 1280, 720);
    CHECK(ui_build(ctx, &st, &fi) == UI_OK, "T-100: build after clear");
    CHECK(find_hit(ctx, 0x9310u) == NULL && find_hit(ctx, 0x9313u) == NULL,
          "T-100: range arrows hidden for unset binding");
    ui_destroy(ctx);
}

static void test_t144_calibration_hints(void) {
    ui_state st;
    ui_ctx *ctx = new_ctx_with_defaults(&st);
    ui_frame_in fi;
    mt_tick_t t = 1000;
    ui_state_init(ctx, &st);
    (void)ui_go(ctx, &st, UI_SCREEN_SETTINGS, t);
    st.tab = 2u;
    st.focus = 0u;
    st.scroll = 0u;
    /* Требуется калибровка: статус + недоступность управления на вкладке «Ввод». */
    ui_cal_state_set(ctx, UI_CAL_STATE_REQUIRED, 1u, 0u, "Test Radio", "serial:TR-1");
    make_frame(&fi, t += 10, 1280, 720);
    CHECK(ui_build(ctx, &st, &fi) == UI_OK, "T-144 build required status");
    (void)rr_draw_list_begin(RR_PASS_UI);
    CHECK(ui_emit(ctx, &g_dl) == UI_OK, "T-144 emit required status");
    rr_draw_list_end(&g_dl);
    CHECK(strstr(g_dl.text_buf, "ТРЕБУЕТСЯ КАЛИБРОВКА") != NULL,
          "T-144 settings INPUT shows calibration required");
    CHECK(strstr(g_dl.text_buf, "Test Radio") != NULL, "T-144 settings INPUT shows active device");
    CHECK(strstr(g_dl.text_buf, "ЦЕНТР/ТРИМ НЕ НУЛЕВЫЕ") != NULL,
          "T-144 settings INPUT shows center/trim warning");
    /* OK + общая запись fallback. */
    ui_cal_state_set(ctx, UI_CAL_STATE_SHARED, 0u, 1u, "Pocket", "desc:1209:4f54:0001:0005:0");
    make_frame(&fi, t += 10, 1280, 720);
    CHECK(ui_build(ctx, &st, &fi) == UI_OK, "T-144 build shared status");
    (void)rr_draw_list_begin(RR_PASS_UI);
    CHECK(ui_emit(ctx, &g_dl) == UI_OK, "T-144 emit shared status");
    rr_draw_list_end(&g_dl);
    CHECK(strstr(g_dl.text_buf, "ОБЩАЯ ЗАПИСЬ КАЛИБРОВКИ") != NULL,
          "T-144 settings INPUT shows shared fallback warning");
    /* Клавиатура/тест (exempt) не рисует блок статуса. */
    ui_cal_state_set(ctx, UI_CAL_STATE_EXEMPT, 0u, 0u, "Keyboard", "test:default");
    make_frame(&fi, t += 10, 1280, 720);
    CHECK(ui_build(ctx, &st, &fi) == UI_OK, "T-144 build exempt status");
    (void)rr_draw_list_begin(RR_PASS_UI);
    CHECK(ui_emit(ctx, &g_dl) == UI_OK, "T-144 emit exempt status");
    rr_draw_list_end(&g_dl);
    CHECK(strstr(g_dl.text_buf, "ТРЕБУЕТСЯ КАЛИБРОВКА") == NULL,
          "T-144 exempt input has no blocking status");
    /* Экран калибровки: статус в заголовке и предупреждение о центре/триме. */
    ui_cal_state_set(ctx, UI_CAL_STATE_REQUIRED, 1u, 0u, "Test Radio", "serial:TR-1");
    ui_state_init(ctx, &st);
    (void)ui_go(ctx, &st, UI_SCREEN_CALIBRATION, t += 10);
    make_frame(&fi, t += 10, 1280, 720);
    CHECK(ui_build(ctx, &st, &fi) == UI_OK, "T-144 build calibration status");
    (void)rr_draw_list_begin(RR_PASS_UI);
    CHECK(ui_emit(ctx, &g_dl) == UI_OK, "T-144 emit calibration status");
    rr_draw_list_end(&g_dl);
    CHECK(strstr(g_dl.text_buf, "! КАЛИБРОВКА") != NULL,
          "T-144 calibration header shows required status");
    CHECK(strstr(g_dl.text_buf, "ЦЕНТР/ТРИМ ≠ 0") != NULL,
          "T-144 calibration shows center/trim warning");
    ui_destroy(ctx);
}

static void test_t145_hotplug_link_banner(void) {
    ui_state st;
    ui_ctx *ctx;
    ui_frame_in fi;
    mt_tick_t t = 2000;
    reset_stubs();
    ctx = new_ctx_with_defaults(&st);
    ui_state_init(ctx, &st);
    /* Обычное состояние/подключённый пульт — баннера нет (golden не меняются). */
    ui_hid_link_set(ctx, UI_HID_LINK_NONE, NULL);
    make_frame(&fi, t += 10, 1280, 720);
    CHECK(ui_build(ctx, &st, &fi) == UI_OK, "T-145 build main normal");
    (void)rr_draw_list_begin(RR_PASS_UI);
    CHECK(ui_emit(ctx, &g_dl) == UI_OK, "T-145 emit main normal");
    rr_draw_list_end(&g_dl);
    CHECK(strstr(g_dl.text_buf, "ТРЕБУЕТСЯ КАЛИБРОВКА ПУЛЬТА") == NULL,
          "T-145 no banner in normal state");
    ui_hid_link_set(ctx, UI_HID_LINK_CONNECTED, "usb://hp-a");
    make_frame(&fi, t += 10, 1280, 720);
    CHECK(ui_build(ctx, &st, &fi) == UI_OK, "T-145 build connected");
    (void)rr_draw_list_begin(RR_PASS_UI);
    CHECK(ui_emit(ctx, &g_dl) == UI_OK, "T-145 emit connected");
    rr_draw_list_end(&g_dl);
    CHECK(strstr(g_dl.text_buf, "ПУЛЬТ ОТКЛЮЧЁН") == NULL &&
              strstr(g_dl.text_buf, "ТРЕБУЕТСЯ КАЛИБРОВКА ПУЛЬТА") == NULL,
          "T-145 no banner for connected radio");
    /* Блокировка неоткалиброванного пульта — баннер на MAIN/FLIGHT + подсказка. */
    ui_hid_link_set(ctx, UI_HID_LINK_BLOCKED, "usb://hp-b");
    make_frame(&fi, t += 10, 1280, 720);
    CHECK(ui_build(ctx, &st, &fi) == UI_OK, "T-145 build blocked main");
    (void)rr_draw_list_begin(RR_PASS_UI);
    CHECK(ui_emit(ctx, &g_dl) == UI_OK, "T-145 emit blocked main");
    rr_draw_list_end(&g_dl);
    CHECK(strstr(g_dl.text_buf, "ТРЕБУЕТСЯ КАЛИБРОВКА ПУЛЬТА") != NULL &&
              strstr(g_dl.text_buf, "УПРАВЛЕНИЕ ЗАБЛОКИРОВАНО") != NULL &&
              strstr(g_dl.text_buf, "МАСТЕР КАЛИБРОВКИ") != NULL,
          "T-145 blocked banner guides to calibration");
    ui_state_init(ctx, &st);
    (void)ui_go(ctx, &st, UI_SCREEN_FLIGHT, t += 10);
    make_frame(&fi, t += 10, 1280, 720);
    CHECK(ui_build(ctx, &st, &fi) == UI_OK, "T-145 build blocked flight");
    (void)rr_draw_list_begin(RR_PASS_UI);
    CHECK(ui_emit(ctx, &g_dl) == UI_OK, "T-145 emit blocked flight");
    rr_draw_list_end(&g_dl);
    CHECK(strstr(g_dl.text_buf, "ТРЕБУЕТСЯ КАЛИБРОВКА ПУЛЬТА") != NULL,
          "T-145 blocked banner shown in flight");
    /* Клавиатурный fallback и ожидание отключения. */
    ui_hid_link_set(ctx, UI_HID_LINK_FALLBACK, "");
    make_frame(&fi, t += 10, 1280, 720);
    CHECK(ui_build(ctx, &st, &fi) == UI_OK, "T-145 build fallback");
    (void)rr_draw_list_begin(RR_PASS_UI);
    CHECK(ui_emit(ctx, &g_dl) == UI_OK, "T-145 emit fallback");
    rr_draw_list_end(&g_dl);
    CHECK(strstr(g_dl.text_buf, "ПУЛЬТ ОТКЛЮЧЁН — КЛАВИАТУРА") != NULL &&
              strstr(g_dl.text_buf, "БЕЗОПАСНЫЙ РЕЖИМ") != NULL,
          "T-145 keyboard fallback safe-mode banner");
    ui_hid_link_set(ctx, UI_HID_LINK_DISCONNECTED, "");
    make_frame(&fi, t += 10, 1280, 720);
    CHECK(ui_build(ctx, &st, &fi) == UI_OK, "T-145 build disconnected");
    (void)rr_draw_list_begin(RR_PASS_UI);
    CHECK(ui_emit(ctx, &g_dl) == UI_OK, "T-145 emit disconnected");
    rr_draw_list_end(&g_dl);
    CHECK(strstr(g_dl.text_buf, "ОЖИДАНИЕ ПОДКЛЮЧЕНИЯ") != NULL &&
              strstr(g_dl.text_buf, "RC НЕЙТРАЛЬ") != NULL,
          "T-145 disconnected waiting banner");
    /* Английский язык строк. */
    ui_hid_link_set(ctx, UI_HID_LINK_BLOCKED, "usb://hp-b");
    CHECK(ui_set_lang(ctx, &st, UI_LANG_EN) == UI_OK, "T-145 set EN lang");
    make_frame(&fi, t += 10, 1280, 720);
    CHECK(ui_build(ctx, &st, &fi) == UI_OK, "T-145 build blocked EN");
    (void)rr_draw_list_begin(RR_PASS_UI);
    CHECK(ui_emit(ctx, &g_dl) == UI_OK, "T-145 emit blocked EN");
    rr_draw_list_end(&g_dl);
    CHECK(strstr(g_dl.text_buf, "RADIO CALIBRATION REQUIRED") != NULL &&
              strstr(g_dl.text_buf, "CONTROL BLOCKED") != NULL,
          "T-145 EN blocked banner");
    ui_destroy(ctx);
}

static void test_t149_loading_progress_ui(void) {
    ui_state st;
    ui_ctx *ctx;
    ui_frame_in fi;
    ui_build_stats s0, s1, s2;
    mt_tick_t t = 2000;
    reset_stubs();
    ctx = new_ctx_with_defaults(&st);
    ui_state_init(ctx, &st);
    (void)ui_go(ctx, &st, UI_SCREEN_FLIGHT, t);
    CHECK(ctx->load_active == 0u && ctx->load_percent == 0u, "T-149 load defaults idle");

    /* 0% -> 35% -> 100%: текст этапа/процента и полоса меняются, хеш детерминирован. */
    ui_loading_set(ctx, 1u, 0u, UI_LOAD_STAGE_READ);
    make_frame(&fi, t += 10, 1280, 720);
    fi.osd = NULL;
    CHECK(ui_build(ctx, &st, &fi) == UI_OK, "T-149 build boot 0%");
    ui_build_stats_get(ctx, &s0);
    (void)rr_draw_list_begin(RR_PASS_UI);
    (void)ui_emit(ctx, &g_dl);
    rr_draw_list_end(&g_dl);
    CHECK(strstr(g_dl.text_buf, "ЧТЕНИЕ ФАЙЛА") != NULL, "T-149 boot stage read RU");
    CHECK(strstr(g_dl.text_buf, "0 %") != NULL, "T-149 boot shows 0 %");
    CHECK(strstr(g_dl.text_buf, "64 %") == NULL, "T-149 boot has no 64% placeholder");

    ui_loading_set(ctx, 1u, 35u, UI_LOAD_STAGE_PARSE);
    make_frame(&fi, t += 10, 1280, 720);
    fi.osd = NULL;
    CHECK(ui_build(ctx, &st, &fi) == UI_OK, "T-149 build boot 35%");
    ui_build_stats_get(ctx, &s1);
    (void)rr_draw_list_begin(RR_PASS_UI);
    (void)ui_emit(ctx, &g_dl);
    rr_draw_list_end(&g_dl);
    CHECK(strstr(g_dl.text_buf, "РАЗБОР ГЕОМЕТРИИ") != NULL, "T-149 boot stage parse RU");
    CHECK(strstr(g_dl.text_buf, "35 %") != NULL, "T-149 boot shows 35 %");
    CHECK(s0.hash != s1.hash, "T-149 loading percent changes UI frame");
    CHECK(s0.cmds > 0u && s1.cmds >= s0.cmds, "T-149 boot builds commands");

    /* Детерминизм: тот же этап/процент -> тот же хеш. */
    make_frame(&fi, t += 10, 1280, 720);
    fi.osd = NULL;
    CHECK(ui_build(ctx, &st, &fi) == UI_OK, "T-149 build boot 35% repeat");
    ui_build_stats_get(ctx, &s2);
    CHECK(s1.hash == s2.hash, "T-149 loading UI deterministic");

    /* EN-локализация этапа и процента. */
    CHECK(ui_set_lang(ctx, &st, UI_LANG_EN) == UI_OK, "T-149 set EN");
    make_frame(&fi, t += 10, 1280, 720);
    fi.osd = NULL;
    CHECK(ui_build(ctx, &st, &fi) == UI_OK, "T-149 build boot EN");
    (void)rr_draw_list_begin(RR_PASS_UI);
    (void)ui_emit(ctx, &g_dl);
    rr_draw_list_end(&g_dl);
    CHECK(strstr(g_dl.text_buf, "PARSING GEOMETRY") != NULL &&
              strstr(g_dl.text_buf, "35 %") != NULL,
          "T-149 boot stage parse EN");

    /* Клавиши во время реальной загрузки игнорируются (не пропускают этапы). */
    tap_key(ctx, &st, UI_KEY_PAUSE, t += 10);
    CHECK(st.screen == UI_SCREEN_FLIGHT && (st.pending_request & UI_REQ_TOGGLE_PAUSE) == 0u,
          "T-149 loading blocks pause key");

    /* 100% READY, затем active=0 завершает экран загрузки переходом в HUD. */
    ui_loading_set(ctx, 1u, 100u, UI_LOAD_STAGE_READY);
    make_frame(&fi, t += 10, 1280, 720);
    fi.osd = NULL;
    CHECK(ui_build(ctx, &st, &fi) == UI_OK, "T-149 build boot 100%");
    ui_build_stats_get(ctx, &s1);
    (void)rr_draw_list_begin(RR_PASS_UI);
    (void)ui_emit(ctx, &g_dl);
    rr_draw_list_end(&g_dl);
    CHECK(strstr(g_dl.text_buf, "READY") != NULL && strstr(g_dl.text_buf, "100 %") != NULL,
          "T-149 boot 100% READY EN");
    ui_loading_set(ctx, 0u, 100u, UI_LOAD_STAGE_READY);
    make_frame(&fi, t += 10, 1280, 720);
    fi.osd = NULL;
    CHECK(ui_build(ctx, &st, &fi) == UI_OK, "T-149 build flight after loading");
    ui_build_stats_get(ctx, &s0);
    CHECK(s0.hash != s1.hash, "T-149 loading overlay ends into flight HUD");
    CHECK(ctx->load_active == 0u, "T-149 load inactive at completion");
    /* Клэмп процента/этапа. */
    ui_loading_set(ctx, 1u, 250u, 99u);
    CHECK(ctx->load_percent == 100u && ctx->load_stage == (uint8_t)UI_LOAD_STAGE_READY,
          "T-149 clamps percent/stage");
    ui_loading_set(ctx, 0u, 0u, UI_LOAD_STAGE_READ);
    ui_destroy(ctx);
}

int main(void) {
    reset_stubs();
    test_header_contract();
    test_errors_config_theme();
    test_formatting_and_tr();
    test_state_settings();
    test_navigation_and_modals();
    test_t097_ui_layout_interaction();
    test_t102_bf_bridge_ui();
    test_hr001_levels_selection();
    test_settings_navigation();
    test_t098_gfx_drone_settings();
    test_device_name_display();
    test_hid_name_not_periodic();
    test_hr001_ui_fixes();
    test_calibration_wizard();
    test_t099_bars_order_and_calibrated_live();
    test_t099_settings_per_axis();
    test_bindings_screen();
    test_t100_bindings_rise_algorithm();
    test_t100_bindings_cancel_button();
    test_t100_bindings_aux_bars_scroll();
    test_t100_bindings_range_editor();
    test_t144_calibration_hints();
    test_t145_hotplug_link_banner();
    test_t149_loading_progress_ui();
    test_tips_and_pointer();
    test_sticks_and_switches();
    test_build_all_screens_and_golden();
    test_overlays_and_sticks_build();
    test_emit_and_facade();
    test_pressure_and_alloc();
    test_garage_and_presets();
    if (fails != 0) {
        printf("test_ui_layer: %d failure(s) of %d checks\n", fails, checks);
        return 1;
    }
    printf("test_ui_layer: OK (%d checks)\n", checks);
    return 0;
}
