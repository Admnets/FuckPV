/* include/mt_api/mt_platform.h — платформенный слой (окно, GL-контекст, файлы, потоки).
 * Единственный слой, который знает ОС, SDL3 и GL. Core-модули его не включают.
 */
#ifndef MT_API_MT_PLATFORM_H
#define MT_API_MT_PLATFORM_H

#include <stdint.h>
#include <stddef.h>
#include "mt_api/mt_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Непрозрачные платформенные объекты. Владелец — mt_platform; заимствованы render/audio. */
typedef struct mt_window mt_window;
typedef struct mt_gl_context mt_gl_context;
typedef struct mt_audio_device mt_audio_device;

typedef struct {
    const char* title;
    int width;
    int height;
    uint32_t flags;      /* 0 = значения по умолчанию */
} mt_window_desc;

typedef struct {
    uint32_t struct_size;
    int opengl_major;
    int opengl_minor;
    int samples;
    uint8_t webgl;
    uint8_t reserved[3];
} mt_gl_desc;

int  mt_platform_init(void);
void mt_platform_shutdown(void);

mt_status mt_window_create(const mt_window_desc* d, mt_window** out);
void      mt_window_destroy(mt_window* w);
void      mt_window_size(const mt_window* w, int* out_w, int* out_h);
int       mt_window_pump(void);   /* 0 = continue, 1 = quit */

mt_status mt_gl_create(mt_window* w, const mt_gl_desc* d, mt_gl_context** out);
void      mt_gl_destroy(mt_gl_context* gl);
void      mt_gl_swap(mt_gl_context* gl);

#ifdef __cplusplus
}
#endif

#endif /* MT_API_MT_PLATFORM_H */
