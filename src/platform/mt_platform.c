/* mt_platform.c — minimal Stage-3 platform layer (ADR-028, T-032).
 *
 * Implements the desktop-render subset of include/mt_api/mt_platform.h:
 *   mt_platform_init/shutdown, mt_window_create/destroy/size/pump,
 *   mt_gl_create/destroy/swap.
 * No HID/audio/filesystem yet (Stage 4+).
 *
 * Windows: hidden Win32 window + WGL (opengl32/gdi32/user32).
 * Linux:   dynamic dlopen of libEGL.so.1 (surfaceless/pbuffer) or GLX/X11;
 *          no GL/EGL headers or link-time GL dependencies.
 * Emscripten/other: compile-time stubs so WASM builds keep working
 *          (browser WebGL1 smoke is Stage 5).
 *
 * Private hook for the render_retro GL loader (src/render/rr_gl_loader.c):
 *   void*       mt__platform_gl_proc(const char* name);
 *   const char* mt__platform_gl_error(void);
 */
#include "mt_api/mt_platform.h"
#include "mt_platform_internal.h"

#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32) && !defined(__EMSCRIPTEN__)
#include <windows.h>
#define MT_PLAT_WIN32 1
#elif defined(__linux__) && !defined(__EMSCRIPTEN__)
#include <dlfcn.h>
#define MT_PLAT_LINUX 1
#endif

/* Real GL entry points used only behind ABI adapters (glClearDepth takes
 * double on desktop GL, glGetString returns GLubyte*). */
static const unsigned char* (*g_real_get_string)(unsigned int) = NULL;
static void (*g_real_clear_depth)(double) = NULL;

static char g_platform_error[256] = "";

/* T-075: внешний GL-контекст (SDL3-окно mt_app). Пока хук активен,
 * mt__platform_gl_proc() берёт указатели из него, а адаптеры ядра —
 * из переданных функций. */
static mt_platform_proc_hook g_gl_proc_hook = NULL;

void mt__platform_set_gl_hook(mt_platform_proc_hook hook,
                              const void* get_string_fn,
                              const void* clear_depth_fn) {
    g_gl_proc_hook = hook;
    memset((void *)&g_real_get_string, 0, sizeof(g_real_get_string));
    memset((void *)&g_real_clear_depth, 0, sizeof(g_real_clear_depth));
    if (!hook) return;
    if (get_string_fn) {
        memcpy((void *)&g_real_get_string, get_string_fn, sizeof(g_real_get_string));
    }
    if (clear_depth_fn) {
        memcpy((void *)&g_real_clear_depth, clear_depth_fn, sizeof(g_real_clear_depth));
    }
}

static void plat_clear_error(void) {
    g_platform_error[0] = '\0';
}

static void plat_set_error(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(g_platform_error, sizeof(g_platform_error), fmt, ap);
    va_end(ap);
    g_platform_error[sizeof(g_platform_error) - 1u] = '\0';
}

const char* mt__platform_gl_error(void) {
    return g_platform_error;
}

/* Adapters matching the rr_gl_api signatures (rr_gl_char/rr_gl_float). */
static const char* platform_get_string_adapter(unsigned int name) {
    const unsigned char* s;
    if (!g_real_get_string) return NULL;
    s = g_real_get_string(name);
    return (const char*)s;
}

static void platform_clear_depth_adapter(float depth) {
    if (g_real_clear_depth) g_real_clear_depth((double)depth);
}

static void* fnptr_storage_to_void(const void* fnptr, size_t fnptr_size) {
    void* out = NULL;
    size_t n = sizeof(out);
    if (fnptr_size < n) n = fnptr_size;
    memcpy(&out, fnptr, n);
    return out;
}

static void* adapterGetStringPtr(void) {
    const char* (*fn)(unsigned int) = platform_get_string_adapter;
    return fnptr_storage_to_void(&fn, sizeof(fn));
}

static void* adapterClearDepthPtr(void) {
    void (*fn)(float) = platform_clear_depth_adapter;
    return fnptr_storage_to_void(&fn, sizeof(fn));
}

#if defined(MT_PLAT_WIN32)
static int fnptr_bits_valid(const void* fnptr, size_t fnptr_size) {
    unsigned long long bits = 0;
    size_t n = sizeof(bits);
    if (fnptr_size < n) n = fnptr_size;
    memcpy(&bits, fnptr, n);
    if (bits == 0u) return 0;
    if (bits == 1u || bits == 2u || bits == 3u) return 0;
    if (bits == ~(unsigned long long)0u) return 0;
    return 1;
}
#endif

#if defined(MT_PLAT_WIN32) || defined(MT_PLAT_LINUX)
static void parse_version_str(const char* s, int* major, int* minor) {
    int m = 0;
    int n = 0;
    *major = 0;
    *minor = 0;
    if (!s) return;
    while (*s != '\0' && (*s < '0' || *s > '9')) s++;
    while (*s >= '0' && *s <= '9') {
        m = m * 10 + (int)(*s - '0');
        s++;
    }
    if (*s == '.') {
        s++;
        while (*s >= '0' && *s <= '9') {
            n = n * 10 + (int)(*s - '0');
            s++;
        }
    }
    *major = m;
    *minor = n;
}
#endif

struct mt_window {
    int width;
    int height;
#if defined(MT_PLAT_WIN32)
    HWND hwnd;
    HDC hdc;
    int pf_set;
#elif defined(MT_PLAT_LINUX)
    int unused;
#endif
};

struct mt_gl_context {
    mt_window* win;
    int major;
    int minor;
#if defined(MT_PLAT_WIN32)
    HGLRC rc;
#elif defined(MT_PLAT_LINUX)
    int backend; /* 1 = EGL, 2 = GLX */
    void* lib_gl;
    void* lib_egl;
    void* lib_x11;
    /* EGL state */
    void* egl_display;
    void* egl_surface;
    void* egl_context;
    unsigned int (*egl_make_current)(void*, void*, void*, void*);
    unsigned int (*egl_swap_buffers)(void*, void*);
    unsigned int (*egl_destroy_surface)(void*, void*);
    unsigned int (*egl_destroy_context)(void*, void*);
    unsigned int (*egl_terminate)(void*);
    void* (*egl_get_proc)(const char*);
    /* GLX state */
    void* x_display;
    unsigned long glx_pbuffer;
    void* glx_context;
    int (*x_close_display)(void*);
    int (*glx_make_current)(void*, unsigned long, void*);
    void (*glx_swap_buffers)(void*, unsigned long);
    void (*glx_destroy_context)(void*, void*);
    void (*glx_destroy_pbuffer)(void*, unsigned long);
    void* (*glx_get_proc)(const char*);
#endif
};

#if defined(MT_PLAT_LINUX)
#if defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L
_Static_assert(sizeof(void*) == sizeof(void (*)(void)),
               "mt_platform: function pointer size differs from void*");
#endif

static void* dlopen_first(const char* const* names) {
    const char* const* p;
    for (p = names; *p != NULL; p++) {
        void* h = dlopen(*p, RTLD_NOW | RTLD_LOCAL);
        if (h) return h;
    }
    return NULL;
}

static int dlsym_fn(void* lib, const char* name, void* out, size_t out_size) {
    void* sym;
    const char* err;
    if (!lib || !out) return 0;
    dlerror();
    sym = dlsym(lib, name);
    err = dlerror();
    if (err != NULL || !sym) return 0;
    if (out_size != sizeof(sym)) return 0;
    memset(out, 0, out_size);
    memcpy(out, &sym, out_size);
    return 1;
}

static int fn_from_void(void* sym, void* out, size_t out_size) {
    if (!sym || !out) return 0;
    if (out_size != sizeof(sym)) return 0;
    memset(out, 0, out_size);
    memcpy(out, &sym, out_size);
    return 1;
}

static mt_gl_context* g_active_ctx = NULL;

static void* linux_gl_proc(mt_gl_context* ctx, const char* name) {
    void* sym = NULL;
    if (!ctx) return NULL;
    if (ctx->lib_gl) {
        dlerror();
        sym = dlsym(ctx->lib_gl, name);
        if (dlerror() != NULL) sym = NULL;
    }
    if (!sym && ctx->backend == 1 && ctx->egl_get_proc) {
        sym = ctx->egl_get_proc(name);
    }
    if (!sym && ctx->backend == 2 && ctx->glx_get_proc) {
        sym = ctx->glx_get_proc(name);
    }
    return sym;
}

static int linux_load_gl_core(mt_gl_context* ctx) {
    void* p;
    p = linux_gl_proc(ctx, "glGetString");
    if (!fn_from_void(p, &g_real_get_string, sizeof(g_real_get_string))) {
        plat_set_error("glGetString not found in loaded libGL");
        return 0;
    }
    p = linux_gl_proc(ctx, "glClearDepth");
    if (!fn_from_void(p, &g_real_clear_depth, sizeof(g_real_clear_depth))) {
        plat_set_error("glClearDepth not found in loaded libGL");
        return 0;
    }
    return 1;
}

static void destroy_linux_backend(mt_gl_context* ctx) {
    if (!ctx) return;
    if (ctx->backend == 1) {
        if (ctx->egl_make_current && ctx->egl_display) {
            ctx->egl_make_current(ctx->egl_display, NULL, NULL, NULL);
        }
        if (ctx->egl_destroy_context && ctx->egl_display &&
            ctx->egl_context) {
            ctx->egl_destroy_context(ctx->egl_display, ctx->egl_context);
        }
        if (ctx->egl_destroy_surface && ctx->egl_display &&
            ctx->egl_surface) {
            ctx->egl_destroy_surface(ctx->egl_display, ctx->egl_surface);
        }
        if (ctx->egl_terminate && ctx->egl_display) {
            ctx->egl_terminate(ctx->egl_display);
        }
        ctx->egl_display = NULL;
        ctx->egl_surface = NULL;
        ctx->egl_context = NULL;
    } else if (ctx->backend == 2) {
        if (ctx->glx_make_current && ctx->x_display) {
            ctx->glx_make_current(ctx->x_display, 0ul, NULL);
        }
        if (ctx->glx_destroy_context && ctx->x_display &&
            ctx->glx_context) {
            ctx->glx_destroy_context(ctx->x_display, ctx->glx_context);
        }
        if (ctx->glx_destroy_pbuffer && ctx->x_display &&
            ctx->glx_pbuffer != 0ul) {
            ctx->glx_destroy_pbuffer(ctx->x_display, ctx->glx_pbuffer);
        }
        if (ctx->x_close_display && ctx->x_display) {
            ctx->x_close_display(ctx->x_display);
        }
        ctx->x_display = NULL;
        ctx->glx_context = NULL;
        ctx->glx_pbuffer = 0ul;
    }
    if (ctx->lib_gl) {
        dlclose(ctx->lib_gl);
        ctx->lib_gl = NULL;
    }
    if (ctx->lib_egl) {
        dlclose(ctx->lib_egl);
        ctx->lib_egl = NULL;
    }
    if (ctx->lib_x11) {
        dlclose(ctx->lib_x11);
        ctx->lib_x11 = NULL;
    }
    ctx->backend = 0;
}

static int try_egl(mt_gl_context* ctx) {
    static const char* const egl_names[] = { "libEGL.so.1", "libEGL.so", NULL };
    static const char* const gl_names[] = { "libGL.so.1", "libGL.so", NULL };
    static const int cfg_pb[] = {
        0x3033, 0x0001, /* SURFACE_TYPE = PBUFFER_BIT */
        0x3040, 0x0008, /* RENDERABLE_TYPE = OPENGL_BIT */
        0x3024, 8, 0x3023, 8, 0x3022, 8, 0x3021, 8,
        0x3025, 24,     /* DEPTH_SIZE */
        0x3038          /* NONE */
    };
    static const int cfg_ns[] = {
        0x3040, 0x0008,
        0x3024, 8, 0x3023, 8, 0x3022, 8, 0x3021, 8,
        0x3025, 24,
        0x3038
    };
    static const int pbuf_attrs[] = { 0x3057, 1, 0x3056, 1, 0x3038 };
    static const int ctx_attrs[] = { 0x3098, 2, 0x30FB, 1, 0x3038 };
    void* lib = dlopen_first(egl_names);
    void* lib_gl = NULL;
    void* (*p_get_proc)(const char*) = NULL;
    void* (*p_get_display)(void*) = NULL;
    void* (*p_get_platform_display)(unsigned int, void*, const intptr_t*) = NULL;
    void* (*p_get_platform_display_ext)(unsigned int, void*,
                                        const int*) = NULL;
    unsigned int (*p_initialize)(void*, int*, int*) = NULL;
    unsigned int (*p_bind_api)(unsigned int) = NULL;
    unsigned int (*p_choose_config)(void*, const int*, void**, int,
                                    int*) = NULL;
    void* (*p_create_pbuffer)(void*, void*, const int*) = NULL;
    void* (*p_create_context)(void*, void*, void*, const int*) = NULL;
    unsigned int (*p_make_current)(void*, void*, void*, void*) = NULL;
    unsigned int (*p_swap_buffers)(void*, void*) = NULL;
    unsigned int (*p_destroy_surface)(void*, void*) = NULL;
    unsigned int (*p_destroy_context)(void*, void*) = NULL;
    unsigned int (*p_terminate)(void*) = NULL;
    void* displays[3];
    int ndisp = 0;
    int i;

    if (!lib) return 0;
    if (!dlsym_fn(lib, "eglGetProcAddress", &p_get_proc, sizeof(p_get_proc)) ||
        !dlsym_fn(lib, "eglGetDisplay", &p_get_display, sizeof(p_get_display)) ||
        !dlsym_fn(lib, "eglInitialize", &p_initialize, sizeof(p_initialize)) ||
        !dlsym_fn(lib, "eglBindAPI", &p_bind_api, sizeof(p_bind_api)) ||
        !dlsym_fn(lib, "eglChooseConfig", &p_choose_config,
                  sizeof(p_choose_config)) ||
        !dlsym_fn(lib, "eglCreateContext", &p_create_context,
                  sizeof(p_create_context)) ||
        !dlsym_fn(lib, "eglMakeCurrent", &p_make_current,
                  sizeof(p_make_current))) {
        dlclose(lib);
        return 0;
    }
    /* EGL 1.5 core entry point (glvnd libEGL exports this one); the EXT
     * variant is resolved directly when exported or via eglGetProcAddress. */
    (void)dlsym_fn(lib, "eglGetPlatformDisplay", &p_get_platform_display,
                   sizeof(p_get_platform_display));
    (void)dlsym_fn(lib, "eglGetPlatformDisplayEXT",
                   &p_get_platform_display_ext,
                   sizeof(p_get_platform_display_ext));
    if (!p_get_platform_display && !p_get_platform_display_ext) {
        void* sym = p_get_proc("eglGetPlatformDisplayEXT");
        if (sym) {
            (void)fn_from_void(sym, &p_get_platform_display_ext,
                               sizeof(p_get_platform_display_ext));
        }
    }
    (void)dlsym_fn(lib, "eglCreatePbufferSurface", &p_create_pbuffer,
                   sizeof(p_create_pbuffer));
    (void)dlsym_fn(lib, "eglSwapBuffers", &p_swap_buffers,
                   sizeof(p_swap_buffers));
    (void)dlsym_fn(lib, "eglDestroySurface", &p_destroy_surface,
                   sizeof(p_destroy_surface));
    (void)dlsym_fn(lib, "eglDestroyContext", &p_destroy_context,
                   sizeof(p_destroy_context));
    (void)dlsym_fn(lib, "eglTerminate", &p_terminate, sizeof(p_terminate));

    if (p_get_platform_display) {
        void* dpy = p_get_platform_display(0x31DDu, NULL, NULL);
        if (dpy && ndisp < 3) displays[ndisp++] = dpy;
    }
    if (p_get_platform_display_ext) {
        void* dpy = p_get_platform_display_ext(0x31DDu, NULL, NULL);
        if (dpy && (ndisp == 0 || dpy != displays[0]) && ndisp < 3) {
            displays[ndisp++] = dpy;
        }
    }
    {
        void* dpy = p_get_display(NULL);
        if (dpy && (ndisp == 0 || dpy != displays[0]) && ndisp < 3) {
            displays[ndisp++] = dpy;
        }
    }
    for (i = 0; i < ndisp; i++) {
        void* dpy = displays[i];
        void* cfg = NULL;
        void* surf = NULL;
        void* c = NULL;
        int ncfg = 0;
        int ok_cfg;
        if (!p_initialize(dpy, NULL, NULL)) continue;
        if (!p_bind_api(0x30A2u)) {
            if (p_terminate) p_terminate(dpy);
            continue;
        }
        ok_cfg = p_choose_config(dpy, cfg_pb, &cfg, 1, &ncfg) && ncfg > 0;
        if (!ok_cfg) {
            ncfg = 0;
            ok_cfg = p_choose_config(dpy, cfg_ns, &cfg, 1, &ncfg) &&
                     ncfg > 0;
        }
        if (!ok_cfg) {
            if (p_terminate) p_terminate(dpy);
            continue;
        }
        if (p_create_pbuffer) surf = p_create_pbuffer(dpy, cfg, pbuf_attrs);
        c = p_create_context(dpy, cfg, NULL, ctx_attrs);
        if (!c) c = p_create_context(dpy, cfg, NULL, NULL);
        if (!c) {
            if (surf && p_destroy_surface) p_destroy_surface(dpy, surf);
            if (p_terminate) p_terminate(dpy);
            continue;
        }
        if (!p_make_current(dpy, surf, surf, c)) {
            if (p_destroy_context) p_destroy_context(dpy, c);
            if (surf && p_destroy_surface) p_destroy_surface(dpy, surf);
            if (p_terminate) p_terminate(dpy);
            continue;
        }
        /* libGL is optional: eglGetProcAddress resolves the GL entry points
         * when the EGL implementation does not ship a separate libGL. */
        lib_gl = dlopen_first(gl_names);
        ctx->backend = 1;
        ctx->lib_egl = lib;
        ctx->lib_gl = lib_gl;
        ctx->egl_display = dpy;
        ctx->egl_surface = surf;
        ctx->egl_context = c;
        ctx->egl_make_current = p_make_current;
        ctx->egl_swap_buffers = p_swap_buffers;
        ctx->egl_destroy_surface = p_destroy_surface;
        ctx->egl_destroy_context = p_destroy_context;
        ctx->egl_terminate = p_terminate;
        ctx->egl_get_proc = p_get_proc;
        if (!linux_load_gl_core(ctx)) {
            destroy_linux_backend(ctx);
            return 0;
        }
        return 1;
    }
    dlclose(lib);
    return 0;
}

static int try_glx(mt_gl_context* ctx) {
    static const char* const x11_names[] = { "libX11.so.6", "libX11.so", NULL };
    static const char* const gl_names[] = { "libGL.so.1", "libGL.so", NULL };
    static const int fb_attrs[] = {
        0x8012, 1,      /* GLX_X_RENDERABLE */
        0x8010, 0x0004, /* GLX_DRAWABLE_TYPE = PBUFFER_BIT */
        0x8011, 0x0001, /* GLX_RENDER_TYPE = RGBA_BIT */
        8, 8, 9, 8, 10, 8, 11, 8, 12, 24, /* RGBA/depth sizes */
        0
    };
    static const int pbuf_attrs[] = {
        0x8041, 1, /* GLX_PBUFFER_WIDTH */
        0x8042, 1, /* GLX_PBUFFER_HEIGHT */
        0
    };
    void* lib_x11 = dlopen_first(x11_names);
    void* lib_gl = dlopen_first(gl_names);
    void* (*p_open_display)(const char*) = NULL;
    int (*p_close_display)(void*) = NULL;
    int (*p_default_screen)(void*) = NULL;
    int (*p_free)(void*) = NULL;
    void** (*p_choose_fbconfig)(void*, int, const int*, int*) = NULL;
    unsigned long (*p_create_pbuffer)(void*, void*, const int*) = NULL;
    void* (*p_create_new_context)(void*, void*, int, void*, int) = NULL;
    int (*p_make_current)(void*, unsigned long, void*) = NULL;
    void (*p_swap_buffers)(void*, unsigned long) = NULL;
    void (*p_destroy_context)(void*, void*) = NULL;
    void (*p_destroy_pbuffer)(void*, unsigned long) = NULL;
    void* (*p_get_proc)(const char*) = NULL;
    void* dpy;
    int screen = 0;
    void** fbc = NULL;
    int ncfg = 0;
    unsigned long pbuf = 0ul;
    void* c = NULL;

    if (!lib_x11 || !lib_gl) {
        if (lib_x11) dlclose(lib_x11);
        if (lib_gl) dlclose(lib_gl);
        return 0;
    }
    if (!dlsym_fn(lib_x11, "XOpenDisplay", &p_open_display,
                  sizeof(p_open_display)) ||
        !dlsym_fn(lib_x11, "XCloseDisplay", &p_close_display,
                  sizeof(p_close_display)) ||
        !dlsym_fn(lib_x11, "XFree", &p_free, sizeof(p_free)) ||
        !dlsym_fn(lib_gl, "glXChooseFBConfig", &p_choose_fbconfig,
                  sizeof(p_choose_fbconfig)) ||
        !dlsym_fn(lib_gl, "glXCreatePbuffer", &p_create_pbuffer,
                  sizeof(p_create_pbuffer)) ||
        !dlsym_fn(lib_gl, "glXCreateNewContext", &p_create_new_context,
                  sizeof(p_create_new_context)) ||
        !dlsym_fn(lib_gl, "glXMakeCurrent", &p_make_current,
                  sizeof(p_make_current))) {
        dlclose(lib_x11);
        dlclose(lib_gl);
        return 0;
    }
    (void)dlsym_fn(lib_x11, "XDefaultScreen", &p_default_screen,
                   sizeof(p_default_screen));
    (void)dlsym_fn(lib_gl, "glXSwapBuffers", &p_swap_buffers,
                   sizeof(p_swap_buffers));
    (void)dlsym_fn(lib_gl, "glXDestroyContext", &p_destroy_context,
                   sizeof(p_destroy_context));
    (void)dlsym_fn(lib_gl, "glXDestroyPbuffer", &p_destroy_pbuffer,
                   sizeof(p_destroy_pbuffer));
    (void)dlsym_fn(lib_gl, "glXGetProcAddressARB", &p_get_proc,
                   sizeof(p_get_proc));

    dpy = p_open_display(NULL);
    if (!dpy) {
        dlclose(lib_x11);
        dlclose(lib_gl);
        return 0;
    }
    if (p_default_screen) screen = p_default_screen(dpy);
    fbc = p_choose_fbconfig(dpy, screen, fb_attrs, &ncfg);
    if (!fbc || ncfg <= 0 || !fbc[0]) {
        if (fbc && p_free) p_free(fbc);
        p_close_display(dpy);
        dlclose(lib_x11);
        dlclose(lib_gl);
        return 0;
    }
    {
        void* fbconfig = fbc[0];
        pbuf = p_create_pbuffer(dpy, fbconfig, pbuf_attrs);
        if (p_free) p_free(fbc);
        if (pbuf == 0ul) {
            p_close_display(dpy);
            dlclose(lib_x11);
            dlclose(lib_gl);
            return 0;
        }
        c = p_create_new_context(dpy, fbconfig, 0x8014, NULL, 1);
    }
    if (!c) {
        if (p_destroy_pbuffer) p_destroy_pbuffer(dpy, pbuf);
        p_close_display(dpy);
        dlclose(lib_x11);
        dlclose(lib_gl);
        return 0;
    }
    if (!p_make_current(dpy, pbuf, c)) {
        if (p_destroy_context) p_destroy_context(dpy, c);
        if (p_destroy_pbuffer) p_destroy_pbuffer(dpy, pbuf);
        p_close_display(dpy);
        dlclose(lib_x11);
        dlclose(lib_gl);
        return 0;
    }
    ctx->backend = 2;
    ctx->lib_x11 = lib_x11;
    ctx->lib_gl = lib_gl;
    ctx->x_display = dpy;
    ctx->glx_pbuffer = pbuf;
    ctx->glx_context = c;
    ctx->x_close_display = p_close_display;
    ctx->glx_make_current = p_make_current;
    ctx->glx_swap_buffers = p_swap_buffers;
    ctx->glx_destroy_context = p_destroy_context;
    ctx->glx_destroy_pbuffer = p_destroy_pbuffer;
    ctx->glx_get_proc = p_get_proc;
    if (!linux_load_gl_core(ctx)) {
        destroy_linux_backend(ctx);
        return 0;
    }
    return 1;
}
#endif /* MT_PLAT_LINUX */

int mt_platform_init(void) {
    plat_clear_error();
    return 0;
}

void mt_platform_shutdown(void) {
    plat_clear_error();
}

mt_status mt_window_create(const mt_window_desc* d, mt_window** out) {
    mt_window* w;
    int width;
    int height;
    if (!out) return MT_ERR_INVALID;
    *out = NULL;
    if (!d) return MT_ERR_INVALID;
    width = (d->width > 0) ? d->width : 640;
    height = (d->height > 0) ? d->height : 360;
    w = (mt_window*)calloc(1u, sizeof(*w));
    if (!w) return MT_ERR_NOMEM;
    w->width = width;
    w->height = height;
#if defined(MT_PLAT_WIN32)
    {
        WNDCLASSA wc;
        HWND hwnd;
        HDC hdc;
        HINSTANCE inst = GetModuleHandleA(NULL);
        const char* cls_name = "MultiToolPlatformHidden";
        memset(&wc, 0, sizeof(wc));
        wc.style = CS_OWNDC;
        wc.lpfnWndProc = DefWindowProcA;
        wc.hInstance = inst;
        wc.lpszClassName = cls_name;
        if (!RegisterClassA(&wc)) {
            DWORD err = GetLastError();
            if (err != ERROR_CLASS_ALREADY_EXISTS) {
                plat_set_error("RegisterClassA failed (error %lu)",
                               (unsigned long)err);
                free(w);
                return MT_ERR_CONFIG;
            }
        }
        hwnd = CreateWindowExA(0, cls_name,
                               (d->title && d->title[0]) ? d->title
                                                         : "MultiTool",
                               WS_OVERLAPPEDWINDOW, 0, 0, width, height,
                               NULL, NULL, inst, NULL);
        if (!hwnd) {
            plat_set_error("CreateWindowExA failed (error %lu)",
                           (unsigned long)GetLastError());
            free(w);
            return MT_ERR_CONFIG;
        }
        hdc = GetDC(hwnd);
        if (!hdc) {
            DestroyWindow(hwnd);
            plat_set_error("GetDC failed");
            free(w);
            return MT_ERR_CONFIG;
        }
        w->hwnd = hwnd;
        w->hdc = hdc;
        w->pf_set = 0;
    }
#endif
    *out = w;
    return MT_OK;
}

void mt_window_destroy(mt_window* w) {
    if (!w) return;
#if defined(MT_PLAT_WIN32)
    if (w->hdc && w->hwnd) ReleaseDC(w->hwnd, w->hdc);
    if (w->hwnd) DestroyWindow(w->hwnd);
#endif
    free(w);
}

void mt_window_size(const mt_window* w, int* out_w, int* out_h) {
    if (out_w) *out_w = w ? w->width : 0;
    if (out_h) *out_h = w ? w->height : 0;
}

int mt_window_pump(void) {
#if defined(MT_PLAT_WIN32)
    MSG msg;
    while (PeekMessageA(&msg, NULL, 0u, 0u, PM_REMOVE)) {
        if (msg.message == WM_QUIT) return 1;
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }
#endif
    return 0;
}

mt_status mt_gl_create(mt_window* w, const mt_gl_desc* d, mt_gl_context** out) {
    mt_gl_context* ctx;
    int req_major = 2;
    int req_minor = 1;
    if (!out) return MT_ERR_INVALID;
    *out = NULL;
    if (d) {
        if (d->struct_size != (uint32_t)sizeof(mt_gl_desc)) {
            plat_set_error("bad mt_gl_desc.struct_size");
            return MT_ERR_INVALID;
        }
        if (d->webgl != 0u) {
            plat_set_error("WebGL context is not available in desktop build");
            return MT_ERR_CONFIG;
        }
        if (d->samples > 0) {
            plat_set_error("multisample GL context is not supported");
            return MT_ERR_CONFIG;
        }
        if (d->opengl_major > 0 || d->opengl_minor > 0) {
            req_major = d->opengl_major > 0 ? d->opengl_major : 2;
            req_minor = d->opengl_minor;
        }
    }
    if (req_major < 2 || (req_major == 2 && req_minor < 1)) {
        req_major = 2;
        req_minor = 1;
    }
#if !defined(MT_PLAT_WIN32) && !defined(MT_PLAT_LINUX)
    (void)w;
    (void)ctx;
    (void)req_major;
    (void)req_minor;
    plat_set_error("GL context is not implemented on this platform target");
    return MT_ERR_CONFIG;
#else
    ctx = (mt_gl_context*)calloc(1u, sizeof(*ctx));
    if (!ctx) return MT_ERR_NOMEM;
    ctx->win = w;
    plat_clear_error();
#if defined(MT_PLAT_WIN32)
    {
        PIXELFORMATDESCRIPTOR pfd;
        int pf;
        HGLRC rc;
        HMODULE ogl;
        if (!w || !w->hwnd || !w->hdc) {
            plat_set_error("WGL requires a created window");
            free(ctx);
            return MT_ERR_INVALID;
        }
        if (!w->pf_set) {
            memset(&pfd, 0, sizeof(pfd));
            pfd.nSize = (WORD)sizeof(pfd);
            pfd.nVersion = 1;
            pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL |
                          PFD_DOUBLEBUFFER;
            pfd.iPixelType = PFD_TYPE_RGBA;
            pfd.cColorBits = 32;
            pfd.cDepthBits = 24;
            pfd.cStencilBits = 0;
            pf = ChoosePixelFormat(w->hdc, &pfd);
            if (!pf) {
                plat_set_error("ChoosePixelFormat failed");
                free(ctx);
                return MT_ERR_CONFIG;
            }
            if (!SetPixelFormat(w->hdc, pf, &pfd)) {
                plat_set_error("SetPixelFormat failed");
                free(ctx);
                return MT_ERR_CONFIG;
            }
            w->pf_set = 1;
        }
        rc = wglCreateContext(w->hdc);
        if (!rc) {
            plat_set_error("wglCreateContext failed");
            free(ctx);
            return MT_ERR_CONFIG;
        }
        if (!wglMakeCurrent(w->hdc, rc)) {
            wglDeleteContext(rc);
            plat_set_error("wglMakeCurrent failed");
            free(ctx);
            return MT_ERR_CONFIG;
        }
        ogl = GetModuleHandleA("opengl32.dll");
        if (!ogl) ogl = LoadLibraryA("opengl32.dll");
        if (!ogl) {
            wglMakeCurrent(NULL, NULL);
            wglDeleteContext(rc);
            plat_set_error("opengl32.dll is not available");
            free(ctx);
            return MT_ERR_CONFIG;
        }
        {
            FARPROC p = GetProcAddress(ogl, "glGetString");
            FARPROC c = GetProcAddress(ogl, "glClearDepth");
            if (!p || !c || !fnptr_bits_valid(&p, sizeof(p)) ||
                !fnptr_bits_valid(&c, sizeof(c))) {
                wglMakeCurrent(NULL, NULL);
                wglDeleteContext(rc);
                plat_set_error("opengl32 core entry points are missing");
                free(ctx);
                return MT_ERR_CONFIG;
            }
            memcpy((void *)&g_real_get_string, &p,
                   sizeof(g_real_get_string) < sizeof(p)
                       ? sizeof(g_real_get_string)
                       : sizeof(p));
            memcpy((void *)&g_real_clear_depth, &c,
                   sizeof(g_real_clear_depth) < sizeof(c)
                       ? sizeof(g_real_clear_depth)
                       : sizeof(c));
        }
        ctx->rc = rc;
    }
#else /* MT_PLAT_LINUX */
    (void)w;
    if (!try_egl(ctx)) {
        if (!try_glx(ctx)) {
            destroy_linux_backend(ctx);
            if (g_platform_error[0] == '\0') {
                plat_set_error(
                    "no EGL/GLX OpenGL context available (libEGL/libGL/X11)");
            }
            free(ctx);
            return MT_ERR_CONFIG;
        }
    }
    g_active_ctx = ctx;
#endif
    {
        const char* ver = platform_get_string_adapter(0x1F02u);
        int major = 0;
        int minor = 0;
        parse_version_str(ver, &major, &minor);
        if (major == 0 && minor == 0) {
            plat_set_error("glGetString(GL_VERSION) failed");
#if defined(MT_PLAT_WIN32)
            wglMakeCurrent(NULL, NULL);
            if (ctx->rc) wglDeleteContext(ctx->rc);
            g_real_get_string = NULL;
            g_real_clear_depth = NULL;
#else
            g_active_ctx = NULL;
            destroy_linux_backend(ctx);
#endif
            free(ctx);
            return MT_ERR_CONFIG;
        }
        if (major < 2 || (major == 2 && minor < 1) ||
            major < req_major ||
            (major == req_major && minor < req_minor)) {
            plat_set_error("GL version %d.%d is below required %d.%d",
                           major, minor, req_major, req_minor);
#if defined(MT_PLAT_WIN32)
            wglMakeCurrent(NULL, NULL);
            if (ctx->rc) wglDeleteContext(ctx->rc);
            g_real_get_string = NULL;
            g_real_clear_depth = NULL;
#else
            g_active_ctx = NULL;
            destroy_linux_backend(ctx);
#endif
            free(ctx);
            return MT_ERR_CONFIG;
        }
        ctx->major = major;
        ctx->minor = minor;
    }
    plat_clear_error();
    *out = ctx;
    return MT_OK;
#endif
}

void mt_gl_destroy(mt_gl_context* gl) {
    if (!gl) return;
#if defined(MT_PLAT_WIN32)
    if (gl->rc) {
        wglMakeCurrent(NULL, NULL);
        wglDeleteContext(gl->rc);
        gl->rc = NULL;
    }
    g_real_get_string = NULL;
    g_real_clear_depth = NULL;
#elif defined(MT_PLAT_LINUX)
    if (g_active_ctx == gl) g_active_ctx = NULL;
    destroy_linux_backend(gl);
    g_real_get_string = NULL;
    g_real_clear_depth = NULL;
#endif
    free(gl);
}

void mt_gl_swap(mt_gl_context* gl) {
    if (!gl) return;
#if defined(MT_PLAT_WIN32)
    if (gl->win && gl->win->hdc) SwapBuffers(gl->win->hdc);
#elif defined(MT_PLAT_LINUX)
    if (gl->backend == 1 && gl->egl_swap_buffers && gl->egl_display) {
        (void)gl->egl_swap_buffers(gl->egl_display, gl->egl_surface);
    } else if (gl->backend == 2 && gl->glx_swap_buffers && gl->x_display) {
        gl->glx_swap_buffers(gl->x_display, gl->glx_pbuffer);
    }
#endif
}

void* mt__platform_gl_proc(const char* name) {
    if (!name) return NULL;
    if (g_gl_proc_hook) {
        if (strcmp(name, "glGetString") == 0) {
            return g_real_get_string ? adapterGetStringPtr() : NULL;
        }
        if (strcmp(name, "glClearDepth") == 0) {
            return g_real_clear_depth ? adapterClearDepthPtr() : NULL;
        }
        return g_gl_proc_hook(name);
    }
    if (strcmp(name, "glGetString") == 0) {
        return g_real_get_string ? adapterGetStringPtr() : NULL;
    }
    if (strcmp(name, "glClearDepth") == 0) {
        return g_real_clear_depth ? adapterClearDepthPtr() : NULL;
    }
#if defined(MT_PLAT_WIN32)
    {
        HMODULE ogl = GetModuleHandleA("opengl32.dll");
        FARPROC p = NULL;
        PROC q;
        if (ogl) p = GetProcAddress(ogl, name);
        if (p && fnptr_bits_valid(&p, sizeof(p))) {
            return fnptr_storage_to_void(&p, sizeof(p));
        }
        q = wglGetProcAddress(name);
        if (q && fnptr_bits_valid(&q, sizeof(q))) {
            return fnptr_storage_to_void(&q, sizeof(q));
        }
    }
#elif defined(MT_PLAT_LINUX)
    if (!g_active_ctx) return NULL;
    return linux_gl_proc(g_active_ctx, name);
#endif
    return NULL;
}
