/* app_loading.h — T-149: детерминированный прогресс реальной загрузки уровня.
 * Этапы исполняются в mt_app по одному на кадр; проценты монотонны и
 * соответствуют завершённым этапам (не фиксированная заглушка). */
#ifndef APP_LOADING_H
#define APP_LOADING_H

#include <stdint.h>

typedef enum {
    APP_LOAD_STEP_READ = 0, /* чтение .mtlvl с диска */
    APP_LOAD_STEP_PARSE,    /* разбор секций/геометрии .mtlvl */
    APP_LOAD_STEP_UPLOAD,   /* загрузка мешей/текстур (GPU, если GL готов) */
    APP_LOAD_STEP_PRESET,   /* пресет, video_link, спавн */
    APP_LOAD_STEP_PHYSICS,  /* мир, коллайдеры уровня, FC */
    APP_LOAD_STEP_REBIND,   /* сборка сцены, камеры, RC/видео-состояния */
    APP_LOAD_STEP_READY,    /* финальная готовность полёта (100%) */
    APP_LOAD_STEP_COUNT
} app_load_step;

typedef struct {
    uint8_t active;  /* 1 — загрузка идёт (включая кадр 100%) */
    uint8_t step;    /* следующий этап 0..APP_LOAD_STEP_COUNT */
    uint8_t percent; /* последний достигнутый процент 0..100 */
} app_load_progress;

uint8_t app_load_step_percent(app_load_step step);
const char *app_load_step_name(app_load_step step);
uint8_t app_load_step_ui_stage(app_load_step step);

void app_load_progress_reset(app_load_progress *p);
void app_load_progress_begin(app_load_progress *p, app_load_step start);
int app_load_progress_advance(app_load_progress *p, app_load_step step);
void app_load_progress_finish(app_load_progress *p);

#endif /* APP_LOADING_H */
