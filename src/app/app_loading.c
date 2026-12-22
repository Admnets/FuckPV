/* app_loading.c — T-149: таблица этапов и монотонный прогресс загрузки. */
#include "app_loading.h"

#include "ui_ext.h"

static const uint8_t g_step_percent[APP_LOAD_STEP_COUNT] = {10u, 35u, 55u, 70u, 85u, 95u, 100u};
static const char *const g_step_names[APP_LOAD_STEP_COUNT] = {
    "read", "parse", "upload", "preset", "physics", "rebind", "ready"};
static const uint8_t g_step_ui_stage[APP_LOAD_STEP_COUNT] = {
    UI_LOAD_STAGE_READ,    UI_LOAD_STAGE_PARSE,  UI_LOAD_STAGE_UPLOAD, UI_LOAD_STAGE_PRESET,
    UI_LOAD_STAGE_PHYSICS, UI_LOAD_STAGE_REBIND, UI_LOAD_STAGE_READY};

uint8_t app_load_step_percent(app_load_step step) {
    if ((int)step < 0 || (int)step >= (int)APP_LOAD_STEP_COUNT)
        return 100u;
    return g_step_percent[(int)step];
}

const char *app_load_step_name(app_load_step step) {
    if ((int)step < 0 || (int)step >= (int)APP_LOAD_STEP_COUNT)
        return "ready";
    return g_step_names[(int)step];
}

uint8_t app_load_step_ui_stage(app_load_step step) {
    if ((int)step < 0 || (int)step >= (int)APP_LOAD_STEP_COUNT)
        return (uint8_t)UI_LOAD_STAGE_READY;
    return g_step_ui_stage[(int)step];
}

void app_load_progress_reset(app_load_progress *p) {
    if (!p)
        return;
    p->active = 0u;
    p->step = 0u;
    p->percent = 0u;
}

void app_load_progress_begin(app_load_progress *p, app_load_step start) {
    if (!p)
        return;
    if ((int)start < 0 || (int)start >= (int)APP_LOAD_STEP_COUNT)
        start = APP_LOAD_STEP_READ;
    p->active = 1u;
    p->step = (uint8_t)start;
    p->percent = (start == APP_LOAD_STEP_READ) ? 0u : g_step_percent[(int)start - 1];
}

int app_load_progress_advance(app_load_progress *p, app_load_step step) {
    if (!p || !p->active)
        return 0;
    if ((int)step < 0 || (int)step >= (int)APP_LOAD_STEP_COUNT)
        return 0;
    if (p->step != (uint8_t)step)
        return 0;
    if (step != APP_LOAD_STEP_READ && g_step_percent[(int)step] <= p->percent)
        return 0;
    p->percent = g_step_percent[(int)step];
    p->step = (uint8_t)((int)step + 1);
    return 1;
}

void app_load_progress_finish(app_load_progress *p) {
    if (!p)
        return;
    p->active = 0u;
    p->step = 0u;
    p->percent = 100u;
}
