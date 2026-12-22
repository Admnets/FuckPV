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

/* ------------------------------------------------------------------------- */
/* T-101: горячее подключение HID и выбор устройства (внутреннее API)         */
/* ------------------------------------------------------------------------- */

/* События hot-plug (возвращает hid__hotplug_poll / hid_hotplug_status.last_events). */
#define HID_HOTPLUG_EVT_ATTACHED 0x01u
#define HID_HOTPLUG_EVT_DETACHED 0x02u
#define HID_HOTPLUG_EVT_SWITCHED 0x04u
#define HID_HOTPLUG_EVT_KEYBOARD_FALLBACK 0x08u /* активным стал клавиатурный backend */
#define HID_HOTPLUG_EVT_KEYBOARD_LEFT 0x10u     /* ушли с клавиатуры на HID-устройство */
#define HID_HOTPLUG_EVT_OPEN_FAILED 0x20u       /* не удалось открыть выбранное устройство */

typedef struct {
    uint32_t struct_size;
    uint32_t generation;       /* поколение снимка списка устройств */
    int device_count;          /* число HID-устройств в кэше */
    int selected_index;        /* выбранное устройство 0..count-1; -1 = клавиатура/нет */
    int active_index;          /* активное устройство 0..count-1; -1 = клавиатура/нет */
    uint8_t active_backend;    /* hid_backend активного источника */
    uint8_t keyboard_fallback; /* 1 = активен клавиатурный backend */
    uint8_t manual_keyboard;   /* 1 = клавиатура выбрана пользователем */
    uint8_t connected;         /* 1 = открытое устройство и сэмплы не в failsafe */
    uint8_t device_open;       /* 1 = hid_open() выполнен (любой источник) */
    uint8_t _pad[3];
    char selected_path[256];
    char active_path[256];
    uint32_t last_events; /* последние события poll */
} hid_hotplug_status;

/* Бэкенд: дешёвое поколение списка устройств (без enumerate в вызывающем потоке)
 * и копия кэшированного бэкендом снимка списка (0..cap; <0 если снимка нет). */
uint32_t hid__be_hotplug_generation(void);
int hid__be_hotplug_devices(hid_device_info *out, int cap);

/* Виртуальный бэкенд (T-101, тесты): управление списком устройств.
 * В virtual-сборке реально меняет список и поколение; в остальных сборках
 * функции могут отсутствовать (тесты используют hid__hotplug_debug_set_devices). */
void hid__virtual_devices_reset(void);
int hid__virtual_device_add(uint16_t vid, uint16_t pid, const char *product, const char *path);
int hid__virtual_device_remove(const char *path);
int hid__virtual_device_count(void);

/* Ядро (вызывает mt_app; thread: main):
 * - hid__hotplug_enable(): сохраняет конфиг для автопереоткрытия (backend AUTO,
 *   flags HID_OPEN_*), включает hot-plug-менеджер;
 * - hid__hotplug_set_preference(): предпочитаемое устройство (path) или клавиатура;
 * - hid__hotplug_poll(): дёшево (без enumerate) проверяет поколение бэкенда,
 *   обновляет кэш устройств, обрабатывает attach/detach/переключение/fallback,
 *   возвращает HID_HOTPLUG_EVT_* с прошлого вызова; 0 аллокаций;
 * - hid__hotplug_select()/..._path(): выбрать устройство (index или -1 = keyboard);
 * - hid__hotplug_status_get()/device_count()/device_get(): снимок состояния. */
void hid__hotplug_enable(const hid_device_config *cfg);
void hid__hotplug_set_preference(const char *path, int prefer_keyboard);
uint32_t hid__hotplug_poll(void);
void hid__hotplug_status_get(hid_hotplug_status *out);
int hid__hotplug_device_count(void);
int hid__hotplug_device_get(int index, hid_device_info *out);
int hid__hotplug_select(int index);
int hid__hotplug_select_path(const char *path);

/* Тестовый хук (unit/e2e, --scenario hotplug): подменяет кэш списка устройств
 * детерминированным набором (backend записей HID_BACKEND_REPLAY). После вызова
 * hid__hotplug_poll() видит изменение поколения. 0 = успех. */
int hid__hotplug_debug_set_devices(const hid_device_info *devs, int count);
/* T-145: тестовый хук — эмулировать физический пульт для debug-устройств
 * (backend REPLAY с не-virtual:// path): такие устройства требуют калибровку
 * по T-144 (клавиатура и virtual:// остаются исключениями). */
void hid__hotplug_debug_set_calibration_required(int required);
/* Диагностика для тестов «нет enumerate на каждом кадре»: число обновлений
 * кэша устройств в hid__hotplug_poll(). */
uint32_t hid__hotplug_refresh_count(void);

/* ------------------------------------------------------------------------- */
/* T-144: стабильный идентификатор HID-устройства для калибровок             */
/* ------------------------------------------------------------------------- */

#define HID_DEVICE_KEY_MAX 192
#define HID_DEVICE_KEY_SERIAL 1u     /* уникальный непустой serial */
#define HID_DEVICE_KEY_DESCRIPTOR 2u /* VID:PID + usage + hash report descriptor */
#define HID_DEVICE_KEY_PATH 3u       /* VID:PID + usage + hash device path */
#define HID_DEVICE_KEY_TEST 4u       /* синтетический/тестовый источник */

typedef struct {
    uint32_t struct_size;
    char key[HID_DEVICE_KEY_MAX]; /* стабильный ASCII-ключ для JSON */
    uint8_t kind;                 /* HID_DEVICE_KEY_* */
    uint8_t shared;               /* 1: fallback; одинаковые пульты без serial
                                   *    делят запись (предупреждение в UI) */
    uint8_t serial_unique;        /* 1: ключ построен по уникальному serial */
    uint8_t calibration_required; /* 1: физический HID-пульт (не клавиатура/
                                   *    виртуальный/веб-HID/тест/симуляция) */
    char serial[64];
    uint16_t vendor_id, product_id;
    uint16_t usage_page, usage;
    uint64_t descriptor_hash; /* FNV-1a 64 report descriptor; 0 = недоступен */
    char path[256];
} hid_device_key_info;

/* Чистый расчёт ключа по описанию устройства (и, при наличии, хэшу report
 * descriptor). all/count — список для проверки уникальности serial (NULL/0 —
 * активное устройство единственное). 0 = успех. */
int hid__device_key_compute(const hid_device_info *dev, const hid_device_info *all, int count,
                            uint64_t descriptor_hash, hid_device_key_info *out);
/* Ключ активного открытого устройства: 0 ok; <0 если устройства нет или это
 * клавиатурный backend (приложение использует hid__device_test_key()). */
int hid__device_key_active(hid_device_key_info *out);
/* Ключ синтетического/тестового источника (key="test:default"). 0 = успех. */
int hid__device_test_key(hid_device_key_info *out);
/* Ключ устройства из кэша hot-plug (для T-145; descriptor hash — из кэша
 * путей, если устройство уже открывалось, иначе fallback по path). 0 = успех. */
int hid__hotplug_device_key(int index, hid_device_key_info *out);
/* Описание активного устройства: 1 — открыто (out заполнен), 0 — нет. */
int hid__device_active_info(hid_device_info *out);
/* 1 — активный физический пульт требует калибровки (HIDAPI/SDL joystick, не
 * virtual://); 0 — клавиатура/виртуальный/веб-HID/тест/симуляция/нет ввода. */
int hid__device_calibration_required(void);
const char *hid__device_key_kind_name(uint8_t kind);

#ifdef __cplusplus
}
#endif

#endif /* MT_PLATFORM_HID_INTERNAL_H */
