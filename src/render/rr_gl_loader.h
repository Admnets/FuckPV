/* rr_gl_loader.h — private desktop GL 2.1 loader for render_retro (T-032).
 *
 * Fills the required rr_gl_api pointers from rr_gl.h (and the optional T-118
 * glBlitFramebuffer / glBlitFramebufferEXT when present) from the currently
 * active mt_platform GL context, using the private mt_platform hook
 * mt__platform_gl_proc (WGL/opengl32 on Windows, dlopen/EGL/GLX on Linux,
 * compile-time stub on Emscripten). No GL headers or GL libraries are linked
 * into render_retro; all OS access stays in src/platform.
 */
#ifndef RR_GL_LOADER_H
#define RR_GL_LOADER_H

#include "mt_api/render_retro.h"
#include "rr_gl.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Resolve all rr_gl_api function pointers for the current context and verify
 * that the context reports at least OpenGL 2.1. Returns RR_OK, RR_ERR_INVALID
 * (NULL out), or RR_ERR_UNSUPPORTED (missing pointer or GL < 2.1). The table
 * is left zeroed on failure. */
rr_status rr_gl_api_load(rr_gl_api* out);

/* Parse the current context's GL_VERSION string (e.g. "4.6.0 Compat...",
 * "2.1 ..."). Returns 1 on success, 0 if the string is unavailable. */
int rr_gl_api_version(const rr_gl_api* gl, int* out_major, int* out_minor);

#ifdef __cplusplus
}
#endif
#endif /* RR_GL_LOADER_H */
