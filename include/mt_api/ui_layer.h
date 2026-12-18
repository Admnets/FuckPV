/* mt_api/ui_layer.h — слой пользовательского интерфейса финального тренажёра.
 *
 * Module owner: Agent 06B (modular UI architect).  Consumers: mt_app (композиция, цикл),
 * tests/ui_* (headless golden-тесты).  Depends on: mt_types, core_physics (снапшоты),
 * fc_sitl (буфер OSD), platform_hid (сэмплы HID), render_retro (только rr_draw_list_*).
 *
 * Назначение: экраны (меню, уровни, гараж, настройки, рекорды, пауза, пост-полётная
 * статистика), навигация стиками/клавиатурой/указателем, локализация RU/EN.  ui_layer
 * НЕ вызывает физику и НЕ пишет в снапшоты: только читает cp_state и fc_osd_frame.
 *
 * Ключевые инварианты (CONSTRAINTS.md + решения Agent 06B):
 *   I1  C17, POD-типы, C ABI.  Нет глобального мутабельного состояния: всё в ui_ctx.
 *       Функции baseline-фасада (ui_init/ui_input/ui_render) работают с единственным
 *       модульным экземпляром, созданным ui_init(); для тестов и инструментов есть
 *       контекстные аналоги ui_create/ui_update/ui_build/ui_emit.
 *   I2  Отрисовка — только через rr_draw_list_push()/rr_draw_list_text() в проход
 *       RR_PASS_UI (после грейда, без аналоговой постобработки).  ui_layer не вызывает
 *       GL.  Жёсткий предел списка — RR_MAX_DRAW_CMDS (4096); собственный предел
 *       UI_MAX_CMDS (2048) оставляет запас проходам мира и debug.
 *   I3  Ноль аллокаций в ui_update()/ui_input()/ui_build()/ui_emit()/ui_render().
 *       Память — только mt_alloc при ui_create()/ui_load_strings(); арены фиксированы.
 *   I4  Детерминизм: никаких wall clock, rand(), sinf/cosf/libm.  Время — mt_tick_t.
 *       Одинаковый ui_state и ui_frame_in дают одинаковый ui_build_hash() на всех
 *       платформах (float-математика UI — только +,-,*,/ и сравнения; форматирование
 *       чисел — целочисленное, см. report_ui.md §8).
 *   I5  OSD-буфер fc_osd_frame (30x16, read-only) UI только показывает; при активном
 *       CMS-меню Betaflight (cms_active != 0) стики принадлежат FC и UI их НЕ
 *       перехватывает (обрабатываются только клавиатура/указатель/модальные окна).
 *   I6  ui_state — публичный POD-снимок состояния (совместим с INTERFACES_BASELINE §9:
 *       первые пять полей сохраняют имена, типы и порядок).  ui_ctx — приватный,
 *       непрозрачный; владелец — создатель (ui_create / ui_init).
 *   I7  Все функции — main thread, кроме ui_garage_eval()/ui_garage_to_cp_desc()/
 *       ui_tr_static() (чистые, read-only, потокобезопасны).
 *   I8  Никаких колбэков из ui_layer в core_physics/fc_sitl.  Запросы к mt_app
 *       передаются битовой маской pending_request в ui_state.
 */
#ifndef MT_API_UI_LAYER_H
#define MT_API_UI_LAYER_H

#include <stdint.h>
#include <stddef.h>

#include "mt_api/mt_types.h"
#include "mt_api/core_physics.h"
#include "mt_api/fc_sitl.h"
#include "mt_api/platform_hid.h"

#ifdef __cplusplus
extern "C" {
#endif

/* v2 (ADR-038): append-only события/запросы калибровки/тултипов, поля ui_state/ui_settings
 * (stick_mode, show_stick_indicators) и 9 страйков шрифта в ui_theme. */
#define UI_LAYER_API_VERSION 2u

/* Непрозрачные типы: контекст UI и список команд render_retro.  Forward declarations
 * позволяют заголовку не тянуть render_retro.h и не знать про GL. */
struct ui_ctx;
struct rr_draw_list;

/* ------------------------------------------------------------------ limits */

#define UI_DESIGN_W             1280   /* виртуальный холст UI, px (масштаб от высоты) */
#define UI_DESIGN_H             720
#define UI_MAX_CMDS             2048u  /* собственный предел команд на кадр (<= 4096 rr) */
#define UI_MAX_TEXT_BYTES       8192u  /* арена текста кадра, UTF-8 */
#define UI_MAX_ROWS             24u    /* максимум строк списка на экран */
#define UI_MAX_TABS             6u
#define UI_MAX_PRESETS          64u    /* читается через ui_config, не копируется */
#define UI_MAX_LEVELS           128u
#define UI_MAX_EVENTS           32u    /* внутреннее кольцо событий */
#define UI_MAX_LAPS             64u
#define UI_ERROR_CAP            160u
#define UI_PART_ID_CAP          32u
#define UI_PART_NAME_CAP        48u

/* Тайминги ввода в миллисекундах; внутри переводятся в тики MT_TICK_HZ. */
#define UI_STICK_DEADZONE_DEFAULT  0.15f
#define UI_STICK_DEADZONE_MIN      0.05f
#define UI_STICK_DEADZONE_MAX      0.40f
#define UI_STICK_REPEAT_DELAY_MS   400u  /* пауза до автоповтора стика/клавиши */
#define UI_STICK_REPEAT_RATE_MS    90u   /* шаг автоповтора */
#define UI_SWITCH_DEBOUNCE_MS      30u   /* антидребезг свитчей/кнопок */
#define UI_TOAST_TICKS             (3u * MT_TICK_HZ)
#define UI_CARET_BLINK_TICKS       (500u * MT_TICK_HZ / 1000u)
#define UI_BANNER_FADE_TICKS       (250u * MT_TICK_HZ / 1000u)

static inline mt_tick_t ui_ms_to_ticks(uint32_t ms)
{
    return ((mt_tick_t)ms * (mt_tick_t)MT_TICK_HZ) / 1000u;
}

/* ------------------------------------------------------------------ errors */

typedef enum {
    UI_OK               =  0,
    UI_ERR_INVALID      = -1,  /* NULL-указатель/неверный struct_size/неизвестный enum */
    UI_ERR_NOMEM        = -2,  /* mt_alloc вернул NULL */
    UI_ERR_STATE        = -3,  /* вызов недопустим в текущем состоянии (например, emit вне прохода) */
    UI_ERR_OVERFLOW     = -4,  /* переполнены UI_MAX_CMDS / UI_MAX_TEXT_BYTES / кольцо событий */
    UI_ERR_ASSET        = -5,  /* отсутствует шрифт/панель/иконка (ui_theme*) */
    UI_ERR_CONFIG       = -6,  /* ошибка ui_config/каталога/пресета */
    UI_ERR_BUSY         = -7   /* список RR_PASS_UI уже открыт другим владельцем */
} ui_result;

const char* ui_error_string(ui_result r);          /* статическая строка EN, никогда NULL */
const char* ui_last_error(const struct ui_ctx* ctx); /* буфер контекста, валиден до след. вызова */

/* ------------------------------------------------------------------ screens */

/* Базовые значения 0..5 — INTERFACES_BASELINE §9; 6..8 — расширение (без изменения
 * существующих значений).  Порядок в enum — он же порядок в ui_screen_info_get(). */
typedef enum {
    UI_SCREEN_MAIN     = 0,  /* главное меню */
    UI_SCREEN_LEVELS   = 1,  /* выбор уровня */
    UI_SCREEN_GARAGE   = 2,  /* гараж: сборка дрона, вкладки и метрики */
    UI_SCREEN_FLIGHT   = 3,  /* полёт: HUD + OSD поверх сцены, стики — физике */
    UI_SCREEN_PAUSE    = 4,  /* пауза: подменю поверх замороженного кадра */
    UI_SCREEN_OSD_MENU = 5,  /* просмотр OSD/CMS-подсказки (буфер FC read-only) */
    UI_SCREEN_RESULTS  = 6,  /* пост-полётная статистика */
    UI_SCREEN_RECORDS  = 7,  /* таблица рекордов по уровням */
    UI_SCREEN_SETTINGS = 8,  /* настройки (язык, единицы, HUD, ввод) */
    /* --- append-only v2 (ADR-038) --- */
    UI_SCREEN_CALIBRATION = 9,  /* мастер калибровки пульта (6 шагов) */
    UI_SCREEN_BINDINGS    = 10, /* привязки функций/тумблеров и автоопределение */
    UI_SCREEN_COUNT       = 11
} ui_screen;

typedef struct {
    ui_screen screen;
    const char* id;              /* латинский идентификатор для логов и event-трейсов */
    uint8_t  default_focus;      /* индекс строки фокуса по умолчанию */
    uint8_t  draws_world;        /* 1 = под экраном рисуется сцена (FLIGHT/PAUSE) */
    uint8_t  owns_sticks;        /* 1 = стики обрабатывает UI (иначе физика/FC) */
    uint8_t  accepts_modal;      /* 1 = поверх экрана разрешено модальное окно */
} ui_screen_info;

const ui_screen_info* ui_screen_info_get(ui_screen s);
const char* ui_screen_id(ui_screen s);

/* Модальные окна (перекрывают текущий экран, фокус только внутри окна). */
typedef enum {
    UI_MODAL_NONE = 0,
    UI_MODAL_CONFIRM_RESTART = 1,   /* "Перезапустить полёт?" (Pause -> Restart) */
    UI_MODAL_CONFIRM_EXIT_FLIGHT = 2, /* "Выйти из полёта в меню?" */
    UI_MODAL_CONFIRM_DELETE_PRESET = 3,
    UI_MODAL_CONFIRM_QUIT_APP = 4,
    UI_MODAL_ERROR_BANNER = 5       /* некритичная ошибка (отсутствует уровень/пресет) */
} ui_modal;

/* ------------------------------------------------------------------ state */

/* Флаги ui_state.flags */
#define UI_STATE_FLAG_MODAL_OPEN      (1u << 0)
#define UI_STATE_FLAG_CMS_ACTIVE      (1u << 1)  /* дублирует cms_active для быстрых проверок */
#define UI_STATE_FLAG_DIRTY           (1u << 2)  /* настройки/пресет изменены, не сохранены */
#define UI_STATE_FLAG_SHOW_HINTS      (1u << 3)
#define UI_STATE_FLAG_OSD_HIDDEN      (1u << 4)  /* игрок скрыл OSD в полёте */
#define UI_STATE_FLAG_IN_FLIGHT       (1u << 5)  /* таймер полёта идёт */
#define UI_STATE_FLAG_NEW_RECORD      (1u << 6)  /* на RESULTS подсветить рекорд */
#define UI_STATE_FLAG_CAN_FLY         (1u << 7)  /* гараж: сборка без ошибок */
#define UI_STATE_FLAG_PAD_CONNECTED   (1u << 8)  /* подключён реальный HID-пульт */
#define UI_STATE_FLAG_OSD_DISPLAYPORT (1u << 9)  /* OSD пришёл в режиме MSP DP */

/* Запросы к mt_app (читает и сбрасывает после исполнения; UI не вызывает core сам). */
#define UI_REQ_NONE            0u
#define UI_REQ_LOAD_LEVEL      (1u << 0)   /* загрузить levels/<level_id>/level.json */
#define UI_REQ_START_FLIGHT    (1u << 1)   /* создать cp_world+fc_ctx и войти в FLIGHT */
#define UI_REQ_RESUME_FLIGHT   (1u << 2)
#define UI_REQ_RESTART_FLIGHT  (1u << 3)   /* cp_reset + fc_reset + seed */
#define UI_REQ_EXIT_FLIGHT     (1u << 4)   /* STOP -> MAIN; нужен RESULT-снапшот */
#define UI_REQ_QUIT_APP        (1u << 5)
#define UI_REQ_SAVE_SETTINGS   (1u << 6)
#define UI_REQ_SAVE_RECORDS    (1u << 7)
#define UI_REQ_APPLY_PRESET    (1u << 8)   /* собрать cp_desc из выбранного пресета */
#define UI_REQ_SAVE_PRESET     (1u << 9)
#define UI_REQ_DELETE_PRESET   (1u << 10)
#define UI_REQ_OPEN_REPLAY     (1u << 11)  /* RESULTS -> просмотр реплея (если пилот выбрал) */
#define UI_REQ_SAVE_RESULT     (1u << 12)  /* записать рекорд в таблицу */
#define UI_REQ_TOGGLE_PAUSE    (1u << 13)  /* поставить/снять паузу симуляции */
#define UI_REQ_QUICK_RESTART   (1u << 14)  /* горячая клавиша R в полёте */
#define UI_REQ_SFX_UI          (1u << 15)  /* проиграть ui_move/ui_accept/ui_back */
/* --- append-only v2 (ADR-038) --- */
#define UI_REQ_CALIBRATION_BEGIN (1u << 16) /* начать мастер калибровки HID */
#define UI_REQ_CALIBRATION_SAVE  (1u << 17) /* сохранить калибровку (input_profile_*.json) */
#define UI_REQ_CALIBRATION_CANCEL (1u << 18) /* отменить мастер без сохранения */
#define UI_REQ_SAVE_HID_PROFILE  (1u << 19) /* записать профиль/привязки на диск */

typedef struct {
    ui_screen screen;               /* baseline §9 — первые пять полей идут подряд */
    uint32_t  level_id;             /* baseline §9: выбранный уровень */
    uint32_t  drone_preset_id;      /* baseline §9: выбранный пресет дрона */
    float     osd_alpha;            /* baseline §9: 0..1, прозрачность OSD-слоя */
    uint32_t  flags;                /* baseline §9: UI_STATE_FLAG_* */

    /* --- расширение v1 (порядок и размер фиксированы) --- */
    ui_screen prev_screen;          /* экран-родитель для возврата */
    uint16_t  focus;                /* индекс сфокусированной строки/виджета */
    uint16_t  focus_count;          /* число строк на текущем экране (0..UI_MAX_ROWS) */
    uint16_t  scroll;               /* первая видимая строка списка */
    uint16_t  visible_rows;         /* сколько строк помещается (2..UI_MAX_ROWS) */
    uint8_t   tab;                  /* активная вкладка гаража/настроек */
    uint8_t   tab_count;
    uint8_t   modal;                /* ui_modal */
    uint8_t   modal_return;         /* ui_screen, куда вернуться после модалки */
    uint8_t   dialog_choice;        /* 0 = отмена, 1 = подтвердить */
    uint8_t   lang;                 /* ui_lang */
    uint8_t   cms_active;           /* 1 = CMS Betaflight владеет стиками */
    uint8_t   pause_reason;         /* 0 = пользователь, 1 = потеря фокуса окна, 2 = авто-пауза */
    uint8_t   dirty;                /* 1 = есть несохранённые изменения */
    uint8_t   reserved0;
    uint16_t  cms_hint_alpha;       /* 0..255, плавное появление баннера CMS (по тику) */
    uint32_t  pending_request;      /* битовая маска UI_REQ_* */
    uint32_t  level_cursor;         /* уровень под курсором в LEVELS (до Confirm) */
    uint32_t  preset_cursor;        /* пресет под курсором в GARAGE */
    uint32_t  state_rev;            /* монотонный счётчик изменений ui_state (для кэша текста) */
    mt_tick_t screen_enter_tick;    /* тик входа на экран (анимации входа) */
    mt_tick_t last_input_tick;      /* тик последнего значимого ввода */

    /* --- append-only v2 (ADR-038) --- */
    uint32_t hover_id;              /* id строки/виджета под указателем/фокусом, 0 = нет */
    uint32_t tip_id;                /* id текста подсказки, 0 = нет */
    uint8_t  tip_visible;           /* 0/1 */
    uint8_t  tip_reason;            /* 0=hover, 1=focus, 2=forced */
    uint8_t  stick_mode;            /* 0=Mode2, 1=Mode1, 2=Mode3, 3=Mode4 */
    uint8_t  show_stick_indicators; /* 0/1 (по умолчанию 1) */
    uint8_t  modal_text_lines;      /* строк текста в модалке (контроль лимита/переноса) */
    uint8_t  reserved2;
    uint16_t reserved3;
    uint32_t reserved4;
} ui_state;

/* Совместимость с baseline §9: первые поля обязаны идти в этом порядке. */
typedef char ui_state_baseline_layout_check[
    (offsetof(ui_state, screen) == 0 &&
     offsetof(ui_state, level_id) == offsetof(ui_state, drone_preset_id) - sizeof(uint32_t) &&
     offsetof(ui_state, osd_alpha) == offsetof(ui_state, drone_preset_id) + sizeof(uint32_t) &&
     offsetof(ui_state, flags) == offsetof(ui_state, osd_alpha) + sizeof(float)) ? 1 : -1];

/* ------------------------------------------------------------------ input */

typedef enum {
    UI_LANG_RU = 0,
    UI_LANG_EN = 1,
    UI_LANG_COUNT = 2
} ui_lang;

typedef enum {
    UI_KEY_NONE = 0,
    UI_KEY_UP,          /* W / Arrow Up / D-pad */
    UI_KEY_DOWN,        /* S / Arrow Down */
    UI_KEY_LEFT,        /* A / Arrow Left */
    UI_KEY_RIGHT,       /* D / Arrow Right */
    UI_KEY_CONFIRM,     /* Enter / Space / A (gamepad) */
    UI_KEY_BACK,        /* Esc / Backspace / B */
    UI_KEY_PAUSE,       /* P / Esc in flight */
    UI_KEY_RESTART,     /* R (в полёте — быстрый рестарт с подтверждением при гонке) */
    UI_KEY_TAB_PREV,    /* Q / Shift+Tab */
    UI_KEY_TAB_NEXT,    /* E / Tab */
    UI_KEY_DELETE,      /* Delete (пресеты в гараже) */
    UI_KEY_PAGE_UP,     /* PageUp */
    UI_KEY_PAGE_DOWN,   /* PageDown */
    UI_KEY_LANG,        /* L (переключить RU/EN на любом экране меню) */
    UI_KEY_OSD_TOGGLE,  /* O (в полёте скрыть/показать OSD) */
    UI_KEY_DEBUG,       /* F3: оверлей rr_stats */
    UI_KEY_COUNT
} ui_key;

typedef enum {
    UI_SRC_SYSTEM = 0,  /* клавиатура/мышь от платформы */
    UI_SRC_STICK  = 1,  /* сгенерировано из стиков HID */
    UI_SRC_POINTER = 2, /* мышь */
    UI_SRC_API    = 3   /* тестовый/скриптовый вызов */
} ui_input_source;

typedef struct {
    uint32_t struct_size;     /* = sizeof(ui_key_event) */
    ui_key   key;
    uint8_t  pressed;         /* 1 = нажатие, 0 = отпускание */
    uint8_t  repeat;          /* 1 = автоповтор ОС (UI сам фильтрует, если не нужен) */
    uint8_t  source;          /* ui_input_source */
    uint8_t  reserved;
    mt_tick_t tick;           /* тик выборки события (не wall clock) */
} ui_key_event;

typedef struct {
    int32_t  x_px, y_px;      /* в координатах виртуального холста 1280x720 */
    uint8_t  buttons;         /* бит0 = ЛКМ, бит1 = ПКМ, бит2 = СКМ */
    int8_t   wheel;           /* -1/0/+1 за событие */
    uint8_t  connected;       /* 1 = указатель активен */
    uint8_t  reserved;
    mt_tick_t tick;
} ui_pointer;

/* Состояние стиков/свитчей, вычисленное ui_layer из последних сэмплов HID.
 * Хранится в ui_ctx; публично только для отладки/тестов. */
typedef struct {
    float nav_x, nav_y;       /* -1..1, после мёртвой зоны и кривой (y вверх = +1) */
    float aux;                /* правый стик X для изменения значений (или yaw) */
    uint8_t confirm_held, back_held;
    uint8_t switch_mask;      /* последняя маска свитчей после дебаунса */
    uint8_t reserved;
    mt_tick_t last_change_tick;
} ui_stick_state;

typedef struct {
    uint32_t struct_size;          /* = sizeof(ui_input_frame) */
    mt_tick_t tick;                /* тик кадра/выборки */
    const mt_input_sample* hid;    /* последний сэмпл HID (borrowed, read-only), может быть NULL */
    ui_pointer pointer;            /* состояние указателя на этот тик */
    uint8_t  cms_active;           /* 1 = fc_sitl в CMS-меню (стики у FC) */
    uint8_t  pad_connected;        /* 1 = реальный пульт подключён (скрывать подсказки клавиш) */
    uint8_t  window_focus;         /* 0 = окно потеряло фокус -> авто-пауза в полёте */
    uint8_t  reserved;
} ui_input_frame;

/* ------------------------------------------------------------------ events */

typedef enum {
    UI_EVT_NONE = 0,
    UI_EVT_SCREEN_CHANGED,      /* a = from (ui_screen), b = to */
    UI_EVT_MODAL_OPEN,          /* a = ui_modal */
    UI_EVT_MODAL_CLOSE,         /* a = ui_modal, b = choice */
    UI_EVT_FOCUS_MOVED,         /* a = old focus, b = new focus */
    UI_EVT_TAB_CHANGED,         /* a = old tab, b = new tab */
    UI_EVT_VALUE_CHANGED,       /* a = widget id, b = delta (int32) */
    UI_EVT_REQUEST,             /* a = UI_REQ_* (одиночный бит) */
    UI_EVT_START_FLIGHT,        /* a = level_id, b = drone_preset_id */
    UI_EVT_PAUSE,               /* a = pause_reason */
    UI_EVT_RESUME,
    UI_EVT_RESTART,
    UI_EVT_EXIT_FLIGHT,
    UI_EVT_LANG_CHANGED,        /* a = ui_lang */
    UI_EVT_RECORD_BROKEN,       /* a = level_id, b = ui_garage_check/причина */
    UI_EVT_OVERFLOW,            /* UI_ERR_OVERFLOW при построении кадра */
    /* --- append-only v2 (ADR-038) --- */
    UI_EVT_TIP_OPEN,            /* a = tip_id, b = reason (0 hover,1 focus,2 forced) */
    UI_EVT_TIP_CLOSE,           /* a = tip_id, b = reason */
    UI_EVT_STICK_MODE_CHANGED,  /* a = stick_mode (0=Mode2,1=Mode1,2=Mode3,3=Mode4) */
    UI_EVT_STICK_INDICATORS_CHANGED, /* a = 0/1 */
    UI_EVT_CALIBRATION_STEP,    /* a = step 0..5, b = status (0 in-progress,1 done,2 error) */
    UI_EVT_CALIBRATION_CAPTURE, /* a = channel/axis, b = значение/шаг захвата */
    UI_EVT_CALIBRATION_COMPLETED /* a = result (0 ok,1 cancel,2 error) */
} ui_event_type;

typedef struct {
    ui_event_type type;
    uint32_t a, b;
    mt_tick_t tick;
} ui_event;

/* Забрать накопленные события (FIFO).  Возвращает число записанных. */
uint32_t ui_poll_events(struct ui_ctx* ctx, ui_event* out, uint32_t cap);

/* ------------------------------------------------------------------ config */

#define UI_CFG_NO_SAVE          (1u << 0)  /* запретить запись настроек/рекордов (CI, демо) */
#define UI_CFG_COMPACT          (1u << 1)  /* меньше подсказок (720p на слабых GPU) */
#define UI_CFG_STRICT_CMDS      (1u << 2)  /* overflow команд = UI_ERR_OVERFLOW, а не drop */
#define UI_CFG_SHOW_FPS         (1u << 3)  /* оверлей производительности включён по умолчанию */
#define UI_CFG_NO_ANIM          (1u << 4)  /* отключить анимации входа/затухания (тесты) */

typedef struct {
    uint32_t struct_size;      /* = sizeof(ui_config) */
    uint32_t width, height;    /* размер бэкбуфера, px; 0 => 1280x720 */
    ui_lang  lang;
    uint8_t  hud_scale_pct;    /* 75/100/125; 0 => 100 */
    uint8_t  safe_area_pct;    /* 0..12; 0 => 5 (поля 64x36 px на 1280x720) */
    uint8_t  flags;            /* UI_CFG_* */
    ui_screen initial_screen;  /* обычно UI_SCREEN_MAIN */
    uint32_t osd_alpha_permille; /* 0..1000, стартовое значение osd_alpha */
    const mt_alloc* alloc;     /* NULL => libc malloc/free (только вне тика) */
} ui_config;

ui_result ui_config_defaults(ui_config* out);
ui_result ui_config_validate(const ui_config* cfg, char* err, size_t err_cap);

/* ------------------------------------------------------------------ theme */

/* Ресурсы отрисовки, загруженные через render_retro (rr_upload_texture) владельцем
 * mt_app.  ui_layer хранит только mt_id_t и рисует ими RR_CMD_QUAD.  Шрифт UI —
 * растровый атлас, подключается к render_retro через rr_ui_set_font() (расширение
 * rr; см. ui_assets.md).  Здесь font_texture — резервный материал для случая,
 * когда RR_CMD_TEXT недоступен (LOW-профиль). */
typedef struct {
    uint32_t struct_size;      /* = sizeof(ui_theme) */
    mt_id_t  panel_texture;    /* 9-slice атлас панелей, 0 => процедурные прямоугольники */
    mt_id_t  icon_texture;     /* атлас иконок 16x16 в сетке 8x8, 0 => текст-глифы */
    mt_id_t  font_texture;     /* атлас шрифта (fallback), 0 => RR_CMD_TEXT only */
    float    panel_inset_px;   /* толщина 9-slice рамки в атласе (8 px) */
    int32_t  font_size_px;     /* 16 */
    int32_t  line_height_px;   /* 22 */
    int32_t  icon_size_px;     /* 16 */
    int32_t  small_font_px;    /* 12 (подсказки, единицы) */
    /* --- append-only v2 (ADR-038): 9 хинтованных grayscale-AA страйков R8 (8..48 px);
     * 0 = страйк не загружен (fallback font_texture/процедурный текст). --- */
    mt_id_t  font_atlas_xs;       /* 8 px */
    mt_id_t  font_atlas_small;    /* 12 px */
    mt_id_t  font_atlas_body;     /* 16 px */
    mt_id_t  font_atlas_small_lg; /* 18 px */
    mt_id_t  font_atlas_lg;       /* 24 px */
    mt_id_t  font_atlas_2x;       /* 32 px */
    mt_id_t  font_atlas_small_2x; /* 24 px (может совпадать с font_atlas_lg) */
    mt_id_t  font_atlas_3x;       /* 48 px */
    mt_id_t  font_atlas_small_3x; /* 36 px */
} ui_theme;

ui_result ui_theme_defaults(ui_theme* out);

/* ------------------------------------------------------------------ context */

typedef struct ui_ctx ui_ctx;

/* Создать контекст.  alloc копируется по значению; NULL => libc.
 * thread: main  owns: возвращает владение  alloc: 1 блок ctx + арена команд. */
ui_ctx*   ui_create(const ui_config* cfg, const mt_alloc* alloc);
void      ui_destroy(ui_ctx* ctx);
void      ui_theme_set(ui_ctx* ctx, const ui_theme* theme);
ui_result ui_state_init(ui_ctx* ctx, ui_state* st);       /* экран = initial_screen, фокус 0 */
ui_result ui_state_validate(const ui_state* st, char* err, size_t err_cap);
uint64_t  ui_state_hash(const ui_state* st);              /* xxHash64 канонической раскладки */

/* Язык.  ui_set_lang меняет язык ctx и, если передан st, пишет UI_EVT_LANG_CHANGED. */
ui_result ui_set_lang(ui_ctx* ctx, ui_state* st, ui_lang lang);
ui_lang   ui_get_lang(const ui_ctx* ctx);
/* Перевод по ключу (см. таблицу ключей в ui_screens.md).  Возвращает ключ, если
 * перевода нет (видимый fallback, без падения).  Потокобезопасна, без ctx. */
const char* ui_tr_static(ui_lang lang, const char* key);
const char* ui_tr(const ui_ctx* ctx, const char* key);
/* Форматирование целых/фиксированной точки без libm и locale (см. report_ui.md §8). */
int ui_fmt_int(char* buf, size_t cap, int32_t v);
int ui_fmt_fixed(char* buf, size_t cap, float v, uint8_t decimals);      /* 1..2 знака */
int ui_fmt_time(char* buf, size_t cap, mt_tick_t ticks, uint8_t show_ms); /* "1:23.456" */
int ui_fmt_speed(char* buf, size_t cap, float m_s, uint8_t units_aviation);
int ui_fmt_mass(char* buf, size_t cap, float grams);
int ui_fmt_cells(char* buf, size_t cap, uint8_t cells_series);

/* ------------------------------------------------------------------ input API */

/* Полный кадр ввода: стики/свитчи (ui_ctx сглаживает, дебаунсит, автоповторяет по
 * тику), указатель.  Вызывается mt_app один раз на кадр до ui_build().
 * thread: main  owns: ничего  deterministic: да (зависит только от in и состояния ctx). */
ui_result ui_update(ui_ctx* ctx, ui_state* st, const ui_input_frame* in);

/* Дискретное событие клавиатуры (Enter, Esc, P, R, ...).  Можно вызывать между
 * ui_update сколько угодно раз; события применяются в порядке поступления.
 * thread: main  owns: ничего  alloc: 0. */
ui_result ui_input_key(ui_ctx* ctx, ui_state* st, const ui_key_event* ev);

/* Направленный ввод «как от стика» (для тестов и экранных кнопок). */
ui_result ui_input_nav(ui_ctx* ctx, ui_state* st, ui_key key, uint8_t pressed, mt_tick_t tick);

/* Принудительно открыть/закрыть экран (mt_app: старт уровня, возврат после рестарта). */
ui_result ui_go(ui_ctx* ctx, ui_state* st, ui_screen screen, mt_tick_t tick);
ui_result ui_open_modal(ui_ctx* ctx, ui_state* st, ui_modal m, mt_tick_t tick);
ui_result ui_close_modal(ui_ctx* ctx, ui_state* st, uint8_t confirm, mt_tick_t tick);

/* Сбросить sticky-состояние ввода (после смены экрана/возврата фокуса окна). */
void ui_input_reset(ui_ctx* ctx);

/* ------------------------------------------------------------------ frame input */

#define UI_FRAME_HIDE_WORLD      (1u << 0)  /* не рисовать затемнение-подложку под меню */
#define UI_FRAME_COMPACT         (1u << 1)  /* компактная вёрстка (LOW-профиль) */
#define UI_FRAME_DRAW_HINTS      (1u << 2)  /* показать строку подсказок внизу */
#define UI_FRAME_DEBUG_STATS     (1u << 3)  /* оверлей FPS/CPU/GPU (данные в stats) */
#define UI_FRAME_OSD_VISIBLE     (1u << 4)  /* OSD разрешён (не скрыт игроком) */
#define UI_FRAME_NEW_RECORD      (1u << 5)  /* подсветить рекорд на RESULTS */

/* Запись рекорда (таблица RECORDS + сравнение на RESULTS). */
#define UI_RECORD_VALID   (1u << 0)

typedef struct {
    uint32_t level_id;
    uint32_t drone_preset_id;
    uint32_t flags;               /* UI_RECORD_VALID */
    uint32_t lap_count;
    mt_tick_t best_time_ticks;    /* лучшее время трассы (тики), 0 = нет */
    mt_tick_t best_lap_ticks;     /* лучший круг, 0 = нет */
    float    top_speed_m_s;
    uint32_t completions;
    uint64_t replay_hash;
    uint32_t replay_seed;
    uint32_t reserved;
    char     pilot[24];           /* UTF-8, обрезается по границе символа */
    char     drone_name[UI_PART_NAME_CAP];
} ui_record;

/* Пост-полётная статистика (см. ui_screens.md, garage не участвует).  Заполняется
 * mt_app по снапшотам полёта; UI только отображает и сравнивает с рекордом. */
#define UI_RESULT_COMPLETED      (1u << 0)
#define UI_RESULT_CRASHED        (1u << 1)
#define UI_RESULT_ABORTED        (1u << 2)
#define UI_RESULT_NEW_RECORD     (1u << 3)
#define UI_RESULT_PERSONAL_BEST  (1u << 4)
#define UI_RESULT_NO_RECORD      (1u << 5)
#define UI_RESULT_REPLAY_OK      (1u << 6)

typedef struct {
    uint32_t struct_size;
    uint32_t level_id;
    uint32_t drone_preset_id;
    uint32_t flags;              /* UI_RESULT_* */
    mt_tick_t flight_ticks;      /* общее время полёта (тики) */
    mt_tick_t total_race_ticks;  /* сумма лучших/всех кругов, 0 если не гонка */
    mt_tick_t best_lap_ticks;    /* 0 = нет кругов */
    uint32_t lap_count;
    uint32_t gates_passed, gates_total;
    uint32_t crash_count;
    uint32_t reserved;
    float    distance_m;
    float    max_speed_m_s;
    float    avg_speed_m_s;
    float    max_altitude_m;
    float    max_climb_m_s;
    float    max_current_a;
    float    avg_current_a;
    float    min_vbat_v;
    float    vbat_end_v;
    float    energy_wh;
    float    avg_throttle_pct;   /* 0..100 */
    float    max_esc_temp_c;
    float    sat_rate;           /* доля тиков, где мотор был на 100%, 0..1 */
    uint64_t replay_hash;        /* xxHash64 потока входов (R15) */
    uint32_t replay_seed;
    uint32_t reserved2;
} ui_flight_result;

typedef struct {
    uint32_t struct_size;
    mt_tick_t tick;
    const cp_state*       drone;   /* borrowed read-only снапшот (NULL в меню) */
    const fc_osd_frame*   osd;     /* borrowed read-only буфер FC (NULL допустим) */
    const ui_flight_result* result;/* для RESULTS, NULL на других экранах */
    const mt_tick_t*      lap_ticks; /* массив кругов для RESULTS, borrowed */
    uint32_t              lap_count;
    const ui_record*      record;  /* текущий рекорд уровня для сравнения, borrowed */
    const ui_record*      prev_record; /* рекорд до полёта (для «новый рекорд»), borrowed */
    const float*          history; /* график скорости/тока для RESULTS: [n] float, borrowed */
    uint16_t              history_count;
    uint8_t               cells_series; /* для пересчёта vbat_v -> В/ячейку */
    uint8_t               units_aviation; /* 0 = м/с и м, 1 = км/ч и футы */
    uint8_t               cms_active;
    uint8_t               flags;        /* UI_FRAME_* */
    uint32_t              perf_fps;     /* для UI_FRAME_DEBUG_STATS */
    uint32_t              perf_cpu_us;
    uint32_t              perf_overflow_cmds;
    int32_t               width, height; /* бэкбуфер px; 0 => из ui_config */
} ui_frame_in;

/* ------------------------------------------------------------------ settings */

/* Настройки, сохраняемые mt_app в settings_ui.json (UI только валидирует/меняет). */
typedef struct {
    uint32_t struct_size;
    uint8_t  lang;                /* ui_lang */
    uint8_t  units;               /* 0 = metric, 1 = aviation */
    uint8_t  hud_scale_pct;       /* 75/100/125 */
    uint8_t  osd_alpha_pct;       /* 0..100 */
    uint8_t  show_hints;          /* 0/1 */
    uint8_t  show_fps;            /* 0/1 */
    uint8_t  invert_stick_y;      /* 0/1 (только меню; полётный yaw/throttle не трогаем) */
    uint8_t  deadzone_permille;   /* 50..400 => 0.05..0.40 */
    uint16_t repeat_delay_ms;     /* 100..1500 */
    uint16_t repeat_rate_ms;      /* 40..300 */
    uint32_t flags;
    /* --- append-only v2 (ADR-038) --- */
    uint8_t  stick_mode;            /* 0=Mode2, 1=Mode1, 2=Mode3, 3=Mode4 */
    uint8_t  show_stick_indicators; /* 0/1 (по умолчанию 1) */
    uint8_t  reserved1[2];
} ui_settings;

ui_result ui_settings_defaults(ui_settings* out);
ui_result ui_settings_clamp(ui_settings* io);
ui_result ui_settings_apply(ui_ctx* ctx, ui_state* st, const ui_settings* s);
ui_result ui_settings_export(const ui_settings* s, char* json, size_t cap, size_t* out_len);

/* ------------------------------------------------------------------ render API */

/* Построить кадр в внутренний буфер команд (без GL, без аллокаций, детерминированно).
 * Результат доступен через ui_emit() и ui_build_stats().  Можно вызывать в headless. */
ui_result ui_build(ui_ctx* ctx, const ui_state* st, const ui_frame_in* in);

/* Перенести построенный кадр в открытый список RR_PASS_UI.  Вызывать ПОСЛЕ ui_build()
 * и ДО rr_draw_list_end(), затем rr_render_frame() с RR_FLAG_UI.
 * dl — указатель, возвращённый rr_draw_list_begin(RR_PASS_UI); для ui_layer он
 * непрозрачен (forward declaration, чтобы заголовок не тянул render_retro.h). */
ui_result ui_emit(ui_ctx* ctx, struct rr_draw_list* dl);

/* build + emit одним вызовом. */
ui_result ui_render_frame(ui_ctx* ctx, const ui_state* st, const ui_frame_in* in,
                          struct rr_draw_list* dl);

typedef struct {
    uint32_t struct_size;
    uint32_t cmds;           /* всего команд в буфере */
    uint32_t quads;          /* RR_CMD_QUAD (панели, 9-slice, иконки) */
    uint32_t texts;          /* RR_CMD_TEXT */
    uint32_t lines;          /* RR_CMD_LINE (разделители, графики) */
    uint32_t text_bytes;     /* занято в текстовой арене */
    uint32_t dropped;        /* отброшено из-за лимита (должно быть 0) */
    uint32_t screen;         /* ui_screen, для которого построен кадр */
    uint32_t reserved;
    uint64_t hash;           /* xxHash64 канонического содержимого буфера (golden) */
} ui_build_stats;

void ui_build_stats_get(const ui_ctx* ctx, ui_build_stats* out);
/* Кэш системы координат: перевод px окна в виртуальные 1280x720 и обратно. */
void ui_map_to_virtual(const ui_ctx* ctx, int32_t win_x, int32_t win_y, float* vx, float* vy);
float ui_ui_scale(const ui_ctx* ctx);   /* min(width/1280, height/720), >= 0.5 */

/* ---------------------------------------------------------------- baseline §9
 * Совместимый фасад (единственный модульный экземпляр, создаётся ui_init).
 *   int  ui_init(const ui_config* cfg);
 *   void ui_input(const mt_input_sample* s, ui_state* st);
 *   void ui_render(const ui_state* st, const cp_state* drone, const fc_osd_frame* osd);
 * Имена, параметры и семантика baseline сохранены.  ui_input() обновляет стики по
 * текущему тику (ctx->now_tick, продвигается mt_app через ui_facade_tick или
 * ui_update); ui_render() = ui_build + rr_draw_list_begin(RR_PASS_UI) + ui_emit +
 * rr_draw_list_end() (список должен быть закрыт ДО rr_render_frame с RR_FLAG_UI).
 * Возврат ui_init: 0 (UI_OK) или отрицательный ui_result. */
int  ui_init(const ui_config* cfg);
void ui_shutdown(void);
void ui_facade_tick(mt_tick_t tick, uint8_t cms_active, uint8_t window_focus);
void ui_input(const mt_input_sample* s, ui_state* st);
void ui_render(const ui_state* st, const cp_state* drone, const fc_osd_frame* osd);
ui_ctx* ui_facade_ctx(void);   /* NULL до ui_init; для настроек/событий/theme */

/* ------------------------------------------------------------------ garage model
 * Модель сборки дрона для экрана GARAGE.  Формулы и проверки — garage_model.md;
 * JSON-схема — drone_preset.schema.json.  Единицы SI: кг, м, Ом, Гн, А, В, Н;
 * в UI показываются г/дюймы/мАч/км/ч через ui_fmt_*. */

typedef enum {
    UI_BATT_LIPO = 0,     /* 3.7 / 4.2 В на ячейку */
    UI_BATT_LIHV = 1,     /* 3.8 / 4.35 В */
    UI_BATT_LIION = 2     /* 3.6 / 4.2 В, низкий C-rate */
} ui_battery_chemistry;

typedef struct {
    char     id[UI_PART_ID_CAP];
    char     name[UI_PART_NAME_CAP];
    float    size_in;        /* класс рамы, дюймы (2.5/3/5/7) */
    float    max_prop_in;    /* максимальный диаметр пропа, дюймы */
    float    mass_g;
    uint16_t mount_mm_x10;   /* крепление FC: 200, 255, 305 => 20.0/25.5/30.5 мм */
    uint16_t stack_mm_x10;   /* высота стека, мм x10 (20.0 = 20 мм) */
    uint8_t  arm_count;      /* 4 (квадро) */
    uint8_t  reserved;
} ui_part_frame;

typedef struct {
    char     id[UI_PART_ID_CAP];
    char     name[UI_PART_NAME_CAP];
    uint16_t kv;             /* об/мин на вольт */
    float    r_phase_ohm;    /* фазное сопротивление, Ом */
    float    l_phase_h;      /* фазовая индуктивность, Гн */
    float    mass_g;
    float    max_current_a;  /* длительный ток обмотки, А */
    float    max_power_w;    /* длительная мощность, Вт */
    float    i0_a;           /* ток холостого хода при 6S, А */
    float    peak_eff_pct;   /* КПД на пике, % (75..85) */
    float    r_th_k_per_w;   /* тепловое сопротивление обмотка->среда, К/Вт */
    uint8_t  pole_pairs;     /* 7 для 14P */
    uint8_t  max_cells;      /* макс. число банок */
    uint8_t  stator_mm;      /* 23 для 2306 */
    uint8_t  stator_h_mm;    /* 6 для 2306 */
} ui_part_motor;

typedef struct {
    char     id[UI_PART_ID_CAP];
    char     name[UI_PART_NAME_CAP];
    float    diameter_in;
    float    pitch_in;
    float    mass_g;
    float    ct_static;      /* C_T при J=0 (коэффициент тяги) */
    float    cp_static;      /* C_P при J=0 (коэффициент мощности) */
    uint8_t  blades;
    uint8_t  reserved[3];
} ui_part_prop;

typedef struct {
    char     id[UI_PART_ID_CAP];
    char     name[UI_PART_NAME_CAP];
    uint8_t  chemistry;      /* ui_battery_chemistry */
    uint8_t  cells_series;   /* S */
    uint8_t  cells_parallel; /* P */
    uint16_t cap_mah;        /* на параллельную группу */
    uint16_t c_rate_max;     /* длительный, C */
    uint16_t c_rate_burst;   /* пик 10 с, C */
    float    mass_g;
    float    r_pack_mohm;    /* DC сопротивление сборки + провод, мОм */
    float    r_th_cell_k_per_w; /* тепловое сопротивление ячейки, К/Вт */
} ui_part_battery;

typedef struct {
    char     id[UI_PART_ID_CAP];
    char     name[UI_PART_NAME_CAP];
    uint8_t  max_cells;      /* макс. S */
    uint8_t  reserved;
    uint16_t continuous_a;   /* ток на ESC, А */
    uint16_t burst_a;        /* пик, А */
    float    mass_g;
    uint16_t mount_mm_x10;   /* крепление стека: 200/255/305 (мм x10) */
    uint16_t reserved2;
} ui_part_esc;

typedef struct {
    char     id[UI_PART_ID_CAP];
    char     name[UI_PART_NAME_CAP];
    float    mass_g;
} ui_part_camera;

typedef struct {
    char     id[UI_PART_ID_CAP];
    char     name[UI_PART_NAME_CAP];
    float    mass_g;
    uint16_t power_mw;       /* 25..1000 */
    uint8_t  min_cells;
    uint8_t  max_cells;
    uint32_t flags;          /* UI_VTX_* (гиммер, пит-мод и т.п.) */
} ui_part_vtx;

typedef struct {
    char     id[UI_PART_ID_CAP];
    char     name[UI_PART_NAME_CAP];
    float    mass_g;
    float    gain_dbi;
} ui_part_antenna;

/* Каталог деталей: массивы во владении mt_app (borrowed); ids-строки — ключи
 * пресетов.  ui_garage_resolve связывает сборку с каталогом по строковым id. */
typedef struct {
    uint32_t struct_size;
    const ui_part_frame*   frames;    uint32_t frame_count;
    const ui_part_motor*   motors;    uint32_t motor_count;
    const ui_part_prop*    props;     uint32_t prop_count;
    const ui_part_battery* batteries; uint32_t battery_count;
    const ui_part_esc*     escs;      uint32_t esc_count;
    const ui_part_camera*  cameras;   uint32_t camera_count;
    const ui_part_vtx*     vtxs;      uint32_t vtx_count;
    const ui_part_antenna* antennas;  uint32_t antenna_count;
} ui_parts_catalog;

/* Сборка = ссылки на детали каталога (индексы; 0xFFFF = не выбрано). */
#define UI_PART_NONE 0xFFFFu
typedef struct {
    uint32_t struct_size;
    char     name[UI_PART_NAME_CAP];
    uint16_t frame, motor, prop, battery, esc, camera, vtx, antenna;
    uint8_t  reserved[4];
} ui_garage_assembly;

/* Пресет дрона = сборка как строковые id (как в drone_preset.schema.json). */
typedef struct {
    uint32_t struct_size;
    char     id[UI_PART_ID_CAP];
    char     name[UI_PART_NAME_CAP];
    char     frame[UI_PART_ID_CAP], motor[UI_PART_ID_CAP], prop[UI_PART_ID_CAP];
    char     battery[UI_PART_ID_CAP], esc[UI_PART_ID_CAP], camera[UI_PART_ID_CAP];
    char     vtx[UI_PART_ID_CAP], antenna[UI_PART_ID_CAP];
    uint32_t level_hint;      /* рекомендуемый уровень, 0 = любой */
    uint32_t flags;           /* UI_PRESET_BUILTIN | UI_PRESET_USER */
} ui_drone_preset;

#define UI_PRESET_BUILTIN (1u << 0)
#define UI_PRESET_USER    (1u << 1)

/* Метрики сборки (оценка для UI; источник истины в полёте — core_physics). */
typedef struct {
    uint32_t struct_size;
    float dry_mass_g;            /* без АКБ */
    float auw_g;                 /* all-up weight: сухая + АКБ */
    float thrust_total_n;        /* 4 * T_max(100% газ, свежая АКБ) */
    float thrust_total_kgf;      /* = thrust_total_n / 9.80665 */
    float t_w;                   /* тяговооружённость = thrust_total_kgf / (auw_g/1000) */
    float hover_throttle;        /* 0..1, оценка команды газа для висения */
    float hover_current_a;       /* суммарный ток АКБ в висении, А */
    float peak_current_a;        /* суммарный ток на 100% газе, А */
    float power_hover_w;
    float est_power_w;           /* макс. подводимая мощность на 4 мотора, Вт */
    float est_flight_cruise_min; /* ёмкость / ток висения, мин */
    float est_flight_mixed_min;  /* 0.55*hover + 0.45*peak (freestyle), мин */
    float disk_loading_g_cm2;    /* AUW / суммарная площадь дисков, г/см^2 */
    float battery_max_current_a; /* c_rate_max * ёмкость(Ач) */
    float battery_burst_current_a;
    float motor_max_total_a;     /* 4 * motor.max_current_a */
    float prop_tip_speed_m_s;    /* на полной батарее без нагрузки */
    uint32_t check_errors;
    uint32_t check_warnings;
} ui_garage_metrics;

/* Проверки совместимости.  Коды — в garage_model.md §5. */
typedef enum {
    UI_CHK_NONE = 0,
    /* ERROR (сборка не допускается к полёту) */
    UI_CHK_PART_MISSING = 1,        /* не выбрана обязательная деталь */
    UI_CHK_FRAME_PROP_FIT = 2,      /* диаметр пропа > max_prop_in рамы */
    UI_CHK_MOUNT_MISMATCH = 3,      /* крепление FC не поддерживается рамой */
    UI_CHK_ESC_VOLTAGE = 4,         /* S > esc.max_cells */
    UI_CHK_MOTOR_VOLTAGE = 5,       /* S > motor.max_cells или KV*V_full > 30000 об/мин */
    UI_CHK_BATTERY_CRATE = 6,       /* peak_current > c_rate_burst * I_cap */
    UI_CHK_ESC_CURRENT = 7,         /* peak per ESC > esc.continuous_a * 1.2 / burst_a */
    UI_CHK_PROP_MOTOR_LOAD = 8,     /* требуемая мощность при 100% > motor.max_power_w * 1.25 */
    UI_CHK_TW_MIN = 9,              /* T/W < 1.8 (не взлетит/небезопасно) */
    UI_CHK_VTX_CELLS = 10,          /* S вне диапазона VTX */
    /* WARNING (летать можно, UI подсвечивает жёлтым) */
    UI_CHK_MOTOR_TEMP = 20,         /* оценка установившейся T обмотки > 110 C */
    UI_CHK_BATTERY_TEMP = 21,       /* оценка T АКБ > 55 C */
    UI_CHK_CRATE_MARGIN = 22,       /* peak_current > 0.8 * c_rate_max * I_cap */
    UI_CHK_DISK_LOADING = 23,       /* нагрузка на диск > 1.2 г/см^2 */
    UI_CHK_PROP_TIP_MACH = 24,      /* скорость кончика > 0.65 M (~220 м/с) */
    UI_CHK_FLIGHT_SHORT = 25,       /* оценка полёта mixed < 1.5 мин */
    UI_CHK_TW_LOW = 26,             /* 1.8 <= T/W < 2.5 */
    UI_CHK_IO_OVERHEAD = 27,        /* AUW > 650 г для 5" (слабый отклик) */
    UI_CHK_COUNT = 28
} ui_garage_check;

typedef enum {
    UI_SEV_OK = 0,
    UI_SEV_WARN = 1,
    UI_SEV_ERROR = 2
} ui_garage_severity;

#define UI_GARAGE_MAX_ISSUES 16u

/* Битовая маска полей сборки для подсветки проблемной строки в UI. */
#define UI_REF_FRAME   (1u << 0)
#define UI_REF_MOTOR   (1u << 1)
#define UI_REF_PROP    (1u << 2)
#define UI_REF_BATTERY (1u << 3)
#define UI_REF_ESC     (1u << 4)
#define UI_REF_CAMERA  (1u << 5)
#define UI_REF_VTX     (1u << 6)
#define UI_REF_ANTENNA (1u << 7)

typedef struct {
    uint16_t check;          /* ui_garage_check */
    uint8_t  severity;       /* ui_garage_severity */
    uint8_t  reserved;
    float    value;          /* измеренное/расчётное значение */
    float    limit;          /* порог */
    uint32_t refs;           /* UI_REF_* — какие поля подсветить */
    int16_t  margin_pct;     /* запас до порога, % (-100..999); для прогресс-бара */
    uint16_t reserved2;
} ui_garage_issue;

typedef struct {
    uint32_t struct_size;
    uint32_t issue_count;    /* 0..UI_GARAGE_MAX_ISSUES */
    uint8_t  can_fly;        /* 1 = нет ни одного ERROR */
    uint8_t  reserved[3];
    ui_garage_issue issues[UI_GARAGE_MAX_ISSUES];
} ui_garage_report;

/* Чистые функции гаража — потокобезопасны, без аллокаций и libm. */
ui_result ui_garage_resolve(const ui_parts_catalog* cat, const ui_garage_assembly* a,
                            ui_drone_preset* out_ids);           /* индексы -> строковые id */
ui_result ui_garage_from_preset(const ui_parts_catalog* cat, const ui_drone_preset* p,
                                ui_garage_assembly* out);        /* id -> индексы */
ui_result ui_garage_eval(const ui_parts_catalog* cat, const ui_garage_assembly* a,
                         ui_garage_metrics* out_metrics, ui_garage_report* out_report);
/* Собрать cp_desc для core_physics из проверенной сборки (ошибка, если can_fly == 0).
 * Моторы: FR, RL, FL, RR (Betaflight); spin_dirs = +1,-1,+1,-1. */
ui_result ui_garage_to_cp_desc(const ui_parts_catalog* cat, const ui_garage_assembly* a,
                               cp_desc* out, char* err, size_t err_cap);
/* JSON пресета (drone_preset.schema.json): парсер/сериализатор минимального подмножества
 * (достаточно для пресетов в assets/presets/drone/).  Возвращает UI_OK или ошибку. */
ui_result ui_preset_parse_json(const char* json, size_t len, ui_drone_preset* out,
                               char* err, size_t err_cap);
ui_result ui_preset_write_json(const ui_drone_preset* p, char* json, size_t cap,
                               size_t* out_len);

/* ------------------------------------------------------------------ tests hooks */

/* Проверочные хуки (доступны только при сборке tests; в релизе возвращают UI_ERR_STATE).
 * ui_test_pressure добавляет extra фиктивных команд в буфер кадра — стресс-тест лимита
 * UI_MAX_CMDS и политики drop/strict (UI_CFG_STRICT_CMDS). */
ui_result ui_test_pressure(ui_ctx* ctx, uint32_t extra_cmds);
uint32_t  ui_test_pending_cmds(const ui_ctx* ctx);

#ifdef __cplusplus
}
#endif

#endif /* MT_API_UI_LAYER_H */
