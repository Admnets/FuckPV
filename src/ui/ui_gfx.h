/* ui_gfx.h — приватный интерфейс UI для графических/оконных/OSD/HUD/VTX настроек
 * (T-098). Не публичный заголовок include/mt_api: ui_settings заморожен, поэтому
 * расширенные настройки хранятся в ui_ctx и синхронизируются с mt_app через эти
 * функции (персистентность — settings_ui.json, app_settings.c). */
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

/* Настройки вкладки «Графика» (T-098): сохраняются в settings_ui.json. */
typedef struct {
    uint8_t resolution_idx; /* 0=1280x720, 1=1600x900, 2=1920x1080, 3=2560x1440 */
    uint8_t window_mode;    /* 0=window, 1=borderless, 2=fullscreen */
    uint8_t quality;        /* 0=low, 1=medium, 2=high */
    uint8_t vsync;          /* 0/1 */
    uint8_t hud;            /* 0/1: HUD в полёте */
    uint8_t osd;            /* 0/1: OSD-проход FC */
    uint8_t osd_readable;   /* 1=чистый (readable), 0=реалистичный (burn-in) */
    uint8_t scanlines;      /* 0/1 (хранится; постобработка — T-114/T-115) */
    uint8_t crt;            /* 0=off, 1=reduced, 2=low */
    uint8_t camera_profile; /* 0..4, только отображение (Q7: камеру не подключать) */
    uint8_t reserved[2];
} ui_gfx_settings;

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

void ui_gfx_defaults(ui_gfx_settings *out);
int ui_gfx_resolution_get(uint8_t idx, int *w, int *h);
int ui_gfx_resolution_find(int w, int h, uint8_t *idx);
int ui_gfx_quality_scale_pct(uint8_t quality);
const char *ui_gfx_window_mode_name(uint8_t idx);
int ui_gfx_window_mode_parse(const char *s, uint8_t *idx);
const char *ui_gfx_quality_name(uint8_t quality);
int ui_gfx_quality_parse(const char *s, uint8_t *idx);
void ui_gfx_get(const ui_ctx *ctx, ui_gfx_settings *out);
void ui_gfx_set(ui_ctx *ctx, const ui_gfx_settings *in);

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
