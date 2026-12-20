/* app_graphics.h — settings_graphics.json (T-114): версионируемый файл
 * графических настроек (7 пресетов + Custom), валидация/клампы, атомарная
 * запись, миграция подходящих полей из settings_ui.json, auto-detect GPU. */
#ifndef APP_GRAPHICS_H
#define APP_GRAPHICS_H

#include <stddef.h>
#include <stdint.h>

#include "ui_gfx.h"

#ifdef __cplusplus
extern "C" {
#endif

#define APP_GRAPHICS_FILE "settings_graphics.json"

/* Построить JSON (format_version 1, полный снимок настроек). 0 ok, -1 ошибка. */
int app_graphics_build_json(const ui_gfx_settings *s, char *buf, size_t cap, size_t *out_len);
/* Разобрать JSON: старт от пресета/дефолтов, неизвестные поля игнорируются,
 * отсутствующие получают значения пресета/дефолта, числа клампятся,
 * preset != custom с несовпадающими значениями → custom. 0 ok, -1 битый/
 * неподдерживаемая версия (out не изменяется). */
int app_graphics_parse_json(const char *json, ui_gfx_settings *out, char *err, size_t cap);
/* Атомарная запись (temp + rename). 0 ok, -1 ошибка. */
int app_graphics_save_file(const ui_gfx_settings *s, const char *path, char *err, size_t cap);
/* Загрузка: 1 — файл прочитан (или выполнена одноразовая миграция из
 * settings_ui.json), 0 — файла нет (в памяти дефолты Performance, *first_run=1),
 * -1 — файл битый/ошибка чтения (в памяти дефолты, файл НЕ перезаписывается).
 * *migrated=1 при миграции. При ошибке/предупреждении пишется warn. */
int app_graphics_load_file(ui_gfx_settings *out, const char *gfx_path, const char *ui_path,
                           int *migrated, int *first_run, char *warn, size_t cap);
/* Разбор legacy-полей из settings_ui.json (для миграции; чистая функция).
 * Возвращает 1, если найдены подходящие поля, 0 — нет. */
int app_graphics_parse_legacy(const char *ui_json, ui_gfx_settings *out);
/* Auto-detect класса GPU по GL_VENDOR/GL_RENDERER (не блокирует выбор). */
int app_graphics_detect_gpu_tier(const char *vendor, const char *renderer);
const char *app_graphics_gpu_tier_name(int tier);

#ifdef __cplusplus
}
#endif

#endif /* APP_GRAPHICS_H */
