/* rr_core.h — private GL-core hooks for render_retro (T-024).
 * Not part of the frozen include/mt_api/ surface.
 */
#ifndef RR_CORE_H
#define RR_CORE_H

#include "mt_api/render_retro.h"
#include "rr_gl.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Bind the GL function-pointer table used by rr_init/rr_resize/rr_shutdown.
 * The future real GL loader (glad/WebGL glue) and mock-GL tests call this
 * before rr_init; the public API has no resolver hook yet. Validates
 * struct_size and every pointer; rejects rebinding while a table is bound or
 * the renderer is initialized. */
rr_status rr__core_bind_gl(const rr_gl_api* gl);

/* Release the bound table. Returns RR_ERR_STATE while the renderer is
 * initialized; idempotent once unbound. */
rr_status rr__core_unbind_gl(void);

/* Currently bound table (NULL when unbound). Internal use/tests only. */
const rr_gl_api* rr__core_gl(void);

/* Intropection helpers for tests/future core layers. */
rr_status rr__core_rt_size(int* out_w, int* out_h);
rr_shader_dialect rr__core_dialect(void);
uint32_t rr__core_flags(void);
uint32_t rr__core_debug_flags(void);

#ifdef __cplusplus
}
#endif
#endif /* RR_CORE_H */
