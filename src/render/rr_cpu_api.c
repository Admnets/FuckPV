/* rr_cpu_api.c вЂ” non-GL part of render_retro: status/error and Stage-4 stubs.
 *
 * T-009 slice 1 implements the CPU .mtlvl loader/validator (rr_level.c).
 * T-024 moved lifecycle/caps/render-target/quality/stats state to rr_core.c.
 * T-028 moved texture/mesh/level GPU upload and lifetime to rr_core.c.
 * T-031 moved rr_render_frame/rr_capture to rr_core.c (mock-GL frame path).
 * T-071 moved rr_osd_* to rr_core.c (GL atlas/VBO/pipeline). The debug entry
 * points below remain deliberate minimal Stage-4 stubs. rr_ref_* symbols are
 * not defined here: they belong to the separate rr_ref library
 * (src/render/ref, modules.json).
 */
#include "mt_api/render_retro.h"
#include "rr_internal.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

static char g_last_error[256] = "";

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

/* T-071: rr_osd_* live in rr_core.c (GL atlas/VBO/pipeline). */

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

