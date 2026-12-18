/* mt_window_sdl.h — приватное видимое окно/GL-контекст/события на SDL3
 * для mt_app (T-075, ADR-037). Не публичный заголовок include/mt_api.
 *
 * При сборке без SD3 (submodule не инициализирован / MT_HID_VIRTUAL_ONLY=1)
 * реализуется заглушка: mt_app_sdl_available() == 0, создание окна/контекста
 * возвращает MT_ERR_CONFIG, headless-путь mt_app продолжает работать.
 */
#ifndef MT_PLATFORM_WINDOW_SDL_H
#define MT_PLATFORM_WINDOW_SDL_H

#include <stdint.h>

#include "mt_api/mt_types.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct mt_app_window mt_app_window;
typedef struct mt_app_gl mt_app_gl;

/* События одного опроса SDL3; ненулевое поле = событие произошло. */
typedef struct {
    uint8_t quit;         /* SDL_EVENT_QUIT / WM close requested */
    uint8_t resize;       /* изменён размер окна/пикселей */
    uint8_t focus_lost;   /* окно потеряло фокус (пауза симуляции) */
    uint8_t focus_gained; /* окно получило фокус */
    uint8_t key_escape;   /* нажата Esc (без автоповтора) */
    uint8_t minimized;    /* окно свёрнуто */
    uint8_t restored;     /* окно восстановлено */
} mt_app_events;

/* 1 — SDL3-ветка собрана, 0 — заглушка. */
int mt_app_sdl_available(void);

/* Инициализация видеоподсистемы SDL3 (вызывать до окна). 0/MT_OK при успехе. */
mt_status mt_app_sdl_init(void);
void mt_app_sdl_shutdown(void);

/* Создать видимое окно с клиентской областью width x height (пиксели). */
mt_status mt_app_window_create(const char *title, int width, int height, mt_app_window **out);
void mt_app_window_destroy(mt_app_window *w);

/* Фактический размер drawable/backbuffer GL (пиксели). */
void mt_app_window_drawable_size(const mt_app_window *w, int *out_w, int *out_h);

/* Забрать накопленные события кадра. */
void mt_app_window_poll(mt_app_window *w, mt_app_events *out);

/* Создать GL-контекст требуемой версии (2.1 совместимый) и привязать
 * резолвер GL к mt_platform. vsync != 0 — попросить swap interval 1. */
mt_status mt_app_gl_create(mt_app_window *w, int major, int minor, int vsync, mt_app_gl **out);
void mt_app_gl_destroy(mt_app_gl *gl);
void mt_app_gl_swap(mt_app_gl *gl);
void mt_app_gl_set_vsync(mt_app_gl *gl, int on);
/* Фактически применённый swap interval (1 = установлен, 0 = нет). */
int mt_app_gl_vsync(const mt_app_gl *gl);

/* Монотонное время платформы (нс) для аккумулятора 8 кГц и pacing. */
uint64_t mt_app_now_ns(void);
void mt_app_sleep_ms(uint32_t ms);

/* Текст последней ошибки модуля (статическая строка, никогда NULL). */
const char *mt_app_window_error(void);

#ifdef __cplusplus
}
#endif

#endif /* MT_PLATFORM_WINDOW_SDL_H */
