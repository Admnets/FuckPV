/* platform_hid_internal.h — внутренние интерфейсы модуля platform_hid (T-073).
 *
 * Не публичный заголовок: используется только файлами src/platform/hid/ и
 * unit-тестами (виртуальный бэкенд). Публичный контракт — include/mt_api/platform_hid.h.
 */
#ifndef MT_PLATFORM_HID_INTERNAL_H
#define MT_PLATFORM_HID_INTERNAL_H

#include "mt_api/platform_hid.h"

#ifdef __cplusplus
extern "C" {
#endif

#define HID_INTERNAL_MAX_DEVICES 64
#define HID_INTERNAL_DEFAULT_LMIN 0
#define HID_INTERNAL_DEFAULT_LMAX 2047

/* Клавиши виртуального клавиатурного fallback (hid__be_keyboard_state). */
enum {
    HID_KB_ROLL_L = 0,
    HID_KB_ROLL_R = 1,
    HID_KB_PITCH_FWD = 2,
    HID_KB_PITCH_BACK = 3,
    HID_KB_YAW_L = 4,
    HID_KB_YAW_R = 5,
    HID_KB_THR_UP = 6,
    HID_KB_THR_DOWN = 7,
    HID_KB_SW1 = 8,
    HID_KB_SW2 = 9,
    HID_KB_SW3 = 10,
    HID_KB_KEY_COUNT = 11
};

/* ------------------------------------------------------------------------- */
/* Бэкенд (реализация: platform_hid_backend_{desktop,virtual,web}.c)          */
/* ------------------------------------------------------------------------- */

/* 0 = успех, <0 = ошибка. */
int hid__be_init(void);
void hid__be_shutdown(void);

/* Заполняет до cap устройств; возвращает число записанных (0..cap) или <0. */
int hid__be_enumerate(hid_device_info *out, int cap);

/* Открывает выбранное устройство/источник. info может быть NULL для keyboard/replay.
 * effective_backend — уже разрешённый бэкенд (не AUTO). 0 = успех. */
int hid__be_open(const hid_device_config *cfg, const hid_device_info *info,
                 hid_backend effective_backend);

/* Report descriptor открытого HIDAPI-устройства; длина или <0. */
int hid__be_get_report_descriptor(uint8_t *buf, int cap);

/* Запуск потока опроса/источника. Для keyboard/replay — no-op (источник ведёт ядро). */
int hid__be_start(const hid_report_layout *layout, uint8_t report_id, uint8_t report_len,
                  uint32_t poll_hz);
void hid__be_stop(void);
void hid__be_close(void);

int hid__be_supported(hid_backend b);
int hid__be_request_device(void);
uint64_t hid__be_now_us(void);

/* Состояние клавиш для клавиатурного fallback (1 = доступно, 0 = нет). */
int hid__be_keyboard_state(uint8_t keys[HID_KB_KEY_COUNT]);

/* ------------------------------------------------------------------------- */
/* Ядро — экспорт для бэкенда                                                 */
/* ------------------------------------------------------------------------- */

/* Push сырого сэмпла в SPSC (заполняет seq/device_ts_us/tick_hint, если 0).
 * Возвращает 0 или <0 если очередь полна. Потокобезопасно (SPSC producer). */
int hid__backend_push(hid_raw_sample *raw);

/* События HID_EVT_* (OR), флаги подключения. */
void hid__backend_event(uint32_t flags);
void hid__backend_set_connected(int connected, hid_backend backend);

/* Парсер HID report descriptor (short items) и извлечение сэмпла из payload.
 * payload — байты отчёта без байта Report ID. 0 = успех. */
int hid__parse_report_descriptor(const uint8_t *desc, size_t len, hid_report_layout *out);
void hid__extract_report_sample(const hid_report_layout *layout, const uint8_t *payload,
                                size_t payload_len, hid_raw_sample *out);

/* Профиль/раскладка по умолчанию (EdgeTX Classic, 19 Б). */
void hid__default_profile(hid_profile *p);
void hid__default_layout(hid_report_layout *l);

/* Валидация диапазонов профиля: 0 = валиден, <0 = ошибка. */
int hid__validate_profile(const hid_profile *p);

/* Внутренний тестовый хук виртуального бэкенда (только virtual/web сборки):
 * задаёт битовую маску клавиш (keys[HID_KB_KEY_COUNT]). Возвращает 0 если поддержано. */
int hid__virtual_set_keys(const uint8_t keys[HID_KB_KEY_COUNT]);

#ifdef __cplusplus
}
#endif

#endif /* MT_PLATFORM_HID_INTERNAL_H */
