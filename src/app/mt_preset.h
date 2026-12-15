/* mt_preset.h — детерминированный загрузчик JSON-пресетов дрона (presets/drone_*.json)
 * в cp_desc для приложения (mt_sim, тесты). Только C17, без внешних зависимостей.
 *
 * Формат: JSON-пресет v2 (format_version=2, kind="pt_drone"), схема — presets/drone_*.json,
 * research/03_powertrain_battery/report.md §6.1. Парсер строгий: неизвестные и
 * отсутствующие обязательные поля — ошибка с позицией; дубликаты ключей, NaN/Inf,
 * ведущие нули, управляющие символы в строках и хвостовой мусор отвергаются.
 * В конце вызывается cp_validate. master_seed: из поля JSON или 1 по умолчанию.
 *
 * // thread: init/load (не тик симуляции)  // owns: out, err  // deterministic: yes
 */
#ifndef MT_PRESET_H
#define MT_PRESET_H

#include <stddef.h>
#include <stdint.h>

#include "mt_api/core_physics.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Максимальный размер файла пресета (защита от переполнения/огромных входов). */
#define MT_PRESET_MAX_FILE_BYTES (4u * 1024u * 1024u)

/* Разобрать JSON-пресет из буфера (len байт, не обязан быть NUL-терминирован).
 * Возвращает MT_OK и заполненный cp_desc (struct_size, abi_version, body, powertrain,
 * master_seed) после успешной cp_validate; иначе MT_ERR_INVALID (синтаксис/схема/IO)
 * или MT_ERR_CONFIG (валидация cp_validate) и текст ошибки с позицией в err. */
mt_status mt_preset_load_text(const char* json, size_t len, cp_desc* out,
                              char* err, size_t err_cap);

/* Прочитать файл JSON-пресета и разобрать (stdio/malloc допустимы: код приложения,
 * не горячий путь). Ошибки — как у mt_preset_load_text. */
mt_status mt_preset_load_file(const char* path, cp_desc* out,
                              char* err, size_t err_cap);

#ifdef __cplusplus
}
#endif

#endif /* MT_PRESET_H */
