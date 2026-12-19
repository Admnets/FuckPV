/* app_ui_assets.h — загрузка ассетов UI (assets/ui) для mt_app (T-076).
 *
 * Проверяет manifest.json, читает 9 страйков R8, ui_panels.rgba/ui_icons.rgba
 * (RGBA4444 little-endian r<<12|g<<8|b<<4|a), при наличии GL конвертирует в
 * RGBA8 (белый RGB + coverage/alpha для шрифтов) и загружает в render_retro.
 * ui_layer получает тему (panel_texture/icon_texture + 9 font_atlas_*), а
 * render_retro — таблицу метрик страйков через приватный rr__ui_font_register.
 */
#ifndef APP_UI_ASSETS_H
#define APP_UI_ASSETS_H

#include <stddef.h>
#include <stdint.h>

#include "mt_api/render_retro.h"
#include "mt_api/ui_layer.h"

#ifdef __cplusplus
extern "C" {
#endif

#define APP_UI_STRIKE_COUNT 9

typedef struct {
    int manifest_ok;
    int files_ok;
    int gl_uploaded;
    uint32_t vram_bytes;
    mt_id_t tex_strike[APP_UI_STRIKE_COUNT];
    mt_id_t tex_panels;
    mt_id_t tex_icons;
    ui_theme theme;
} app_ui_assets;

void app_ui_assets_init(app_ui_assets *a);
/* dir — каталог assets/ui. gl_ready=1 — загрузить текстуры в render_retro
 * (вызывать после rr_init); gl_ready=0 — только чтение/проверка ассетов.
 * Возвращает 0 при успехе, -1 при ошибке (err заполнен). */
int app_ui_assets_load(app_ui_assets *a, const char *dir, int gl_ready, char *err, size_t err_cap);
void app_ui_assets_apply_theme(app_ui_assets *a, ui_ctx *ctx);
void app_ui_assets_release(app_ui_assets *a);

#ifdef __cplusplus
}
#endif

#endif /* APP_UI_ASSETS_H */
