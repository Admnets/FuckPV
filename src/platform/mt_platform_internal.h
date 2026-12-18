/* mt_platform_internal.h — приватный хук mt_platform для внешнего GL-контекста
 * (SDL3-окно mt_app, T-075). Не публичный заголовок include/mt_api.
 *
 * Когда активен внешний контекст (SDL3), mt_platform перенаправляет
 * mt__platform_gl_proc() на переданный резолвер и использует переданные
 * функции glGetString/glClearDepth для ABI-адаптеров rr_gl_api.
 */
#ifndef MT_PLATFORM_INTERNAL_H
#define MT_PLATFORM_INTERNAL_H

#ifdef __cplusplus
extern "C" {
#endif

typedef void *(*mt_platform_proc_hook)(const char *name);

/* Установить/сбросить внешний хук GL (hook == NULL — сброс).
 * get_string_fn/clear_depth_fn — указатели на переменные-указатели функций
 * (const unsigned char* (*)(unsigned int) и void (*)(double)); при NULL хук
 * не устанавливает адаптеры ядра. */
void mt__platform_set_gl_hook(mt_platform_proc_hook hook, const void *get_string_fn,
                              const void *clear_depth_fn);

#ifdef __cplusplus
}
#endif

#endif /* MT_PLATFORM_INTERNAL_H */
