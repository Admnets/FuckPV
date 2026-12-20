/* ui_gfx.h — приватный интерфейс UI для графических/оконных/OSD/HUD/VTX настроек
 * (T-098, T-114). Не публичный заголовок include/mt_api: ui_settings заморожен,
 * поэтому расширенные настройки хранятся в ui_ctx и синхронизируются с mt_app
 * через эти функции (персистентность — settings_graphics.json в app_graphics.c).
 *
 * T-114: 7 курируемых пресетов (Performance/Competitive/Balanced/Quality/High/
 * Ultra/True) + Custom. Все поля, кроме window_mode/resolution/vsync (они
 * отвязаны от пресетов), входят в сравнение «совпадает с пресетом»; любое
 * отличие переводит настройки в Custom (сравнение по значениям). */
#ifndef UI_GFX_H
#define UI_GFX_H

#include <stdint.h>

#include "mt_api/ui_layer.h"

#ifdef __cplusplus
extern "C" {
#endif

#define UI_GFX_RES_COUNT 4u
#define UI_GFX_WINDOW_COUNT 3u
#define UI_GFX_QUALITY_COUNT 3u
#define UI_GFX_VIS_COUNT 4u
#define UI_GFX_CAM_COUNT 5u

#define UI_GFX_PRESET_CUSTOM 7u
#define UI_GFX_PRESET_COUNT 8u /* 7 пресетов + custom */

#define UI_GFX_SCALE_MIN 25u
#define UI_GFX_SCALE_MAX 200u
#define UI_GFX_STRENGTH_MAX 2.0f
#define UI_GFX_HUD_SCALE_DEFAULT 100u
#define UI_GFX_OSD_ALPHA_DEFAULT 80u

/* Маска проходов/эффектов постобработки (1:1 с rr__post_controls из
 * src/render/rr_core.h; ui_layer не включает приватный render-заголовок). */
#define UI_GFX_POST_PASS_OPTICS (1u << 0)
#define UI_GFX_POST_PASS_VTX (1u << 1)
#define UI_GFX_POST_PASS_GRADE (1u << 2)
#define UI_GFX_POST_PASS_ALL                                                                       \
    (UI_GFX_POST_PASS_OPTICS | UI_GFX_POST_PASS_VTX | UI_GFX_POST_PASS_GRADE)

#define UI_GFX_POST_FX_AGC (1u << 0)
#define UI_GFX_POST_FX_CRT (1u << 1)
#define UI_GFX_POST_FX_VIGNETTE (1u << 2)
#define UI_GFX_POST_FX_DITHER (1u << 3)
#define UI_GFX_POST_FX_SATURATION (1u << 4)
#define UI_GFX_POST_FX_CA (1u << 5)
#define UI_GFX_POST_FX_ALL                                                                         \
    (UI_GFX_POST_FX_AGC | UI_GFX_POST_FX_CRT | UI_GFX_POST_FX_VIGNETTE | UI_GFX_POST_FX_DITHER |   \
     UI_GFX_POST_FX_SATURATION | UI_GFX_POST_FX_CA)

/* Режим visibility prep (T-116). */
#define UI_GFX_VIS_OFF 0u
#define UI_GFX_VIS_CONTRAST 1u
#define UI_GFX_VIS_PRESHARP 2u
#define UI_GFX_VIS_CONTRAST_PRESHARP 3u

/* Класс GPU для auto-detect/предупреждений (T-114). */
#define UI_GPU_TIER_UNKNOWN 0u
#define UI_GPU_TIER_WEAK 1u
#define UI_GPU_TIER_GT_9600 2u
#define UI_GPU_TIER_MODERN 3u

/* Настройки мощности VTX (редактируется; сохраняется в settings_ui.json). */
typedef struct {
    uint8_t vtx_power_dbm;      /* 23/27/30 dBm */
    uint8_t vtx_power_override; /* 0 = значение пресета, 1 = выбрано пользователем */
    uint8_t reserved[2];
} ui_vtx_settings;

/* Данные пресета/FC для вкладки «Дрон/VTX» (только чтение). */
typedef struct {
    char antenna[32];
    char frequency[32];
    char mass_tw[48];
    char pid_rates[64];     /* PID/рейты Betaflight (bf-версия, Q13) */
    uint8_t vtx_preset_dbm; /* мощность VTX из пресета (23/27/30) */
    uint8_t has_info;
    uint8_t pid_valid;
    uint8_t reserved;
} ui_drone_info;

typedef struct {
    /* Служебные поля пресета. */
    uint8_t preset;      /* 0..6 пресет, 7 = custom */
    uint8_t base_preset; /* 0..6: к чему возвращает «Сбросить к пресету» */
    /* Поля, управляемые пресетом (сравниваются по значениям). */
    uint8_t internal_scale_pct; /* 25..200 */
    uint8_t quality;            /* 0=low, 1=medium, 2=high (rr_quality) */
    uint8_t post_enabled;       /* 0/1: общий выключатель постобработки */
    uint8_t post_passes;        /* UI_GFX_POST_PASS_* */
    uint8_t post_effects;       /* UI_GFX_POST_FX_* */
    uint8_t vis_mode;           /* UI_GFX_VIS_* */
    float vis_contrast;         /* 0..2 */
    float vis_presharp;         /* 0..2 */
    uint8_t osd;                /* 0/1: OSD-проход FC */
    uint8_t hud;                /* 0/1: HUD в полёте */
    uint8_t osd_readable;       /* 1=читаемый, 0=реалистичный (burn-in) */
    uint8_t hud_scale_pct;      /* 75/100/125 */
    uint8_t osd_alpha_pct;      /* 0..100 */
    uint8_t camera_profile;     /* 0..4 (P1..P5) */
    /* Независимые от пресета поля (не меняются при смене пресета и не
     * участвуют в сравнении Custom). */
    uint8_t resolution_idx; /* 0=1280x720, 1=1600x900, 2=1920x1080, 3=2560x1440 */
    uint8_t window_mode;    /* 0=window, 1=borderless, 2=fullscreen */
    uint8_t vsync;          /* 0/1 */
    uint8_t reserved[3];
} ui_gfx_settings;

/* Заполняет дефолт первого запуска: Performance + независимые дефолты
 * (1280x720/window/vsync=1). */
void ui_gfx_defaults(ui_gfx_settings *out);
/* Валидация/клампы всех полей (масштаб 25..200, strength 0..2, перечисления). */
void ui_gfx_clamp(ui_gfx_settings *io);
/* Значения пресета (0..6) в preset-поля; независимые поля и base не трогает
 * (base_preset=preset). */
int ui_gfx_preset_values(uint8_t preset, ui_gfx_settings *out);
/* Выбор пресета 0..6: применяет все его значения, независимые поля сохраняются. */
int ui_gfx_select_preset(ui_gfx_settings *io, uint8_t preset);
/* Сброс preset-полей к base_preset (независимые поля сохраняются). */
int ui_gfx_reset_to_base(ui_gfx_settings *io);
/* Сравнение preset-полей с эталонами; возвращает 0..6 или UI_GFX_PRESET_CUSTOM. */
uint8_t ui_gfx_match_preset(const ui_gfx_settings *s);
/* Кламп + пересчёт имени пресета по значениям: совпало с эталоном -> имя
 * пресета (и base_preset), иначе custom (base_preset сохраняется). */
void ui_gfx_normalize(ui_gfx_settings *io);
/* Сравнение preset-полей двух снимков (1 = равны). */
int ui_gfx_preset_fields_equal(const ui_gfx_settings *a, const ui_gfx_settings *b);

const char *ui_gfx_preset_name(uint8_t preset); /* performance..true/custom */
int ui_gfx_preset_parse(const char *s, uint8_t *preset);
const char *ui_gfx_preset_title_key(uint8_t preset); /* ключ локализации */
const char *ui_gfx_preset_tip_key(uint8_t preset);
const char *ui_gfx_vis_mode_name(uint8_t mode);
int ui_gfx_vis_mode_parse(const char *s, uint8_t *mode);

int ui_gfx_resolution_get(uint8_t idx, int *w, int *h);
int ui_gfx_resolution_find(int w, int h, uint8_t *idx);
int ui_gfx_quality_scale_pct(uint8_t quality);
const char *ui_gfx_window_mode_name(uint8_t idx);
int ui_gfx_window_mode_parse(const char *s, uint8_t *idx);
const char *ui_gfx_quality_name(uint8_t quality);
int ui_gfx_quality_parse(const char *s, uint8_t *idx);

/* Доступ к состоянию в ui_ctx. */
void ui_gfx_get(const ui_ctx *ctx, ui_gfx_settings *out);
void ui_gfx_set(ui_ctx *ctx, const ui_gfx_settings *in);
/* T-114: подсказки/предупреждения по GPU и первому запуску (UI-local). */
void ui_gfx_set_gpu_info(ui_ctx *ctx, uint8_t gpu_tier, const char *renderer);
void ui_gfx_set_first_run(ui_ctx *ctx, int first_run);
uint8_t ui_gfx_gpu_tier(const ui_ctx *ctx);
const char *ui_gfx_gpu_renderer(const ui_ctx *ctx);
int ui_gfx_first_run(const ui_ctx *ctx);
/* Возвращает до max ключей локализации (RU/EN) для блока подсказок/предупреждений
 * экрана «Графика/Видео»; все ключи рисуются в note-области. */
int ui_gfx_note_keys(const ui_gfx_settings *s, uint8_t gpu_tier, int first_run, const char **keys,
                     int max);

/* Доступность (settings_ui.json): flicker reduce / flashes. */
void ui_a11y_get(const ui_ctx *ctx, uint8_t *flicker_reduce, uint8_t *flashes);
void ui_a11y_set(ui_ctx *ctx, uint8_t flicker_reduce, uint8_t flashes);

void ui_vtx_defaults(ui_vtx_settings *out);
void ui_vtx_get(const ui_ctx *ctx, ui_vtx_settings *out);
void ui_vtx_set(ui_ctx *ctx, const ui_vtx_settings *in);
uint8_t ui_vtx_power_effective(const ui_ctx *ctx, const ui_state *st);

void ui_drone_info_set(ui_ctx *ctx, const ui_drone_info *in);
void ui_drone_info_get(const ui_ctx *ctx, ui_drone_info *out);

#ifdef __cplusplus
}
#endif

#endif /* UI_GFX_H */
