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
#include "ui_gfx.h"

#ifdef __cplusplus
extern "C" {
#endif

#define APP_DEFAULT_CALIBRATION_FILE "settings_calibration.json"
#define APP_LEGACY_CALIBRATION_FILE "calibration_settings.json"
#define APP_CAL_KEY_MAX 192
#define APP_CAL_DEVICE_LABEL_MAX 128

typedef struct {
    ui_settings s;
    ui_gfx_settings gfx; /* T-114: графика/пресеты/окно/OSD/HUD/камера
                          * (settings_graphics.json, рядом с settings_ui.json) */
    ui_vtx_settings vtx; /* T-098: мощность VTX (settings_ui.json) */
    uint8_t a11y_flicker_reduce;
    uint8_t a11y_flashes;
    char path[1024];
    char graphics_path[1024];
    char hid_out[1024];
    char calibration_path[1024];
    char graphics_warn[256]; /* предупреждение загрузки settings_graphics.json */
    int disabled;            /* UI_CFG_NO_SAVE: не читать/писать диск */
    int loaded;              /* загружено из файла */
    int source;              /* 0 default, 1 loaded, 2 disabled */
    int graphics_loaded;
    int graphics_migrated;
    int graphics_corrupt; /* битый файл: дефолты в памяти, файл не перезаписан */
    int graphics_first_run;
    int calibration_loaded;
    int calibration_migrated;
    /* T-144: калибровка по устройствам (settings_calibration.json v2). */
    char calibration_key[APP_CAL_KEY_MAX];
    char calibration_kind[16];
    char calibration_device[APP_CAL_DEVICE_LABEL_MAX];
    int calibration_shared;
    int calibration_found;
    int calibration_complete;
    int calibration_key_valid;
    hid_profile cal_base_profile; /* профиль до применения калибровки */
    int cal_base_valid;
    uint32_t saves;             /* успешных записей settings_ui.json */
    uint32_t graphics_saves;    /* успешных записей settings_graphics.json */
    uint32_t hid_saves;         /* успешных записей профиля HID */
    uint32_t calibration_saves; /* успешных записей settings_calibration.json */
} app_settings_state;

void app_settings_init(app_settings_state *ss, const char *path, const char *hid_out, int disabled);
/* T-099: отдельный файл калибровки settings_calibration.json. */
void app_settings_set_calibration_path(app_settings_state *ss, const char *path);
/* Загрузка/применение калибровки активного устройства к профилю HID:
 * 1 — запись найдена и применена, 0 — записи нет/файла нет (профиль сброшен к
 * базовому), -1 — ошибка (профиль не изменён). Поддерживает v1→v2 миграцию
 * одиночной калибровки и старого имени файла. */
int app_settings_load_calibration(app_settings_state *ss, char *err, size_t cap);
/* Сохранение калибровки активного устройства в settings_calibration.json v2
 * (слияние с другими устройствами, атомарно через .tmp). */
int app_settings_save_calibration(app_settings_state *ss, char *err, size_t cap);
/* T-144: обновить ключ активного устройства в состоянии настроек (без чтения
 * файла) — для UI/логов и disabled-режима. */
void app_settings_calibration_update_key(app_settings_state *ss);
/* T-144: полная/валидная калибровка 4 основных каналов (roll/pitch/yaw/thr). */
int app_settings_calibration_profile_complete(const hid_profile *p);
/* T-144: предупреждение о ненулевом центре/триме (через fc_parity_center_nonzero). */
int app_settings_calibration_center_nonzero(const hid_profile *p);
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
