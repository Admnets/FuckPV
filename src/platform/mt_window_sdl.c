/* mt_window_sdl.c — SDL3 3.4.22 окно + GL-контекст + события для mt_app (T-075).
 *
 * Собирается только для desktop (не Emscripten). При MT_WINDOW_SDL_HAVE_SDL=1
 * использует SDL3 (ADR-037), регистрирует резолвер GL в mt_platform через
 * mt__platform_set_gl_hook(); при 0 — заглушка, чтобы mt_app --headless
 * собирался и работал без submodule third_party/SDL.
 */
#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif
#include "mt_window_sdl.h"
#include "mt_platform_internal.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef MT_WINDOW_SDL_HAVE_SDL
#define MT_WINDOW_SDL_HAVE_SDL 0
#endif

static char g_win_error[256] = "";

static void win_clear_error(void) {
    g_win_error[0] = '\0';
}

static void win_set_error(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(g_win_error, sizeof(g_win_error), fmt, ap);
    va_end(ap);
    g_win_error[sizeof(g_win_error) - 1u] = '\0';
}

const char *mt_app_window_error(void) {
    return g_win_error;
}

const char *mt_app_window_mode_name(mt_app_window_mode mode) {
    switch (mode) {
    case MT_APP_WINDOW_BORDERLESS:
        return "borderless";
    case MT_APP_WINDOW_FULLSCREEN:
        return "fullscreen";
    case MT_APP_WINDOW_WINDOW:
    default:
        return "window";
    }
}

int mt_app_window_mode_parse(const char *s, mt_app_window_mode *out) {
    if (!s || !out)
        return 0;
    if (strcmp(s, "window") == 0 || strcmp(s, "windowed") == 0) {
        *out = MT_APP_WINDOW_WINDOW;
        return 1;
    }
    if (strcmp(s, "borderless") == 0) {
        *out = MT_APP_WINDOW_BORDERLESS;
        return 1;
    }
    if (strcmp(s, "fullscreen") == 0 || strcmp(s, "full") == 0) {
        *out = MT_APP_WINDOW_FULLSCREEN;
        return 1;
    }
    return 0;
}

#if MT_WINDOW_SDL_HAVE_SDL

#ifndef SDL_MAIN_HANDLED
#define SDL_MAIN_HANDLED 1
#endif
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

struct mt_app_window {
    SDL_Window *win;
    mt_app_window_mode mode; /* T-117 */
    uint8_t buttons;         /* T-097: persistent SDL button mask for click events */
    int cursor_pointer;
    SDL_Cursor *cursor_default;
    SDL_Cursor *cursor_hand;
};

struct mt_app_gl {
    SDL_Window *win;
    SDL_GLContext ctx;
    int vsync;
};

static int g_sdl_video_up = 0;

static void *sdl_gl_proc_hook(const char *name) {
    SDL_FunctionPointer p;
    void *out = NULL;
    if (!name)
        return NULL;
    p = SDL_GL_GetProcAddress(name);
    if (!p)
        return NULL;
    memcpy(&out, &p, sizeof(out) < sizeof(p) ? sizeof(out) : sizeof(p));
    return out;
}

int mt_app_sdl_available(void) {
    return 1;
}

mt_status mt_app_sdl_init(void) {
    win_clear_error();
    if (g_sdl_video_up)
        return MT_OK;
    SDL_SetMainReady();
    if (!SDL_InitSubSystem(SDL_INIT_VIDEO)) {
        win_set_error("SDL_InitSubSystem(VIDEO) failed: %s", SDL_GetError());
        return MT_ERR_CONFIG;
    }
    g_sdl_video_up = 1;
    return MT_OK;
}

void mt_app_sdl_shutdown(void) {
    if (g_sdl_video_up) {
        SDL_QuitSubSystem(SDL_INIT_VIDEO);
        g_sdl_video_up = 0;
    }
}

/* T-117: окно расположено на мониторе, чей рабочий режим совпадает с запросом
 * (мультимонитор); иначе — на основном мониторе. */
static SDL_DisplayID win_pick_display_for_size(int width, int height) {
    SDL_DisplayID *disps;
    SDL_DisplayID chosen = 0;
    int n = 0;
    int i;
    disps = SDL_GetDisplays(&n);
    if (disps && n > 0) {
        for (i = 0; i < n; i++) {
            const SDL_DisplayMode *dm = SDL_GetDesktopDisplayMode(disps[i]);
            if (dm && dm->w == width && dm->h == height) {
                chosen = disps[i];
                break;
            }
        }
        if (!chosen)
            chosen = SDL_GetPrimaryDisplay();
        if (!chosen)
            chosen = disps[0];
    }
    if (disps)
        SDL_free(disps);
    return chosen;
}

static void win_center_on_display(SDL_Window *win, SDL_DisplayID display, int width, int height) {
    SDL_Rect b;
    int x;
    int y;
    if (!win || !display)
        return;
    if (!SDL_GetDisplayBounds(display, &b))
        return;
    x = b.x + (b.w - width) / 2;
    y = b.y + (b.h - height) / 2;
    if (x < b.x)
        x = b.x;
    if (y < b.y)
        y = b.y;
    SDL_SetWindowPosition(win, x, y);
}

/* Borderless: клиентская область в пикселях должна совпадать с запрошенной
 * (на HiDPI размер окна в координатах меньше; корректируем в пределах 2 попыток). */
static void win_ensure_pixel_size(SDL_Window *win, int width, int height) {
    int attempt;
    for (attempt = 0; attempt < 2; attempt++) {
        int pw = 0;
        int ph = 0;
        int ww = 0;
        int wh = 0;
        float scale;
        int want_w;
        int want_h;
        if (!SDL_GetWindowSizeInPixels(win, &pw, &ph))
            return;
        if (pw == width && ph == height)
            return;
        scale = SDL_GetWindowDisplayScale(win);
        if (!(scale > 0.0f))
            scale = 1.0f;
        want_w = (int)((float)width / scale + 0.5f);
        want_h = (int)((float)height / scale + 0.5f);
        if (want_w < 1)
            want_w = 1;
        if (want_h < 1)
            want_h = 1;
        if (!SDL_GetWindowSize(win, &ww, &wh))
            ww = wh = 0;
        if (ww == want_w && wh == want_h)
            return;
        SDL_SetWindowSize(win, want_w, want_h);
        SDL_SyncWindow(win);
    }
}

/* Fullscreen: предпочитаем режим рабочего стола выбранного монитора
 * (borderless-desktop, без смены режима); если запрошенное разрешение
 * совпадает с отдельным fullscreen-режимом на мониторе — используем его;
 * иначе — полноэкранный режим рабочего стола основного монитора. */
static void win_pick_fullscreen(int width, int height, SDL_DisplayID *out_display,
                                SDL_DisplayMode *out_mode, int *out_have_mode) {
    SDL_DisplayID *disps;
    SDL_DisplayID chosen = 0;
    SDL_DisplayMode chosen_mode;
    int have_mode = 0;
    int n = 0;
    int i;
    memset(&chosen_mode, 0, sizeof(chosen_mode));
    disps = SDL_GetDisplays(&n);
    if (disps && n > 0) {
        for (i = 0; i < n && !chosen; i++) {
            const SDL_DisplayMode *dm = SDL_GetDesktopDisplayMode(disps[i]);
            if (dm && dm->w == width && dm->h == height)
                chosen = disps[i];
        }
        if (!chosen) {
            for (i = 0; i < n && !chosen; i++) {
                SDL_DisplayMode **modes;
                int nm = 0;
                int j;
                modes = SDL_GetFullscreenDisplayModes(disps[i], &nm);
                if (!modes)
                    continue;
                for (j = 0; j < nm; j++) {
                    if (modes[j] && modes[j]->w == width && modes[j]->h == height) {
                        chosen = disps[i];
                        chosen_mode = *modes[j];
                        have_mode = 1;
                        break;
                    }
                }
                SDL_free(modes);
            }
        }
        if (!chosen)
            chosen = SDL_GetPrimaryDisplay();
        if (!chosen)
            chosen = disps[0];
    }
    if (disps)
        SDL_free(disps);
    if (out_display)
        *out_display = chosen;
    if (out_mode)
        *out_mode = chosen_mode;
    if (out_have_mode)
        *out_have_mode = have_mode;
}

mt_status mt_app_window_create_ex(const char *title, int width, int height,
                                  mt_app_window_mode mode, mt_app_window **out) {
    mt_app_window *w;
    SDL_Window *win;
    SDL_WindowFlags flags;
    const char *ttl;
    if (!out)
        return MT_ERR_INVALID;
    *out = NULL;
    if (width <= 0 || height <= 0)
        return MT_ERR_INVALID;
    if (mode != MT_APP_WINDOW_WINDOW && mode != MT_APP_WINDOW_BORDERLESS &&
        mode != MT_APP_WINDOW_FULLSCREEN)
        return MT_ERR_INVALID;
    win_clear_error();
    if (!g_sdl_video_up) {
        win_set_error("SDL video subsystem is not initialized");
        return MT_ERR_CONFIG;
    }
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 2);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 1);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_COMPATIBILITY);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);
    SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, 0);
    SDL_GL_SetAttribute(SDL_GL_RED_SIZE, 8);
    SDL_GL_SetAttribute(SDL_GL_GREEN_SIZE, 8);
    SDL_GL_SetAttribute(SDL_GL_BLUE_SIZE, 8);
    ttl = (title && title[0]) ? title : "FuckPV";
    flags = SDL_WINDOW_OPENGL;
    if (mode == MT_APP_WINDOW_WINDOW) {
        flags |= SDL_WINDOW_RESIZABLE;
    } else if (mode == MT_APP_WINDOW_BORDERLESS) {
        /* T-117: SDL3 по умолчанию добавляет WS_CAPTION/WS_SYSMENU
         * (SDL_BORDERLESS_WINDOWED_STYLE=1) — это оконный стиль с DWM-композицией.
         * Для низкого present-налога нужен истинно безрамочный WS_POPUP. */
        SDL_SetHint("SDL_BORDERLESS_WINDOWED_STYLE", "0");
        flags |= SDL_WINDOW_BORDERLESS;
    } else {
        flags |= SDL_WINDOW_HIDDEN; /* fullscreen настроим до показа */
    }
    win = SDL_CreateWindow(ttl, width, height, flags);
    if (!win) {
        win_set_error("SDL_CreateWindow failed: %s", SDL_GetError());
        return MT_ERR_CONFIG;
    }
    if (mode == MT_APP_WINDOW_BORDERLESS) {
        SDL_DisplayID disp = win_pick_display_for_size(width, height);
        win_center_on_display(win, disp, width, height);
        win_ensure_pixel_size(win, width, height);
        SDL_SyncWindow(win);
    } else if (mode == MT_APP_WINDOW_FULLSCREEN) {
        SDL_DisplayID disp = 0;
        SDL_DisplayMode fsmode;
        int have_mode = 0;
        int ok;
        win_pick_fullscreen(width, height, &disp, &fsmode, &have_mode);
        win_center_on_display(win, disp, width, height);
        if (have_mode)
            ok = SDL_SetWindowFullscreenMode(win, &fsmode) ? 1 : 0;
        else
            ok = SDL_SetWindowFullscreenMode(win, NULL) ? 1 : 0;
        if (!ok || !SDL_SetWindowFullscreen(win, true)) {
            /* fallback: полноэкранный режим рабочего стола основного монитора */
            if (!have_mode ||
                !SDL_SetWindowFullscreenMode(win, NULL) ||
                !SDL_SetWindowFullscreen(win, true)) {
                win_set_error("SDL fullscreen failed: %s", SDL_GetError());
                SDL_DestroyWindow(win);
                return MT_ERR_CONFIG;
            }
        }
        SDL_ShowWindow(win);
        SDL_SyncWindow(win);
    }
    w = (mt_app_window *)calloc(1u, sizeof(*w));
    if (!w) {
        SDL_DestroyWindow(win);
        return MT_ERR_NOMEM;
    }
    w->win = win;
    w->mode = mode;
    *out = w;
    return MT_OK;
}

mt_status mt_app_window_create(const char *title, int width, int height, mt_app_window **out) {
    return mt_app_window_create_ex(title, width, height, MT_APP_WINDOW_WINDOW, out);
}

void mt_app_window_destroy(mt_app_window *w) {
    if (!w)
        return;
    if (w->cursor_default)
        SDL_DestroyCursor(w->cursor_default);
    if (w->cursor_hand)
        SDL_DestroyCursor(w->cursor_hand);
    if (w->win)
        SDL_DestroyWindow(w->win);
    free(w);
}

void mt_app_window_set_cursor(mt_app_window *w, int pointer) {
    if (!w || !w->win)
        return;
    pointer = pointer ? 1 : 0;
    if (pointer == w->cursor_pointer)
        return;
    if (pointer) {
        if (!w->cursor_hand)
            w->cursor_hand = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_POINTER);
        if (w->cursor_hand)
            SDL_SetCursor(w->cursor_hand);
    } else {
        if (!w->cursor_default)
            w->cursor_default = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_DEFAULT);
        if (w->cursor_default)
            SDL_SetCursor(w->cursor_default);
    }
    w->cursor_pointer = pointer;
}

void mt_app_window_drawable_size(const mt_app_window *w, int *out_w, int *out_h) {
    int ww = 0;
    int hh = 0;
    if (out_w)
        *out_w = 0;
    if (out_h)
        *out_h = 0;
    if (!w || !w->win)
        return;
    if (!SDL_GetWindowSizeInPixels(w->win, &ww, &hh)) {
        if (!SDL_GetWindowSize(w->win, &ww, &hh)) {
            ww = 0;
            hh = 0;
        }
    }
    if (out_w)
        *out_w = ww;
    if (out_h)
        *out_h = hh;
}

/* T-094 (HR-002-2g): буквенные клавиши маппятся по физическому scancode,
 * чтобы R/P/O/L/Q/E/W/A/S/D работали независимо от раскладки (RU/EN):
 * SDL_Keycode зависит от активной раскладки (на RU физическая R даёт не SDLK_R).
 * Keycode остаётся fallback для синтезированных событий без scancode. */
static uint8_t map_sdl_scancode(SDL_Scancode sc, SDL_Keymod mod) {
    switch (sc) {
    case SDL_SCANCODE_UP:
    case SDL_SCANCODE_W:
        return (uint8_t)MT_APP_KEY_UP;
    case SDL_SCANCODE_DOWN:
    case SDL_SCANCODE_S:
        return (uint8_t)MT_APP_KEY_DOWN;
    case SDL_SCANCODE_LEFT:
    case SDL_SCANCODE_A:
        return (uint8_t)MT_APP_KEY_LEFT;
    case SDL_SCANCODE_RIGHT:
    case SDL_SCANCODE_D:
        return (uint8_t)MT_APP_KEY_RIGHT;
    case SDL_SCANCODE_RETURN:
    case SDL_SCANCODE_KP_ENTER:
    case SDL_SCANCODE_SPACE:
        return (uint8_t)MT_APP_KEY_CONFIRM;
    case SDL_SCANCODE_ESCAPE:
    case SDL_SCANCODE_BACKSPACE:
        return (uint8_t)MT_APP_KEY_BACK;
    case SDL_SCANCODE_P:
        return (uint8_t)MT_APP_KEY_PAUSE;
    case SDL_SCANCODE_R:
        return (uint8_t)MT_APP_KEY_RESTART;
    case SDL_SCANCODE_Q:
        return (uint8_t)MT_APP_KEY_TAB_PREV;
    case SDL_SCANCODE_E:
        return (uint8_t)MT_APP_KEY_TAB_NEXT;
    case SDL_SCANCODE_TAB:
        return (uint8_t)((mod & SDL_KMOD_SHIFT) ? MT_APP_KEY_TAB_PREV : MT_APP_KEY_TAB_NEXT);
    case SDL_SCANCODE_DELETE:
        return (uint8_t)MT_APP_KEY_DELETE;
    case SDL_SCANCODE_PAGEUP:
        return (uint8_t)MT_APP_KEY_PAGE_UP;
    case SDL_SCANCODE_PAGEDOWN:
        return (uint8_t)MT_APP_KEY_PAGE_DOWN;
    case SDL_SCANCODE_L:
        return (uint8_t)MT_APP_KEY_LANG;
    case SDL_SCANCODE_O:
        return (uint8_t)MT_APP_KEY_OSD_TOGGLE;
    case SDL_SCANCODE_F3:
        return (uint8_t)MT_APP_KEY_DEBUG;
    case SDL_SCANCODE_LEFTBRACKET:
    case SDL_SCANCODE_MINUS:
        return (uint8_t)MT_APP_KEY_SNR_DOWN;
    case SDL_SCANCODE_RIGHTBRACKET:
    case SDL_SCANCODE_EQUALS:
        return (uint8_t)MT_APP_KEY_SNR_UP;
    default:
        return (uint8_t)MT_APP_KEY_UNKNOWN;
    }
}

static uint8_t map_sdl_key(SDL_Keycode key, SDL_Keymod mod) {
    switch (key) {
    case SDLK_UP:
    case SDLK_W:
        return (uint8_t)MT_APP_KEY_UP;
    case SDLK_DOWN:
    case SDLK_S:
        return (uint8_t)MT_APP_KEY_DOWN;
    case SDLK_LEFT:
    case SDLK_A:
        return (uint8_t)MT_APP_KEY_LEFT;
    case SDLK_RIGHT:
    case SDLK_D:
        return (uint8_t)MT_APP_KEY_RIGHT;
    case SDLK_RETURN:
    case SDLK_KP_ENTER:
    case SDLK_SPACE:
        return (uint8_t)MT_APP_KEY_CONFIRM;
    case SDLK_ESCAPE:
    case SDLK_BACKSPACE:
        return (uint8_t)MT_APP_KEY_BACK;
    case SDLK_P:
        return (uint8_t)MT_APP_KEY_PAUSE;
    case SDLK_R:
        return (uint8_t)MT_APP_KEY_RESTART;
    case SDLK_Q:
        return (uint8_t)MT_APP_KEY_TAB_PREV;
    case SDLK_E:
        return (uint8_t)MT_APP_KEY_TAB_NEXT;
    case SDLK_TAB:
        return (uint8_t)((mod & SDL_KMOD_SHIFT) ? MT_APP_KEY_TAB_PREV : MT_APP_KEY_TAB_NEXT);
    case SDLK_DELETE:
        return (uint8_t)MT_APP_KEY_DELETE;
    case SDLK_PAGEUP:
        return (uint8_t)MT_APP_KEY_PAGE_UP;
    case SDLK_PAGEDOWN:
        return (uint8_t)MT_APP_KEY_PAGE_DOWN;
    case SDLK_L:
        return (uint8_t)MT_APP_KEY_LANG;
    case SDLK_O:
        return (uint8_t)MT_APP_KEY_OSD_TOGGLE;
    case SDLK_F3:
        return (uint8_t)MT_APP_KEY_DEBUG;
    case SDLK_LEFTBRACKET:
    case SDLK_MINUS:
        return (uint8_t)MT_APP_KEY_SNR_DOWN;
    case SDLK_RIGHTBRACKET:
    case SDLK_EQUALS:
        return (uint8_t)MT_APP_KEY_SNR_UP;
    default:
        return (uint8_t)MT_APP_KEY_UNKNOWN;
    }
}

static uint8_t map_buttons(SDL_MouseButtonFlags mask) {
    uint8_t b = 0u;
    if (mask & SDL_BUTTON_LMASK)
        b |= 1u;
    if (mask & SDL_BUTTON_RMASK)
        b |= 2u;
    if (mask & SDL_BUTTON_MMASK)
        b |= 4u;
    return b;
}

void mt_app_window_poll(mt_app_window *w, mt_app_events *out) {
    SDL_Event e;
    float mx = 0.0f;
    float my = 0.0f;
    if (!out)
        return;
    memset(out, 0, sizeof(*out));
    if (!w || !w->win)
        return;
    while (SDL_PollEvent(&e)) {
        switch (e.type) {
        case SDL_EVENT_QUIT:
            out->quit = 1u;
            break;
        case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
            out->quit = 1u;
            break;
        case SDL_EVENT_WINDOW_RESIZED:
        case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
            out->resize = 1u;
            break;
        case SDL_EVENT_WINDOW_FOCUS_LOST:
            out->focus_lost = 1u;
            break;
        case SDL_EVENT_WINDOW_FOCUS_GAINED:
            out->focus_gained = 1u;
            break;
        case SDL_EVENT_WINDOW_MINIMIZED:
            out->minimized = 1u;
            break;
        case SDL_EVENT_WINDOW_RESTORED:
            out->restored = 1u;
            break;
        case SDL_EVENT_KEY_DOWN:
        case SDL_EVENT_KEY_UP: {
            uint8_t code = map_sdl_scancode(e.key.scancode, e.key.mod);
            if (code == (uint8_t)MT_APP_KEY_UNKNOWN)
                code = map_sdl_key(e.key.key, e.key.mod);
            if (code != (uint8_t)MT_APP_KEY_UNKNOWN &&
                out->key_count < (uint8_t)MT_APP_MAX_KEYS_PER_POLL) {
                mt_app_key_event *ke = &out->keys[out->key_count++];
                ke->code = code;
                ke->pressed = (e.type == SDL_EVENT_KEY_DOWN) ? 1u : 0u;
                ke->repeat = (e.type == SDL_EVENT_KEY_DOWN && e.key.repeat) ? 1u : 0u;
            }
            break;
        }
        case SDL_EVENT_MOUSE_MOTION:
            out->pointer_connected = 1u;
            out->pointer_moved = 1u;
            out->pointer_x = (int32_t)e.motion.x;
            out->pointer_y = (int32_t)e.motion.y;
            w->buttons = map_buttons(e.motion.state);
            out->pointer_buttons = w->buttons;
            break;
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
        case SDL_EVENT_MOUSE_BUTTON_UP: {
            uint8_t bit = 0u;
            if (e.button.button == SDL_BUTTON_LEFT)
                bit = 1u;
            else if (e.button.button == SDL_BUTTON_RIGHT)
                bit = 2u;
            else if (e.button.button == SDL_BUTTON_MIDDLE)
                bit = 4u;
            if (e.button.down)
                w->buttons |= bit;
            else
                w->buttons &= (uint8_t)~bit;
            out->pointer_connected = 1u;
            out->pointer_x = (int32_t)e.button.x;
            out->pointer_y = (int32_t)e.button.y;
            out->pointer_buttons = w->buttons;
            out->pointer_moved = 1u;
            break;
        }
        case SDL_EVENT_MOUSE_WHEEL:
            if (e.wheel.y > 0.0f)
                out->pointer_wheel = 1;
            else if (e.wheel.y < 0.0f)
                out->pointer_wheel = -1;
            break;
        default:
            break;
        }
    }
    if (out->pointer_connected == 0u) {
        SDL_MouseButtonFlags mask = SDL_GetMouseState(&mx, &my);
        int ww = 0;
        int wh = 0;
        int dw = 0;
        int dh = 0;
        float sx;
        float sy;
        out->pointer_connected = 1u;
        w->buttons = map_buttons(mask);
        out->pointer_buttons = w->buttons;
        out->pointer_x = (int32_t)mx;
        out->pointer_y = (int32_t)my;
        if (SDL_GetWindowSize(w->win, &ww, &wh) && ww > 0 && wh > 0) {
            dw = ww;
            dh = wh;
            (void)SDL_GetWindowSizeInPixels(w->win, &dw, &dh);
            sx = (float)dw / (float)ww;
            sy = (float)dh / (float)wh;
            out->pointer_x = (int32_t)(mx * sx);
            out->pointer_y = (int32_t)(my * sy);
        }
    }
}

mt_status mt_app_gl_create(mt_app_window *w, int major, int minor, int vsync, mt_app_gl **out) {
    mt_app_gl *gl;
    SDL_GLContext ctx;
    SDL_FunctionPointer p_get;
    SDL_FunctionPointer p_clear;
    const unsigned char *(*get_fn)(unsigned int) = NULL;
    void (*clear_fn)(double) = NULL;
    int gl_vsync_applied = 0;
    if (!out)
        return MT_ERR_INVALID;
    *out = NULL;
    if (!w || !w->win)
        return MT_ERR_INVALID;
    win_clear_error();
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, major > 0 ? major : 2);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, minor > 0 ? minor : 1);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_COMPATIBILITY);
    ctx = SDL_GL_CreateContext(w->win);
    if (!ctx) {
        win_set_error("SDL_GL_CreateContext failed: %s", SDL_GetError());
        return MT_ERR_CONFIG;
    }
    if (!SDL_GL_MakeCurrent(w->win, ctx)) {
        win_set_error("SDL_GL_MakeCurrent failed: %s", SDL_GetError());
        SDL_GL_DestroyContext(ctx);
        return MT_ERR_CONFIG;
    }
    {
        int applied = 0;
        if (vsync) {
            applied = SDL_GL_SetSwapInterval(1) ? 1 : 0;
        } else {
            (void)SDL_GL_SetSwapInterval(0);
        }
        gl_vsync_applied = applied;
    }
    p_get = SDL_GL_GetProcAddress("glGetString");
    p_clear = SDL_GL_GetProcAddress("glClearDepth");
    if (p_get) {
        memcpy((void *)&get_fn, &p_get,
               sizeof(get_fn) < sizeof(p_get) ? sizeof(get_fn) : sizeof(p_get));
    }
    if (p_clear) {
        memcpy((void *)&clear_fn, &p_clear,
               sizeof(clear_fn) < sizeof(p_clear) ? sizeof(clear_fn) : sizeof(p_clear));
    }
    mt__platform_set_gl_hook(sdl_gl_proc_hook, &get_fn, &clear_fn);
    gl = (mt_app_gl *)calloc(1u, sizeof(*gl));
    if (!gl) {
        mt__platform_set_gl_hook(NULL, NULL, NULL);
        SDL_GL_DestroyContext(ctx);
        return MT_ERR_NOMEM;
    }
    gl->win = w->win;
    gl->ctx = ctx;
    gl->vsync = gl_vsync_applied;
    *out = gl;
    return MT_OK;
}

void mt_app_gl_destroy(mt_app_gl *gl) {
    if (!gl)
        return;
    mt__platform_set_gl_hook(NULL, NULL, NULL);
    if (gl->ctx) {
        SDL_GL_MakeCurrent(gl->win, NULL);
        SDL_GL_DestroyContext(gl->ctx);
        gl->ctx = NULL;
    }
    free(gl);
}

void mt_app_gl_swap(mt_app_gl *gl) {
    if (!gl || !gl->win)
        return;
    SDL_GL_SwapWindow(gl->win);
}

void mt_app_gl_set_vsync(mt_app_gl *gl, int on) {
    if (!gl || !gl->ctx)
        return;
    (void)SDL_GL_MakeCurrent(gl->win, gl->ctx);
    if (on) {
        gl->vsync = SDL_GL_SetSwapInterval(1) ? 1 : 0;
    } else {
        (void)SDL_GL_SetSwapInterval(0);
        gl->vsync = 0;
    }
}

int mt_app_gl_vsync(const mt_app_gl *gl) {
    return gl ? gl->vsync : 0;
}

uint64_t mt_app_now_ns(void) {
    uint64_t freq = SDL_GetPerformanceFrequency();
    uint64_t c = SDL_GetPerformanceCounter();
    if (freq == 0u)
        return 0u;
    return (c / freq) * 1000000000ull + ((c % freq) * 1000000000ull) / freq;
}

void mt_app_sleep_ms(uint32_t ms) {
    if (ms > 0u)
        SDL_Delay(ms);
}

#else /* !MT_WINDOW_SDL_HAVE_SDL */

struct mt_app_window {
    int unused;
};

struct mt_app_gl {
    int unused;
};

int mt_app_sdl_available(void) {
    win_clear_error();
    win_set_error("SDL3 is not built (initialize third_party/SDL submodule or use "
                  "--headless)");
    return 0;
}

mt_status mt_app_sdl_init(void) {
    win_clear_error();
    win_set_error("SDL3 is not built (initialize third_party/SDL submodule or use "
                  "--headless)");
    return MT_ERR_CONFIG;
}

void mt_app_sdl_shutdown(void) {}

mt_status mt_app_window_create_ex(const char *title, int width, int height,
                                  mt_app_window_mode mode, mt_app_window **out) {
    (void)title;
    (void)width;
    (void)height;
    (void)mode;
    if (out)
        *out = NULL;
    win_set_error("SDL3 is not built (initialize third_party/SDL submodule or use "
                  "--headless)");
    return MT_ERR_CONFIG;
}

mt_status mt_app_window_create(const char *title, int width, int height, mt_app_window **out) {
    return mt_app_window_create_ex(title, width, height, MT_APP_WINDOW_WINDOW, out);
}

void mt_app_window_destroy(mt_app_window *w) {
    (void)w;
}

void mt_app_window_drawable_size(const mt_app_window *w, int *out_w, int *out_h) {
    (void)w;
    if (out_w)
        *out_w = 0;
    if (out_h)
        *out_h = 0;
}

void mt_app_window_poll(mt_app_window *w, mt_app_events *out) {
    (void)w;
    if (out)
        memset(out, 0, sizeof(*out));
}

void mt_app_window_set_cursor(mt_app_window *w, int pointer) {
    (void)w;
    (void)pointer;
}

mt_status mt_app_gl_create(mt_app_window *w, int major, int minor, int vsync, mt_app_gl **out) {
    (void)w;
    (void)major;
    (void)minor;
    (void)vsync;
    if (out)
        *out = NULL;
    win_set_error("SDL3 is not built (initialize third_party/SDL submodule or use "
                  "--headless)");
    return MT_ERR_CONFIG;
}

void mt_app_gl_destroy(mt_app_gl *gl) {
    (void)gl;
}

void mt_app_gl_swap(mt_app_gl *gl) {
    (void)gl;
}

void mt_app_gl_set_vsync(mt_app_gl *gl, int on) {
    (void)gl;
    (void)on;
}

int mt_app_gl_vsync(const mt_app_gl *gl) {
    (void)gl;
    return 0;
}

#if defined(_WIN32)
#include <windows.h>
uint64_t mt_app_now_ns(void) {
    static LARGE_INTEGER freq;
    LARGE_INTEGER c;
    uint64_t q;
    uint64_t r;
    if (freq.QuadPart == 0) {
        if (!QueryPerformanceFrequency(&freq) || freq.QuadPart <= 0)
            return 0u;
    }
    if (!QueryPerformanceCounter(&c) || c.QuadPart < 0)
        return 0u;
    q = (uint64_t)c.QuadPart / (uint64_t)freq.QuadPart;
    r = (uint64_t)c.QuadPart % (uint64_t)freq.QuadPart;
    return q * 1000000000ull + (r * 1000000000ull) / (uint64_t)freq.QuadPart;
}
void mt_app_sleep_ms(uint32_t ms) {
    if (ms > 0u)
        Sleep(ms);
}
#else
#include <time.h>
uint64_t mt_app_now_ns(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0)
        return 0u;
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}
void mt_app_sleep_ms(uint32_t ms) {
    struct timespec ts;
    if (ms == 0u)
        return;
    ts.tv_sec = (time_t)(ms / 1000u);
    ts.tv_nsec = (long)((ms % 1000u) * 1000000u);
    nanosleep(&ts, NULL);
}
#endif

#endif /* MT_WINDOW_SDL_HAVE_SDL */
