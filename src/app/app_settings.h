/* app_settings.h — settings_ui.json и HID-профиль для mt_app (T-076).
 *
 * Настройки UI сохраняются/загружаются через публичный контракт ui_layer
 * (ui_settings_export/ui_settings_apply); зеркало текущих значений ведётся по
 * событиям UI_EVT_* (LANG_CHANGED, STICK_MODE/INDICATORS, VALUE_CHANGED) без
 * доступа к приватным структурам ui_layer.
 */
#ifndef APP_SETTINGS_H
#define APP_SETTINGS_H

#include <stddef.h>
#include <stdint.h>

#include "mt_api/ui_layer.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    ui_settings s;
    char path[1024];
    char hid_out[1024];
    int disabled;       /* UI_CFG_NO_SAVE: не читать/писать диск */
    int loaded;         /* загружено из файла */
    int source;         /* 0 default, 1 loaded, 2 disabled */
    uint32_t saves;     /* успешных записей settings_ui.json */
    uint32_t hid_saves; /* успешных записей профиля HID */
} app_settings_state;

void app_settings_init(app_settings_state *ss, const char *path, const char *hid_out, int disabled);
/* Загрузка: 0 — файла нет/дефолты, 1 — загружено и применено, -1 — ошибка
 * (дефолты остаются). */
int app_settings_load(app_settings_state *ss, ui_ctx *ui, ui_state *st, char *err, size_t cap);
/* Сохранить зеркало в path (атомарно через .tmp). 0 ok, -1 error. */
int app_settings_save(app_settings_state *ss, ui_state *st, char *err, size_t cap);
/* Обновить зеркало по событию ui_layer. Возвращает 1, если состояние изменилось. */
int app_settings_on_event(app_settings_state *ss, const ui_event *ev);
/* Сохранить активный профиль hid_get_profile() в hid_out (JSON v1). 0 ok. */
int app_settings_save_hid_profile(app_settings_state *ss, char *err, size_t cap);

#ifdef __cplusplus
}
#endif

#endif /* APP_SETTINGS_H */
