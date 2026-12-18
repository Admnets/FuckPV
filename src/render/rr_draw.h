/* rr_draw.h — private draw-list arena for render_retro (T-070).
 * Not part of the frozen include/mt_api/ surface.
 *
 * The public API (rr_draw_list_begin/push/text/end) lives in rr_draw.c and
 * uses one fixed, statically allocated arena: RR_MAX_DRAW_CMDS commands plus
 * RR_MAX_TEXT_BYTES of UTF-8 text. No heap allocation, no libm, main thread.
 */
#ifndef RR_DRAW_H
#define RR_DRAW_H

#include "mt_api/render_retro.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Frame-side read accessors for rr_core.c. */
int             rr__draw_list_ready(rr_pass pass);
uint32_t        rr__draw_list_count(void);
const rr_draw_cmd* rr__draw_list_cmd(uint32_t index);
const char*     rr__draw_list_text_bytes(void);

/* Drop the open/closed list (rr_shutdown). */
void rr__draw_list_reset(void);

#ifdef __cplusplus
}
#endif
#endif /* RR_DRAW_H */
