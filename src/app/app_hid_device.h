/* app_hid_device.h — выбор HID-устройства (hot-plug, T-101) для mt_app.
 *
 * Хранит предпочитаемое устройство (path из hid_enumerate) или явный выбор
 * клавиатуры в отдельном файле settings_hid.json рядом с settings_ui.json.
 * Не публичный контракт include/mt_api; состояние — app-уровня.
 */
#ifndef APP_HID_DEVICE_H
#define APP_HID_DEVICE_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    char path[1024];         /* путь settings_hid.json */
    char selected_path[256]; /* сохранённый path устройства */
    int prefer_keyboard;     /* 1 = пользователь явно выбрал клавиатуру */
    int disabled;            /* --no-save / headless без --settings */
    int loaded;              /* файл найден и прочитан */
    uint32_t saves;          /* успешных записей */
} app_hid_device_state;

/* sidecar-путь рядом с settings_ui.json (в том же каталоге): settings_hid.json. */
void app_hid_device_init(app_hid_device_state *st, const char *settings_ui_path, int disabled);
/* 1 — загружено, 0 — файла нет/ошибка/disabled (остаются дефолты). */
int app_hid_device_load(app_hid_device_state *st);
/* 0 — ok (включая disabled), -1 — ошибка записи. */
int app_hid_device_save(app_hid_device_state *st);
void app_hid_device_set(app_hid_device_state *st, const char *path, int prefer_keyboard);

#ifdef __cplusplus
}
#endif

#endif /* APP_HID_DEVICE_H */
