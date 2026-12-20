/* mt_window_sdl.h — приватное видимое окно/GL-контекст/события на SDL3
 * для mt_app (T-075, ADR-037; T-076: клавиши/указатель для ui_layer).
 * Не публичный заголовок include/mt_api.
 *
 * При сборке без SDL3 (submodule не инициализирован / MT_HID_VIRTUAL_ONLY=1)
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

/* T-117: режим окна (независимо от пресетов рендера).
 * window     — обычное окно с рамкой и изменяемым размером;
 * borderless — безрамочное окно запрошенного размера (низкий present-налог);
 * fullscreen — полноэкранный режим на выбранном мониторе (режим рабочего стола
 *              либо эксклюзивный режим под запрошенное разрешение). */
typedef enum {
    MT_APP_WINDOW_WINDOW = 0,
    MT_APP_WINDOW_BORDERLESS = 1,
    MT_APP_WINDOW_FULLSCREEN = 2
} mt_app_window_mode;

/* Название режима: "window" | "borderless" | "fullscreen". */
const char *mt_app_window_mode_name(mt_app_window_mode mode);
/* Разбор CLI-строки режима; синонимы: windowed, full. 1 — успех. */
int mt_app_window_mode_parse(const char *s, mt_app_window_mode *out);

/* Нейтральные коды клавиш (SDL-независимые; mt_app маппит в ui_key). */
typedef enum {
    MT_APP_KEY_UNKNOWN = 0,
    MT_APP_KEY_UP,
    MT_APP_KEY_DOWN,
    MT_APP_KEY_LEFT,
    MT_APP_KEY_RIGHT,
    MT_APP_KEY_CONFIRM,
    MT_APP_KEY_BACK,
    MT_APP_KEY_PAUSE,
    MT_APP_KEY_RESTART,
    MT_APP_KEY_TAB_PREV,
    MT_APP_KEY_TAB_NEXT,
    MT_APP_KEY_DELETE,
    MT_APP_KEY_PAGE_UP,
    MT_APP_KEY_PAGE_DOWN,
    MT_APP_KEY_LANG,
    MT_APP_KEY_OSD_TOGGLE,
    MT_APP_KEY_DEBUG,
    MT_APP_KEY_SNR_DOWN, /* T-096: ручное SNR -1 дБ (вариант C) */
    MT_APP_KEY_SNR_UP    /* T-096: ручное SNR +1 дБ (вариант C) */
} mt_app_key_code;

typedef struct {
    uint8_t code;    /* mt_app_key_code */
    uint8_t pressed; /* 1 = key down, 0 = key up */
    uint8_t repeat;  /* 1 = OS auto-repeat */
} mt_app_key_event;

#define MT_APP_MAX_KEYS_PER_POLL 64u

/* События одного опроса SDL3; ненулевое поле = событие произошло. */
typedef struct {
    uint8_t quit;         /* SDL_EVENT_QUIT / WM close requested */
    uint8_t resize;       /* изменён размер окна/пикселей */
    uint8_t focus_lost;   /* окно потеряло фокус (пауза симуляции) */
    uint8_t focus_gained; /* окно получило фокус */
    uint8_t minimized;    /* окно свёрнуто */
    uint8_t restored;     /* окно восстановлено */
    /* T-076: клавиатура и указатель (в порядке поступления). */
    uint8_t key_count;
    mt_app_key_event keys[MT_APP_MAX_KEYS_PER_POLL];
    uint8_t pointer_connected;
    int32_t pointer_x, pointer_y; /* координаты в пикселях drawable */
    uint8_t pointer_buttons;      /* бит0 ЛКМ, бит1 ПКМ, бит2 СКМ */
    int8_t pointer_wheel;         /* накопленный знак колеса за опрос */
    uint8_t pointer_moved;
} mt_app_events;

/* 1 — SDL3-ветка собрана, 0 — заглушка. */
int mt_app_sdl_available(void);

/* Инициализация видеоподсистемы SDL3 (вызывать до окна). 0/MT_OK при успехе. */
mt_status mt_app_sdl_init(void);
void mt_app_sdl_shutdown(void);

/* Создать видимое окно с клиентской областью width x height (пиксели). */
mt_status mt_app_window_create(const char *title, int width, int height, mt_app_window **out);
/* T-117: то же с явным режимом окна (window/borderless/fullscreen). */
mt_status mt_app_window_create_ex(const char *title, int width, int height,
                                  mt_app_window_mode mode, mt_app_window **out);
void mt_app_window_destroy(mt_app_window *w);

/* Фактический размер drawable/backbuffer GL (пиксели). */
void mt_app_window_drawable_size(const mt_app_window *w, int *out_w, int *out_h);

/* Забрать накопленные события кадра. */
void mt_app_window_poll(mt_app_window *w, mt_app_events *out);

/* T-097 (8h): cursor pointer над кликабельными элементами UI (0 — обычный). */
void mt_app_window_set_cursor(mt_app_window *w, int pointer);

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
