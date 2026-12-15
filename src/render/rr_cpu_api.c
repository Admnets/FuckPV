/* rr_cpu_api.c — non-GL part of render_retro: status/error + GL stubs.
 *
 * T-009 slice 1 implements the CPU .mtlvl loader/validator (rr_level.c).
 * All GPU/GL entry points are deliberate minimal stubs returning RR_ERR_GL
 * (or RR_ERR_STATE where a renderer would have to be initialized first).
 * rr_ref_* symbols are not defined here: they belong to the separate rr_ref
 * library (src/render/ref, modules.json).
 */
#include "mt_api/render_retro.h"
#include "rr_internal.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

static char g_last_error[256] = "";
static rr_quality g_quality = RR_QUALITY_MEDIUM;

void rr__clear_error(void) {
    g_last_error[0] = '\0';
}

void rr__set_error(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(g_last_error, sizeof(g_last_error), fmt, ap);
    va_end(ap);
    g_last_error[sizeof(g_last_error) - 1u] = '\0';
}

const char* rr__get_error(void) {
    return g_last_error;
}

const char* rr_last_error(void) {
    return g_last_error;
}

const char* rr_status_string(rr_status st) {
    switch (st) {
        case RR_OK: return "ok";
        case RR_ERR_INVALID: return "invalid argument";
        case RR_ERR_NOMEM: return "out of memory";
        case RR_ERR_STATE: return "bad state";
        case RR_ERR_GL: return "GL error / GL renderer not implemented";
        case RR_ERR_FORMAT: return "format error";
        case RR_ERR_UNSUPPORTED: return "unsupported";
        case RR_ERR_BUDGET: return "budget exceeded";
        default: return "unknown status";
    }
}

mt_status rr_get_caps(rr_caps* out) {
    if (!out || out->struct_size != (uint32_t)sizeof(rr_caps)) {
        rr__set_error("rr_get_caps: invalid out/struct_size");
        return (mt_status)RR_ERR_INVALID;
    }
    rr__set_error("rr_get_caps: GL renderer not implemented (T-009 slice 1, CPU loader only)");
    return (mt_status)RR_ERR_STATE;
}

mt_status rr_init(const rr_config* cfg) {
    if (!cfg || cfg->struct_size != (uint32_t)sizeof(rr_config)) {
        rr__set_error("rr_init: invalid cfg/struct_size");
        return (mt_status)RR_ERR_INVALID;
    }
    rr__set_error("rr_init: GL renderer not implemented (T-009 slice 1, CPU loader only)");
    return (mt_status)RR_ERR_GL;
}

void rr_shutdown(void) {
    rr__clear_error();
}

mt_status rr_resize(int width, int height) {
    if (width <= 0 || height <= 0) {
        rr__set_error("rr_resize: invalid dimensions %d x %d", width, height);
        return (mt_status)RR_ERR_INVALID;
    }
    rr__set_error("rr_resize: renderer not initialized (GL path is T-010+)");
    return (mt_status)RR_ERR_STATE;
}

void rr_set_quality(rr_quality q) {
    if ((int)q >= RR_QUALITY_LOW && (int)q <= RR_QUALITY_HIGH) g_quality = q;
}

rr_quality rr_get_quality(void) {
    return g_quality;
}

void rr_set_debug_flags(uint32_t flags) {
    (void)flags;
}

mt_status rr_upload_texture(const rr_texture_desc* d, mt_id_t* out_id) {
    if (!d || !out_id || d->struct_size != (uint32_t)sizeof(rr_texture_desc)) {
        rr__set_error("rr_upload_texture: invalid descriptor");
        return (mt_status)RR_ERR_INVALID;
    }
    rr__set_error("rr_upload_texture: GL renderer not implemented (T-009 slice 1)");
    return (mt_status)RR_ERR_GL;
}

void rr_release_texture(mt_id_t id) {
    (void)id;
}

mt_status rr_upload_mesh(const rr_mesh_desc* d, mt_id_t* out_id) {
    if (!d || !out_id || d->struct_size != (uint32_t)sizeof(rr_mesh_desc)) {
        rr__set_error("rr_upload_mesh: invalid descriptor");
        return (mt_status)RR_ERR_INVALID;
    }
    rr__set_error("rr_upload_mesh: GL renderer not implemented (T-009 slice 1)");
    return (mt_status)RR_ERR_GL;
}

void rr_release_mesh(mt_id_t id) {
    (void)id;
}

mt_status rr_render_frame(const rr_frame_desc* f) {
    if (!f || f->struct_size != (uint32_t)sizeof(rr_frame_desc)) {
        rr__set_error("rr_render_frame: invalid frame descriptor");
        return (mt_status)RR_ERR_INVALID;
    }
    rr__set_error("rr_render_frame: GL renderer not implemented (T-009 slice 1)");
    return (mt_status)RR_ERR_GL;
}

rr_draw_list* rr_draw_list_begin(rr_pass pass) {
    if ((int)pass < RR_PASS_WORLD || (int)pass > RR_PASS_DEBUG) {
        rr__set_error("rr_draw_list_begin: invalid pass %d", (int)pass);
        return NULL;
    }
    rr__set_error("rr_draw_list_begin: UI draw lists are not implemented in T-009 slice 1");
    return NULL;
}

mt_status rr_draw_list_push(rr_draw_list* dl, const rr_draw_cmd* cmd) {
    if (!dl || !cmd) {
        rr__set_error("rr_draw_list_push: NULL argument");
        return (mt_status)RR_ERR_INVALID;
    }
    rr__set_error("rr_draw_list_push: UI draw lists are not implemented in T-009 slice 1");
    return (mt_status)RR_ERR_STATE;
}

uint32_t rr_draw_list_text(rr_draw_list* dl, const char* utf8, size_t len) {
    if (!dl || (!utf8 && len > 0u)) {
        rr__set_error("rr_draw_list_text: NULL argument");
        return 0u;
    }
    return 0u;
}

void rr_draw_list_end(rr_draw_list* dl) {
    (void)dl;
}

mt_status rr_osd_set_font(const void* mcm, size_t len) {
    if (!mcm || len != (size_t)RR_OSD_MCM_BYTES) {
        rr__set_error("rr_osd_set_font: expected %u bytes", (unsigned)RR_OSD_MCM_BYTES);
        return (mt_status)RR_ERR_INVALID;
    }
    rr__set_error("rr_osd_set_font: renderer not initialized (GL path is T-010+)");
    return (mt_status)RR_ERR_STATE;
}

mt_status rr_osd_set_mode(rr_osd_mode mode) {
    if (mode != RR_OSD_SD && mode != RR_OSD_HD) {
        rr__set_error("rr_osd_set_mode: invalid mode %d", (int)mode);
        return (mt_status)RR_ERR_INVALID;
    }
    rr__set_error("rr_osd_set_mode: renderer not initialized (GL path is T-010+)");
    return (mt_status)RR_ERR_STATE;
}

void rr_osd_set_layout(float x_px, float y_px, float cell_w_px, float cell_h_px) {
    (void)x_px; (void)y_px; (void)cell_w_px; (void)cell_h_px;
}

void rr_osd_set_palette(uint32_t fg_rgba, uint32_t bg_rgba, uint32_t outline_rgba) {
    (void)fg_rgba; (void)bg_rgba; (void)outline_rgba;
}

void rr_osd_set_invert(uint8_t invert) {
    (void)invert;
}

void rr_osd_set_enabled(uint8_t enabled) {
    (void)enabled;
}

uint32_t rr_osd_upload(const fc_osd_frame* frame) {
    (void)frame;
    return 0u;
}

void rr_get_stats(rr_stats* out) {
    if (!out || out->struct_size != (uint32_t)sizeof(rr_stats)) {
        rr__set_error("rr_get_stats: invalid out/struct_size");
        return;
    }
    memset(out, 0, sizeof(*out));
    out->struct_size = (uint32_t)sizeof(*out);
}

void rr_reset_stats(void) {
}

void rr_set_stats_enabled(uint8_t enabled) {
    (void)enabled;
}

void rr_debug_line(const float a[3], const float b[3], uint32_t rgba) {
    (void)a; (void)b; (void)rgba;
}

void rr_debug_aabb(const float mn[3], const float mx[3], uint32_t rgba) {
    (void)mn; (void)mx; (void)rgba;
}

void rr_debug_corridor(const float centre[3], const float dir[3], float radius,
                       float approach, float exit, uint32_t rgba) {
    (void)centre; (void)dir; (void)radius; (void)approach; (void)exit; (void)rgba;
}

void rr_debug_text(float x, float y, const char* utf8, uint32_t rgba) {
    (void)x; (void)y; (void)utf8; (void)rgba;
}

mt_status rr_capture(const rr_image* img) {
    if (!img || img->struct_size != (uint32_t)sizeof(rr_image)) {
        rr__set_error("rr_capture: invalid image descriptor");
        return (mt_status)RR_ERR_INVALID;
    }
    rr__set_error("rr_capture: renderer not initialized (GL path is T-010+)");
    return (mt_status)RR_ERR_STATE;
}
