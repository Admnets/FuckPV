/* test_app_loading.c — T-149: unit-тесты таблицы этапов/прогресса загрузки. */
#include "app_loading.h"
#include "ui_ext.h"

#include <stdio.h>
#include <string.h>

static int checks = 0;
static int fails = 0;

#define CHECK(cond, msg)                                                                           \
    do {                                                                                           \
        checks++;                                                                                  \
        if (!(cond)) {                                                                             \
            printf("FAIL: %s (%s:%d)\n", msg, __FILE__, __LINE__);                                 \
            fails++;                                                                               \
        }                                                                                          \
    } while (0)

int main(void) {
    app_load_progress p;
    uint8_t prev = 0u;
    int i;
    int unique_names = 1;
    int ui_stage_ok = 1;

    app_load_progress_reset(&p);
    CHECK(p.active == 0u && p.step == 0u && p.percent == 0u, "reset zeroes progress");

    /* Таблица процентов строго монотонна, завершается 100%, без 64-заглушки. */
    for (i = 0; i < (int)APP_LOAD_STEP_COUNT; i++) {
        uint8_t pct = app_load_step_percent((app_load_step)i);
        CHECK(pct > prev, "percent strictly increasing");
        CHECK(pct != 64u, "no hardcoded 64% placeholder");
        prev = pct;
        CHECK(strlen(app_load_step_name((app_load_step)i)) > 0u, "stage name non-empty");
        if (app_load_step_ui_stage((app_load_step)i) != (uint8_t)i)
            ui_stage_ok = 0;
        for (int j = i + 1; j < (int)APP_LOAD_STEP_COUNT; j++) {
            if (strcmp(app_load_step_name((app_load_step)i),
                       app_load_step_name((app_load_step)j)) == 0)
                unique_names = 0;
        }
    }
    CHECK(prev == 100u, "last stage reaches 100%");
    CHECK(unique_names, "stage names unique");
    CHECK(ui_stage_ok, "ui stage mapping ordered");

    /* Полный проход этапов: 0 -> ... -> 100, active до finish. */
    app_load_progress_begin(&p, APP_LOAD_STEP_READ);
    CHECK(p.active == 1u && p.step == 0u && p.percent == 0u, "begin at read 0%");
    prev = p.percent;
    for (i = 0; i < (int)APP_LOAD_STEP_COUNT; i++) {
        CHECK(app_load_progress_advance(&p, (app_load_step)i) == 1, "advance ordered stage");
        CHECK(p.percent > prev, "progress increased");
        prev = p.percent;
        CHECK(p.step == (uint8_t)(i + 1), "step pointer advanced");
    }
    CHECK(p.percent == 100u && p.active == 1u, "100% reached with active frame");
    CHECK(app_load_progress_advance(&p, APP_LOAD_STEP_READY) == 0, "no advance past ready");
    app_load_progress_finish(&p);
    CHECK(p.active == 0u && p.percent == 100u && p.step == 0u, "finish keeps 100%");

    /* Пропуск этапов (без перезагрузки уровня): старт с PRESET. */
    app_load_progress_begin(&p, APP_LOAD_STEP_PRESET);
    CHECK(p.active == 1u && p.step == (uint8_t)APP_LOAD_STEP_PRESET, "begin at preset");
    CHECK(p.percent == app_load_step_percent(APP_LOAD_STEP_UPLOAD), "preset starts at prior pct");
    CHECK(app_load_progress_advance(&p, APP_LOAD_STEP_PRESET) == 1, "advance preset");
    CHECK(p.percent == app_load_step_percent(APP_LOAD_STEP_PRESET), "preset percent applied");
    CHECK(app_load_progress_advance(&p, APP_LOAD_STEP_READ) == 0, "out-of-order rejected");

    if (fails) {
        printf("test_app_loading: %d failure(s) of %d checks\n", fails, checks);
        return 1;
    }
    printf("test_app_loading: OK (%d checks)\n", checks);
    return 0;
}
