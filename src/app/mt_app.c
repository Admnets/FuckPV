/* mt_app.c — приложение FuckPV: Stage 4 сценарий + UI/HID/OSD (T-075/T-076).
 *
 * Поток кадра:
 *   UI-события/клавиши -> сценарий/платформа -> HID raw -> тик 8 кГц
 *   (hid_tick_begin -> hid_to_rc -> fc_set_rc -> cp_step -> sensors -> fc_step)
 *   -> ui_update -> обработка UI_REQ_* -> ui_build/ui_emit (RR_PASS_UI)
 *   -> камера/VTX/OSD -> rr_render_frame (RR_FLAG_UI|OSD) -> present.
 *
 * --headless/--smoke: без окна и GL; тот же сценарий/UI/HID/тик/OSD-контракт.
 *
 * Коды возврата: 0 ok; 1 аргументы/формат/рендер; 2 SDL/GL недоступны;
 * 3 IO (нет файла/не пишется/файл существует); 4 внутренняя ошибка/память.
 */
#include "mt_api/mt_types.h"
#include "mt_api/core_math.h"
#include "mt_api/core_physics.h"
#include "mt_api/fc_sitl.h"
#include "mt_api/platform_hid.h"
#include "mt_api/ui_layer.h"
#include "mt_api/camera.h"
#include "mt_api/render_retro.h"
#include "camera/camera_profiles.h"

#include "app_bf_bridge.h"
#ifdef MT_FC_BACKEND_BETAFLIGHT
#include "fc_sitl_ext.h"
#endif
#include "app_hid_device.h"
#include "app_graphics.h"
#include "app_level_colliders.h"
#include "app_loading.h"
#include "app_settings.h"
#include "app_ui_assets.h"
#include "platform_hid_internal.h"
#include "ui_ext.h"
#include "mt_preset.h"
#include "mt_sim_fc.h"
#include "mt_window_sdl.h"
#include "rr_core.h"
#include "rr_gl_loader.h"
#include "ui_gfx.h"
#include "video_link.h"

#include <math.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef MT_DEFAULT_LEVEL
#define MT_DEFAULT_LEVEL "levels/race_ring/race_ring.mtlvl"
#endif
#ifndef MT_DEFAULT_PRESET
#define MT_DEFAULT_PRESET "presets/drone_5_freestyle.json"
#endif
#ifndef MT_PRESETS_DIR
#define MT_PRESETS_DIR "presets"
#endif
#ifndef MT_LEVELS_DIR
#define MT_LEVELS_DIR "levels"
#endif
#ifndef MT_ASSETS_UI_DIR
#define MT_ASSETS_UI_DIR "assets/ui"
#endif
#ifndef MT_DEFAULT_SETTINGS
#define MT_DEFAULT_SETTINGS "settings_ui.json"
#endif
#ifndef MT_DEFAULT_HID_PROFILE_OUT
#define MT_DEFAULT_HID_PROFILE_OUT "input_profile_custom.json"
#endif

/* T-134: единые дефолты приложения для cleanroom и Betaflight (ADR-040):
 * газ висения 5" и сценарный таймлайн ARM/газ — из mt_sim_fc.h, без
 * backend-зависимых веток. */
#define MT_APP_DEFAULT_THROTTLE_US MT_SIM_FC_HOVER_THROTTLE_US
#define MT_APP_SCEN_ARM_TICKS MT_SIM_FC_SCEN_ARM_TICKS
#define MT_APP_SCEN_THROTTLE_TICKS MT_SIM_FC_SCEN_THROTTLE_TICKS

#define APP_MAX_DIM 4096
#define APP_MAX_PIXELS (4096u * 2048u)
#define APP_TICK_NS 125000ull /* 1/8000 c */
#define APP_FRAME_NS_DEFAULT (1000000000ull / 60ull)
#define APP_MAX_STEPS_PER_FRAME 8000ull /* 1 c тиков за кадр (антиспираль) */
#define APP_PI 3.14159265358979323846f

_Static_assert(sizeof(mt_rc_frame) == sizeof(fc_rc_input), "mt_rc_frame vs fc_rc_input size");
_Static_assert(offsetof(mt_rc_frame, rc_us) == offsetof(fc_rc_input, rc_us),
               "mt_rc_frame vs fc_rc_input rc_us offset");

typedef enum {
    SCEN_NONE = 0,
    SCEN_STAGE4,
    SCEN_STAGE4_BANDO,
    SCEN_SETTINGS,
    SCEN_CALIB,
    SCEN_INPUT,
    SCEN_QUIT,
    SCEN_SELECT,
    SCEN_SNR, /* T-096: полёт + ручное изменение SNR (вариант C) */
    SCEN_RESTART,
    SCEN_DBLCLICK,
    SCEN_SETTINGS_GFX, /* T-098: настройки графики/окна/OSD/HUD/VTX */
    SCEN_CALRESET,
    SCEN_CALBLOCK, /* T-144: блокировка неоткалиброванного пульта / повтор после калибровки */
    SCEN_BINDINGS,
    SCEN_HOTPLUG,
    SCEN_HOTPLUG_CAL, /* T-145: hot-plug с калибровкой по ключу/блокировкой/безопасным режимом */
    SCEN_BF_BRIDGE,  /* T-102: кнопка Betaflight Configurator в «Дрон/VTX» */
    SCEN_BF_BRIDGE_BG,   /* T-147: горячий мост при неактивном/свёрнутом окне */
    SCEN_BF_BRIDGE_TABS, /* T-147: вкладки Configurator (MSP/CLI) без зависаний */
    SCEN_BF_BRIDGE_SAVE, /* T-147: CLI save/reboot + сохранение NVM BF */
    SCEN_GFX_PRESETS, /* T-114: 7 пресетов, Custom, сброс к пресету, Ultra вручную */
    SCEN_LOADING      /* T-149: реальный прогресс загрузки уровня и переход в полёт */
} app_scenario;

typedef enum { APP_INPUT_AUTO = 0, APP_INPUT_SYNTHETIC, APP_INPUT_KEYBOARD } app_input_mode;

typedef enum {
    APP_VIS_OFF = 0,
    APP_VIS_CONTRAST,
    APP_VIS_PRESHARP,
    APP_VIS_CONTRAST_PRESHARP
} app_visibility_mode;

typedef struct {
    const char *level_path;
    const char *preset_path;
    char preset_buf[4096];
    char level_buf[4096];
    const char *screenshot_path;
    const char *settings_path;
    const char *calibration_path;
    const char *hid_profile_path;
    const char *hid_profile_out;
    char hid_profile_buf[4096];
    char hid_out_buf[4096];
    int frames;
    int frames_set;
    int headless;
    int smoke;
    int width;
    int height;
    int width_set;
    int height_set;
    int force;
    int vsync;
    int vsync_set;
    int window_mode_set;
    int internal_scale_set;
    uint8_t quality_current; /* T-098: применённый rr_quality */
    int osd_readable;
    int throttle_us;
    int demo_sticks; /* T-134: явные демо-стики только по --demo-sticks */
    int no_save;
    int settings_explicit;
    int profile;
    int profile_cpu;
    int bf_bridge_port; /* T-102: TCP-порт моста Betaflight Configurator (0=эфемерный) */
    int snr_override_set;
    float snr_override_db;
    mt_app_window_mode window_mode;      /* T-117: независимо от пресетов рендера */
    int internal_scale_pct;              /* T-117: внутренний масштаб RT, 25..200 */
    app_visibility_mode visibility_mode; /* T-116: visibility prep (effective) */
    int visibility_mode_set;
    int visibility_strength_set;
    double visibility_strength;
    int visibility_contrast_set;
    double visibility_contrast_strength;
    int visibility_presharp_set;
    double visibility_presharp_strength;
    app_scenario scenario;
    app_input_mode input_mode;
} app_options;

typedef struct {
    cp_world *world;
    fc_ctx *fc;
    cp_state st;
    fc_outputs fcout;
    fc_rc_input rc;
    int have_out;
    uint64_t fc_tick;
    uint64_t tick_count;
    uint32_t nan_count;
} app_sim;

typedef struct {
    mt_lens_desc lens;
    mt_cam_rig rig;
    mt_cam_vib_state vib;
    mt_vl_config vl_cfg;
    mt_vl_home home;
    mt_vl_state vl_state;
    rr_level_gpu *level;
    uint32_t level_id;
    mt_preset_video_link pvl;
} app_scene;

typedef struct {
    app_options opt;
    uint8_t *level_bytes;
    size_t level_size;
    rr_level_gpu *level;
    cp_desc desc;
    fc_config fcfg;
    app_sim sim;
    app_scene scene;
    mt_vl_frame vl_frame;
    uint32_t last_font_rev;
    uint32_t font_loads;
    int font_loaded;
    uint32_t osd_frames;
    uint32_t last_fc_tick;
    rr_stats stats;
    float last_snr_db;
    uint32_t snr_manual_changes; /* T-096: ручные изменения SNR в полёте */

    /* T-076: UI / HID / настройки / сценарий */
    ui_ctx *ui;
    ui_state uist;
    app_ui_assets assets;
    app_settings_state settings;
    app_bf_bridge *bf_bridge; /* T-102: горячий TCP/MSP-мост Configurator */
    uint16_t bf_bridge_port;  /* T-102: фактический/последний порт моста */
    int ui_ready;
    uint64_t app_tick;
    uint64_t ui_frames;
    /* T-148: меню не рендерит сцену уровня и не тикает полёт/FC. */
    uint32_t scene_frames;
    uint32_t menu_frames;
    uint64_t flight_ticks;
    uint64_t menu_skip_ticks;
    uint64_t hid_ticks;
    int last_frame_menu;
    int render_mode_valid;
    int last_render_menu;
    ui_screen last_render_screen;
    uint8_t last_render_modal;
    ui_build_stats ui_stats;
    uint32_t ui_requests;
    uint32_t ui_quits;
    uint32_t ui_overflows;
    int flight_active;
    int focus_lost;
    int quit_requested;
    int hid_ready;
    int hid_opened;
    int hid_synthetic;
    int hid_keyboard_backend;
    int hid_connected_flag;
    int hid_profile_loaded;
    /* T-144: калибровка по устройствам и блокировка управления. */
    int hid_cal_required;
    int hid_cal_valid;
    int hid_cal_blocked;
    int hid_cal_shared;
    int hid_cal_center_warn;
    int hid_cal_force_required;
    int hid_cal_state_logged;
    uint32_t hid_cal_blocked_ticks;
    uint32_t hid_cal_flight_blocked;
    char hid_cal_active_path[256];
    /* T-101: hot-plug HID и выбор устройства */
    app_hid_device_state hid_dev;
    int hid_hotplug_active;
    uint32_t hid_hotplug_events;
    uint32_t hid_hotplug_switches;
    int hid_hotplug_devices;
    int hid_hotplug_selected;
    int hid_hotplug_keyboard;
    int hid_hotplug_manual_kb;
    char hid_device_path[256];
    uint32_t ui_fps_est;
    /* T-086: счётчики выбора/спавна/падений для e2e/GL-проверок */
    uint32_t flight_starts;
    uint32_t respawn_count;
    uint32_t crash_count;
    uint8_t was_crashed;
    /* указатель/фокус окна */
    uint8_t ptr_connected;
    int32_t ptr_x;
    int32_t ptr_y;
    uint8_t ptr_buttons;
    int8_t ptr_wheel;
    int window_focus;
    char level_path_storage[4096];
    char preset_path_storage[4096];

    /* T-149: пошаговая реальная загрузка уровня (один этап на кадр). */
    app_load_progress load_progress;
    uint8_t load_need_level;
    uint8_t load_gl_ready;
    uint32_t load_level_id;
    uint32_t load_preset_id;
    uint32_t load_level_gpu_id;
    char load_level_path[4096];
    char load_preset_path[4096];
    uint8_t *load_bytes;
    size_t load_size;
    rr_level_gpu *load_level;
    cp_desc load_desc;
    mt_preset_video_link load_pvl;
    mt_vl_home load_home;
    fc_config load_fcfg;
    cp_world *load_world;

    /* T-098/T-114: графика/окно/OSD/HUD/VTX и live-применение настроек. */
    mt_app_window *win;
    mt_app_gl *gl;
    int rr_ready;
    int gl_ready_now;
    int vsync_eff;
    ui_gfx_settings applied_gfx;
    ui_vtx_settings applied_vtx;
    int last_osd_visible;
    uint32_t osd_palette_state;
    uint32_t gfx_applied_rev;
    int gfx_preset_logged;
    int gfx_first_run;
    int gfx_gpu_tier;
    char gfx_gpu_vendor[128];
    char gfx_gpu_renderer[128];
    uint8_t applied_camera_profile;
    int applied_post_valid;
    uint8_t applied_post_enabled;
    uint8_t applied_post_passes;
    uint8_t applied_post_effects;
    uint8_t applied_vis_mode;
    float applied_vis_contrast;
    float applied_vis_presharp;
    uint8_t applied_quality;
    int applied_scale_pct;
    /* T-098 Q13: PID/рейты Betaflight (bf-версия), асинхронный MSP-запрос. */
    int bf_msp_requested;
    uint8_t bf_have_pid;
    uint8_t bf_have_rates;
    char bf_pid_str[48];
    char bf_rates_str[32];
    uint8_t bf_pid_raw[9];
    uint8_t bf_rc_rates[3];
    uint8_t bf_srates[3];
    uint8_t bf_msp_buf[1024];
    size_t bf_msp_len;
    int sim_minimized; /* T-147: headless-сценарий «окно свёрнуто» */
} app_ctx;

static void app_hid_safe_rc(mt_rc_frame *rf);
static void app_hid_calibration_reload(app_ctx *ctx, int log_loaded);
static void app_fail_flight_start(app_ctx *ctx);

/* T-148: «пользователь в меню» — любой экран кроме FLIGHT, а также открытая
 * модалка поверх экрана. В меню полностью отключаются рендер сцены уровня и
 * полётный тик/управление (UI/меню остаются работоспособны). */
static int app_menu_active(const app_ctx *ctx) {
    if (!ctx || !ctx->ui || !ctx->ui_ready)
        return 0;
    if (ctx->load_progress.active)
        return 1;
    if (ctx->uist.screen != UI_SCREEN_FLIGHT)
        return 1;
    if (ctx->uist.modal != (uint8_t)UI_MODAL_NONE)
        return 1;
    if ((ctx->uist.flags & UI_STATE_FLAG_MODAL_OPEN) != 0u)
        return 1;
    return 0;
}

static void app_log_render_mode(app_ctx *ctx, int in_menu, int frame_no) {
    ui_screen scr = ctx->uist.screen;
    uint8_t modal = ctx->uist.modal;
    if (ctx->render_mode_valid && ctx->last_render_menu == in_menu &&
        (!in_menu || (ctx->last_render_screen == scr && ctx->last_render_modal == modal)))
        return;
    ctx->render_mode_valid = 1;
    ctx->last_render_menu = in_menu;
    ctx->last_render_screen = scr;
    ctx->last_render_modal = modal;
    printf("mt_app: RENDER_MODE scene=%d menu=%d screen=%s modal=%u frame=%d\n",
           in_menu ? 0 : 1, in_menu ? 1 : 0, ui_screen_id(scr), (unsigned)modal, frame_no);
}

/* ------------------------------------------------------------- utilities */

static void err_msg(const char *tag, const char *fmt, ...) {
    va_list ap;
    fprintf(stderr, "error: %s: ", tag);
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
}

static int f32_finite(float v) {
    uint32_t u;
    memcpy(&u, &v, sizeof(u));
    return (u & 0x7F800000u) != 0x7F800000u;
}

static int vec3_finite(mt_vec3 v) {
    return f32_finite(v.x) && f32_finite(v.y) && f32_finite(v.z);
}

static int quat_finite(mt_quat q) {
    return f32_finite(q.x) && f32_finite(q.y) && f32_finite(q.z) && f32_finite(q.w);
}

static int parse_int_arg(const char *s, int lo, int hi, int *out) {
    char *end = NULL;
    long v;
    if (!s || !*s || !out)
        return 0;
    v = strtol(s, &end, 10);
    if (end == s || *end != '\0')
        return 0;
    if (v < (long)lo || v > (long)hi)
        return 0;
    *out = (int)v;
    return 1;
}

static uint8_t *slurp_file(const char *path, size_t *out_len) {
    FILE *f = fopen(path, "rb");
    long sz;
    uint8_t *buf;
    size_t rd;
    if (!f)
        return NULL;
    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        return NULL;
    }
    sz = ftell(f);
    if (sz < 0) {
        fclose(f);
        return NULL;
    }
    if (fseek(f, 0, SEEK_SET) != 0) {
        fclose(f);
        return NULL;
    }
    buf = (uint8_t *)malloc((size_t)sz + 1u);
    if (!buf) {
        fclose(f);
        return NULL;
    }
    rd = fread(buf, 1u, (size_t)sz, f);
    fclose(f);
    if (rd != (size_t)sz) {
        free(buf);
        return NULL;
    }
    buf[sz] = 0u;
    if (out_len)
        *out_len = (size_t)sz;
    return buf;
}

static int file_exists(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f)
        return 0;
    fclose(f);
    return 1;
}

/* ------------------------------------------------------ T-098: settings glue */

static void app_update_drone_info(app_ctx *ctx) {
    ui_drone_info info;
    double mass_g;
    const char *tw = "";
    if (!ctx->ui || !ctx->ui_ready)
        return;
    memset(&info, 0, sizeof(info));
    {
        int dbm = (int)(ctx->scene.pvl.tx_power_dbm + 0.5f);
        if (dbm < 23)
            dbm = 23;
        if (dbm > 30)
            dbm = 30;
        if (dbm != 23 && dbm != 27 && dbm != 30) {
            if (dbm < 25)
                dbm = 23;
            else if (dbm < 29)
                dbm = 27;
            else
                dbm = 30;
        }
        info.vtx_preset_dbm = (uint8_t)dbm;
    }
    snprintf(info.antenna, sizeof(info.antenna), "RHCP %.0f dBi",
             (double)ctx->scene.pvl.tx_gain_dbi);
    snprintf(info.frequency, sizeof(info.frequency), "%.0f MHz", (double)ctx->scene.pvl.freq_mhz);
    mass_g = ((double)ctx->desc.body.dry_mass_kg + (double)ctx->desc.body.battery_mass_kg) * 1000.0;
    if (ctx->uist.drone_preset_id == 0u)
        tw = " · ≈5.6";
    else if (ctx->uist.drone_preset_id == 1u)
        tw = " · 9.3";
    else if (ctx->uist.drone_preset_id == 2u)
        tw = " · ≈5.2";
    snprintf(info.mass_tw, sizeof(info.mass_tw), "%.0f g%s", mass_g, tw);
    info.has_info = 1u;
    if (ctx->bf_have_pid) {
        int n = snprintf(info.pid_rates, sizeof(info.pid_rates), "%u/%u/%u,%u/%u/%u,%u/%u/%u",
                         (unsigned)ctx->bf_pid_raw[0], (unsigned)ctx->bf_pid_raw[1],
                         (unsigned)ctx->bf_pid_raw[2], (unsigned)ctx->bf_pid_raw[3],
                         (unsigned)ctx->bf_pid_raw[4], (unsigned)ctx->bf_pid_raw[5],
                         (unsigned)ctx->bf_pid_raw[6], (unsigned)ctx->bf_pid_raw[7],
                         (unsigned)ctx->bf_pid_raw[8]);
        if (n > 0 && (size_t)n < sizeof(info.pid_rates) && ctx->bf_have_rates) {
            snprintf(info.pid_rates + n, sizeof(info.pid_rates) - (size_t)n, ";%u/%u/%u;%u/%u/%u",
                     (unsigned)ctx->bf_rc_rates[0], (unsigned)ctx->bf_rc_rates[1],
                     (unsigned)ctx->bf_rc_rates[2], (unsigned)ctx->bf_srates[0],
                     (unsigned)ctx->bf_srates[1], (unsigned)ctx->bf_srates[2]);
        }
        info.pid_valid = 1u;
    }
    ui_drone_info_set(ctx->ui, &info);
}

static void app_apply_vtx_power(app_ctx *ctx) {
    ui_vtx_settings vx;
    if (ctx->ui && ctx->ui_ready) {
        ui_vtx_get(ctx->ui, &vx);
        ctx->settings.vtx = vx;
        ctx->applied_vtx = vx;
        ctx->scene.vl_cfg.link.tx_power_dbm = (float)vx.vtx_power_dbm;
    } else {
        ctx->scene.vl_cfg.link.tx_power_dbm = ctx->scene.pvl.tx_power_dbm;
    }
}

static uint32_t app_scale_rgba_alpha(uint32_t rgba, uint32_t pct) {
    uint32_t a = (rgba >> 24) & 0xffu;
    uint32_t na = (a * pct) / 80u;
    if (na > 255u)
        na = 255u;
    return (rgba & 0x00ffffffu) | (na << 24);
}

static void app_apply_osd_palette(app_ctx *ctx) {
    uint32_t pct = (uint32_t)ctx->applied_gfx.osd_alpha_pct;
    if (pct > 100u)
        pct = 100u;
    rr_osd_set_palette(app_scale_rgba_alpha(0xFFFAF5F2u, pct),
                       app_scale_rgba_alpha(0xE6140E0Bu, pct),
                       app_scale_rgba_alpha(0xB3BDA79Au, pct));
}

#ifdef MT_FC_BACKEND_BETAFLIGHT
static size_t app_msp_v1_req(uint8_t cmd, uint8_t out[6]) {
    out[0] = '$';
    out[1] = 'M';
    out[2] = '<';
    out[3] = 0u;
    out[4] = cmd;
    out[5] = (uint8_t)(cmd & 0xffu);
    return 6u;
}
#endif

static void app_bf_request_info(app_ctx *ctx) {
#ifdef MT_FC_BACKEND_BETAFLIGHT
    /* T-147: при запущенном мосте VCP принадлежит Configurator'у; не
     * подмешиваем служебные MSP_PID/MSP_RC_TUNING в его поток. */
    if (ctx && ctx->bf_bridge && app_bf_bridge_is_running(ctx->bf_bridge))
        return;
#endif
    ctx->bf_have_pid = 0u;
    ctx->bf_have_rates = 0u;
    ctx->bf_pid_str[0] = '\0';
    ctx->bf_rates_str[0] = '\0';
    ctx->bf_msp_len = 0u;
    ctx->bf_msp_requested = 0;
#ifdef MT_FC_BACKEND_BETAFLIGHT
    if (ctx->sim.fc) {
        uint8_t req[6];
        (void)fc_msp_rx(ctx->sim.fc, req, app_msp_v1_req(112u, req)); /* MSP_PID */
        (void)fc_msp_rx(ctx->sim.fc, req, app_msp_v1_req(111u, req)); /* MSP_RC_TUNING */
        ctx->bf_msp_requested = 1;
    }
#else
    (void)ctx;
#endif
}

static void app_bf_poll_info(app_ctx *ctx) {
#ifdef MT_FC_BACKEND_BETAFLIGHT
    size_t pos = 0u;
    int changed = 0;
    if (ctx->bf_bridge && app_bf_bridge_is_running(ctx->bf_bridge))
        return;
    if (!ctx->bf_msp_requested || !ctx->sim.fc)
        return;
    for (;;) {
        size_t got;
        if (ctx->bf_msp_len >= sizeof(ctx->bf_msp_buf))
            break;
        got = fc_msp_poll(ctx->sim.fc, ctx->bf_msp_buf + ctx->bf_msp_len,
                          sizeof(ctx->bf_msp_buf) - ctx->bf_msp_len);
        if (got == 0u)
            break;
        ctx->bf_msp_len += got;
    }
    while (pos + 6u <= ctx->bf_msp_len) {
        const uint8_t *f = ctx->bf_msp_buf + pos;
        size_t plen, flen, k;
        uint8_t crc = 0u;
        if (f[0] != '$' || f[1] != 'M' || (f[2] != '>' && f[2] != '!')) {
            pos++;
            continue;
        }
        plen = (size_t)f[3];
        flen = 6u + plen;
        if (pos + flen > ctx->bf_msp_len)
            break;
        for (k = 3u; k < 5u + plen; k++)
            crc ^= f[k];
        if (f[2] != '>' || crc != f[5u + plen]) {
            pos += flen;
            continue;
        }
        if (f[4] == 112u && plen >= 9u) {
            int i;
            for (i = 0; i < 9; i++)
                ctx->bf_pid_raw[i] = f[5u + (size_t)i];
            ctx->bf_have_pid = 1u;
            changed = 1;
        } else if (f[4] == 111u && plen >= 14u) {
            ctx->bf_rc_rates[0] = f[5u + 0u];
            ctx->bf_rc_rates[1] = f[5u + 12u];
            ctx->bf_rc_rates[2] = f[5u + 11u];
            ctx->bf_srates[0] = f[5u + 2u];
            ctx->bf_srates[1] = f[5u + 3u];
            ctx->bf_srates[2] = f[5u + 4u];
            ctx->bf_have_rates = 1u;
            changed = 1;
        }
        pos += flen;
    }
    if (pos > 0u) {
        memmove(ctx->bf_msp_buf, ctx->bf_msp_buf + pos, ctx->bf_msp_len - pos);
        ctx->bf_msp_len -= pos;
    }
    if (changed) {
        if (ctx->bf_have_pid) {
            snprintf(ctx->bf_pid_str, sizeof(ctx->bf_pid_str), "%u/%u/%u,%u/%u/%u,%u/%u/%u",
                     (unsigned)ctx->bf_pid_raw[0], (unsigned)ctx->bf_pid_raw[1],
                     (unsigned)ctx->bf_pid_raw[2], (unsigned)ctx->bf_pid_raw[3],
                     (unsigned)ctx->bf_pid_raw[4], (unsigned)ctx->bf_pid_raw[5],
                     (unsigned)ctx->bf_pid_raw[6], (unsigned)ctx->bf_pid_raw[7],
                     (unsigned)ctx->bf_pid_raw[8]);
        }
        if (ctx->bf_have_rates) {
            snprintf(ctx->bf_rates_str, sizeof(ctx->bf_rates_str), "%u/%u/%u,%u/%u/%u",
                     (unsigned)ctx->bf_rc_rates[0], (unsigned)ctx->bf_rc_rates[1],
                     (unsigned)ctx->bf_rc_rates[2], (unsigned)ctx->bf_srates[0],
                     (unsigned)ctx->bf_srates[1], (unsigned)ctx->bf_srates[2]);
        }
        app_update_drone_info(ctx);
        if (ctx->bf_have_pid && ctx->bf_have_rates)
            printf("mt_app: BF_PID pids=%s rates=%s\n", ctx->bf_pid_str, ctx->bf_rates_str);
    }
#else
    (void)ctx;
#endif
}

/* T-148/T-147: в меню/фоне, когда sim_step_tick/fc_step не идут (загрузка,
 * пауза, MAIN/LEVELS/SETTINGS/OSD-меню и т.п.), обслуживаем только служебный
 * MSP-запрос UI (PID/рейты для вкладки «Дрон/VTX») через fc_msp_service():
 * без полётного тика, HID, физики и рендера сцены. */
static void app_bf_service_ui_msp(app_ctx *ctx) {
#ifdef MT_FC_BACKEND_BETAFLIGHT
    if (!ctx || !ctx->sim.fc || !ctx->bf_msp_requested)
        return;
    if (ctx->bf_have_pid && ctx->bf_have_rates)
        return;
    if (ctx->bf_bridge && app_bf_bridge_is_running(ctx->bf_bridge))
        return;
    if (fc_msp_service(ctx->sim.fc))
        ctx->sim.fcout.status_flags |= FC_STATUS_REBOOT_REQUIRED;
#else
    (void)ctx;
#endif
}

#ifdef MT_FC_BACKEND_BETAFLIGHT
/* T-147: NVM BF Configurator в workspace — settings_bf_nvm.bin рядом с
 * settings_ui.json (атомарная запись .tmp -> rename). Отключается вместе с
 * настройками приложения (--no-save; headless без явного --settings). */
#define APP_BF_NVM_FILE "settings_bf_nvm.bin"
static char g_bf_nvm_path[1100];
static int g_bf_nvm_enabled;

static int app_bf_nvm_derive_path(const char *settings_path, char *out, size_t cap) {
    const char *s1;
    const char *s2;
    const char *sep;
    size_t n;
    if (!out || cap == 0u)
        return 0;
    if (!settings_path || settings_path[0] == '\0')
        settings_path = MT_DEFAULT_SETTINGS;
    s1 = strrchr(settings_path, '/');
    s2 = strrchr(settings_path, '\\');
    sep = (s1 && (!s2 || s1 > s2)) ? s1 : s2;
    if (!sep)
        return snprintf(out, cap, "%s", APP_BF_NVM_FILE) < (int)cap;
    n = (size_t)(sep - settings_path) + 1u;
    if (n + strlen(APP_BF_NVM_FILE) + 1u > cap)
        return 0;
    memcpy(out, settings_path, n);
    memcpy(out + n, APP_BF_NVM_FILE, strlen(APP_BF_NVM_FILE) + 1u);
    return 1;
}

static int app_bf_nvm_load_cb(void *user, uint8_t *out, size_t cap, size_t *out_len) {
    FILE *f;
    size_t n;
    (void)user;
    if (!g_bf_nvm_enabled || !g_bf_nvm_path[0] || !out || !out_len || cap == 0u)
        return 0;
    f = fopen(g_bf_nvm_path, "rb");
    if (!f)
        return 0;
    n = fread(out, 1u, cap, f);
    if (ferror(f)) {
        fclose(f);
        return -1;
    }
    fclose(f);
    if (n == 0u)
        return 0;
    *out_len = n;
    printf("mt_app: BF_NVM_LOAD path=%s bytes=%u\n", g_bf_nvm_path, (unsigned)n);
    return 1;
}

static int app_bf_nvm_store_cb(void *user, const uint8_t *data, size_t len) {
    char tmp[1200];
    FILE *f;
    int ok = 0;
    (void)user;
    if (!g_bf_nvm_enabled || !g_bf_nvm_path[0] || !data || len == 0u)
        return -1;
    if (snprintf(tmp, sizeof(tmp), "%s.tmp", g_bf_nvm_path) >= (int)sizeof(tmp))
        return -1;
    f = fopen(tmp, "wb");
    if (f) {
        const int wrote = (fwrite(data, 1u, len, f) == len);
        const int flushed = (fflush(f) == 0);
        const int closed = (fclose(f) == 0);
        if (wrote && flushed && closed) {
            (void)remove(g_bf_nvm_path);
            if (rename(tmp, g_bf_nvm_path) == 0)
                ok = 1;
        }
    }
    if (!ok)
        (void)remove(tmp);
    printf("mt_app: BF_NVM_SAVED path=%s bytes=%u ok=%d\n", g_bf_nvm_path, (unsigned)len,
           ok);
    return ok ? 0 : -1;
}

static void app_bf_nvm_configure(const app_options *o) {
    fc_nvm_backend nb;
    const int disabled = (o->no_save || (o->headless && !o->settings_explicit)) ? 1 : 0;
    g_bf_nvm_path[0] = '\0';
    g_bf_nvm_enabled = 0;
    memset(&nb, 0, sizeof(nb));
    if (!disabled && o->settings_path &&
        app_bf_nvm_derive_path(o->settings_path, g_bf_nvm_path, sizeof(g_bf_nvm_path))) {
        g_bf_nvm_enabled = 1;
        nb.user = NULL;
        nb.load = app_bf_nvm_load_cb;
        nb.store = app_bf_nvm_store_cb;
        fc_nvm_set_backend(&nb);
        printf("mt_app: BF_NVM path=%s enabled=1\n", g_bf_nvm_path);
    } else {
        fc_nvm_set_backend(NULL);
        printf("mt_app: BF_NVM enabled=0\n");
    }
}
#endif

static int app_vis_has_contrast(int mode) {
    return mode == (int)APP_VIS_CONTRAST || mode == (int)APP_VIS_CONTRAST_PRESHARP;
}

static int app_vis_has_presharp(int mode) {
    return mode == (int)APP_VIS_PRESHARP || mode == (int)APP_VIS_CONTRAST_PRESHARP;
}

static void app_gfx_compute_visibility(app_ctx *ctx, const ui_gfx_settings *g, int with_cli) {
    app_options *o = &ctx->opt;
    int mode = (int)(g->vis_mode % UI_GFX_VIS_COUNT);
    double contrast = (double)g->vis_contrast;
    double presharp = (double)g->vis_presharp;
    if (with_cli) {
        if (o->visibility_mode_set)
            mode = (int)o->visibility_mode;
        if (o->visibility_strength_set) {
            if (app_vis_has_contrast(mode) && !o->visibility_contrast_set)
                contrast = o->visibility_strength;
            if (app_vis_has_presharp(mode) && !o->visibility_presharp_set)
                presharp = o->visibility_strength;
        }
        if (o->visibility_contrast_set)
            contrast = o->visibility_contrast_strength;
        if (o->visibility_presharp_set)
            presharp = o->visibility_presharp_strength;
    }
    o->visibility_mode = (app_visibility_mode)mode;
    o->visibility_contrast_strength = contrast;
    o->visibility_presharp_strength = presharp;
}

static void app_apply_camera_profile(app_ctx *ctx, uint8_t profile) {
    static const mt_cam_profile_id ids[5] = {
        MT_CAM_PROFILE_P1_RATEL2, MT_CAM_PROFILE_P2_PREDATOR5_M8,
        MT_CAM_PROFILE_P3_PHOENIX2_SP_V3_43, MT_CAM_PROFILE_P4_TOOTHLESS2_43,
        MT_CAM_PROFILE_P5_ANT};
    const mt_cam_profile_info *info;
    uint8_t idx = (uint8_t)(profile % 5u);
    if (ctx->applied_camera_profile == idx) {
        (void)mt_cam_profile_fill(ids[idx], &ctx->scene.lens);
        return;
    }
    if (mt_cam_profile_fill(ids[idx], &ctx->scene.lens) == MT_OK) {
        ctx->applied_camera_profile = idx;
        info = mt_cam_profile_get_info(ids[idx]);
        printf("mt_app: CAMERA_PROFILE index=%u id=%s hfov=%.2f vfov=%.2f k1=%.4f k2=%.4f\n",
               (unsigned)idx, info ? info->id_str : "?", (double)ctx->scene.lens.hfov_eff_deg,
               (double)ctx->scene.lens.vfov_eff_deg, (double)ctx->scene.lens.k1,
               (double)ctx->scene.lens.k2);
    }
}

static void app_gfx_apply_render(app_ctx *ctx) {
    const ui_gfx_settings *g = &ctx->applied_gfx;
    ctx->scene.vl_cfg.feature_mask =
        mt_post_feature_mask((mt_post_profile)(g->quality % UI_GFX_QUALITY_COUNT));
    ctx->opt.quality_current = (uint8_t)(g->quality % UI_GFX_QUALITY_COUNT);
    if (!ctx->rr_ready || !ctx->gl_ready_now)
        return;
    {
        rr__post_controls pc;
        rr_status st;
        memset(&pc, 0, sizeof(pc));
        pc.struct_size = (uint32_t)sizeof(pc);
        pc.enabled = g->post_enabled ? 1u : 0u;
        pc.passes = (uint32_t)(g->post_passes & UI_GFX_POST_PASS_ALL);
        pc.effects = (uint32_t)(g->post_effects & UI_GFX_POST_FX_ALL);
        st = rr__core_post_controls_set(&pc);
        if (st != RR_OK)
            err_msg("MT-E-RENDER", "post controls rejected: %s", rr_last_error());
        ctx->applied_post_enabled = pc.enabled;
        ctx->applied_post_passes = (uint8_t)pc.passes;
        ctx->applied_post_effects = (uint8_t)pc.effects;
        ctx->applied_post_valid = 1;
    }
    {
        rr__visibility_controls vc;
        rr_status st;
        uint8_t mode = (uint8_t)ctx->opt.visibility_mode;
        memset(&vc, 0, sizeof(vc));
        vc.struct_size = (uint32_t)sizeof(vc);
        vc.enabled = (mode != (uint8_t)APP_VIS_OFF) ? 1u : 0u;
        vc.contrast_strength =
            app_vis_has_contrast(mode) ? (float)ctx->opt.visibility_contrast_strength : 0.0f;
        vc.presharp_strength =
            app_vis_has_presharp(mode) ? (float)ctx->opt.visibility_presharp_strength : 0.0f;
        st = rr__core_visibility_controls_set(&vc);
        if (st != RR_OK)
            err_msg("MT-E-RENDER", "visibility controls rejected: %s", rr_last_error());
        ctx->applied_vis_mode = mode;
        ctx->applied_vis_contrast = vc.contrast_strength;
        ctx->applied_vis_presharp = vc.presharp_strength;
    }
    {
        rr_status st = rr__core_graphics_apply((rr_quality)(g->quality % UI_GFX_QUALITY_COUNT),
                                               (int32_t)ctx->opt.internal_scale_pct);
        if (st != RR_OK)
            err_msg("MT-E-RENDER", "graphics apply rejected: %s", rr_last_error());
        ctx->applied_quality = (uint8_t)(g->quality % UI_GFX_QUALITY_COUNT);
        ctx->applied_scale_pct = ctx->opt.internal_scale_pct;
    }
}

static void app_gfx_log_applied(app_ctx *ctx, const char *reason) {
    const ui_gfx_settings *g = &ctx->applied_gfx;
    int rw = 1280, rh = 720;
    (void)ui_gfx_resolution_get(g->resolution_idx, &rw, &rh);
    printf("mt_app: GFX_APPLIED reason=%s preset=%s base=%s custom=%d scale=%d quality=%s "
           "post=%u passes=%u effects=%u visibility=%s vis_contrast=%.3f vis_presharp=%.3f "
           "window_mode=%s res=%dx%d vsync=%d hud=%u osd=%u osd_mode=%s hud_scale=%u "
           "osd_alpha=%u camera=%u\n",
           reason ? reason : "-", ui_gfx_preset_name(g->preset),
           ui_gfx_preset_name(g->base_preset < 7u ? g->base_preset : 0u),
           g->preset == UI_GFX_PRESET_CUSTOM ? 1 : 0, ctx->opt.internal_scale_pct,
           ui_gfx_quality_name(g->quality), (unsigned)g->post_enabled,
           (unsigned)(g->post_passes & UI_GFX_POST_PASS_ALL),
           (unsigned)(g->post_effects & UI_GFX_POST_FX_ALL),
           ui_gfx_vis_mode_name((uint8_t)ctx->opt.visibility_mode),
           (double)ctx->opt.visibility_contrast_strength,
           (double)ctx->opt.visibility_presharp_strength, ui_gfx_window_mode_name(g->window_mode),
           rw, rh, g->vsync ? 1 : 0, (unsigned)g->hud, (unsigned)g->osd,
           g->osd_readable ? "readable" : "realistic", (unsigned)g->hud_scale_pct,
           (unsigned)g->osd_alpha_pct, (unsigned)g->camera_profile);
}

static void app_gfx_log_notes(app_ctx *ctx) {
    const char *keys[8];
    const ui_gfx_settings *g = &ctx->applied_gfx;
    int n;
    int i;
    n = ui_gfx_note_keys(g, (uint8_t)ctx->gfx_gpu_tier, ctx->gfx_first_run, keys, 8);
    for (i = 0; i < n; i++)
        printf("mt_app: GFX_NOTE key=%s\n", keys[i]);
    if (ctx->gfx_first_run) {
        printf("mt_app: GFX_FIRST_RUN preset=%s hint=1\n", ui_gfx_preset_name(g->preset));
        printf("mt_app: GFX_TIP key=%s\n", ui_gfx_preset_tip_key(g->preset));
    }
    if (g->preset == UI_GFX_PRESET_CUSTOM)
        printf("mt_app: GFX_CUSTOM base=%s\n",
               ui_gfx_preset_name(g->base_preset < 7u ? g->base_preset : 0u));
    if (g->preset >= 4u && g->preset < 7u)
        printf("mt_app: GFX_WARNING preset=%s gpu=%s manual=1\n", ui_gfx_preset_name(g->preset),
               app_graphics_gpu_tier_name(ctx->gfx_gpu_tier));
}

static void app_sync_gfx_from_ui(app_ctx *ctx) {
    ui_gfx_settings g;
    ui_vtx_settings vx;
    if (!ctx->ui || !ctx->ui_ready)
        return;
    ui_gfx_get(ctx->ui, &g);
    ui_vtx_get(ctx->ui, &vx);
    if (memcmp(&g, &ctx->applied_gfx, sizeof(g)) != 0) {
        uint8_t old_preset = ctx->applied_gfx.preset;
        ctx->applied_gfx = g;
        ctx->settings.gfx = g;
        ctx->settings.s.hud_scale_pct = g.hud_scale_pct;
        ctx->settings.s.osd_alpha_pct = g.osd_alpha_pct;
        ctx->opt.internal_scale_pct = (int)g.internal_scale_pct;
        ctx->opt.vsync = g.vsync ? 1 : 0;
        app_gfx_compute_visibility(ctx, &g, 0);
        app_apply_camera_profile(ctx, g.camera_profile);
        app_gfx_apply_render(ctx);
        if (ctx->gl && ctx->gl_ready_now) {
            mt_app_gl_set_vsync(ctx->gl, g.vsync ? 1 : 0);
            ctx->vsync_eff = mt_app_gl_vsync(ctx->gl);
        }
        if (ctx->rr_ready && ctx->gl_ready_now &&
            ctx->applied_gfx.osd_alpha_pct != (uint8_t)ctx->osd_palette_state) {
            ctx->osd_palette_state = (uint32_t)ctx->applied_gfx.osd_alpha_pct;
            app_apply_osd_palette(ctx);
        }
        if (ctx->gfx_first_run) {
            ctx->gfx_first_run = 0;
            ui_gfx_set_first_run(ctx->ui, 0);
        }
        ctx->gfx_applied_rev++;
        app_gfx_log_applied(ctx, "ui");
        if (g.preset != old_preset || g.preset == UI_GFX_PRESET_CUSTOM)
            app_gfx_log_notes(ctx);
    }
    if (memcmp(&vx, &ctx->applied_vtx, sizeof(vx)) != 0) {
        ctx->applied_vtx = vx;
        ctx->settings.vtx = vx;
        app_apply_vtx_power(ctx);
        printf("mt_app: VTX_POWER dbm=%u override=%u\n", (unsigned)vx.vtx_power_dbm,
               (unsigned)vx.vtx_power_override);
    }
}

/* ----------------------------------------------------------- scenario keys */

typedef struct {
    int16_t frame;
    uint8_t code;
    uint8_t pressed;
} scen_key;

static const scen_key g_keys_stage4[] = {
    {10, MT_APP_KEY_CONFIRM, 1},  {11, MT_APP_KEY_CONFIRM, 0}, {16, MT_APP_KEY_RIGHT, 1},
    {17, MT_APP_KEY_RIGHT, 0},    {20, MT_APP_KEY_LEFT, 1},    {21, MT_APP_KEY_LEFT, 0},
    {24, MT_APP_KEY_DOWN, 1},     {25, MT_APP_KEY_DOWN, 0},    {28, MT_APP_KEY_UP, 1},
    {29, MT_APP_KEY_UP, 0},       {32, MT_APP_KEY_CONFIRM, 1}, {33, MT_APP_KEY_CONFIRM, 0},
    {105, MT_APP_KEY_PAUSE, 1},   {106, MT_APP_KEY_PAUSE, 0},  {112, MT_APP_KEY_DOWN, 1},
    {113, MT_APP_KEY_DOWN, 0},    {114, MT_APP_KEY_DOWN, 1},   {115, MT_APP_KEY_DOWN, 0},
    {116, MT_APP_KEY_DOWN, 1},    {117, MT_APP_KEY_DOWN, 0},   {118, MT_APP_KEY_CONFIRM, 1},
    {119, MT_APP_KEY_CONFIRM, 0}, {126, MT_APP_KEY_RIGHT, 1},  {127, MT_APP_KEY_RIGHT, 0},
    {128, MT_APP_KEY_CONFIRM, 1}, {129, MT_APP_KEY_CONFIRM, 0}};

static const scen_key g_keys_bando[] = {
    {10, MT_APP_KEY_CONFIRM, 1}, {11, MT_APP_KEY_CONFIRM, 0},  {16, MT_APP_KEY_LEFT, 1},
    {17, MT_APP_KEY_LEFT, 0},    {20, MT_APP_KEY_DOWN, 1},     {21, MT_APP_KEY_DOWN, 0},
    {24, MT_APP_KEY_CONFIRM, 1}, {25, MT_APP_KEY_CONFIRM, 0},  {98, MT_APP_KEY_PAUSE, 1},
    {99, MT_APP_KEY_PAUSE, 0},   {104, MT_APP_KEY_DOWN, 1},    {105, MT_APP_KEY_DOWN, 0},
    {106, MT_APP_KEY_DOWN, 1},   {107, MT_APP_KEY_DOWN, 0},    {108, MT_APP_KEY_DOWN, 1},
    {109, MT_APP_KEY_DOWN, 0},   {110, MT_APP_KEY_CONFIRM, 1}, {111, MT_APP_KEY_CONFIRM, 0},
    {114, MT_APP_KEY_RIGHT, 1},  {115, MT_APP_KEY_RIGHT, 0},   {116, MT_APP_KEY_CONFIRM, 1},
    {117, MT_APP_KEY_CONFIRM, 0}};

static const scen_key g_keys_settings[] = {
    {5, MT_APP_KEY_DOWN, 1},      {6, MT_APP_KEY_DOWN, 0},      {7, MT_APP_KEY_CONFIRM, 1},
    {8, MT_APP_KEY_CONFIRM, 0},   {12, MT_APP_KEY_RIGHT, 1},    {13, MT_APP_KEY_RIGHT, 0},
    {16, MT_APP_KEY_DOWN, 1},     {17, MT_APP_KEY_DOWN, 0},     {18, MT_APP_KEY_RIGHT, 1},
    {19, MT_APP_KEY_RIGHT, 0},    {22, MT_APP_KEY_DOWN, 1},     {23, MT_APP_KEY_DOWN, 0},
    {24, MT_APP_KEY_RIGHT, 1},    {25, MT_APP_KEY_RIGHT, 0},    {28, MT_APP_KEY_DOWN, 1},
    {29, MT_APP_KEY_DOWN, 0},     {30, MT_APP_KEY_RIGHT, 1},    {31, MT_APP_KEY_RIGHT, 0},
    {34, MT_APP_KEY_DOWN, 1},     {35, MT_APP_KEY_DOWN, 0},     {36, MT_APP_KEY_RIGHT, 1},
    {37, MT_APP_KEY_RIGHT, 0},    {40, MT_APP_KEY_TAB_NEXT, 1}, {41, MT_APP_KEY_TAB_NEXT, 0},
    {44, MT_APP_KEY_TAB_NEXT, 1}, {45, MT_APP_KEY_TAB_NEXT, 0}, {48, MT_APP_KEY_DOWN, 1},
    {49, MT_APP_KEY_DOWN, 0},     {52, MT_APP_KEY_RIGHT, 1},    {53, MT_APP_KEY_RIGHT, 0},
    {58, MT_APP_KEY_BACK, 1},     {59, MT_APP_KEY_BACK, 0},     {62, MT_APP_KEY_BACK, 1},
    {63, MT_APP_KEY_BACK, 0}};

#define SCEN_KEY_PAIR(f, c) {(f), (c), 1}, {(f) + 1, (c), 0}

/* T-114: сценарий «settings-gfx» — общие UI-настройки (FPS/индикаторы), затем
 * вкладка «Графика/Видео»: пресет Competitive, тонкая настройка масштаба ->
 * Custom, окно/разрешение/VSync (независимые), HUD/OSD/режим OSD/масштаб HUD/
 * прозрачность OSD, сохранение в settings_graphics.json. */
static const scen_key g_keys_settings_gfx[] = {
    SCEN_KEY_PAIR(5, MT_APP_KEY_DOWN),      SCEN_KEY_PAIR(7, MT_APP_KEY_CONFIRM),
    SCEN_KEY_PAIR(12, MT_APP_KEY_DOWN),     SCEN_KEY_PAIR(15, MT_APP_KEY_DOWN),
    SCEN_KEY_PAIR(18, MT_APP_KEY_DOWN),     SCEN_KEY_PAIR(21, MT_APP_KEY_RIGHT),
    SCEN_KEY_PAIR(24, MT_APP_KEY_DOWN),     SCEN_KEY_PAIR(27, MT_APP_KEY_RIGHT),
    SCEN_KEY_PAIR(31, MT_APP_KEY_TAB_NEXT), SCEN_KEY_PAIR(34, MT_APP_KEY_RIGHT),
    SCEN_KEY_PAIR(40, MT_APP_KEY_DOWN),     SCEN_KEY_PAIR(43, MT_APP_KEY_DOWN),
    SCEN_KEY_PAIR(46, MT_APP_KEY_RIGHT),    SCEN_KEY_PAIR(49, MT_APP_KEY_DOWN),
    SCEN_KEY_PAIR(52, MT_APP_KEY_DOWN),     SCEN_KEY_PAIR(55, MT_APP_KEY_DOWN),
    SCEN_KEY_PAIR(58, MT_APP_KEY_DOWN),     SCEN_KEY_PAIR(61, MT_APP_KEY_DOWN),
    SCEN_KEY_PAIR(64, MT_APP_KEY_DOWN),     SCEN_KEY_PAIR(67, MT_APP_KEY_DOWN),
    SCEN_KEY_PAIR(70, MT_APP_KEY_DOWN),     SCEN_KEY_PAIR(73, MT_APP_KEY_DOWN),
    SCEN_KEY_PAIR(76, MT_APP_KEY_DOWN),     SCEN_KEY_PAIR(79, MT_APP_KEY_DOWN),
    SCEN_KEY_PAIR(82, MT_APP_KEY_DOWN),     SCEN_KEY_PAIR(85, MT_APP_KEY_DOWN),
    SCEN_KEY_PAIR(88, MT_APP_KEY_DOWN),     SCEN_KEY_PAIR(91, MT_APP_KEY_RIGHT),
    SCEN_KEY_PAIR(94, MT_APP_KEY_DOWN),     SCEN_KEY_PAIR(97, MT_APP_KEY_RIGHT),
    SCEN_KEY_PAIR(100, MT_APP_KEY_DOWN),    SCEN_KEY_PAIR(103, MT_APP_KEY_RIGHT),
    SCEN_KEY_PAIR(106, MT_APP_KEY_DOWN),    SCEN_KEY_PAIR(109, MT_APP_KEY_RIGHT),
    SCEN_KEY_PAIR(112, MT_APP_KEY_DOWN),    SCEN_KEY_PAIR(115, MT_APP_KEY_RIGHT),
    SCEN_KEY_PAIR(118, MT_APP_KEY_DOWN),    SCEN_KEY_PAIR(121, MT_APP_KEY_RIGHT),
    SCEN_KEY_PAIR(124, MT_APP_KEY_DOWN),    SCEN_KEY_PAIR(127, MT_APP_KEY_RIGHT),
    SCEN_KEY_PAIR(130, MT_APP_KEY_DOWN),    SCEN_KEY_PAIR(133, MT_APP_KEY_RIGHT),
    SCEN_KEY_PAIR(138, MT_APP_KEY_BACK)};

/* T-114: сценарий «gfx-presets» — выбор Competitive, правка масштаба -> Custom,
 * сброс к пресету -> Competitive, ручной выбор Ultra (с предупреждением),
 * правка масштаба -> Custom (base Ultra), сохранение. */
static const scen_key g_keys_gfx_presets[] = {
    SCEN_KEY_PAIR(5, MT_APP_KEY_DOWN),      SCEN_KEY_PAIR(7, MT_APP_KEY_CONFIRM),
    SCEN_KEY_PAIR(12, MT_APP_KEY_TAB_NEXT), SCEN_KEY_PAIR(16, MT_APP_KEY_RIGHT),
    SCEN_KEY_PAIR(20, MT_APP_KEY_DOWN),     SCEN_KEY_PAIR(24, MT_APP_KEY_DOWN),
    SCEN_KEY_PAIR(28, MT_APP_KEY_RIGHT),    SCEN_KEY_PAIR(32, MT_APP_KEY_UP),
    SCEN_KEY_PAIR(36, MT_APP_KEY_CONFIRM),  SCEN_KEY_PAIR(40, MT_APP_KEY_UP),
    SCEN_KEY_PAIR(44, MT_APP_KEY_RIGHT),    SCEN_KEY_PAIR(48, MT_APP_KEY_RIGHT),
    SCEN_KEY_PAIR(52, MT_APP_KEY_RIGHT),    SCEN_KEY_PAIR(56, MT_APP_KEY_RIGHT),
    SCEN_KEY_PAIR(60, MT_APP_KEY_DOWN),     SCEN_KEY_PAIR(64, MT_APP_KEY_DOWN),
    SCEN_KEY_PAIR(68, MT_APP_KEY_RIGHT),    SCEN_KEY_PAIR(72, MT_APP_KEY_BACK),
    SCEN_KEY_PAIR(76, MT_APP_KEY_BACK)};
#undef SCEN_KEY_PAIR

static const scen_key g_keys_calib[] = {
    {5, MT_APP_KEY_DOWN, 1},
    {6, MT_APP_KEY_DOWN, 0},
    {7, MT_APP_KEY_CONFIRM, 1},
    {8, MT_APP_KEY_CONFIRM, 0},
    {12, MT_APP_KEY_TAB_NEXT, 1},
    {13, MT_APP_KEY_TAB_NEXT, 0},
    {16, MT_APP_KEY_TAB_NEXT, 1},
    {17, MT_APP_KEY_TAB_NEXT, 0},
    {20, MT_APP_KEY_DOWN, 1},
    {21, MT_APP_KEY_DOWN, 0},
    {22, MT_APP_KEY_DOWN, 1},
    {23, MT_APP_KEY_DOWN, 0},
    {24, MT_APP_KEY_CONFIRM, 1},
    {25, MT_APP_KEY_CONFIRM, 0},
    {28, MT_APP_KEY_CONFIRM, 1},
    {29, MT_APP_KEY_CONFIRM, 0},
    {34, MT_APP_KEY_CONFIRM, 1},
    {35, MT_APP_KEY_CONFIRM, 0},
    {46, MT_APP_KEY_CONFIRM, 1},
    {47, MT_APP_KEY_CONFIRM, 0},
    {136, MT_APP_KEY_CONFIRM, 1},
    {137, MT_APP_KEY_CONFIRM, 0},
    {138, MT_APP_KEY_RIGHT, 1},
    {139, MT_APP_KEY_RIGHT, 0},
    {140, MT_APP_KEY_DOWN, 1},
    {141, MT_APP_KEY_DOWN, 0},
    {142, MT_APP_KEY_RIGHT, 1},
    {143, MT_APP_KEY_RIGHT, 0},
    {144, MT_APP_KEY_CONFIRM, 1},
    {145, MT_APP_KEY_CONFIRM, 0},
    {150, MT_APP_KEY_CONFIRM, 1},
    {151, MT_APP_KEY_CONFIRM, 0},
    /* T-085: после калибровки настройки возвращаются на ту же вкладку «Ввод» и пункт
     * «Калибровка» (focus=2), поэтому для перехода к привязкам достаточно одного DOWN. */
    {158, MT_APP_KEY_DOWN, 1},
    {159, MT_APP_KEY_DOWN, 0},
    {164, MT_APP_KEY_CONFIRM, 1},
    {165, MT_APP_KEY_CONFIRM, 0},
    {174, MT_APP_KEY_CONFIRM, 1},
    {175, MT_APP_KEY_CONFIRM, 0},
    {180, MT_APP_KEY_BACK, 1},
    {181, MT_APP_KEY_BACK, 0},
    {184, MT_APP_KEY_BACK, 1},
    {185, MT_APP_KEY_BACK, 0}};

/* T-144: попытка старта полёта при неоткалиброванном пульте (MAIN -> LEVELS ->
 * CONFIRM): управление/старт блокируются, доступ к мастеру калибровки остаётся. */
static const scen_key g_keys_calblock[] = {
    {10, MT_APP_KEY_CONFIRM, 1}, {11, MT_APP_KEY_CONFIRM, 0}, {16, MT_APP_KEY_RIGHT, 1},
    {17, MT_APP_KEY_RIGHT, 0},   {20, MT_APP_KEY_LEFT, 1},    {21, MT_APP_KEY_LEFT, 0},
    {32, MT_APP_KEY_CONFIRM, 1}, {33, MT_APP_KEY_CONFIRM, 0}};

/* T-099: settings -> INPUT -> «Сбросить калибровку» (row 16) -> сохранить/назад. */
static const scen_key g_keys_calreset[] = {
    {5, MT_APP_KEY_DOWN, 1},      {6, MT_APP_KEY_DOWN, 0},      {7, MT_APP_KEY_CONFIRM, 1},
    {8, MT_APP_KEY_CONFIRM, 0},   {12, MT_APP_KEY_TAB_NEXT, 1}, {13, MT_APP_KEY_TAB_NEXT, 0},
    {16, MT_APP_KEY_TAB_NEXT, 1}, {17, MT_APP_KEY_TAB_NEXT, 0}, {20, MT_APP_KEY_DOWN, 1},
    {21, MT_APP_KEY_DOWN, 0},     {22, MT_APP_KEY_DOWN, 1},     {23, MT_APP_KEY_DOWN, 0},
    {24, MT_APP_KEY_DOWN, 1},     {25, MT_APP_KEY_DOWN, 0},     {26, MT_APP_KEY_DOWN, 1},
    {27, MT_APP_KEY_DOWN, 0},     {28, MT_APP_KEY_DOWN, 1},     {29, MT_APP_KEY_DOWN, 0},
    {30, MT_APP_KEY_DOWN, 1},     {31, MT_APP_KEY_DOWN, 0},     {32, MT_APP_KEY_DOWN, 1},
    {33, MT_APP_KEY_DOWN, 0},     {34, MT_APP_KEY_DOWN, 1},     {35, MT_APP_KEY_DOWN, 0},
    {36, MT_APP_KEY_DOWN, 1},     {37, MT_APP_KEY_DOWN, 0},     {38, MT_APP_KEY_DOWN, 1},
    {39, MT_APP_KEY_DOWN, 0},     {40, MT_APP_KEY_DOWN, 1},     {41, MT_APP_KEY_DOWN, 0},
    {42, MT_APP_KEY_DOWN, 1},     {43, MT_APP_KEY_DOWN, 0},     {44, MT_APP_KEY_DOWN, 1},
    {45, MT_APP_KEY_DOWN, 0},     {46, MT_APP_KEY_DOWN, 1},     {47, MT_APP_KEY_DOWN, 0},
    {48, MT_APP_KEY_DOWN, 1},     {49, MT_APP_KEY_DOWN, 0},     {50, MT_APP_KEY_DOWN, 1},
    {51, MT_APP_KEY_DOWN, 0},     {54, MT_APP_KEY_CONFIRM, 1},  {55, MT_APP_KEY_CONFIRM, 0},
    {64, MT_APP_KEY_BACK, 1},     {65, MT_APP_KEY_BACK, 0}};

/* T-100 (HR-002-8j1..8j4): привязки — фронт AUX4 вверх (AUX2 вниз игнорируется),
 * затем правка МИН/МАКС стрелками и сохранение HID-профиля. */
static const scen_key g_keys_bindings[] = {
    {5, MT_APP_KEY_DOWN, 1},       {6, MT_APP_KEY_DOWN, 0},       {7, MT_APP_KEY_CONFIRM, 1},
    {8, MT_APP_KEY_CONFIRM, 0},    {12, MT_APP_KEY_TAB_NEXT, 1},  {13, MT_APP_KEY_TAB_NEXT, 0},
    {16, MT_APP_KEY_TAB_NEXT, 1},  {17, MT_APP_KEY_TAB_NEXT, 0},  {20, MT_APP_KEY_DOWN, 1},
    {21, MT_APP_KEY_DOWN, 0},      {22, MT_APP_KEY_DOWN, 1},      {23, MT_APP_KEY_DOWN, 0},
    {24, MT_APP_KEY_DOWN, 1},      {25, MT_APP_KEY_DOWN, 0},      {28, MT_APP_KEY_CONFIRM, 1},
    {29, MT_APP_KEY_CONFIRM, 0},   {34, MT_APP_KEY_UP, 1},        {35, MT_APP_KEY_UP, 0},
    {38, MT_APP_KEY_CONFIRM, 1},   {39, MT_APP_KEY_CONFIRM, 0},   {110, MT_APP_KEY_RIGHT, 1},
    {111, MT_APP_KEY_RIGHT, 0},    {116, MT_APP_KEY_RIGHT, 1},    {117, MT_APP_KEY_RIGHT, 0},
    {122, MT_APP_KEY_TAB_NEXT, 1}, {123, MT_APP_KEY_TAB_NEXT, 0}, {128, MT_APP_KEY_LEFT, 1},
    {129, MT_APP_KEY_LEFT, 0},     {134, MT_APP_KEY_BACK, 1},     {135, MT_APP_KEY_BACK, 0},
    {140, MT_APP_KEY_BACK, 1},     {141, MT_APP_KEY_BACK, 0}};

/* T-149: MAIN -> LEVELS -> CONFIRM (LOAD_LEVEL|START_FLIGHT): прогресс
 * реальной загрузки (этапы по кадрам), 100% и переход в полёт. */
static const scen_key g_keys_loading[] = {{10, MT_APP_KEY_CONFIRM, 1},
                                          {11, MT_APP_KEY_CONFIRM, 0},
                                          {14, MT_APP_KEY_CONFIRM, 1},
                                          {15, MT_APP_KEY_CONFIRM, 0}};

/* T-149: полёт стартует после 7 кадров реальной загрузки, поэтому события
 * после старта сдвинуты на 8 кадров (60->62, 58->66 и т.д.): окно полёта до
 * паузы сохраняет 36+ кадров, нужных таймлайну ARM 5200 тиков (39 кадров). */
static const scen_key g_keys_input[] = {
    {5, MT_APP_KEY_DOWN, 1},        {6, MT_APP_KEY_DOWN, 0},        {7, MT_APP_KEY_UP, 1},
    {8, MT_APP_KEY_UP, 0},          {9, MT_APP_KEY_CONFIRM, 1},     {10, MT_APP_KEY_CONFIRM, 0},
    {12, MT_APP_KEY_BACK, 1},       {13, MT_APP_KEY_BACK, 0},       {15, MT_APP_KEY_CONFIRM, 1},
    {16, MT_APP_KEY_CONFIRM, 0},    {18, MT_APP_KEY_CONFIRM, 1},    {19, MT_APP_KEY_CONFIRM, 0},
    {58, MT_APP_KEY_OSD_TOGGLE, 1}, {59, MT_APP_KEY_OSD_TOGGLE, 0}, {62, MT_APP_KEY_PAUSE, 1},
    {63, MT_APP_KEY_PAUSE, 0},      {66, MT_APP_KEY_BACK, 1},       {67, MT_APP_KEY_BACK, 0},
    {70, MT_APP_KEY_LANG, 1},       {71, MT_APP_KEY_LANG, 0},       {74, MT_APP_KEY_PAUSE, 1},
    {75, MT_APP_KEY_PAUSE, 0}};

static const scen_key g_keys_quit[] = {{5, MT_APP_KEY_BACK, 1},     {6, MT_APP_KEY_BACK, 0},
                                       {9, MT_APP_KEY_RIGHT, 1},    {10, MT_APP_KEY_RIGHT, 0},
                                       {11, MT_APP_KEY_CONFIRM, 1}, {12, MT_APP_KEY_CONFIRM, 0}};

/* T-086 (HR-001-01): выбор уровня/пресета клавиатурой без старта полёта
 * (UP/DOWN/LEFT/TAB только меняют выбор); старт — только явным CONFIRM на 50. */
static const scen_key g_keys_select[] = {
    {10, MT_APP_KEY_CONFIRM, 1},  {11, MT_APP_KEY_CONFIRM, 0},  {14, MT_APP_KEY_DOWN, 1},
    {15, MT_APP_KEY_DOWN, 0},     {18, MT_APP_KEY_UP, 1},       {19, MT_APP_KEY_UP, 0},
    {22, MT_APP_KEY_TAB_NEXT, 1}, {23, MT_APP_KEY_TAB_NEXT, 0}, {26, MT_APP_KEY_DOWN, 1},
    {27, MT_APP_KEY_DOWN, 0},     {30, MT_APP_KEY_TAB_PREV, 1}, {31, MT_APP_KEY_TAB_PREV, 0},
    {34, MT_APP_KEY_TAB_NEXT, 1}, {35, MT_APP_KEY_TAB_NEXT, 0}, {50, MT_APP_KEY_CONFIRM, 1},
    {51, MT_APP_KEY_CONFIRM, 0}};

/* T-097 (PP2): двойной клик по карточке уровня запускает полёт; одиночный — только выбор. */
typedef struct {
    int16_t frame;
    int32_t x, y;
    uint8_t buttons;
    uint8_t connected;
} scen_ptr;

static const scen_key g_keys_dblclick[] = {{10, MT_APP_KEY_CONFIRM, 1},
                                           {11, MT_APP_KEY_CONFIRM, 0}};

/* T-102 (PP5, Q9): MAIN -> SETTINGS -> вкладка «Дрон/VTX» (3×TAB_NEXT) ->
 * строка «Betaflight Configurator» (8×DOWN, row 8) -> CONFIRM (запуск моста);
 * на кадре 160 CONFIRM (остановка моста). 180 кадров = 3 с; в headless при
 * активном мосте темп кадров реальный (1/60 с), чтобы клиент (Configurator /
 * e2e-тест) успел подключиться по TCP. */
static const scen_key g_keys_bf_bridge_start[] = {
    {5, MT_APP_KEY_DOWN, 1},      {6, MT_APP_KEY_DOWN, 0},      {7, MT_APP_KEY_CONFIRM, 1},
    {8, MT_APP_KEY_CONFIRM, 0},   {12, MT_APP_KEY_TAB_NEXT, 1}, {13, MT_APP_KEY_TAB_NEXT, 0},
    {15, MT_APP_KEY_TAB_NEXT, 1}, {16, MT_APP_KEY_TAB_NEXT, 0}, {18, MT_APP_KEY_TAB_NEXT, 1},
    {19, MT_APP_KEY_TAB_NEXT, 0}, {22, MT_APP_KEY_DOWN, 1},     {23, MT_APP_KEY_DOWN, 0},
    {25, MT_APP_KEY_DOWN, 1},     {26, MT_APP_KEY_DOWN, 0},     {28, MT_APP_KEY_DOWN, 1},
    {29, MT_APP_KEY_DOWN, 0},     {31, MT_APP_KEY_DOWN, 1},     {32, MT_APP_KEY_DOWN, 0},
    {34, MT_APP_KEY_DOWN, 1},     {35, MT_APP_KEY_DOWN, 0},     {37, MT_APP_KEY_DOWN, 1},
    {38, MT_APP_KEY_DOWN, 0},     {40, MT_APP_KEY_DOWN, 1},     {41, MT_APP_KEY_DOWN, 0},
    {43, MT_APP_KEY_DOWN, 1},     {44, MT_APP_KEY_DOWN, 0},     {46, MT_APP_KEY_CONFIRM, 1},
    {47, MT_APP_KEY_CONFIRM, 0}};

static const scen_key g_keys_bf_bridge[] = {
    {5, MT_APP_KEY_DOWN, 1},      {6, MT_APP_KEY_DOWN, 0},      {7, MT_APP_KEY_CONFIRM, 1},
    {8, MT_APP_KEY_CONFIRM, 0},   {12, MT_APP_KEY_TAB_NEXT, 1}, {13, MT_APP_KEY_TAB_NEXT, 0},
    {15, MT_APP_KEY_TAB_NEXT, 1}, {16, MT_APP_KEY_TAB_NEXT, 0}, {18, MT_APP_KEY_TAB_NEXT, 1},
    {19, MT_APP_KEY_TAB_NEXT, 0}, {22, MT_APP_KEY_DOWN, 1},     {23, MT_APP_KEY_DOWN, 0},
    {25, MT_APP_KEY_DOWN, 1},     {26, MT_APP_KEY_DOWN, 0},     {28, MT_APP_KEY_DOWN, 1},
    {29, MT_APP_KEY_DOWN, 0},     {31, MT_APP_KEY_DOWN, 1},     {32, MT_APP_KEY_DOWN, 0},
    {34, MT_APP_KEY_DOWN, 1},     {35, MT_APP_KEY_DOWN, 0},     {37, MT_APP_KEY_DOWN, 1},
    {38, MT_APP_KEY_DOWN, 0},     {40, MT_APP_KEY_DOWN, 1},     {41, MT_APP_KEY_DOWN, 0},
    {43, MT_APP_KEY_DOWN, 1},     {44, MT_APP_KEY_DOWN, 0},     {46, MT_APP_KEY_CONFIRM, 1},
    {47, MT_APP_KEY_CONFIRM, 0},  {160, MT_APP_KEY_CONFIRM, 1}, {161, MT_APP_KEY_CONFIRM, 0}};

/* T-147: сценарии e2e моста Configurator. bf-bridge-bg: старт, 120 кадров
 * неактивного окна, 120 свёрнутого, 90 активного, остановка; bf-bridge-tabs:
 * старт и длинное окно для запросов вкладок/CLI; bf-bridge-save: старт,
 * CLI set/save/reboot и проверка сохранённого NVM. */
static const scen_key g_keys_bf_bridge_bg[] = {
    {5, MT_APP_KEY_DOWN, 1},      {6, MT_APP_KEY_DOWN, 0},      {7, MT_APP_KEY_CONFIRM, 1},
    {8, MT_APP_KEY_CONFIRM, 0},   {12, MT_APP_KEY_TAB_NEXT, 1}, {13, MT_APP_KEY_TAB_NEXT, 0},
    {15, MT_APP_KEY_TAB_NEXT, 1}, {16, MT_APP_KEY_TAB_NEXT, 0}, {18, MT_APP_KEY_TAB_NEXT, 1},
    {19, MT_APP_KEY_TAB_NEXT, 0}, {22, MT_APP_KEY_DOWN, 1},     {23, MT_APP_KEY_DOWN, 0},
    {25, MT_APP_KEY_DOWN, 1},     {26, MT_APP_KEY_DOWN, 0},     {28, MT_APP_KEY_DOWN, 1},
    {29, MT_APP_KEY_DOWN, 0},     {31, MT_APP_KEY_DOWN, 1},     {32, MT_APP_KEY_DOWN, 0},
    {34, MT_APP_KEY_DOWN, 1},     {35, MT_APP_KEY_DOWN, 0},     {37, MT_APP_KEY_DOWN, 1},
    {38, MT_APP_KEY_DOWN, 0},     {40, MT_APP_KEY_DOWN, 1},     {41, MT_APP_KEY_DOWN, 0},
    {43, MT_APP_KEY_DOWN, 1},     {44, MT_APP_KEY_DOWN, 0},     {46, MT_APP_KEY_CONFIRM, 1},
    {47, MT_APP_KEY_CONFIRM, 0},  {390, MT_APP_KEY_CONFIRM, 1}, {391, MT_APP_KEY_CONFIRM, 0}};

static const scen_key g_keys_bf_bridge_tabs[] = {
    {5, MT_APP_KEY_DOWN, 1},      {6, MT_APP_KEY_DOWN, 0},      {7, MT_APP_KEY_CONFIRM, 1},
    {8, MT_APP_KEY_CONFIRM, 0},   {12, MT_APP_KEY_TAB_NEXT, 1}, {13, MT_APP_KEY_TAB_NEXT, 0},
    {15, MT_APP_KEY_TAB_NEXT, 1}, {16, MT_APP_KEY_TAB_NEXT, 0}, {18, MT_APP_KEY_TAB_NEXT, 1},
    {19, MT_APP_KEY_TAB_NEXT, 0}, {22, MT_APP_KEY_DOWN, 1},     {23, MT_APP_KEY_DOWN, 0},
    {25, MT_APP_KEY_DOWN, 1},     {26, MT_APP_KEY_DOWN, 0},     {28, MT_APP_KEY_DOWN, 1},
    {29, MT_APP_KEY_DOWN, 0},     {31, MT_APP_KEY_DOWN, 1},     {32, MT_APP_KEY_DOWN, 0},
    {34, MT_APP_KEY_DOWN, 1},     {35, MT_APP_KEY_DOWN, 0},     {37, MT_APP_KEY_DOWN, 1},
    {38, MT_APP_KEY_DOWN, 0},     {40, MT_APP_KEY_DOWN, 1},     {41, MT_APP_KEY_DOWN, 0},
    {43, MT_APP_KEY_DOWN, 1},     {44, MT_APP_KEY_DOWN, 0},     {46, MT_APP_KEY_CONFIRM, 1},
    {47, MT_APP_KEY_CONFIRM, 0},  {220, MT_APP_KEY_CONFIRM, 1}, {221, MT_APP_KEY_CONFIRM, 0}};

/* T-101 (PP3): MAIN -> SETTINGS (вкладка «Ввод», строка «Устройство»), затем
 * выбор устройства стрелками RIGHT; присоединения/отключения — по кадрам. */
static const scen_key g_keys_hotplug[] = {
    {5, MT_APP_KEY_DOWN, 1},      {6, MT_APP_KEY_DOWN, 0},      {7, MT_APP_KEY_CONFIRM, 1},
    {8, MT_APP_KEY_CONFIRM, 0},   {12, MT_APP_KEY_TAB_NEXT, 1}, {13, MT_APP_KEY_TAB_NEXT, 0},
    {16, MT_APP_KEY_TAB_NEXT, 1}, {17, MT_APP_KEY_TAB_NEXT, 0}, {30, MT_APP_KEY_RIGHT, 1},
    {31, MT_APP_KEY_RIGHT, 0},    {60, MT_APP_KEY_RIGHT, 1},    {61, MT_APP_KEY_RIGHT, 0},
    {90, MT_APP_KEY_RIGHT, 1},    {91, MT_APP_KEY_RIGHT, 0}};

/* T-145: hot-plug с per-device калибровкой: B (неоткалиброван) -> попытка старта
 * полёта заблокирована; A (калиброван) -> полёт; смена порта A; B снова ->
 * блокировка/безопасный RC; нет устройств -> клавиатура (исключение T-144);
 * A возвращается -> калибровка подхвачена без перезапуска; снова B -> блокировка. */
static const scen_key g_keys_hotplugcal[] = {
    {10, MT_APP_KEY_CONFIRM, 1}, {11, MT_APP_KEY_CONFIRM, 0}, {16, MT_APP_KEY_RIGHT, 1},
    {17, MT_APP_KEY_RIGHT, 0},   {20, MT_APP_KEY_LEFT, 1},    {21, MT_APP_KEY_LEFT, 0},
    {32, MT_APP_KEY_CONFIRM, 1}, {33, MT_APP_KEY_CONFIRM, 0}, {50, MT_APP_KEY_CONFIRM, 1},
    {51, MT_APP_KEY_CONFIRM, 0}};

static const scen_ptr g_ptr_dblclick[] = {{20, 700, 400, 1, 1},  {21, 700, 400, 0, 1},
                                          {120, 700, 400, 1, 1}, {121, 700, 400, 0, 1},
                                          {125, 700, 400, 1, 1}, {126, 700, 400, 0, 1}};

/* T-094 (HR-002-2g): R в полёте после 3 с (раньше UI молча не открывал модалку
 * над FLIGHT) и R в паузе (раньше UI игнорировал R в PAUSE). Оба должны
 * перезапускать полёт (RESTART quick=1; из PAUSE — возврат во FLIGHT). */
static const scen_key g_keys_restart[] = {
    {5, MT_APP_KEY_CONFIRM, 1},  {6, MT_APP_KEY_CONFIRM, 0},   {10, MT_APP_KEY_CONFIRM, 1},
    {11, MT_APP_KEY_CONFIRM, 0}, {205, MT_APP_KEY_RESTART, 1}, {206, MT_APP_KEY_RESTART, 0},
    {212, MT_APP_KEY_PAUSE, 1},  {213, MT_APP_KEY_PAUSE, 0},   {216, MT_APP_KEY_RESTART, 1},
    {217, MT_APP_KEY_RESTART, 0}};

/* T-096: полёт как stage4 (CONFIRM 10, RIGHT 16, LEFT 20, CONFIRM 32), затем
 * ручное SNR прямо в полёте: -1 дБ (50), -1 дБ (54), +1 дБ (70) => 40→38→39. */
static const scen_key g_keys_snr[] = {
    {10, MT_APP_KEY_CONFIRM, 1},  {11, MT_APP_KEY_CONFIRM, 0},  {16, MT_APP_KEY_RIGHT, 1},
    {17, MT_APP_KEY_RIGHT, 0},    {20, MT_APP_KEY_LEFT, 1},     {21, MT_APP_KEY_LEFT, 0},
    {32, MT_APP_KEY_CONFIRM, 1},  {33, MT_APP_KEY_CONFIRM, 0},  {50, MT_APP_KEY_SNR_DOWN, 1},
    {51, MT_APP_KEY_SNR_DOWN, 0}, {54, MT_APP_KEY_SNR_DOWN, 1}, {55, MT_APP_KEY_SNR_DOWN, 0},
    {70, MT_APP_KEY_SNR_UP, 1},   {71, MT_APP_KEY_SNR_UP, 0}};

#define APP_PROFILE_SAMPLES 8192u

typedef struct {
    int enabled;
    uint32_t frames;
    uint64_t total_ns;
    uint64_t max_ns;
    uint64_t min_ns;
    uint32_t stalls_50ms;
    uint32_t stalls_100ms;
    uint32_t stalls_250ms;
    uint64_t prev_ns;
    uint32_t sample_count;
    uint32_t samples_us[APP_PROFILE_SAMPLES];
} app_profile;

/* T-121: диагностическое CPU-разложение кадра (--profile-cpu), не влияет на симуляцию. */
typedef struct {
    int enabled;
    uint64_t frames;
    uint64_t ticks;
    uint64_t t_hid_ns;
    uint64_t t_fc_rc_ns;
    uint64_t t_cp_ns;
    uint64_t t_sensors_ns;
    uint64_t t_fc_ns;
    uint64_t t_tick_ns;
    uint64_t t_pre_ns;
    uint64_t t_post_ticks_ns;
    uint64_t t_ui_update_ns;
    uint64_t t_ui_build_ns;
    uint64_t t_build_frame_ns;
    uint64_t t_render_ns;
    uint64_t t_swap_ns;
    uint64_t t_frame_ns;
} app_cpu_prof;

static app_cpu_prof g_cpu_prof;

static void app_cpu_prof_reset(int enabled) {
    memset(&g_cpu_prof, 0, sizeof(g_cpu_prof));
    g_cpu_prof.enabled = enabled;
}

static void app_cpu_prof_print(void) {
    const app_cpu_prof *c = &g_cpu_prof;
    double n;
    double other_ns;
    if (!c->enabled || c->frames == 0u)
        return;
    n = (double)c->frames;
    other_ns = (double)c->t_tick_ns - (double)c->t_hid_ns - (double)c->t_fc_rc_ns -
               (double)c->t_cp_ns - (double)c->t_sensors_ns - (double)c->t_fc_ns;
    printf("mt_app: PROFILE_CPU frames=%llu ticks=%llu tick_ms=%.3f hid_ms=%.3f "
           "fc_set_rc_ms=%.3f cp_step_ms=%.3f sensors_ms=%.3f fc_step_ms=%.3f "
           "tick_other_ms=%.3f pre_ms=%.3f post_ticks_ms=%.3f ui_update_ms=%.3f "
           "ui_build_ms=%.3f build_frame_ms=%.3f render_ms=%.3f swap_ms=%.3f "
           "frame_total_ms=%.3f\n",
           (unsigned long long)c->frames, (unsigned long long)c->ticks,
           (double)c->t_tick_ns / n / 1e6, (double)c->t_hid_ns / n / 1e6,
           (double)c->t_fc_rc_ns / n / 1e6, (double)c->t_cp_ns / n / 1e6,
           (double)c->t_sensors_ns / n / 1e6, (double)c->t_fc_ns / n / 1e6, other_ns / n / 1e6,
           (double)c->t_pre_ns / n / 1e6, (double)c->t_post_ticks_ns / n / 1e6,
           (double)c->t_ui_update_ns / n / 1e6, (double)c->t_ui_build_ns / n / 1e6,
           (double)c->t_build_frame_ns / n / 1e6, (double)c->t_render_ns / n / 1e6,
           (double)c->t_swap_ns / n / 1e6, (double)c->t_frame_ns / n / 1e6);
}

static void app_profile_frame(app_profile *p, uint64_t now_ns) {
    if (!p || !p->enabled)
        return;
    if (p->frames > 0u) {
        uint64_t d = (now_ns > p->prev_ns) ? (now_ns - p->prev_ns) : 0u;
        p->total_ns += d;
        if (d > p->max_ns)
            p->max_ns = d;
        if (p->frames == 1u || d < p->min_ns)
            p->min_ns = d;
        if (d > 50000000ull)
            p->stalls_50ms++;
        if (d > 100000000ull) {
            p->stalls_100ms++;
            if (p->stalls_100ms <= 10u)
                printf("mt_app: PROFILE_STALL frame=%u ms=%.2f\n", (unsigned)(p->frames + 1u),
                       (double)d / 1e6);
        }
        if (d > 250000000ull)
            p->stalls_250ms++;
        if (p->sample_count < APP_PROFILE_SAMPLES) {
            uint64_t us = (d + 500ull) / 1000ull;
            p->samples_us[p->sample_count++] = (us > 4000000000ull) ? 4000000000u : (uint32_t)us;
        }
    }
    p->prev_ns = now_ns;
    p->frames++;
}

static int app_profile_cmp_u32(const void *a, const void *b) {
    uint32_t va = *(const uint32_t *)a;
    uint32_t vb = *(const uint32_t *)b;
    return (va > vb) - (va < vb);
}

static double app_profile_percentile_ms(const app_profile *p, int pct) {
    uint32_t n = p->sample_count;
    static uint32_t sorted[APP_PROFILE_SAMPLES];
    uint32_t i;
    uint32_t idx;
    if (n == 0u)
        return 0.0;
    if (n > APP_PROFILE_SAMPLES)
        n = APP_PROFILE_SAMPLES;
    memcpy(sorted, p->samples_us, (size_t)n * sizeof(uint32_t));
    qsort(sorted, n, sizeof(uint32_t), app_profile_cmp_u32);
    idx = (uint32_t)(((uint64_t)(n - 1u) * (uint64_t)pct + 99ull) / 100ull);
    if (idx >= n)
        idx = n - 1u;
    i = idx;
    return (double)sorted[i] / 1000.0;
}

static const char *visibility_mode_name(app_visibility_mode m);
static double visibility_reported_strength(const app_options *o);

static void app_profile_print(const app_profile *p, const app_options *o) {
    uint32_t n;
    double mean_ms;
    if (!p || !p->enabled)
        return;
    n = (p->frames > 1u) ? (p->frames - 1u) : 0u;
    mean_ms = n ? ((double)p->total_ns / (double)n) / 1e6 : 0.0;
    printf("mt_app: PROFILE frames=%u mean_ms=%.3f median_ms=%.3f p95_ms=%.3f p99_ms=%.3f "
           "min_ms=%.3f max_ms=%.3f stalls_50ms=%u "
           "stalls_100ms=%u stalls_250ms=%u window_mode=%s internal_scale_pct=%d "
           "visibility=%s visibility_strength=%.3f\n",
           (unsigned)p->frames, mean_ms, app_profile_percentile_ms(p, 50),
           app_profile_percentile_ms(p, 95), app_profile_percentile_ms(p, 99),
           (double)p->min_ns / 1e6, (double)p->max_ns / 1e6, (unsigned)p->stalls_50ms,
           (unsigned)p->stalls_100ms, (unsigned)p->stalls_250ms,
           mt_app_window_mode_name(o ? o->window_mode : MT_APP_WINDOW_WINDOW),
           o ? o->internal_scale_pct : 100, o ? visibility_mode_name(o->visibility_mode) : "off",
           o ? visibility_reported_strength(o) : 0.0);
}

static const char *scenario_name(app_scenario s) {
    switch (s) {
    case SCEN_STAGE4:
        return "stage4";
    case SCEN_STAGE4_BANDO:
        return "stage4-bando";
    case SCEN_SETTINGS:
        return "settings";
    case SCEN_CALIB:
        return "calib";
    case SCEN_INPUT:
        return "input";
    case SCEN_QUIT:
        return "quit";
    case SCEN_SELECT:
        return "select";
    case SCEN_SNR:
        return "snr";
    case SCEN_RESTART:
        return "restart";
    case SCEN_DBLCLICK:
        return "dblclick";
    case SCEN_SETTINGS_GFX:
        return "settings-gfx";
    case SCEN_CALRESET:
        return "calreset";
    case SCEN_CALBLOCK:
        return "calblock";
    case SCEN_BINDINGS:
        return "bindings";
    case SCEN_HOTPLUG:
        return "hotplug";
    case SCEN_HOTPLUG_CAL:
        return "hotplugcal";
    case SCEN_BF_BRIDGE:
        return "bf-bridge";
    case SCEN_BF_BRIDGE_BG:
        return "bf-bridge-bg";
    case SCEN_BF_BRIDGE_TABS:
        return "bf-bridge-tabs";
    case SCEN_BF_BRIDGE_SAVE:
        return "bf-bridge-save";
    case SCEN_GFX_PRESETS:
        return "gfx-presets";
    case SCEN_LOADING:
        return "loading";
    default:
        return "none";
    }
}

static int scenario_default_frames(app_scenario s) {
    switch (s) {
    case SCEN_STAGE4:
        return 140;
    case SCEN_STAGE4_BANDO:
        return 140;
    case SCEN_SETTINGS:
        return 70;
    case SCEN_SETTINGS_GFX:
        return 160;
    case SCEN_CALIB:
        return 200;
    case SCEN_INPUT:
        return 80;
    case SCEN_QUIT:
        return 30;
    case SCEN_SELECT:
        return 60;
    case SCEN_SNR:
        return 100;
    case SCEN_RESTART:
        return 230;
    case SCEN_DBLCLICK:
        return 160;
    case SCEN_CALRESET:
        return 80;
    case SCEN_CALBLOCK:
        return 60;
    case SCEN_BINDINGS:
        return 160;
    case SCEN_HOTPLUG:
        return 190;
    case SCEN_HOTPLUG_CAL:
        return 220;
    case SCEN_BF_BRIDGE:
        return 180;
    case SCEN_BF_BRIDGE_BG:
        return 420;
    case SCEN_BF_BRIDGE_TABS:
        return 260;
    case SCEN_BF_BRIDGE_SAVE:
        return 220;
    case SCEN_GFX_PRESETS:
        return 100;
    case SCEN_LOADING:
        return 40;
    default:
        return 60;
    }
}

/* --------------------------------------------------------------- PNG out */

static uint32_t png_crc32_update(uint32_t crc, const uint8_t *data, size_t len) {
    size_t i;
    crc = ~crc;
    for (i = 0; i < len; i++) {
        uint32_t mask;
        int k;
        crc ^= (uint32_t)data[i];
        for (k = 0; k < 8; k++) {
            mask = (uint32_t)(-(int32_t)(crc & 1u));
            crc = (crc >> 1) ^ (0xEDB88320u & mask);
        }
    }
    return ~crc;
}

static uint32_t png_adler32_update(uint32_t adler, const uint8_t *data, size_t len) {
    uint32_t a = adler & 0xFFFFu;
    uint32_t b = (adler >> 16) & 0xFFFFu;
    size_t i;
    for (i = 0; i < len; i++) {
        a += data[i];
        if (a >= 65521u)
            a -= 65521u;
        b += a;
        if (b >= 65521u)
            b -= 65521u;
    }
    return (b << 16) | a;
}

static void png_put_be32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)((v >> 24) & 0xFFu);
    p[1] = (uint8_t)((v >> 16) & 0xFFu);
    p[2] = (uint8_t)((v >> 8) & 0xFFu);
    p[3] = (uint8_t)(v & 0xFFu);
}

static int png_fwrite_chunk(FILE *f, const char *tag, const uint8_t *data, size_t len) {
    uint8_t len_be[4];
    uint8_t crc_be[4];
    uint32_t crc;
    png_put_be32(len_be, (uint32_t)len);
    crc = png_crc32_update(0u, (const uint8_t *)tag, 4u);
    if (data && len > 0u)
        crc = png_crc32_update(crc, data, len);
    png_put_be32(crc_be, crc);
    if (fwrite(len_be, 1u, 4u, f) != 4u)
        return 0;
    if (fwrite(tag, 1u, 4u, f) != 4u)
        return 0;
    if (len > 0u && data && fwrite(data, 1u, len, f) != len)
        return 0;
    if (fwrite(crc_be, 1u, 4u, f) != 4u)
        return 0;
    return 1;
}

static int write_png_rgb(const char *path, int width, int height, const uint8_t *rgba, int stride) {
    size_t row_bytes = (size_t)width * 3u;
    size_t raw_len = (size_t)height * (row_bytes + 1u);
    uint8_t *raw = (uint8_t *)malloc(raw_len ? raw_len : 1u);
    uint8_t *z;
    size_t max_blocks;
    size_t zlen;
    size_t zp = 0u;
    size_t off = 0u;
    uint32_t adler;
    FILE *f;
    static const uint8_t sig[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    uint8_t ihdr[13];
    int ok;
    int y;
    if (!raw)
        return 0;
    for (y = 0; y < height; y++) {
        uint8_t *dst = raw + (size_t)y * (row_bytes + 1u);
        const uint8_t *src = rgba + (size_t)y * (size_t)stride;
        int x;
        dst[0] = 0u;
        for (x = 0; x < width; x++) {
            dst[1 + (size_t)x * 3u + 0u] = src[(size_t)x * 4u + 0u];
            dst[1 + (size_t)x * 3u + 1u] = src[(size_t)x * 4u + 1u];
            dst[1 + (size_t)x * 3u + 2u] = src[(size_t)x * 4u + 2u];
        }
    }
    max_blocks = (raw_len + 65534u) / 65535u;
    zlen = 2u + max_blocks * 5u + raw_len + 4u;
    z = (uint8_t *)malloc(zlen ? zlen : 1u);
    if (!z) {
        free(raw);
        return 0;
    }
    z[zp++] = 0x78u;
    z[zp++] = 0x01u;
    while (off < raw_len) {
        size_t chunk = raw_len - off;
        uint16_t nlen;
        int last;
        if (chunk > 65535u)
            chunk = 65535u;
        last = (off + chunk >= raw_len) ? 1 : 0;
        z[zp++] = (uint8_t)(last ? 1u : 0u);
        z[zp++] = (uint8_t)(chunk & 0xFFu);
        z[zp++] = (uint8_t)((chunk >> 8) & 0xFFu);
        nlen = (uint16_t)(~(uint16_t)chunk);
        z[zp++] = (uint8_t)(nlen & 0xFFu);
        z[zp++] = (uint8_t)((nlen >> 8) & 0xFFu);
        memcpy(z + zp, raw + off, chunk);
        zp += chunk;
        off += chunk;
    }
    adler = png_adler32_update(1u, raw, raw_len);
    z[zp++] = (uint8_t)((adler >> 24) & 0xFFu);
    z[zp++] = (uint8_t)((adler >> 16) & 0xFFu);
    z[zp++] = (uint8_t)((adler >> 8) & 0xFFu);
    z[zp++] = (uint8_t)(adler & 0xFFu);
    free(raw);
    f = fopen(path, "wb");
    if (!f) {
        free(z);
        return 0;
    }
    png_put_be32(ihdr + 0, (uint32_t)width);
    png_put_be32(ihdr + 4, (uint32_t)height);
    ihdr[8] = 8u;
    ihdr[9] = 2u;
    ihdr[10] = 0u;
    ihdr[11] = 0u;
    ihdr[12] = 0u;
    ok = fwrite(sig, 1u, 8u, f) == 8u;
    ok = ok && png_fwrite_chunk(f, "IHDR", ihdr, sizeof(ihdr));
    ok = ok && png_fwrite_chunk(f, "IDAT", z, zp);
    ok = ok && png_fwrite_chunk(f, "IEND", NULL, 0u);
    if (fclose(f) != 0)
        ok = 0;
    free(z);
    return ok;
}

/* ----------------------------------------------------------- sim/scene */

static void rc_frame_to_fc(const mt_rc_frame *in, fc_rc_input *out) {
    int i;
    if (!in || !out)
        return;
    memset(out, 0, sizeof(*out));
    out->rc_us[0] = in->rc_us[0]; /* Roll */
    out->rc_us[1] = in->rc_us[1]; /* Pitch */
    out->rc_us[2] = in->rc_us[3]; /* Throttle (Betaflight/AETR: index 2) */
    out->rc_us[3] = in->rc_us[2]; /* Yaw      (index 3) */
    for (i = 4; i < 16; i++)
        out->rc_us[i] = in->rc_us[i];
    for (i = 0; i < 16; i++)
        out->switch_state[i] = in->switch_state[i];
    out->channel_count = in->channel_count ? in->channel_count : 16u;
}

/* T-098 (Q12): режим стиков реально меняет назначение осей полёта.
 * hid_to_rc: rc_us[0]=roll, [1]=pitch, [2]=yaw, [3]=throttle (Mode 2 по умолчанию). */
static void app_apply_stick_mode(const app_ctx *ctx, mt_rc_frame *rf) {
    uint8_t mode = ctx->settings.s.stick_mode & 3u;
    uint16_t tmp;
    if (mode == 1u) { /* Mode 1: left pitch/yaw, right throttle/roll */
        tmp = rf->rc_us[1];
        rf->rc_us[1] = rf->rc_us[3];
        rf->rc_us[3] = tmp;
    } else if (mode == 2u) { /* Mode 3: left roll/pitch, right throttle/yaw */
        tmp = rf->rc_us[0];
        rf->rc_us[0] = rf->rc_us[2];
        rf->rc_us[2] = tmp;
        tmp = rf->rc_us[1];
        rf->rc_us[1] = rf->rc_us[3];
        rf->rc_us[3] = tmp;
    } else if (mode == 3u) { /* Mode 4: left throttle/roll, right pitch/yaw */
        tmp = rf->rc_us[0];
        rf->rc_us[0] = rf->rc_us[2];
        rf->rc_us[2] = tmp;
    }
}

static void sim_step_tick(app_ctx *ctx, int hid_tick_enabled) {
    app_sim *s = &ctx->sim;
    cp_esc_input in;
    fc_sensors fs;
    uint64_t t0 = 0u;
    uint64_t ta = 0u;
    uint64_t tb = 0u;
    if (g_cpu_prof.enabled) {
        t0 = mt_app_now_ns();
        ta = t0;
    }
    if (hid_tick_enabled && ctx->hid_ready) {
        mt_input_tick_sample ts;
        mt_rc_frame rf;
        memset(&ts, 0, sizeof(ts));
        memset(&rf, 0, sizeof(rf));
        if (hid_tick_begin((mt_tick_t)ctx->app_tick, &ts) == 0) {
            ctx->hid_ticks++;
            if (ctx->hid_cal_blocked) {
                /* T-144: неоткалиброванный пульт — стики/ARM заблокированы,
                 * в FC уходит безопасный нейтральный кадр. */
                app_hid_safe_rc(&rf);
                rc_frame_to_fc(&rf, &s->rc);
                ctx->hid_cal_blocked_ticks++;
            } else {
                hid_to_rc(&ts, &rf);
                app_apply_stick_mode(ctx, &rf);
                rc_frame_to_fc(&rf, &s->rc);
            }
        } else {
            /* T-145: сбой HID-тика/отключение — безопасный нейтральный RC
             * вместо удержания последнего кадра стиков. */
            app_hid_safe_rc(&rf);
            rc_frame_to_fc(&rf, &s->rc);
        }
    }
    if (g_cpu_prof.enabled) {
        tb = mt_app_now_ns();
        g_cpu_prof.t_hid_ns += tb - ta;
        ta = tb;
    }
    fc_set_rc(s->fc, &s->rc);
    if (g_cpu_prof.enabled) {
        tb = mt_app_now_ns();
        g_cpu_prof.t_fc_rc_ns += tb - ta;
        ta = tb;
    }
    memset(&in, 0, sizeof(in));
    if (s->have_out) {
        int k;
        for (k = 0; k < 4; k++)
            in.dshot[k] = s->fcout.dshot[k];
        in.dshot_valid = 0x0Fu;
    }
    cp_step(s->world, &in, &s->st);
    if (g_cpu_prof.enabled) {
        tb = mt_app_now_ns();
        g_cpu_prof.t_cp_ns += tb - ta;
        ta = tb;
    }
    if ((s->st.flags & CP_STATE_FLAG_CRASHED) != 0u) {
        if (!ctx->was_crashed)
            ctx->crash_count++;
        ctx->was_crashed = 1u;
    } else {
        ctx->was_crashed = 0u;
    }
    if ((s->st.flags & CP_STATE_FLAG_RESPAWNED) != 0u)
        ctx->respawn_count++;
    mt_sim_fc_fill_sensors(&s->st, s->fc_tick, &fs);
    if (g_cpu_prof.enabled) {
        tb = mt_app_now_ns();
        g_cpu_prof.t_sensors_ns += tb - ta;
        ta = tb;
    }
    fc_step(s->fc, &fs, &s->fcout);
    if (g_cpu_prof.enabled) {
        tb = mt_app_now_ns();
        g_cpu_prof.t_fc_ns += tb - ta;
        g_cpu_prof.t_tick_ns += tb - t0;
        g_cpu_prof.ticks++;
    }
    s->have_out = 1;
    s->fc_tick++;
    s->tick_count++;
    if (s->st.nan_count > 0)
        s->nan_count = (uint32_t)s->st.nan_count;
}

static int cp_state_finite(const cp_state *st) {
    int i;
    if (!vec3_finite(st->pose.pos) || !quat_finite(st->pose.rot) || !vec3_finite(st->pose.vel) ||
        !vec3_finite(st->pose.ang_vel) || !vec3_finite(st->accel_body) ||
        !vec3_finite(st->gyro_body)) {
        return 0;
    }
    if (!f32_finite(st->vbat_v) || !f32_finite(st->ibat_a) || !f32_finite(st->soc) ||
        !f32_finite(st->airspeed_m_s) || !f32_finite(st->g_load) || !f32_finite(st->height_agl_m)) {
        return 0;
    }
    for (i = 0; i < 4; i++) {
        if (!f32_finite(st->rpm[i]) || !f32_finite(st->erpm[i]) ||
            !f32_finite(st->motor_cmd_applied[i])) {
            return 0;
        }
    }
    return 1;
}

static int rr_camera_finite(const rr_camera *c) {
    int i;
    for (i = 0; i < 16; i++) {
        if (!f32_finite(c->view[i]) || !f32_finite(c->proj[i]))
            return 0;
    }
    if (!f32_finite(c->fov_deg) || !f32_finite(c->cam_tilt_deg) || !f32_finite(c->lens_k1) ||
        !f32_finite(c->lens_k2) || !vec3_finite(c->pos) || !vec3_finite(c->forward) ||
        !f32_finite(c->near_m) || !f32_finite(c->far_m) || !f32_finite(c->aspect)) {
        return 0;
    }
    return 1;
}

static int analog_finite(const mt_analog_params *a) {
    size_t n = offsetof(mt_analog_params, flags) / sizeof(float);
    size_t i;
    if (n > sizeof(mt_analog_params) / sizeof(float))
        return 0;
    for (i = 0; i < n; i++) {
        float v;
        memcpy(&v, (const char *)a + i * sizeof(float), sizeof(v));
        if (!f32_finite(v))
            return 0;
    }
    return 1;
}

static void build_rr_camera(rr_camera *cam, const mt_cam_view *v, const mt_lens_desc *lens,
                            const mt_cam_rig *rig, int width, int height) {
    float aspect = (width > 0 && height > 0) ? (float)width / (float)height : 1.0f;
    float near_m = (v->near_m > 0.0f) ? v->near_m : MT_CAM_NEAR_M;
    float far_m = (v->far_m > near_m) ? v->far_m : MT_CAM_FAR_M;
    float fov =
        (v->hfov_deg > 1.0f && v->hfov_deg < 179.0f) ? v->hfov_deg : MT_CAM_HFOV_DEFAULT_DEG;
    float fovx = fov * (APP_PI / 180.0f);
    float fy = 1.0f / tanf(fovx * 0.5f);
    mt_vec3 fwd_local;
    mt_vec3 fwd;
    memset(cam, 0, sizeof(*cam));
    memcpy(cam->view, v->view, sizeof(cam->view));
    cam->proj[0] = fy / aspect;
    cam->proj[5] = fy;
    cam->proj[10] = -(far_m + near_m) / (far_m - near_m);
    cam->proj[11] = -1.0f;
    cam->proj[14] = -2.0f * far_m * near_m / (far_m - near_m);
    cam->fov_deg = fov;
    cam->cam_tilt_deg = rig ? rig->tilt_deg : 0.0f;
    cam->lens_k1 = lens ? lens->k1 : 0.0f;
    cam->lens_k2 = lens ? lens->k2 : 0.0f;
    cam->pos = v->pos;
    fwd_local.x = 0.0f;
    fwd_local.y = 0.0f;
    fwd_local.z = -1.0f;
    mt_quat_rotate_vec3(&fwd, v->rot, fwd_local);
    cam->forward = fwd;
    cam->near_m = near_m;
    cam->far_m = far_m;
    cam->aspect = aspect;
}

static void app_scene_defaults(app_ctx *ctx) {
    char lerr[128];
    mt_lens_default(&ctx->scene.lens);
    (void)mt_lens_solve(&ctx->scene.lens, lerr, sizeof(lerr));
    memset(&ctx->scene.rig, 0, sizeof(ctx->scene.rig));
    ctx->scene.rig.tilt_deg = MT_CAM_TILT_DEFAULT_DEG;
    ctx->scene.rig.shutter_s = 1.0f / 120.0f;
    ctx->scene.rig.readout_s = 1.0f / 90.0f;
    ctx->scene.rig.vib_gain = 0.5f;
    mt_cam_vib_init(&ctx->scene.vib);
    mt_vl_config_default(&ctx->scene.vl_cfg);
    mt_vl_state_init(&ctx->scene.vl_state);
}

static int resolve_preset_by_id(uint32_t id, char *buf, size_t cap) {
    const char *name;
    switch (id % 3u) {
    case 0u:
        name = "drone_3_cinewhoop.json";
        break;
    case 1u:
        name = "drone_5_freestyle.json";
        break;
    default:
        name = "drone_7_longrange.json";
        break;
    }
    if (snprintf(buf, cap, "%s/%s", MT_PRESETS_DIR, name) >= (int)cap)
        return 0;
    return 1;
}

static int resolve_level_by_id(uint32_t id, char *buf, size_t cap) {
    const char *rel;
    if (id == 0u)
        rel = "race_ring/race_ring.mtlvl";
    else if (id == 1u)
        rel = "bando/bando.mtlvl";
    else
        return 0;
    if (snprintf(buf, cap, "%s/%s", MT_LEVELS_DIR, rel) >= (int)cap)
        return 0;
    return 1;
}

static int preset_id_from_path(const char *path) {
    if (!path)
        return 1;
    if (strstr(path, "drone_3") || strcmp(path, "3") == 0)
        return 0;
    if (strstr(path, "drone_7") || strcmp(path, "7") == 0)
        return 2;
    return 1;
}

static int level_id_from_path(const char *path) {
    if (path && strstr(path, "bando"))
        return 1;
    return 0;
}

static int scene_load_level_mem(app_ctx *ctx, const char *path, int gl_ready) {
    size_t sz = 0u;
    uint8_t *bytes;
    rr_level_gpu *nlvl = NULL;
    rr_status rst;
    uint32_t nid = 0u;
    bytes = slurp_file(path, &sz);
    if (!bytes) {
        err_msg("MT-E-IO-NOTFOUND", "cannot read level %s", path);
        return 3;
    }
    rst = (rr_status)rr_level_load(bytes, sz, &nlvl);
    if (rst != RR_OK) {
        err_msg("MT-E-FORMAT", "cannot load level %s: %s (%s)", path, rr_status_string(rst),
                rr_last_error());
        free(bytes);
        return (rst == RR_ERR_NOMEM) ? 4 : 1;
    }
    if (gl_ready) {
        rst = (rr_status)rr_upload_level(nlvl);
        if (rst != RR_OK) {
            err_msg("MT-E-RENDER", "rr_upload_level failed: %s (%s)", rr_status_string(rst),
                    rr_last_error());
            rr_level_free(nlvl);
            free(bytes);
            return 1;
        }
        nid = rr_level_id();
        if (nid == 0u) {
            err_msg("MT-E-RENDER", "rr_level_id returned 0 after upload");
            rr_level_free(nlvl);
            free(bytes);
            return 1;
        }
    }
    free(ctx->level_bytes);
    if (ctx->level)
        rr_level_free(ctx->level);
    ctx->level_bytes = bytes;
    ctx->level_size = sz;
    ctx->level = nlvl;
    ctx->scene.level = nlvl;
    if (gl_ready)
        ctx->scene.level_id = nid;
    snprintf(ctx->level_path_storage, sizeof(ctx->level_path_storage), "%s", path);
    ctx->opt.level_path = ctx->level_path_storage;
    return 0;
}

/* T-086 (HR-001-02): дрон стартует на опоре (земле/площадке), а не в воздухе.
 * SPWN уровней задаёт стартовую точку над землёй (altitude_agl_m); для физики
 * центр корпуса ставится на высоту опоры под точкой спавна (raycast вниз по
 * COLL уровня, fallback — ground_y_m пресета) + габарит корпуса/пропов.
 * Ориентация (yaw) из SPWN сохраняется. */
static mt_vec3 app_ground_spawn_pos(const rr_level_gpu *level, const cp_desc *desc, mt_vec3 pos) {
    float rest = desc->body.body_radius_m;
    float support_y = desc->body.ground_y_m;
    float org[3];
    float dir[3];
    rr_ray_hit hit;
    mt_status rst;

    if ((desc->body.collision_mask & CB_COL_PROPS) != 0u && desc->body.prop_hit_radius_m > rest) {
        rest = desc->body.prop_hit_radius_m;
    }
    if (!(rest > 0.0f) || !f32_finite(rest))
        rest = 0.05f;
    org[0] = pos.x;
    org[1] = pos.y + 0.05f;
    org[2] = pos.z;
    dir[0] = 0.0f;
    dir[1] = -1.0f;
    dir[2] = 0.0f;
    memset(&hit, 0, sizeof(hit));
    hit.struct_size = (uint32_t)sizeof(hit);
    if (level) {
        rst = rr_level_raycast(level, org, dir, 200.0f, &hit);
        if (rst == MT_OK && hit.normal[1] > 0.9f && hit.t > 1.0e-4f && f32_finite(hit.point[1]) &&
            hit.point[1] <= pos.y + 0.01f)
            support_y = hit.point[1];
    }
    pos.y = support_y + rest;
    return pos;
}

/* T-149: этап PRESET — чтение/валидация пресета, video_link, спавн, FC-конфиг. */
static int app_preset_prepare(app_ctx *ctx, const char *preset_path, const uint8_t *level_bytes,
                              size_t level_size, const rr_level_gpu *level_gpu, cp_desc *out_desc,
                              mt_preset_video_link *out_pvl, mt_vl_home *out_home,
                              fc_config *out_fcfg, char *err, size_t err_cap) {
    cp_desc desc;
    cp_desc desc_sp;
    mt_preset_video_link pvl;
    mt_vl_home home;
    fc_config fcfg;
    char perr[256];
    char ferr[256];
    mt_status st;
    int have_spawn = 0;

    if (!file_exists(preset_path)) {
        err_msg("MT-E-IO-NOTFOUND", "cannot read preset %s", preset_path);
        return 3;
    }
    st = mt_preset_load_file(preset_path, &desc, err, err_cap);
    if (st != MT_OK) {
        err_msg("MT-E-CONFIG", "cannot load preset %s: %s", preset_path, err);
        return 1;
    }
    mt_preset_video_link_default(&pvl);
    st = mt_preset_load_video_link_file(preset_path, &pvl, perr, sizeof(perr));
    if (st != MT_OK) {
        err_msg("MT-E-CONFIG", "cannot load video_link from %s: %s", preset_path, perr);
        return 1;
    }
    memset(&home, 0, sizeof(home));
    if (mt_vl_home_from_mtlvl(level_bytes, level_size, MT_VL_SPAWN_ANY, &home) == MT_OK) {
        have_spawn = 1;
    }
    if (!have_spawn) {
        if (mt_vl_home_from_cp_desc(&desc, &home) != MT_OK) {
            err_msg("MT-E-CONFIG", "cannot determine pilot home/spawn");
            return 1;
        }
    }
    {
        mt_vec3 grounded = app_ground_spawn_pos(level_gpu, &desc, home.pos);
        printf("mt_app: SPAWN level_y=%.3f drone_y=%.3f body_radius=%.3f grounded=1\n",
               (double)home.pos.y, (double)grounded.y, (double)desc.body.body_radius_m);
        home.pos = grounded;
        desc_sp = desc;
        desc_sp.spawn_pos = home.pos;
        desc_sp.spawn_rot = home.rot;
        if (cp_validate(&desc_sp, err, err_cap) != MT_OK) {
            err_msg("MT-E-CONFIG", "grounded spawn invalid: %s", err);
            return 1;
        }
        desc = desc_sp;
    }
    mt_sim_fc_default_config(&desc, desc.master_seed, &fcfg);
    /* T-134: приложение не обходит parity-профиль ADR-040: tune всегда ноль
     * (для cleanroom — канонический профиль, для Betaflight — bf_host_parity_default
     * внутри fc_betaflight), IMU-профиль/RC одинаковы для обоих бэкендов. */
    memset(&fcfg.tune, 0, sizeof(fcfg.tune));
    fcfg.osd.mode = (uint8_t)FC_OSD_MODE_MAX7456;
    fcfg.osd.cols = (uint8_t)FC_OSD_COLS;
    fcfg.osd.rows = (uint8_t)FC_OSD_ROWS;
    fcfg.osd.video_system = (uint8_t)FC_VIDEO_PAL;
    fcfg.osd.framerate_hz = 12u;
    fcfg.osd.invert = 0u;
    fcfg.osd.los = 0u;
#ifdef MT_FC_BACKEND_BETAFLIGHT
    /* T-102: VCP MSP/CLI для горячего подключения Betaflight Configurator. */
    fcfg.msp.enabled = 1u;
    if (fcfg.msp.tx_ring < 32768u)
        fcfg.msp.tx_ring = 32768u;
#endif
    if (fc_validate_config(&fcfg, ferr, sizeof(ferr)) < 0) {
        err_msg("MT-E-CONFIG", "fc_validate_config failed: %s", ferr);
        return 1;
    }
    if (out_desc)
        *out_desc = desc;
    if (out_pvl)
        *out_pvl = pvl;
    if (out_home)
        *out_home = home;
    if (out_fcfg)
        *out_fcfg = fcfg;
    (void)ctx;
    return 0;
}

/* T-149: этап PHYSICS — мир, коллайдеры уровня, cp_reset. */
static cp_world *app_world_prepare(const cp_desc *desc, const rr_level_gpu *level_gpu) {
    cp_world *nw;
    uint32_t ncoll = 0u;
    nw = cp_create(desc, NULL);
    if (!nw) {
        err_msg("MT-E-CONFIG", "cp_create failed (preset/level config)");
        return NULL;
    }
    if (app_level_colliders_apply(nw, level_gpu, &ncoll) < 0) {
        cp_destroy(nw);
        err_msg("MT-E-CONFIG", "level colliders failed");
        return NULL;
    }
    printf("mt_app: COLLIDERS count=%u\n", (unsigned)ncoll);
    cp_reset(nw, desc, desc->master_seed);
    return nw;
}

/* T-149: этап REBIND — FC и финальная привязка сцены/камеры/видео. */
static int app_scene_commit(app_ctx *ctx, const char *preset_path, const cp_desc *desc,
                            const mt_preset_video_link *pvl, const mt_vl_home *home,
                            const fc_config *fcfg, cp_world *nw) {
    int i;
    if (!ctx->sim.fc) {
        ctx->sim.fc = fc_create(fcfg, NULL);
        if (!ctx->sim.fc) {
            cp_destroy(nw);
            err_msg("MT-E-INTERNAL", "fc_create failed");
            return 4;
        }
    } else {
        fc_reset(ctx->sim.fc, fcfg);
    }
    if (ctx->sim.world)
        cp_destroy(ctx->sim.world);
    ctx->sim.world = nw;
    ctx->desc = *desc;
    ctx->fcfg = *fcfg;
    ctx->scene.pvl = *pvl;
    ctx->scene.home = *home;
    ctx->scene.level = ctx->level;
    ctx->sim.rc.channel_count = 16u;
    for (i = 0; i < 16; i++)
        ctx->sim.rc.rc_us[i] = 1500u;
    ctx->sim.rc.rc_us[2] = 1000u;
    ctx->sim.rc.rc_us[4] = 1000u;
    memset(&ctx->sim.fcout, 0, sizeof(ctx->sim.fcout));
    ctx->sim.have_out = 0;
    ctx->sim.fc_tick = 0u;
    ctx->sim.tick_count = 0u;
    ctx->sim.nan_count = 0u;
    ctx->respawn_count = 0u;
    ctx->crash_count = 0u;
    ctx->was_crashed = 0u;
    cp_get_state(ctx->sim.world, &ctx->sim.st);
    mt_vl_config_default(&ctx->scene.vl_cfg);
    mt_vl_config_apply_preset(&ctx->scene.vl_cfg, &ctx->scene.pvl);
    ctx->scene.vl_cfg.feature_mask =
        mt_post_feature_mask((mt_post_profile)(ctx->settings.gfx.quality % 3u));
    if (ctx->opt.snr_override_set)
        mt_vl_set_fixed_snr(&ctx->scene.vl_cfg, ctx->opt.snr_override_db);
    /* T-148: в меню кадр сцены не строится — сводка сразу показывает
     * действующий фиксированный SNR (вариант C), а не 0 до первого полёта. */
    ctx->last_snr_db = ctx->scene.vl_cfg.snr_fixed ? ctx->scene.vl_cfg.snr_fixed_db : 0.0f;
    mt_vl_state_init(&ctx->scene.vl_state);
    mt_cam_vib_init(&ctx->scene.vib);
    ctx->last_font_rev = 0xFFFFFFFFu;
    ctx->font_loaded = 0;
    snprintf(ctx->preset_path_storage, sizeof(ctx->preset_path_storage), "%s", preset_path);
    ctx->opt.preset_path = ctx->preset_path_storage;
    app_update_drone_info(ctx);
    app_apply_vtx_power(ctx);
    app_bf_request_info(ctx);
    return 0;
}

static int scene_rebind(app_ctx *ctx, const char *preset_path, char *err, size_t err_cap) {
    cp_desc desc;
    mt_preset_video_link pvl;
    mt_vl_home home;
    cp_world *nw;
    fc_config fcfg;
    int rc;

    rc = app_preset_prepare(ctx, preset_path, ctx->level_bytes, ctx->level_size, ctx->level, &desc,
                            &pvl, &home, &fcfg, err, err_cap);
    if (rc != 0)
        return rc;
    nw = app_world_prepare(&desc, ctx->level);
    if (!nw)
        return 1;
    return app_scene_commit(ctx, preset_path, &desc, &pvl, &home, &fcfg, nw);
}

/* T-149: освобождение временных ресурсов незавершённой пошаговой загрузки. */
static void app_load_cleanup(app_ctx *ctx) {
    if (!ctx)
        return;
    if (ctx->load_world) {
        cp_destroy(ctx->load_world);
        ctx->load_world = NULL;
    }
    if (ctx->load_level) {
        rr_level_free(ctx->load_level);
        ctx->load_level = NULL;
    }
    free(ctx->load_bytes);
    ctx->load_bytes = NULL;
    ctx->load_size = 0u;
    ctx->load_level_gpu_id = 0u;
    ctx->load_need_level = 0u;
    ctx->load_gl_ready = 0u;
    ctx->load_level_id = 0u;
    ctx->load_preset_id = 0u;
    ctx->load_level_path[0] = '\0';
    ctx->load_preset_path[0] = '\0';
}

static int app_load_step_read(app_ctx *ctx) {
    size_t sz = 0u;
    uint8_t *bytes = slurp_file(ctx->load_level_path, &sz);
    if (!bytes) {
        err_msg("MT-E-IO-NOTFOUND", "cannot read level %s", ctx->load_level_path);
        return 3;
    }
    ctx->load_bytes = bytes;
    ctx->load_size = sz;
    return 0;
}

static int app_load_step_parse(app_ctx *ctx) {
    rr_status rst = (rr_status)rr_level_load(ctx->load_bytes, ctx->load_size, &ctx->load_level);
    if (rst != RR_OK) {
        err_msg("MT-E-FORMAT", "cannot load level %s: %s (%s)", ctx->load_level_path,
                rr_status_string(rst), rr_last_error());
        return (rst == RR_ERR_NOMEM) ? 4 : 1;
    }
    return 0;
}

static int app_load_step_upload(app_ctx *ctx, int gl_ready) {
    rr_status rst;
    uint32_t nid = 0u;
    if (!gl_ready)
        return 0;
    rst = (rr_status)rr_upload_level(ctx->load_level);
    if (rst != RR_OK) {
        err_msg("MT-E-RENDER", "rr_upload_level failed: %s (%s)", rr_status_string(rst),
                rr_last_error());
        return 1;
    }
    nid = rr_level_id();
    if (nid == 0u) {
        err_msg("MT-E-RENDER", "rr_level_id returned 0 after upload");
        return 1;
    }
    ctx->load_level_gpu_id = nid;
    return 0;
}

static int app_load_step_preset(app_ctx *ctx, char *err, size_t err_cap) {
    const uint8_t *bytes = ctx->load_need_level ? ctx->load_bytes : ctx->level_bytes;
    size_t size = ctx->load_need_level ? ctx->load_size : ctx->level_size;
    const rr_level_gpu *lvl = ctx->load_need_level ? ctx->load_level : ctx->level;
    return app_preset_prepare(ctx, ctx->load_preset_path, bytes, size, lvl, &ctx->load_desc,
                              &ctx->load_pvl, &ctx->load_home, &ctx->load_fcfg, err, err_cap);
}

static int app_load_step_physics(app_ctx *ctx) {
    const rr_level_gpu *lvl = ctx->load_need_level ? ctx->load_level : ctx->level;
    ctx->load_world = app_world_prepare(&ctx->load_desc, lvl);
    return ctx->load_world ? 0 : 1;
}

static int app_load_step_rebind(app_ctx *ctx, char *err, size_t err_cap) {
    int rc;
    if (ctx->load_need_level) {
        free(ctx->level_bytes);
        if (ctx->level)
            rr_level_free(ctx->level);
        ctx->level_bytes = ctx->load_bytes;
        ctx->level_size = ctx->load_size;
        ctx->level = ctx->load_level;
        ctx->load_bytes = NULL;
        ctx->load_size = 0u;
        ctx->load_level = NULL;
        ctx->scene.level = ctx->level;
        if (ctx->load_gl_ready)
            ctx->scene.level_id = ctx->load_level_gpu_id;
        snprintf(ctx->level_path_storage, sizeof(ctx->level_path_storage), "%s",
                 ctx->load_level_path);
        ctx->opt.level_path = ctx->level_path_storage;
    }
    rc = app_scene_commit(ctx, ctx->load_preset_path, &ctx->load_desc, &ctx->load_pvl,
                          &ctx->load_home, &ctx->load_fcfg, ctx->load_world);
    ctx->load_world = NULL;
    if (rc != 0)
        return rc;
    (void)err;
    (void)err_cap;
    if (ctx->load_need_level) {
        printf("mt_app: LEVEL path=%s id=%u\n", ctx->level_path_storage,
               (unsigned)ctx->load_level_id);
    }
    return 0;
}

static int app_load_step_ready(app_ctx *ctx) {
    ctx->flight_active = 1;
    ctx->flight_starts++;
    return 0;
}

/* T-149: один этап реальной загрузки на кадр; прогресс монотонен 0->100%. */
static int app_loading_tick(app_ctx *ctx, int gl_ready) {
    app_load_progress *lp = &ctx->load_progress;
    app_load_step step;
    char err[256];
    int rc = 0;
    int skipped = 0;
    if (!lp->active)
        return 1;
    if (lp->step >= (uint8_t)APP_LOAD_STEP_COUNT) {
        printf("mt_app: LOAD_DONE kind=level percent=%u\n", (unsigned)lp->percent);
        app_load_progress_finish(lp);
        app_load_cleanup(ctx);
        if (ctx->ui)
            ui_loading_set(ctx->ui, 0u, 100u, (uint8_t)UI_LOAD_STAGE_READY);
        return 1;
    }
    step = (app_load_step)lp->step;
    err[0] = '\0';
    switch (step) {
    case APP_LOAD_STEP_READ:
        rc = app_load_step_read(ctx);
        break;
    case APP_LOAD_STEP_PARSE:
        rc = app_load_step_parse(ctx);
        break;
    case APP_LOAD_STEP_UPLOAD:
        skipped = gl_ready ? 0 : 1;
        rc = app_load_step_upload(ctx, gl_ready);
        break;
    case APP_LOAD_STEP_PRESET:
        rc = app_load_step_preset(ctx, err, sizeof(err));
        break;
    case APP_LOAD_STEP_PHYSICS:
        rc = app_load_step_physics(ctx);
        break;
    case APP_LOAD_STEP_REBIND:
        rc = app_load_step_rebind(ctx, err, sizeof(err));
        break;
    case APP_LOAD_STEP_READY:
        rc = app_load_step_ready(ctx);
        break;
    default:
        break;
    }
    if (rc != 0) {
        app_load_cleanup(ctx);
        app_load_progress_reset(lp);
        if (ctx->ui)
            ui_loading_set(ctx->ui, 0u, 0u, (uint8_t)UI_LOAD_STAGE_READY);
        app_fail_flight_start(ctx);
        return 1;
    }
    if (!app_load_progress_advance(lp, step)) {
        app_load_cleanup(ctx);
        app_load_progress_reset(lp);
        if (ctx->ui)
            ui_loading_set(ctx->ui, 0u, 0u, (uint8_t)UI_LOAD_STAGE_READY);
        app_fail_flight_start(ctx);
        return 1;
    }
    printf("mt_app: LOAD_PROGRESS kind=level percent=%u stage=%s active=1%s\n",
           (unsigned)lp->percent, app_load_step_name(step), skipped ? " skipped=1" : "");
    if (ctx->ui)
        ui_loading_set(ctx->ui, 1u, lp->percent, app_load_step_ui_stage(step));
    if (step == APP_LOAD_STEP_READY)
        printf("mt_app: FLIGHT_START level=%s preset=%s seed=0x%016llx\n", ctx->level_path_storage,
               ctx->preset_path_storage, (unsigned long long)ctx->desc.master_seed);
    return 1;
}

/* T-149: запуск пошаговой загрузки уровня/полёта (один этап на кадр). */
static int app_loading_start(app_ctx *ctx, uint32_t req) {
    char lvl_buf[1024];
    char preset_buf[1024];
    app_load_step start = APP_LOAD_STEP_READ;
    uint8_t need_level;
    if (!ctx->ui || ctx->load_progress.active)
        return 0;
    need_level = (uint8_t)(((req & UI_REQ_LOAD_LEVEL) != 0u || !ctx->level) ? 1u : 0u);
    if (need_level) {
        if (!resolve_level_by_id(ctx->uist.level_id, lvl_buf, sizeof(lvl_buf))) {
            err_msg("MT-E-CONFIG", "unknown level_id %u", (unsigned)ctx->uist.level_id);
            return 0;
        }
    } else {
        lvl_buf[0] = '\0';
    }
    if (!resolve_preset_by_id(ctx->uist.drone_preset_id, preset_buf, sizeof(preset_buf))) {
        err_msg("MT-E-CONFIG", "unknown preset_id %u", (unsigned)ctx->uist.drone_preset_id);
        return 0;
    }
    app_load_cleanup(ctx);
    ctx->load_need_level = need_level;
    ctx->load_gl_ready = (uint8_t)(ctx->gl_ready_now ? 1 : 0);
    ctx->load_level_id = ctx->uist.level_id;
    ctx->load_preset_id = ctx->uist.drone_preset_id;
    snprintf(ctx->load_level_path, sizeof(ctx->load_level_path), "%s",
             need_level ? lvl_buf : ctx->level_path_storage);
    snprintf(ctx->load_preset_path, sizeof(ctx->load_preset_path), "%s", preset_buf);
    if (!need_level)
        start = APP_LOAD_STEP_PRESET;
    app_load_progress_begin(&ctx->load_progress, start);
    printf("mt_app: LOAD_BEGIN kind=level level=%s preset=%s need_level=%u\n",
           ctx->load_level_path[0] ? ctx->load_level_path : "-", ctx->load_preset_path,
           (unsigned)need_level);
    printf("mt_app: LOAD_PROGRESS kind=level percent=%u stage=%s active=1\n",
           (unsigned)ctx->load_progress.percent, app_load_step_name(start));
    ui_loading_set(ctx->ui, 1u, ctx->load_progress.percent, app_load_step_ui_stage(start));
    return 1;
}

/* Контракт T-078: font_rev из fc_osd_get/out.osd -> rr_osd_set_font. */
static const fc_osd_frame *osd_sync(app_ctx *ctx, int gl_ready, int *ok) {
    const fc_osd_frame *ofr;
    const uint8_t *fnt;
    size_t fsz = 0u;
    *ok = 1;
    ofr = fc_osd_get(ctx->sim.fc);
    if (!ofr) {
        ctx->font_loaded = 0;
        return NULL;
    }
    fnt = fc_osd_font(ctx->sim.fc, &fsz);
    if (!fnt || fsz != (size_t)FC_OSD_FONT_BYTES) {
        ctx->font_loaded = 0;
        return NULL;
    }
    if (!ctx->font_loaded || ofr->font_rev != ctx->last_font_rev) {
        if (gl_ready) {
            mt_status st = rr_osd_set_font(fnt, fsz);
            if (st != MT_OK) {
                err_msg("MT-E-RENDER", "rr_osd_set_font failed: %s (%s)",
                        rr_status_string((rr_status)st), rr_last_error());
                *ok = 0;
                return NULL;
            }
        }
        ctx->last_font_rev = ofr->font_rev;
        ctx->font_loaded = 1;
        ctx->font_loads++;
    }
    if (gl_ready) {
        (void)rr_osd_upload(ofr);
        rr_osd_set_invert((uint8_t)((ofr->flags & FC_OSD_FLAG_INVERT) ? 1u : 0u));
    }
    return ofr;
}

static int build_frame(app_ctx *ctx, int width, int height, float dt_s, int gl_ready, int capture,
                       int ui_present, rr_frame_desc *fd) {
    app_sim *s = &ctx->sim;
    app_scene *sc = &ctx->scene;
    mt_cam_vib_in vin;
    mt_cam_view camv;
    const fc_osd_frame *ofr;
    float sim_time_s;
    int osd_ok = 1;
    int i;
    int osd_visible;

    if (width <= 0 || height <= 0)
        return 0;
    sim_time_s = (float)((double)s->tick_count / (double)MT_TICK_HZ);

    memset(&vin, 0, sizeof(vin));
    for (i = 0; i < 4; i++) {
        vin.rpm[i] = s->st.rpm[i];
        vin.motor_cmd[i] = s->st.motor_cmd_applied[i];
    }
    vin.blades = 3;
    vin.contact_flags = s->st.contact_flags;
    vin.armed = (s->fcout.status_flags & FC_STATUS_ARMED) ? 1u : 0u;
    mt_cam_vib_step(&sc->vib, &vin, dt_s);
    mt_cam_build_view(&camv, &sc->lens, &sc->rig, &s->st.pose, &s->st.pose.ang_vel, &sc->vib, 60.0f,
                      width, height);

    memset(&ctx->vl_frame, 0, sizeof(ctx->vl_frame));
    {
        mt_status vst = mt_vl_update(&sc->vl_state, &sc->vl_cfg, &sc->home, &s->st, sc->level,
                                     sim_time_s, dt_s, &ctx->vl_frame);
        if (vst != MT_OK && vst != MT_ERR_CONFIG) {
            err_msg("MT-E-RENDER", "mt_vl_update failed (%d)", (int)vst);
            return 0;
        }
        ctx->last_snr_db = ctx->vl_frame.link.snr_db;
    }

    ofr = osd_sync(ctx, gl_ready, &osd_ok);
    if (!osd_ok)
        return 0;
    if (ofr)
        ctx->osd_frames++;
    osd_visible = (ofr && ctx->font_loaded && !(ctx->uist.flags & UI_STATE_FLAG_OSD_HIDDEN) &&
                   ctx->applied_gfx.osd)
                      ? 1
                      : 0;
    ctx->last_osd_visible = osd_visible;

    memset(fd, 0, sizeof(*fd));
    fd->struct_size = (uint32_t)sizeof(*fd);
    fd->states = &s->st;
    fd->states_prev = NULL;
    fd->state_count = 1;
    fd->alpha = 0.0f;
    fd->osd = osd_visible ? ofr : NULL;
    build_rr_camera(&fd->cam, &camv, &sc->lens, &sc->rig, width, height);
    fd->level_id = sc->level_id;
    fd->time_of_day = 12.0f;
    fd->time_s = sim_time_s;
    fd->flags = 0u;
    if (fd->osd)
        fd->flags |= RR_FLAG_OSD;
    if (gl_ready && ctx->opt.vsync)
        fd->flags |= RR_FLAG_VSYNC;
    if (fd->osd && (ctx->applied_gfx.osd_readable || ctx->opt.osd_readable))
        fd->flags |= RR_FLAG_OSD_READABLE;
    if (capture)
        fd->flags |= RR_FLAG_CAPTURE;
    if (ui_present)
        fd->flags |= RR_FLAG_UI;
    fd->viewport[0] = 0u;
    fd->viewport[1] = 0u;
    fd->viewport[2] = 0u;
    fd->viewport[3] = 0u;
    fd->analog = &ctx->vl_frame.analog;
    fd->motion_x = camv.motion_x;
    fd->motion_y = camv.motion_y;
    fd->roll_shear = camv.roll_shear;
    fd->roll_shift_y = camv.roll_shift_y;

    if (!cp_state_finite(&s->st) || !rr_camera_finite(&fd->cam) || !analog_finite(fd->analog) ||
        !f32_finite(camv.motion_x) || !f32_finite(camv.motion_y) || !f32_finite(camv.roll_shear) ||
        !f32_finite(camv.roll_shift_y)) {
        err_msg("MT-E-SIM", "non-finite frame data (nan_count=%d)", (int)s->st.nan_count);
        return 0;
    }
    ctx->last_fc_tick = (uint32_t)s->fc_tick;
    return 1;
}

/* T-148: кадр меню — без камеры/видеолинка/OSD/уровня; rr_render_ui_only
 * очищает экран фоном и рисует только UI (RR_PASS_UI), не трогая сцену. */
static void build_menu_frame(app_ctx *ctx, int gl_ready, int capture, int ui_present,
                             rr_frame_desc *fd) {
    memset(fd, 0, sizeof(*fd));
    fd->struct_size = (uint32_t)sizeof(*fd);
    fd->flags = 0u;
    if (gl_ready && ctx->opt.vsync)
        fd->flags |= RR_FLAG_VSYNC;
    if (capture)
        fd->flags |= RR_FLAG_CAPTURE;
    if (ui_present)
        fd->flags |= RR_FLAG_UI;
    memset(&ctx->vl_frame, 0, sizeof(ctx->vl_frame));
}

/* ----------------------------------------------------------- screenshot */

static int save_screenshot(const char *path, int force, int width, int height) {
    int stride = width * 4;
    uint8_t *pixels;
    rr_image img;
    char tmp_path[4096];
    mt_status st;
    pixels = (uint8_t *)malloc((size_t)stride * (size_t)height);
    if (!pixels) {
        err_msg("MT-E-INTERNAL", "out of memory for screenshot %dx%d", width, height);
        return 0;
    }
    memset(&img, 0, sizeof(img));
    img.struct_size = (uint32_t)sizeof(img);
    img.width = width;
    img.height = height;
    img.stride = stride;
    img.format = 0u;
    img.data = pixels;
    img.capacity = (size_t)stride * (size_t)height;
    st = rr_capture(&img);
    if (st != MT_OK) {
        err_msg("MT-E-RENDER", "rr_capture failed: %s (%s)", rr_status_string((rr_status)st),
                rr_last_error());
        free(pixels);
        return 0;
    }
    if (strlen(path) + 5u >= sizeof(tmp_path)) {
        err_msg("MT-E-ARG", "screenshot path too long");
        free(pixels);
        return 0;
    }
    snprintf(tmp_path, sizeof(tmp_path), "%s.tmp", path);
    if (!write_png_rgb(tmp_path, width, height, pixels, stride)) {
        remove(tmp_path);
        err_msg("MT-E-IO-WRITE", "cannot write screenshot %s", path);
        free(pixels);
        return 0;
    }
    if (force)
        remove(path);
    if (rename(tmp_path, path) != 0) {
        remove(tmp_path);
        err_msg("MT-E-IO-WRITE", "cannot replace screenshot %s", path);
        free(pixels);
        return 0;
    }
    free(pixels);
    return 1;
}

/* --------------------------------------------------------------- HID/UI */

static void raw_fill(hid_raw_sample *r, const int32_t axes[HID_MAX_AXES]) {
    int i;
    memset(r, 0, sizeof(*r));
    r->axis_count = (uint8_t)HID_MAX_AXES;
    for (i = 0; i < (int)HID_MAX_AXES; i++)
        r->axis_raw[i] = axes ? axes[i] : 1024;
    r->button_count = 0u;
    r->report_len = 19u;
    r->flags = HID_RAW_FLAG_SYNTHETIC;
}

static int32_t us_to_raw(uint16_t us) {
    int32_t v = ((int32_t)us - 1000) * 2047;
    if (v < 0)
        v = 0;
    return (v + 500) / 1000;
}

/* ------------------------------------------------- T-101: hot-plug/выбор HID */

static const char *app_hid_backend_name(uint8_t b) {
    switch (b) {
    case HID_BACKEND_AUTO:
        return "auto";
    case HID_BACKEND_HIDAPI:
        return "hidapi";
    case HID_BACKEND_SDL_JOYSTICK:
        return "sdl_joystick";
    case HID_BACKEND_WEBHID:
        return "webhid";
    case HID_BACKEND_GAMEPAD:
        return "gamepad";
    case HID_BACKEND_KEYBOARD:
        return "keyboard";
    case HID_BACKEND_REPLAY:
        return "replay";
    default:
        return "unknown";
    }
}

static void app_hid_events_str(uint32_t ev, char *buf, size_t cap) {
    static const struct {
        uint32_t bit;
        const char *name;
    } names[] = {{HID_HOTPLUG_EVT_ATTACHED, "attached"},
                 {HID_HOTPLUG_EVT_DETACHED, "detached"},
                 {HID_HOTPLUG_EVT_SWITCHED, "switched"},
                 {HID_HOTPLUG_EVT_KEYBOARD_FALLBACK, "keyboard_fallback"},
                 {HID_HOTPLUG_EVT_KEYBOARD_LEFT, "keyboard_left"},
                 {HID_HOTPLUG_EVT_OPEN_FAILED, "open_failed"}};
    size_t pos = 0u;
    size_t i;
    if (!buf || cap == 0u)
        return;
    buf[0] = '\0';
    for (i = 0u; i < sizeof(names) / sizeof(names[0]); i++) {
        int n;
        if ((ev & names[i].bit) == 0u)
            continue;
        n = snprintf(buf + pos, cap - pos, "%s%s", pos ? "+" : "", names[i].name);
        if (n < 0 || (size_t)n >= cap - pos)
            break;
        pos += (size_t)n;
    }
    if (pos == 0u)
        snprintf(buf, cap, "none");
}

static void app_hid_refresh_state(app_ctx *ctx) {
    hid_hotplug_status hs;
    if (!ctx || !ctx->hid_ready)
        return;
    memset(&hs, 0, sizeof(hs));
    hs.struct_size = (uint32_t)sizeof(hs);
    hid__hotplug_status_get(&hs);
    ctx->hid_hotplug_devices = hs.device_count;
    ctx->hid_hotplug_selected = hs.selected_index;
    ctx->hid_hotplug_keyboard = hs.keyboard_fallback ? 1 : 0;
    ctx->hid_hotplug_manual_kb = hs.manual_keyboard ? 1 : 0;
    ctx->hid_opened = hs.device_open ? 1 : 0;
    ctx->hid_keyboard_backend = hs.keyboard_fallback ? 1 : 0;
    ctx->hid_connected_flag = hs.connected ? 1 : 0;
    if (hs.active_path[0] != '\0')
        snprintf(ctx->hid_device_path, sizeof(ctx->hid_device_path), "%s", hs.active_path);
    else if (hs.selected_path[0] != '\0')
        snprintf(ctx->hid_device_path, sizeof(ctx->hid_device_path), "%s", hs.selected_path);
    else
        ctx->hid_device_path[0] = '\0';
}

static void app_hid_hotplug_poll(app_ctx *ctx) {
    uint32_t ev = 0u;
    hid_hotplug_status hs;
    hid_device_info dinfo;
    char evbuf[128];
    if (!ctx || !ctx->hid_ready)
        return;
    if (ctx->hid_hotplug_active)
        ev = hid__hotplug_poll();
    app_hid_refresh_state(ctx);
    if (ctx->hid_cal_state_logged != 0 &&
        (strcmp(ctx->hid_cal_active_path, ctx->hid_device_path) != 0 ||
         (ev & (HID_HOTPLUG_EVT_SWITCHED | HID_HOTPLUG_EVT_KEYBOARD_FALLBACK |
                HID_HOTPLUG_EVT_KEYBOARD_LEFT | HID_HOTPLUG_EVT_DETACHED)) != 0u)) {
        snprintf(ctx->hid_cal_active_path, sizeof(ctx->hid_cal_active_path), "%s",
                 ctx->hid_device_path);
        /* T-145 использует этот же путь перезагрузки калибровки по ключу. */
        app_hid_calibration_reload(ctx, 0);
        printf("mt_app: CALIBRATION_SWITCHED key=%s kind=%s complete=%d found=%d blocked=%d "
               "path=%s\n",
               ctx->settings.calibration_key[0] ? ctx->settings.calibration_key : "-",
               ctx->settings.calibration_kind[0] ? ctx->settings.calibration_kind : "-",
               ctx->settings.calibration_complete, ctx->settings.calibration_found,
               ctx->hid_cal_blocked, ctx->hid_device_path[0] ? ctx->hid_device_path : "-");
    }
    if (ev == 0u)
        return;
    ctx->hid_hotplug_events++;
    if ((ev & HID_HOTPLUG_EVT_SWITCHED) != 0u)
        ctx->hid_hotplug_switches++;
    app_hid_events_str(ev, evbuf, sizeof(evbuf));
    memset(&hs, 0, sizeof(hs));
    hs.struct_size = (uint32_t)sizeof(hs);
    hid__hotplug_status_get(&hs);
    memset(&dinfo, 0, sizeof(dinfo));
    if (hs.active_index >= 0)
        (void)hid__hotplug_device_get(hs.active_index, &dinfo);
    else if (hs.selected_index >= 0)
        (void)hid__hotplug_device_get(hs.selected_index, &dinfo);
    printf("mt_app: HID_HOTPLUG evt=%s devices=%d active=%d selected=%d backend=%s "
           "keyboard_fallback=%d manual_keyboard=%d path=%s product=\"%s\"\n",
           evbuf, hs.device_count, hs.active_index, hs.selected_index,
           app_hid_backend_name(hs.active_backend), hs.keyboard_fallback ? 1 : 0,
           hs.manual_keyboard ? 1 : 0, (hs.active_path[0] != '\0') ? hs.active_path : "-",
           dinfo.product[0] != '\0' ? dinfo.product : "-");
}

static void app_hid_device_cycle(app_ctx *ctx, int dir) {
    hid_hotplug_status hs;
    hid_device_info d;
    int n;
    int nslots;
    int cur_slot;
    int next_slot;
    int target_index;
    int rc;
    const char *target_path = "keyboard";
    if (!ctx || !ctx->hid_ready || !ctx->hid_hotplug_active)
        return;
    memset(&hs, 0, sizeof(hs));
    hs.struct_size = (uint32_t)sizeof(hs);
    hid__hotplug_status_get(&hs);
    n = hs.device_count;
    if (n < 0)
        n = 0;
    nslots = n + 1;
    if (!hs.manual_keyboard && hs.selected_index >= 0 && hs.selected_index < n)
        cur_slot = hs.selected_index;
    else
        cur_slot = n;
    next_slot = (cur_slot + (dir > 0 ? 1 : -1) + nslots) % nslots;
    target_index = (next_slot >= n) ? -1 : next_slot;
    if (target_index >= 0) {
        memset(&d, 0, sizeof(d));
        if (hid__hotplug_device_get(target_index, &d) == 0)
            target_path = d.path;
    }
    rc = hid__hotplug_select(target_index);
    printf("mt_app: HID_DEVICE_SELECT source=key slot=%d index=%d path=%s ok=%d\n", next_slot,
           target_index, target_path, rc == 0 ? 1 : 0);
    if (rc == 0) {
        int ok = 0;
        memset(&hs, 0, sizeof(hs));
        hs.struct_size = (uint32_t)sizeof(hs);
        hid__hotplug_status_get(&hs);
        app_hid_device_set(&ctx->hid_dev, hs.manual_keyboard ? "" : hs.selected_path,
                           hs.manual_keyboard);
        if (!ctx->hid_dev.disabled)
            ok = (app_hid_device_save(&ctx->hid_dev) == 0) ? 1 : 0;
        printf("mt_app: HID_DEVICE_SAVED path=%s ok=%d skipped=%d\n", ctx->hid_dev.path, ok,
               ctx->hid_dev.disabled ? 1 : 0);
    }
    app_hid_hotplug_poll(ctx);
}

static void app_hid_make_fake(hid_device_info *d, uint16_t vid, uint16_t pid, const char *product,
                              const char *path) {
    memset(d, 0, sizeof(*d));
    d->vendor_id = vid;
    d->product_id = pid;
    snprintf(d->path, sizeof(d->path), "%s", path);
    snprintf(d->product, sizeof(d->product), "%s", product);
    d->usage_page = 1u;
    d->usage = 5u;
    d->release_number = 0x0100u;
    d->interface_number = 0u;
    d->bus = 3u;
    d->backend = (uint8_t)HID_BACKEND_REPLAY;
    d->is_gamepad = 1u;
    d->report_len = 19u;
    d->poll_hz_max = 1000u;
}

static int app_scen_hotplug_stage_devices(int stage) {
    hid_device_info devs[2];
    hid_device_info a;
    hid_device_info b;
    int count = 0;
    app_hid_make_fake(&a, 0x1209u, 0x4F55u, "Virtual Pocket A", "virtual://hp-a");
    app_hid_make_fake(&b, 0x1209u, 0x4F56u, "Virtual Pocket B", "virtual://hp-b");
    switch (stage) {
    case 0:
        devs[count++] = a;
        break;
    case 1:
        devs[count++] = a;
        devs[count++] = b;
        break;
    case 2:
        devs[count++] = b;
        break;
    case 3:
        devs[count++] = b;
        devs[count++] = a;
        break;
    case 4:
        devs[count++] = a;
        break;
    case 5:
        break;
    case 6:
        devs[count++] = b;
        break;
    default:
        break;
    }
    return hid__hotplug_debug_set_devices(devs, count);
}

/* T-145: эмуляция физических пультов с уникальным serial (debug-устройства
 * с USB-путём требуют калибровку по T-144). A — калиброван, B — нет. */
static int app_scen_hotplugcal_stage_devices(int stage) {
    hid_device_info devs[2];
    hid_device_info a;
    hid_device_info b;
    int count = 0;
    app_hid_make_fake(&a, 0x1209u, 0x4F54u, "Pocket A", "usb://hp-a");
    snprintf(a.serial, sizeof(a.serial), "%s", "HP-A");
    app_hid_make_fake(&b, 0x1209u, 0x4F54u, "Pocket B", "usb://hp-b");
    snprintf(b.serial, sizeof(b.serial), "%s", "HP-B");
    switch (stage) {
    case 0:
        devs[count++] = b;
        break;
    case 1:
        devs[count++] = a;
        break;
    case 2:
        snprintf(a.path, sizeof(a.path), "%s", "usb://hp-a2");
        devs[count++] = a;
        break;
    case 3:
        devs[count++] = b;
        break;
    case 4:
        break;
    case 5:
        devs[count++] = a;
        break;
    case 6:
        devs[count++] = b;
        break;
    default:
        break;
    }
    return hid__hotplug_debug_set_devices(devs, count);
}

static void app_apply_scenario_hotplug(app_ctx *ctx, int frame_no) {
    int stage = -1;
    int hotcal = 0;
    if (!ctx || (ctx->opt.scenario != SCEN_HOTPLUG && ctx->opt.scenario != SCEN_HOTPLUG_CAL))
        return;
    hotcal = (ctx->opt.scenario == SCEN_HOTPLUG_CAL) ? 1 : 0;
    if (hotcal) {
        switch (frame_no) {
        case 40:
            stage = 1;
            break;
        case 70:
            stage = 2;
            break;
        case 100:
            stage = 3;
            break;
        case 130:
            stage = 4;
            break;
        case 160:
            stage = 5;
            break;
        case 190:
            stage = 6;
            break;
        default:
            break;
        }
    } else {
        switch (frame_no) {
        case 10:
            stage = 1;
            break;
        case 50:
            stage = 2;
            break;
        case 80:
            stage = 3;
            break;
        case 110:
            stage = 4;
            break;
        case 130:
            stage = 5;
            break;
        case 150:
            stage = 6;
            break;
        case 170:
            stage = 7;
            break;
        default:
            break;
        }
    }
    if (stage >= 0) {
        int rc = hotcal ? app_scen_hotplugcal_stage_devices(stage)
                        : app_scen_hotplug_stage_devices(stage);
        printf("mt_app: HID_SCEN devices stage=%d rc=%d\n", stage, rc);
    }
}

/* T-147: детерминированная эмуляция неактивного/свёрнутого окна для
 * headless e2e (реальные события окна в CI недоступны). */
static void app_apply_scenario_window_state(app_ctx *ctx, int frame_no) {
    const char *state = NULL;
    if (!ctx)
        return;
    if (ctx->opt.scenario == SCEN_BF_BRIDGE_BG) {
        if (frame_no == 60) {
            ctx->focus_lost = 1;
            ctx->sim_minimized = 0;
            state = "focus_lost";
        } else if (frame_no == 180) {
            ctx->focus_lost = 0;
            ctx->sim_minimized = 1;
            state = "minimized";
        } else if (frame_no == 300) {
            ctx->focus_lost = 0;
            ctx->sim_minimized = 0;
            state = "active";
        }
    }
    if (state)
        printf("mt_app: WINDOW_STATE state=%s frame=%d\n", state, frame_no);
}

/* T-144: статус калибровки активного пульта, блокировка и синхронизация UI. */
static uint8_t app_cal_ui_state(const app_ctx *ctx) {
    if (ctx->hid_cal_blocked)
        return (uint8_t)UI_CAL_STATE_REQUIRED;
    if (!ctx->hid_cal_required)
        return (uint8_t)UI_CAL_STATE_EXEMPT;
    if (ctx->hid_cal_shared)
        return (uint8_t)UI_CAL_STATE_SHARED;
    return (uint8_t)UI_CAL_STATE_OK;
}

static void app_ui_cal_sync(app_ctx *ctx) {
    char label[APP_CAL_DEVICE_LABEL_MAX];
    if (!ctx || !ctx->ui)
        return;
    if (ctx->settings.calibration_device[0] != '\0')
        snprintf(label, sizeof(label), "%s", ctx->settings.calibration_device);
    else
        snprintf(label, sizeof(label), "%s", "-");
    ui_cal_state_set(ctx->ui, app_cal_ui_state(ctx), (uint8_t)ctx->hid_cal_center_warn,
                     (uint8_t)ctx->hid_cal_shared, label,
                     ctx->settings.calibration_key[0] ? ctx->settings.calibration_key : "-");
}

/* T-145: статус подключения hot-plug пульта для UI-баннера (блокировка/отключение/
 * клавиатурный fallback). Обычный подключённый пульт баннер не рисует. */
static void app_ui_link_sync(app_ctx *ctx) {
    uint8_t state = (uint8_t)UI_HID_LINK_NONE;
    if (!ctx || !ctx->ui)
        return;
    if (ctx->hid_cal_blocked) {
        state = (uint8_t)UI_HID_LINK_BLOCKED;
    } else if (ctx->hid_hotplug_active) {
        if (ctx->hid_keyboard_backend) {
            if (!ctx->hid_hotplug_manual_kb)
                state = (uint8_t)UI_HID_LINK_FALLBACK;
        } else if (ctx->hid_opened && !ctx->hid_connected_flag) {
            state = (uint8_t)UI_HID_LINK_DISCONNECTED;
        } else if (ctx->hid_opened && ctx->hid_connected_flag) {
            state = (uint8_t)UI_HID_LINK_CONNECTED;
        }
    }
    ui_hid_link_set(ctx->ui, state, ctx->hid_device_path[0] ? ctx->hid_device_path : "");
}

static void app_hid_calibration_apply_state(app_ctx *ctx, int log_changes) {
    const hid_profile *p;
    int complete;
    int req;
    int packed;
    if (!ctx)
        return;
    p = hid_get_profile();
    complete = (p && app_settings_calibration_profile_complete(p)) ? 1 : 0;
    req = (hid__device_calibration_required() || ctx->hid_cal_force_required) ? 1 : 0;
    ctx->hid_cal_required = req;
    /* Для физического пульта калибровка действительна только если профиль
     * полный И есть запись/калибровка для активного ключа устройства. */
    ctx->hid_cal_valid = (complete && (!req || ctx->settings.calibration_found)) ? 1 : 0;
    ctx->hid_cal_blocked = (req && !ctx->hid_cal_valid) ? 1 : 0;
    ctx->hid_cal_shared = (ctx->settings.calibration_shared && req) ? 1 : 0;
    ctx->hid_cal_center_warn = p ? app_settings_calibration_center_nonzero(p) : 0;
    ctx->settings.calibration_complete = complete;
    app_ui_cal_sync(ctx);
    app_ui_link_sync(ctx);
    packed = (ctx->hid_cal_required ? 1 : 0) | (ctx->hid_cal_valid ? 2 : 0) |
             (ctx->hid_cal_blocked ? 4 : 0) | (ctx->hid_cal_shared ? 8 : 0) |
             (ctx->hid_cal_center_warn ? 16 : 0);
    if (log_changes && packed + 1 != ctx->hid_cal_state_logged) {
        ctx->hid_cal_state_logged = packed + 1;
        printf("mt_app: CAL_STATE required=%d valid=%d blocked=%d shared=%d complete=%d found=%d "
               "center_warn=%d key=%s kind=%s\n",
               ctx->hid_cal_required, ctx->hid_cal_valid, ctx->hid_cal_blocked, ctx->hid_cal_shared,
               complete, ctx->settings.calibration_found, ctx->hid_cal_center_warn,
               ctx->settings.calibration_key[0] ? ctx->settings.calibration_key : "-",
               ctx->settings.calibration_kind[0] ? ctx->settings.calibration_kind : "-");
    }
}

static void app_hid_calibration_reload(app_ctx *ctx, int log_loaded) {
    char cerr[256];
    int crc = 0;
    if (!ctx)
        return;
    app_settings_calibration_update_key(&ctx->settings);
    if (!ctx->settings.disabled) {
        cerr[0] = '\0';
        crc = app_settings_load_calibration(&ctx->settings, cerr, sizeof(cerr));
        if (crc < 0)
            err_msg("MT-E-CONFIG", "calibration ignored: %s", cerr);
    } else {
        ctx->settings.calibration_found = 0;
    }
    if (log_loaded) {
        printf("mt_app: CALIBRATION_LOADED path=%s ok=%d migrated=%d skipped=%d key=%s kind=%s "
               "shared=%d complete=%d\n",
               ctx->settings.disabled ? "-" : ctx->settings.calibration_path, crc > 0 ? 1 : 0,
               ctx->settings.calibration_migrated, ctx->settings.disabled ? 1 : 0,
               ctx->settings.calibration_key[0] ? ctx->settings.calibration_key : "-",
               ctx->settings.calibration_kind[0] ? ctx->settings.calibration_kind : "-",
               ctx->settings.calibration_shared, ctx->settings.calibration_complete);
    }
    app_hid_calibration_apply_state(ctx, 1);
}

static void app_hid_safe_rc(mt_rc_frame *rf) {
    int i;
    if (!rf)
        return;
    memset(rf, 0, sizeof(*rf));
    for (i = 0; i < 16; i++) {
        rf->rc_us[i] = 1500u;
        rf->switch_state[i] = 0xFFu;
    }
    /* hid_to_rc: rc_us[2]=yaw, rc_us[3]=throttle; aux1..12 = rc_us[4..15]. */
    rf->rc_us[3] = 1000u;
    for (i = 4; i < 16; i++)
        rf->rc_us[i] = 1000u;
    rf->channel_count = 16u;
}

static int app_hid_setup(app_ctx *ctx, int window_mode) {
    char err[256];
    uint8_t *json;
    size_t len = 0u;
    hid_profile prof;
    hid_status hs;
    int rc;
    int i;

    if (hid_init() != 0) {
        err_msg("MT-E-HID", "hid_init failed");
        return 4;
    }
    ctx->hid_ready = 1;
    json = slurp_file(ctx->opt.hid_profile_path, &len);
    if (!json) {
        err_msg("MT-E-IO-NOTFOUND", "cannot read HID profile %s", ctx->opt.hid_profile_path);
        return 3;
    }
    err[0] = '\0';
    rc = hid_profile_from_json((const char *)json, len, &prof, err, sizeof(err));
    free(json);
    if (rc < 0) {
        err_msg("MT-E-CONFIG", "cannot parse HID profile: %s", err);
        return 1;
    }
    if (hid_set_profile(&prof) != 0) {
        err_msg("MT-E-CONFIG", "hid_set_profile failed");
        return 1;
    }
    ctx->hid_profile_loaded = 1;
    /* T-144: сценарии калибровки/блокировки явно проверяют политику даже для
     * синтетического ввода (обычные тестовые/виртуальные сценарии освобождены). */
    ctx->hid_cal_force_required =
        (ctx->opt.scenario == SCEN_CALIB || ctx->opt.scenario == SCEN_CALBLOCK) ? 1 : 0;
    for (i = 0; i < 16; i++)
        ctx->sim.rc.rc_us[i] = 1500u;
    ctx->sim.rc.rc_us[2] = 1000u;
    ctx->sim.rc.rc_us[4] = 1000u;
    ctx->sim.rc.channel_count = 16u;

    {
        int disabled =
            (ctx->opt.no_save || (ctx->opt.headless && !ctx->opt.settings_explicit)) ? 1 : 0;
        app_hid_device_init(&ctx->hid_dev, ctx->opt.settings_path, disabled);
        (void)app_hid_device_load(&ctx->hid_dev);
        printf("mt_app: HID_DEVICE_SETTINGS path=%s loaded=%d pref_keyboard=%d device_path=%s "
               "saves=%u\n",
               ctx->hid_dev.path, ctx->hid_dev.loaded, ctx->hid_dev.prefer_keyboard,
               ctx->hid_dev.selected_path[0] ? ctx->hid_dev.selected_path : "-",
               (unsigned)ctx->hid_dev.saves);
    }

    if (ctx->opt.scenario == SCEN_HOTPLUG || ctx->opt.scenario == SCEN_HOTPLUG_CAL) {
        hid_device_config cfg;
        int hotcal = (ctx->opt.scenario == SCEN_HOTPLUG_CAL) ? 1 : 0;
        if (hotcal) {
            hid__hotplug_debug_set_calibration_required(1);
            (void)app_scen_hotplugcal_stage_devices(0);
        } else {
            (void)app_scen_hotplug_stage_devices(0);
        }
        memset(&cfg, 0, sizeof(cfg));
        cfg.struct_size = (uint32_t)sizeof(cfg);
        cfg.backend = HID_BACKEND_AUTO;
        cfg.channels = 16u;
        cfg.poll_hz = 1000u;
        cfg.read_timeout_ms = 1u;
        cfg.flags = HID_OPEN_KEYBOARD_FALLBACK | HID_OPEN_AUTO_RECONNECT;
        hid__hotplug_enable(&cfg);
        hid__hotplug_set_preference(ctx->hid_dev.selected_path, ctx->hid_dev.prefer_keyboard);
        ctx->hid_hotplug_active = 1;
        if (hid_open(HID_DEVICE_ANY, &cfg) == 0) {
            ctx->hid_opened = 1;
        } else {
            ctx->hid_synthetic = 1;
        }
    } else if (ctx->opt.scenario != SCEN_NONE || ctx->opt.input_mode == APP_INPUT_SYNTHETIC)
        ctx->hid_synthetic = 1;
    else if (ctx->opt.input_mode == APP_INPUT_KEYBOARD) {
        hid_device_config cfg;
        memset(&cfg, 0, sizeof(cfg));
        cfg.struct_size = (uint32_t)sizeof(cfg);
        cfg.backend = HID_BACKEND_KEYBOARD;
        cfg.channels = 16u;
        cfg.poll_hz = 1000u;
        if (hid_open(HID_DEVICE_ANY, &cfg) == 0) {
            ctx->hid_opened = 1;
            ctx->hid_keyboard_backend = 1;
        } else {
            ctx->hid_synthetic = 1;
        }
    } else if (!window_mode || !mt_app_sdl_available()) {
        ctx->hid_synthetic = 1;
    } else {
        hid_device_config cfg;
        memset(&cfg, 0, sizeof(cfg));
        cfg.struct_size = (uint32_t)sizeof(cfg);
        cfg.backend = HID_BACKEND_AUTO;
        cfg.channels = 16u;
        cfg.poll_hz = 1000u;
        cfg.read_timeout_ms = 1u;
        cfg.flags = HID_OPEN_KEYBOARD_FALLBACK | HID_OPEN_AUTO_RECONNECT;
        hid__hotplug_enable(&cfg);
        if (ctx->hid_dev.loaded)
            hid__hotplug_set_preference(ctx->hid_dev.selected_path, ctx->hid_dev.prefer_keyboard);
        if (hid_open(HID_DEVICE_ANY, &cfg) == 0) {
            ctx->hid_opened = 1;
            ctx->hid_hotplug_active = 1;
            memset(&hs, 0, sizeof(hs));
            hs.struct_size = (uint32_t)sizeof(hs);
            hid_get_status(&hs);
            if (hs.backend == (uint8_t)HID_BACKEND_KEYBOARD)
                ctx->hid_keyboard_backend = 1;
            else if (hs.backend == (uint8_t)HID_BACKEND_REPLAY)
                ctx->hid_synthetic = 1;
        } else {
            ctx->hid_synthetic = 1;
        }
    }
    app_hid_hotplug_poll(ctx);
    snprintf(ctx->hid_cal_active_path, sizeof(ctx->hid_cal_active_path), "%s",
             ctx->hid_device_path);
    app_hid_calibration_reload(ctx, 1);
    printf("mt_app: HID mode=%s profile=%s keyboard_fallback=%d\n",
           ctx->hid_synthetic
               ? "synthetic"
               : (ctx->hid_keyboard_backend ? "keyboard" : (ctx->hid_opened ? "device" : "none")),
           ctx->opt.hid_profile_path, ctx->hid_keyboard_backend);
    return 0;
}

static void app_hid_shutdown(app_ctx *ctx) {
    if (!ctx->hid_ready)
        return;
    if (ctx->hid_opened) {
        (void)hid_close();
        ctx->hid_opened = 0;
    }
    hid_shutdown();
    ctx->hid_ready = 0;
}

static void app_inject_frame_hid(app_ctx *ctx, int frame_no) {
    int32_t a[HID_MAX_AXES];
    hid_raw_sample r;
    int i;
    int s;
    if (!ctx->hid_ready || !(ctx->hid_synthetic || ctx->opt.scenario == SCEN_HOTPLUG ||
                             ctx->opt.scenario == SCEN_HOTPLUG_CAL))
        return;
    if (ctx->uist.screen == UI_SCREEN_PAUSE || ctx->focus_lost)
        return;
    for (i = 0; i < (int)HID_MAX_AXES; i++)
        a[i] = 1024;
    if (ctx->opt.scenario == SCEN_CALIB) {
        if (ctx->uist.screen == UI_SCREEN_CALIBRATION) {
            /* T-099: детерминированный таймлайн по кадрам — центр (шаг 1), края всех
             * осей (шаг 2), затем 4 направления с удержанием >=250 мс (шаг 3).
             * Каждый кадр ≈133 тика 8 кГц; блок направления 22 кадра: 18 удержание,
             * 4 возврат в центр (сброс захвата). Направления: roll=axis0 вверх,
             * pitch=axis1 вниз (инверсия), throttle=axis2 вверх, yaw=axis3 вверх. */
            (void)s;
            for (i = 0; i < (int)HID_MAX_AXES; i++)
                a[i] = 1024;
            if (frame_no >= 34 && frame_no <= 45) {
                int32_t v = (frame_no & 1) ? 2047 : 0;
                for (i = 0; i < 4; i++)
                    a[i] = v;
            } else if (frame_no >= 46 && frame_no <= 133) {
                int off = frame_no - 46;
                int block = off / 22;
                int phase = off % 22;
                if (phase < 18) {
                    if (block == 0)
                        a[0] = 2047;
                    else if (block == 1)
                        a[1] = 0;
                    else if (block == 2)
                        a[2] = 2047;
                    else if (block == 3)
                        a[3] = 2047;
                }
            }
            raw_fill(&r, a);
            r.tick_hint = (uint32_t)ctx->app_tick;
            (void)hid_inject_sample(&r);
            return;
        }
        if (ctx->uist.screen == UI_SCREEN_BINDINGS) {
            a[4] = (frame_no & 1) ? 2047 : 0;
            a[5] = (frame_no % 3 == 0) ? 0 : 2047;
            a[6] = 1024;
            raw_fill(&r, a);
            r.tick_hint = (uint32_t)ctx->app_tick;
            (void)hid_inject_sample(&r);
            return;
        }
    }
    if (ctx->opt.scenario == SCEN_BINDINGS && ctx->uist.screen == UI_SCREEN_BINDINGS) {
        /* AUX2 (axis5): high -> low (descending) на кадре 72 — игнорируется;
         * AUX4 (axis7): low -> high на кадре 80 — привязка FREE AUX. */
        a[4] = 0;
        a[5] = (frame_no < 72) ? 2047 : 0;
        a[6] = 0;
        a[7] = (frame_no < 80) ? 0 : 2047;
        raw_fill(&r, a);
        r.tick_hint = (uint32_t)ctx->app_tick;
        (void)hid_inject_sample(&r);
        return;
    }
    if (ctx->uist.screen == UI_SCREEN_FLIGHT || ctx->uist.screen == UI_SCREEN_PAUSE) {
        if (ctx->opt.scenario == SCEN_STAGE4 || ctx->opt.scenario == SCEN_STAGE4_BANDO ||
            ctx->opt.scenario == SCEN_INPUT) {
            uint64_t ft = ctx->sim.fc_tick;
            uint16_t tus =
                (ft < MT_APP_SCEN_THROTTLE_TICKS) ? 1000u : (uint16_t)ctx->opt.throttle_us;
            /* T-134: проверочные сценарии (stage4/stage4-bando/input) держат
             * roll/pitch/yaw по центру, чтобы проверки паритета/приёмки не
             * искажались демо-стиками. Ненулевые стики — только явный демо-режим
             * --demo-sticks (маркер demo_sticks=1 в сводке). */
            if (ft >= MT_APP_SCEN_THROTTLE_TICKS && ctx->opt.demo_sticks) {
                a[0] = 1177;
                a[1] = 1126;
                a[3] = 973;
            } else {
                a[0] = 1024;
                a[1] = 1024;
                a[3] = 1024;
            }
            a[2] = us_to_raw(tus);
            a[4] = (ft < MT_APP_SCEN_ARM_TICKS) ? 0 : 2047;
            a[5] = 0;
            a[6] = 0;
            a[7] = 1024;
        } else {
            fc_rc_input tmp;
            mt_sim_fc_fill_rc_bf(ctx->sim.fc_tick, (uint16_t)ctx->opt.throttle_us, &tmp);
            a[0] = us_to_raw(tmp.rc_us[0]);
            a[1] = us_to_raw(tmp.rc_us[1]);
            a[2] = us_to_raw(tmp.rc_us[2]);
            a[3] = us_to_raw(tmp.rc_us[3]);
            a[4] = (tmp.rc_us[4] >= 1700u) ? 2047 : 0;
            a[5] = 0;
            a[6] = 0;
            a[7] = 1024;
        }
        raw_fill(&r, a);
        r.tick_hint = (uint32_t)ctx->app_tick;
        (void)hid_inject_sample(&r);
        return;
    }
    /* Вне полёта: нейтральный сэмпл, чтобы пульт оставался подключённым. */
    raw_fill(&r, NULL);
    r.tick_hint = (uint32_t)ctx->app_tick;
    (void)hid_inject_sample(&r);
}

static void app_ui_hid_sample(app_ctx *ctx, int frame_no, mt_input_sample *out) {
    memset(out, 0, sizeof(*out));
    if (ctx->opt.scenario == SCEN_CALIB && ctx->uist.screen == UI_SCREEN_CALIBRATION) {
        /* Как у реального устройства: последний tick-сэмпл в CALIBRATION устарел
         * (hid_tick_begin выключен), живой мастер обязан брать значения из hid_poll_raw. */
        (void)frame_no;
        out->connected = 1u;
        return;
    }
    if (ctx->opt.scenario == SCEN_CALIB && ctx->uist.screen == UI_SCREEN_BINDINGS) {
        out->connected = 1u;
        out->switches = (frame_no & 1) ? 0x1u : 0u;
        return;
    }
    if (ctx->hid_ready) {
        mt_input_tick_sample ts;
        memset(&ts, 0, sizeof(ts));
        if (hid_get_last_sample(&ts) == 0 && (ts.flags & HID_TICK_VALID) != 0u) {
            memcpy(out->ch, ts.ch, sizeof(out->ch));
            out->seq = ts.seq;
            out->switches = ts.switches;
            out->connected =
                ((ts.flags & (HID_TICK_FAILSAFE | HID_TICK_DISCONNECTED)) == 0u) ? 1u : 0u;
        }
    }
}

static ui_key app_ui_key_from_code(uint8_t code) {
    switch (code) {
    case MT_APP_KEY_UP:
        return UI_KEY_UP;
    case MT_APP_KEY_DOWN:
        return UI_KEY_DOWN;
    case MT_APP_KEY_LEFT:
        return UI_KEY_LEFT;
    case MT_APP_KEY_RIGHT:
        return UI_KEY_RIGHT;
    case MT_APP_KEY_CONFIRM:
        return UI_KEY_CONFIRM;
    case MT_APP_KEY_BACK:
        return UI_KEY_BACK;
    case MT_APP_KEY_PAUSE:
        return UI_KEY_PAUSE;
    case MT_APP_KEY_RESTART:
        return UI_KEY_RESTART;
    case MT_APP_KEY_TAB_PREV:
        return UI_KEY_TAB_PREV;
    case MT_APP_KEY_TAB_NEXT:
        return UI_KEY_TAB_NEXT;
    case MT_APP_KEY_DELETE:
        return UI_KEY_DELETE;
    case MT_APP_KEY_PAGE_UP:
        return UI_KEY_PAGE_UP;
    case MT_APP_KEY_PAGE_DOWN:
        return UI_KEY_PAGE_DOWN;
    case MT_APP_KEY_LANG:
        return UI_KEY_LANG;
    case MT_APP_KEY_OSD_TOGGLE:
        return UI_KEY_OSD_TOGGLE;
    case MT_APP_KEY_DEBUG:
        return UI_KEY_DEBUG;
    default:
        return UI_KEY_NONE;
    }
}

static void app_adjust_snr_key(app_ctx *ctx, uint8_t code, int pressed, int repeat) {
    float delta;
    float before;
    int was_fixed;
    if (!pressed)
        return;
    if (code == MT_APP_KEY_SNR_UP)
        delta = MT_VL_SNR_FIXED_STEP_DB;
    else if (code == MT_APP_KEY_SNR_DOWN)
        delta = -MT_VL_SNR_FIXED_STEP_DB;
    else
        return;
    before = ctx->scene.vl_cfg.snr_fixed_db;
    was_fixed = ctx->scene.vl_cfg.snr_fixed;
    mt_vl_adjust_fixed_snr(&ctx->scene.vl_cfg, delta);
    if (!was_fixed || ctx->scene.vl_cfg.snr_fixed_db != before) {
        ctx->snr_manual_changes++;
        printf("mt_app: SNR_MANUAL snr_db=%.2f fixed=%d screen=%s repeat=%d\n",
               (double)ctx->scene.vl_cfg.snr_fixed_db, ctx->scene.vl_cfg.snr_fixed ? 1 : 0,
               (ctx->ui && ctx->ui_ready) ? ui_screen_id(ctx->uist.screen) : "-", repeat ? 1 : 0);
    }
}

static int app_try_restart(app_ctx *ctx);

static void app_push_key(app_ctx *ctx, uint8_t code, int pressed, int repeat) {
    ui_key_event ev;
    ui_key key;
    /* T-101 (PP3): выбор HID-устройства/клавиатуры в строке «Устройство»
     * вкладки «Ввод» настроек (LEFT/RIGHT). UI-строку не меняем. */
    if (ctx->hid_hotplug_active && pressed && !repeat && ctx->ui &&
        ctx->uist.screen == UI_SCREEN_SETTINGS && ctx->uist.tab == 2u && ctx->uist.focus == 0u &&
        (code == MT_APP_KEY_LEFT || code == MT_APP_KEY_RIGHT)) {
        app_hid_device_cycle(ctx, code == MT_APP_KEY_RIGHT ? 1 : -1);
        return;
    }
    /* T-096: ручное SNR в полёте обрабатывается в приложении, в UI не идёт. */
    if (code == MT_APP_KEY_SNR_UP || code == MT_APP_KEY_SNR_DOWN) {
        app_adjust_snr_key(ctx, code, pressed, repeat);
        return;
    }
    if (!ctx->ui)
        return;
    key = app_ui_key_from_code(code);
    if (key == UI_KEY_NONE)
        return;
    /* T-094 (HR-002-2g): R — горячий рестарт в полёте/паузе. UI не обрабатывает
     * R в PAUSE и не может открыть модалку поверх FLIGHT (accepts_modal=0),
     * поэтому после 3 с полёта R «молчал»; приложение обрабатывает R само. */
    if (key == UI_KEY_RESTART && pressed && !repeat) {
        if (app_try_restart(ctx))
            return;
    }
    memset(&ev, 0, sizeof(ev));
    ev.struct_size = (uint32_t)sizeof(ev);
    ev.key = key;
    ev.pressed = pressed ? 1u : 0u;
    ev.repeat = repeat ? 1u : 0u;
    ev.source = (uint8_t)UI_SRC_SYSTEM;
    ev.tick = (mt_tick_t)ctx->app_tick;
    (void)ui_input_key(ctx->ui, &ctx->uist, &ev);
}

/* T-102 (PP5, Q9): синхронизация состояния горячего TCP/MSP-моста Betaflight
 * Configurator в ui_layer (приватный канал ui_ext.h; ui_layer.h не меняется). */
static void app_bf_bridge_sync_ui(app_ctx *ctx, uint8_t notice) {
    app_bf_bridge_info bi;
    uint8_t err_code = UI_BF_ERR_NONE;
    uint16_t port;
    if (!ctx)
        return;
    memset(&bi, 0, sizeof(bi));
    if (ctx->bf_bridge)
        app_bf_bridge_get_info(ctx->bf_bridge, &bi);
    if (bi.available) {
        if (bi.error == (uint8_t)APP_BF_BRIDGE_ERR_PORT_BUSY)
            err_code = UI_BF_ERR_PORT_BUSY;
        else if (bi.error == (uint8_t)APP_BF_BRIDGE_ERR_START ||
                 bi.error == (uint8_t)APP_BF_BRIDGE_ERR_TRANSPORT)
            err_code = UI_BF_ERR_GENERAL;
    }
    if (bi.running && bi.bound_port != 0u)
        ctx->bf_bridge_port = bi.bound_port;
    port = bi.running ? bi.bound_port : bi.configured_port;
    if (port == 0u)
        port = (uint16_t)ctx->opt.bf_bridge_port;
    if (ctx->ui)
        ui_bf_bridge_set_state(ctx->ui, bi.available, bi.running, err_code, port, notice);
}

static void app_bf_bridge_toggle(app_ctx *ctx) {
    app_bf_bridge_info bi;
    uint8_t notice = (uint8_t)UI_BF_NOTICE_NONE;
    if (!ctx || !ctx->bf_bridge)
        return;
    memset(&bi, 0, sizeof(bi));
    app_bf_bridge_get_info(ctx->bf_bridge, &bi);
    if (!bi.available) {
        uint16_t dummy = 0u;
        (void)app_bf_bridge_start(ctx->bf_bridge, ctx->sim.fc, &dummy);
        app_bf_bridge_get_info(ctx->bf_bridge, &bi);
        printf("mt_app: BF_BRIDGE_UNAVAILABLE detail=%s\n", bi.detail);
        app_bf_bridge_sync_ui(ctx, (uint8_t)UI_BF_NOTICE_ERR_UNAVAILABLE);
        return;
    }
    if (app_bf_bridge_is_running(ctx->bf_bridge)) {
        const uint16_t old_port = ctx->bf_bridge_port;
        const uint8_t had_client = bi.client_connected;
        (void)app_bf_bridge_stop(ctx->bf_bridge, ctx->sim.fc);
        if (had_client)
            printf("mt_app: BF_BRIDGE_CLIENT connected=0 reason=stop\n");
        printf("mt_app: BF_BRIDGE_STOP port=%u\n", (unsigned)old_port);
        notice = (uint8_t)UI_BF_NOTICE_STOPPED;
        /* T-147: после остановки моста VCP снова свободен для UI-опроса PID. */
        app_bf_request_info(ctx);
    } else {
        uint16_t port = 0u;
        int rc;
        ctx->bf_msp_requested = 0;
        ctx->bf_msp_len = 0u;
        rc = app_bf_bridge_start(ctx->bf_bridge, ctx->sim.fc, &port);
        app_bf_bridge_get_info(ctx->bf_bridge, &bi);
        if (rc == 0) {
            ctx->bf_bridge_port = port;
            printf("mt_app: BF_BRIDGE_START host=127.0.0.1 port=%u\n", (unsigned)port);
            notice = (uint8_t)UI_BF_NOTICE_STARTED;
        } else {
            printf("mt_app: BF_BRIDGE_ERROR reason=%s detail=%s\n",
                   app_bf_bridge_error_name((app_bf_bridge_err)bi.error), bi.detail);
            if (bi.error == (uint8_t)APP_BF_BRIDGE_ERR_PORT_BUSY)
                notice = (uint8_t)UI_BF_NOTICE_ERR_BUSY;
            else if (bi.error == (uint8_t)APP_BF_BRIDGE_ERR_UNAVAILABLE)
                notice = (uint8_t)UI_BF_NOTICE_ERR_UNAVAILABLE;
            else
                notice = (uint8_t)UI_BF_NOTICE_ERR_START;
        }
    }
    app_bf_bridge_sync_ui(ctx, notice);
}

static void app_log_ui_event(app_ctx *ctx, const ui_event *ev) {
    (void)ctx;
    switch (ev->type) {
    case UI_EVT_SCREEN_CHANGED:
        printf("mt_app: SCREEN from=%s to=%s\n", ui_screen_id((ui_screen)ev->a),
               ui_screen_id((ui_screen)ev->b));
        break;
    case UI_EVT_MODAL_OPEN:
        printf("mt_app: MODAL_OPEN modal=%u\n", (unsigned)ev->a);
        break;
    case UI_EVT_MODAL_CLOSE:
        printf("mt_app: MODAL_CLOSE modal=%u choice=%u\n", (unsigned)ev->a, (unsigned)ev->b);
        break;
    case UI_EVT_CALIBRATION_STEP:
        printf("mt_app: CAL_STEP step=%u status=%u\n", (unsigned)ev->a, (unsigned)ev->b);
        break;
    case UI_EVT_CALIBRATION_COMPLETED:
        printf("mt_app: CAL_COMPLETED result=%u\n", (unsigned)ev->a);
        break;
    default:
        break;
    }
}

static void app_poll_ui_events(app_ctx *ctx) {
    ui_event evs[16];
    uint32_t n;
    uint32_t i;
    if (!ctx->ui)
        return;
    for (;;) {
        n = ui_poll_events(ctx->ui, evs, 16u);
        if (n == 0u)
            break;
        for (i = 0u; i < n; i++) {
            (void)app_settings_on_event(&ctx->settings, &evs[i]);
            /* T-102: кнопка «Подключить/Отключить» на вкладке «Дрон/VTX». */
            if (evs[i].type == UI_EVT_VALUE_CHANGED && evs[i].a == 0x1308u)
                app_bf_bridge_toggle(ctx);
            app_log_ui_event(ctx, &evs[i]);
        }
    }
    app_sync_gfx_from_ui(ctx);
}

static void app_reset_flight(app_ctx *ctx) {
    cp_reset(ctx->sim.world, &ctx->desc, ctx->desc.master_seed);
    fc_reset(ctx->sim.fc, &ctx->fcfg);
    cp_get_state(ctx->sim.world, &ctx->sim.st);
    memset(&ctx->sim.fcout, 0, sizeof(ctx->sim.fcout));
    ctx->sim.have_out = 0;
    ctx->sim.fc_tick = 0u;
    ctx->sim.tick_count = 0u;
    ctx->sim.nan_count = 0u;
    ctx->respawn_count = 0u;
    ctx->crash_count = 0u;
    ctx->was_crashed = 0u;
    mt_vl_state_init(&ctx->scene.vl_state);
    mt_cam_vib_init(&ctx->scene.vib);
    ctx->font_loaded = 0;
    ctx->last_font_rev = 0xFFFFFFFFu;
    app_bf_request_info(ctx);
}

/* T-102: обслуживание TCP-моста Configurator (каждый кадр) и reboot FC по
 * CLI save / MSP reboot, как в fc_e2e_bridge. */
static void app_bf_bridge_poll(app_ctx *ctx) {
    app_bf_bridge_info bi;
    int ev;
    if (!ctx || !ctx->bf_bridge || !app_bf_bridge_is_running(ctx->bf_bridge))
        return;
    ev = app_bf_bridge_service(ctx->bf_bridge, ctx->sim.fc);
    if (ev & APP_BF_BRIDGE_EV_CONNECTED)
        printf("mt_app: BF_BRIDGE_CLIENT connected=1 port=%u\n", (unsigned)ctx->bf_bridge_port);
    if (ev & APP_BF_BRIDGE_EV_DISCONNECTED)
        printf("mt_app: BF_BRIDGE_CLIENT connected=0\n");
    if (ev & APP_BF_BRIDGE_EV_ERROR) {
        app_bf_bridge_get_info(ctx->bf_bridge, &bi);
        printf("mt_app: BF_BRIDGE_ERROR reason=%s detail=%s\n",
               app_bf_bridge_error_name((app_bf_bridge_err)bi.error), bi.detail);
        app_bf_bridge_sync_ui(ctx, (uint8_t)UI_BF_NOTICE_ERR_START);
        return;
    }
    if (ctx->sim.fc && (ctx->sim.fcout.status_flags & FC_STATUS_REBOOT_REQUIRED) != 0u) {
        printf("mt_app: BF_BRIDGE_REBOOT requested=1\n");
        app_bf_bridge_on_fc_reset(ctx->bf_bridge, ctx->sim.fc);
        app_reset_flight(ctx);
        app_bf_bridge_sync_ui(ctx, (uint8_t)UI_BF_NOTICE_NONE);
    }
}

/* T-147: фоновая обработка моста и FC, когда тик симуляции не идёт
 * (окно неактивно/свёрнуто/пауза): транспорт + MSP/CLI без fc_step(). */
static void app_bg_service(app_ctx *ctx, int rounds) {
#ifdef MT_FC_BACKEND_BETAFLIGHT
    int i;
    if (!ctx || !ctx->bf_bridge || !app_bf_bridge_is_running(ctx->bf_bridge))
        return;
    for (i = 0; i < rounds; i++) {
        app_bf_bridge_poll(ctx);
        if (!app_bf_bridge_is_running(ctx->bf_bridge))
            break;
        if (ctx->sim.fc) {
            if (fc_msp_service(ctx->sim.fc))
                ctx->sim.fcout.status_flags |= FC_STATUS_REBOOT_REQUIRED;
        }
        app_bf_bridge_poll(ctx);
    }
#else
    (void)ctx;
    (void)rounds;
#endif
}

static int app_try_restart(app_ctx *ctx) {
    ui_screen scr = ctx->uist.screen;
    if (ctx->load_progress.active)
        return 0;
    if (scr != UI_SCREEN_FLIGHT && scr != UI_SCREEN_PAUSE && scr != UI_SCREEN_OSD_MENU)
        return 0;
    if (!ctx->sim.world || !ctx->sim.fc)
        return 0;
    /* R в открытой модалке подтверждения рестарта — подтвердить. */
    if (ctx->uist.modal == (uint8_t)UI_MODAL_CONFIRM_RESTART) {
        (void)ui_close_modal(ctx->ui, &ctx->uist, 1u, (mt_tick_t)ctx->app_tick);
        return 1;
    }
    if (ctx->uist.modal != (uint8_t)UI_MODAL_NONE &&
        ctx->uist.modal != (uint8_t)UI_MODAL_ERROR_BANNER)
        return 1;
    if (scr != UI_SCREEN_FLIGHT)
        (void)ui_go(ctx->ui, &ctx->uist, UI_SCREEN_FLIGHT, (mt_tick_t)ctx->app_tick);
    app_reset_flight(ctx);
    ctx->flight_active = 1;
    if (ctx->ui)
        ui_loading_set(ctx->ui, 0u, 100u, (uint8_t)UI_LOAD_STAGE_READY);
    printf("mt_app: RESTART quick=1\n");
    return 1;
}

static void app_fail_flight_start(app_ctx *ctx) {
    ctx->flight_active = 0;
    app_load_cleanup(ctx);
    app_load_progress_reset(&ctx->load_progress);
    if (ctx->ui) {
        ui_loading_set(ctx->ui, 0u, 0u, (uint8_t)UI_LOAD_STAGE_READY);
        (void)ui_go(ctx->ui, &ctx->uist, UI_SCREEN_LEVELS, (mt_tick_t)ctx->app_tick);
        (void)ui_open_modal(ctx->ui, &ctx->uist, UI_MODAL_ERROR_BANNER, (mt_tick_t)ctx->app_tick);
    }
}

static void app_process_requests(app_ctx *ctx, int gl_ready) {
    uint32_t req;
    int load_ok = 1;
    if (!ctx->ui)
        return;
    req = ctx->uist.pending_request;
    if (req == 0u)
        return;
    ctx->uist.pending_request = 0u;
    ctx->ui_requests++;
    printf("mt_app: REQUEST bits=0x%08x screen=%s\n", (unsigned)req,
           ui_screen_id(ctx->uist.screen));

    if ((req & UI_REQ_LOAD_LEVEL) && !(req & UI_REQ_START_FLIGHT)) {
        /* T-086 (HR-001-01): LOAD_LEVEL только загружает/выбирает уровень;
         * полёт не стартует — старт только по явному UI_REQ_START_FLIGHT. */
        char buf[1024];
        if (resolve_level_by_id(ctx->uist.level_id, buf, sizeof(buf))) {
            int lrc = scene_load_level_mem(ctx, buf, gl_ready);
            if (lrc != 0) {
                load_ok = 0;
                app_fail_flight_start(ctx);
            } else {
                printf("mt_app: LEVEL path=%s id=%u\n", ctx->level_path_storage,
                       (unsigned)ctx->uist.level_id);
            }
        } else {
            load_ok = 0;
            err_msg("MT-E-CONFIG", "unknown level_id %u", (unsigned)ctx->uist.level_id);
            app_fail_flight_start(ctx);
        }
    }
    if ((req & UI_REQ_APPLY_PRESET) && !(req & UI_REQ_START_FLIGHT) && load_ok) {
        char buf[1024];
        char err[256];
        if (resolve_preset_by_id(ctx->uist.drone_preset_id, buf, sizeof(buf)) &&
            scene_rebind(ctx, buf, err, sizeof(err)) == 0) {
            printf("mt_app: PRESET_APPLIED path=%s id=%u\n", ctx->preset_path_storage,
                   (unsigned)ctx->uist.drone_preset_id);
        } else {
            err_msg("MT-E-CONFIG", "apply preset failed");
        }
    }
    if ((req & UI_REQ_START_FLIGHT) && load_ok) {
        if (ctx->hid_cal_blocked) {
            /* T-144/T-145: полёт/ARM заблокированы до калибровки активного пульта;
             * UI остаётся доступен (в т.ч. мастер калибровки), экран не уходит в
             * полёт — остаёмся на выборе уровня с баннером-подсказкой. */
            ctx->hid_cal_flight_blocked++;
            printf("mt_app: FLIGHT_BLOCKED reason=calibration_required key=%s\n",
                   ctx->settings.calibration_key[0] ? ctx->settings.calibration_key : "-");
            if (ctx->ui)
                (void)ui_go(ctx->ui, &ctx->uist, UI_SCREEN_LEVELS, (mt_tick_t)ctx->app_tick);
        } else if (!ctx->load_progress.active) {
            if (!app_loading_start(ctx, req))
                app_fail_flight_start(ctx);
        }
    }
    if (req & UI_REQ_RESUME_FLIGHT) {
        if (ctx->hid_cal_blocked) {
            ctx->hid_cal_flight_blocked++;
            printf("mt_app: FLIGHT_BLOCKED reason=calibration_required key=%s\n",
                   ctx->settings.calibration_key[0] ? ctx->settings.calibration_key : "-");
            if (ctx->ui)
                (void)ui_go(ctx->ui, &ctx->uist, UI_SCREEN_PAUSE, (mt_tick_t)ctx->app_tick);
        } else {
            ctx->flight_active = 1;
            printf("mt_app: RESUME\n");
        }
    }
    if (req & (UI_REQ_RESTART_FLIGHT | UI_REQ_QUICK_RESTART)) {
        if (ctx->sim.world && ctx->sim.fc) {
            app_reset_flight(ctx);
            ctx->flight_active = 1;
            if (ctx->ui)
                ui_loading_set(ctx->ui, 0u, 100u, (uint8_t)UI_LOAD_STAGE_READY);
            printf("mt_app: RESTART quick=%d\n", (req & UI_REQ_QUICK_RESTART) ? 1 : 0);
        }
    }
    if (req & UI_REQ_TOGGLE_PAUSE) {
        printf("mt_app: PAUSE_TOGGLE screen=%s\n", ui_screen_id(ctx->uist.screen));
    }
    if (req & UI_REQ_EXIT_FLIGHT) {
        ctx->flight_active = 0;
        printf("mt_app: EXIT_FLIGHT\n");
    }
    if (req & UI_REQ_QUIT_APP) {
        ctx->ui_quits++;
        ctx->quit_requested = 1;
        printf("mt_app: QUIT_APP\n");
    }
    if (req & UI_REQ_SAVE_SETTINGS) {
        int ok = 0;
        app_sync_gfx_from_ui(ctx);
        if (ctx->ui) {
            uint8_t fl = 1u, fls = 1u;
            ui_a11y_get(ctx->ui, &fl, &fls);
            ctx->settings.a11y_flicker_reduce = fl;
            ctx->settings.a11y_flashes = fls;
        }
        if (!ctx->settings.disabled) {
            char serr[256];
            ok = (app_settings_save(&ctx->settings, &ctx->uist, serr, sizeof(serr)) == 0) ? 1 : 0;
            if (!ok)
                err_msg("MT-E-IO-WRITE", "settings save failed: %s", serr);
        }
        printf("mt_app: SETTINGS_SAVED path=%s ok=%d skipped=%d graphics_path=%s\n",
               ctx->settings.path, ok, ctx->settings.disabled ? 1 : 0,
               ctx->settings.graphics_path[0] ? ctx->settings.graphics_path : "-");
        if (ok && !ctx->settings.disabled)
            printf("mt_app: GFX_SAVED path=%s ok=1 preset=%s\n", ctx->settings.graphics_path,
                   ui_gfx_preset_name(ctx->settings.gfx.preset));
    }
    if (req & UI_REQ_SAVE_RECORDS) {
        printf("mt_app: RECORDS_SAVED ok=0 skipped=1\n");
    }
    if (req & UI_REQ_CALIBRATION_BEGIN) {
        printf("mt_app: CALIBRATION_BEGIN\n");
    }
    if (req & UI_REQ_CALIBRATION_CANCEL) {
        printf("mt_app: CALIBRATION_CANCEL\n");
    }
    if (req & (UI_REQ_CALIBRATION_SAVE | UI_REQ_SAVE_HID_PROFILE)) {
        int ok = 0;
        int cal_ok = 0;
        if (!ctx->settings.disabled) {
            char herr[256];
            ok = (app_settings_save_hid_profile(&ctx->settings, herr, sizeof(herr)) == 0) ? 1 : 0;
            if (!ok)
                err_msg("MT-E-IO-WRITE", "HID profile save failed: %s", herr);
            cal_ok =
                (app_settings_save_calibration(&ctx->settings, herr, sizeof(herr)) == 0) ? 1 : 0;
            if (!cal_ok)
                err_msg("MT-E-IO-WRITE", "calibration save failed: %s", herr);
        }
        if ((cal_ok || ctx->settings.disabled) && hid_get_profile()) {
            ctx->settings.calibration_found =
                app_settings_calibration_profile_complete(hid_get_profile()) ? 1 : 0;
            ctx->settings.calibration_loaded = ctx->settings.calibration_found;
        }
        printf("mt_app: HID_PROFILE_SAVED path=%s ok=%d skipped=%d\n", ctx->settings.hid_out, ok,
               ctx->settings.disabled ? 1 : 0);
        printf("mt_app: CALIBRATION_SAVED path=%s ok=%d skipped=%d\n",
               ctx->settings.disabled ? "-" : ctx->settings.calibration_path, cal_ok,
               ctx->settings.disabled ? 1 : 0);
        /* T-144: после успешной калибровки/сохранения разрешаем управление без
         * перезапуска (и наоборот, сброс калибровки снова блокирует пульт). */
        app_hid_calibration_apply_state(ctx, 1);
    }
    if (req & (UI_REQ_SAVE_PRESET | UI_REQ_DELETE_PRESET | UI_REQ_OPEN_REPLAY | UI_REQ_SAVE_RESULT |
               UI_REQ_SFX_UI)) {
        printf("mt_app: REQ_NOOP bits=0x%08x\n",
               (unsigned)(req & (UI_REQ_SAVE_PRESET | UI_REQ_DELETE_PRESET | UI_REQ_OPEN_REPLAY |
                                 UI_REQ_SAVE_RESULT | UI_REQ_SFX_UI)));
    }
}

static void app_apply_scenario_keys(app_ctx *ctx, int frame_no) {
    const scen_key *keys = NULL;
    size_t n = 0u;
    size_t i;
    switch (ctx->opt.scenario) {
    case SCEN_STAGE4:
        keys = g_keys_stage4;
        n = sizeof(g_keys_stage4) / sizeof(g_keys_stage4[0]);
        break;
    case SCEN_STAGE4_BANDO:
        keys = g_keys_bando;
        n = sizeof(g_keys_bando) / sizeof(g_keys_bando[0]);
        break;
    case SCEN_SETTINGS:
        keys = g_keys_settings;
        n = sizeof(g_keys_settings) / sizeof(g_keys_settings[0]);
        break;
    case SCEN_SETTINGS_GFX:
        keys = g_keys_settings_gfx;
        n = sizeof(g_keys_settings_gfx) / sizeof(g_keys_settings_gfx[0]);
        break;
    case SCEN_CALIB:
        keys = g_keys_calib;
        n = sizeof(g_keys_calib) / sizeof(g_keys_calib[0]);
        break;
    case SCEN_INPUT:
        keys = g_keys_input;
        n = sizeof(g_keys_input) / sizeof(g_keys_input[0]);
        break;
    case SCEN_QUIT:
        keys = g_keys_quit;
        n = sizeof(g_keys_quit) / sizeof(g_keys_quit[0]);
        break;
    case SCEN_SELECT:
        keys = g_keys_select;
        n = sizeof(g_keys_select) / sizeof(g_keys_select[0]);
        break;
    case SCEN_SNR:
        keys = g_keys_snr;
        n = sizeof(g_keys_snr) / sizeof(g_keys_snr[0]);
        break;
    case SCEN_RESTART:
        keys = g_keys_restart;
        n = sizeof(g_keys_restart) / sizeof(g_keys_restart[0]);
        break;
    case SCEN_DBLCLICK:
        keys = g_keys_dblclick;
        n = sizeof(g_keys_dblclick) / sizeof(g_keys_dblclick[0]);
        break;
    case SCEN_CALRESET:
        keys = g_keys_calreset;
        n = sizeof(g_keys_calreset) / sizeof(g_keys_calreset[0]);
        break;
    case SCEN_CALBLOCK:
        keys = g_keys_calblock;
        n = sizeof(g_keys_calblock) / sizeof(g_keys_calblock[0]);
        break;
    case SCEN_BINDINGS:
        keys = g_keys_bindings;
        n = sizeof(g_keys_bindings) / sizeof(g_keys_bindings[0]);
        break;
    case SCEN_HOTPLUG:
        keys = g_keys_hotplug;
        n = sizeof(g_keys_hotplug) / sizeof(g_keys_hotplug[0]);
        break;
    case SCEN_HOTPLUG_CAL:
        keys = g_keys_hotplugcal;
        n = sizeof(g_keys_hotplugcal) / sizeof(g_keys_hotplugcal[0]);
        break;
    case SCEN_BF_BRIDGE:
        keys = g_keys_bf_bridge;
        n = sizeof(g_keys_bf_bridge) / sizeof(g_keys_bf_bridge[0]);
        break;
    case SCEN_BF_BRIDGE_BG:
        keys = g_keys_bf_bridge_bg;
        n = sizeof(g_keys_bf_bridge_bg) / sizeof(g_keys_bf_bridge_bg[0]);
        break;
    case SCEN_BF_BRIDGE_TABS:
        keys = g_keys_bf_bridge_tabs;
        n = sizeof(g_keys_bf_bridge_tabs) / sizeof(g_keys_bf_bridge_tabs[0]);
        break;
    case SCEN_BF_BRIDGE_SAVE:
        keys = g_keys_bf_bridge_start;
        n = sizeof(g_keys_bf_bridge_start) / sizeof(g_keys_bf_bridge_start[0]);
        break;
    case SCEN_GFX_PRESETS:
        keys = g_keys_gfx_presets;
        n = sizeof(g_keys_gfx_presets) / sizeof(g_keys_gfx_presets[0]);
        break;
    case SCEN_LOADING:
        keys = g_keys_loading;
        n = sizeof(g_keys_loading) / sizeof(g_keys_loading[0]);
        break;
    default:
        break;
    }
    for (i = 0u; i < n; i++) {
        if ((int)keys[i].frame == frame_no)
            app_push_key(ctx, keys[i].code, keys[i].pressed, 0);
    }
}

/* T-097 (PP2): сценарий указателя для e2e двойного клика (координаты виртуального холста). */
static void app_apply_scenario_pointer(app_ctx *ctx, int frame_no) {
    size_t i;
    if (ctx->opt.scenario != SCEN_DBLCLICK)
        return;
    for (i = 0u; i < sizeof(g_ptr_dblclick) / sizeof(g_ptr_dblclick[0]); i++) {
        if ((int)g_ptr_dblclick[i].frame == frame_no) {
            ctx->ptr_connected = g_ptr_dblclick[i].connected;
            ctx->ptr_x = g_ptr_dblclick[i].x;
            ctx->ptr_y = g_ptr_dblclick[i].y;
            ctx->ptr_buttons = g_ptr_dblclick[i].buttons;
        }
    }
}

static int app_build_ui_frame(app_ctx *ctx, int width, int height, int gl_ready, int *ui_present) {
    ui_frame_in fin;
    ui_result r;
    *ui_present = 0;
    if (!ctx->ui || !ctx->ui_ready)
        return 1;
    memset(&fin, 0, sizeof(fin));
    fin.struct_size = (uint32_t)sizeof(fin);
    fin.tick = (mt_tick_t)ctx->app_tick;
    fin.drone = &ctx->sim.st;
    fin.osd = ctx->sim.fc ? fc_osd_get(ctx->sim.fc) : NULL;
    fin.cells_series = ctx->desc.powertrain.battery.cells_series;
    fin.units_aviation = ctx->settings.s.units;
    fin.flags = ctx->applied_gfx.osd ? (uint8_t)UI_FRAME_OSD_VISIBLE : 0u;
    if (ctx->uist.flags & UI_STATE_FLAG_SHOW_HINTS)
        fin.flags |= (uint8_t)UI_FRAME_DRAW_HINTS;
    fin.perf_fps = ctx->ui_fps_est ? ctx->ui_fps_est : 60u;
    fin.width = (int32_t)width;
    fin.height = (int32_t)height;
    r = ui_build(ctx->ui, &ctx->uist, &fin);
    if (r != UI_OK) {
        err_msg("MT-E-UI", "ui_build failed: %d", (int)r);
        return 0;
    }
    ui_build_stats_get(ctx->ui, &ctx->ui_stats);
    if (ctx->ui_stats.dropped > 0u) {
        ctx->ui_overflows += ctx->ui_stats.dropped;
        err_msg("MT-E-UI", "ui_build dropped %u commands", (unsigned)ctx->ui_stats.dropped);
    }
    if (gl_ready && ctx->ui_stats.cmds > 0u) {
        rr_draw_list *dl = rr_draw_list_begin(RR_PASS_UI);
        if (!dl) {
            err_msg("MT-E-RENDER", "rr_draw_list_begin(RR_PASS_UI) failed: %s", rr_last_error());
            return 0;
        }
        r = ui_emit(ctx->ui, dl);
        rr_draw_list_end(dl);
        if (r != UI_OK) {
            err_msg("MT-E-UI", "ui_emit failed: %d", (int)r);
            return 0;
        }
    }
    *ui_present = (ctx->ui_stats.cmds > 0u) ? 1 : 0;
    ctx->ui_frames++;
    return 1;
}

static int app_process_frame(app_ctx *ctx, int frame_no, int width, int height, int gl_ready,
                             int capture, uint64_t steps, float dt_s, rr_frame_desc *fd) {
    uint64_t k;
    int ui_present = 0;
    int sim_running;
    int hid_enabled;
    int in_menu;
    ui_input_frame in;
    mt_input_sample hs;
    ui_pointer pin;
    uint64_t p0 = g_cpu_prof.enabled ? mt_app_now_ns() : 0u;
    uint64_t pq = p0;
    uint64_t pt;

    ctx->gl_ready_now = gl_ready;
    if (!app_loading_tick(ctx, gl_ready))
        return 0;
    if (ctx->opt.scenario != SCEN_NONE)
        app_apply_scenario_keys(ctx, frame_no);
    app_apply_scenario_pointer(ctx, frame_no);
    app_apply_scenario_hotplug(ctx, frame_no);
    app_hid_hotplug_poll(ctx);
    app_poll_ui_events(ctx);
    app_process_requests(ctx, gl_ready);
    app_poll_ui_events(ctx);
    if (ctx->quit_requested)
        return 1;

    app_inject_frame_hid(ctx, frame_no);
    if (g_cpu_prof.enabled) {
        pt = mt_app_now_ns();
        g_cpu_prof.t_pre_ns += pt - pq;
        pq = pt;
    }
    /* T-148: в меню полётный тик/управление полностью отключены (включая
     * паузу, настройки, выбор уровня/пресета, OSD-меню, калибровку, привязки
     * и модалки). */
    in_menu = app_menu_active(ctx);
    sim_running = (!ctx->focus_lost && !ctx->sim_minimized && !in_menu);
    hid_enabled =
        !in_menu &&
        !(ctx->uist.screen == UI_SCREEN_CALIBRATION || ctx->uist.screen == UI_SCREEN_BINDINGS);
    for (k = 0u; k < steps; k++) {
        ctx->app_tick++;
        if (sim_running && ctx->sim.world && ctx->sim.fc) {
            sim_step_tick(ctx, hid_enabled);
            ctx->flight_ticks++;
        } else if (in_menu) {
            ctx->menu_skip_ticks++;
        }
    }
    if (g_cpu_prof.enabled) {
        pt = mt_app_now_ns();
        pq = pt;
    }
    /* T-147: активный тик FC обслуживает MSP внутри fc_step; при паузе/
     * неактивном/свёрнутом окне дрейним VCP-мост фоново. */
    if (sim_running && steps > 0u && ctx->sim.world && ctx->sim.fc) {
        app_bf_bridge_poll(ctx);
    } else {
        app_bg_service(ctx, 4);
        app_bf_service_ui_msp(ctx);
    }
    app_bf_poll_info(ctx);
    if (g_cpu_prof.enabled) {
        pt = mt_app_now_ns();
        g_cpu_prof.t_post_ticks_ns += pt - pq;
        pq = pt;
    }

    memset(&in, 0, sizeof(in));
    memset(&pin, 0, sizeof(pin));
    app_ui_hid_sample(ctx, frame_no, &hs);
    pin.tick = (mt_tick_t)ctx->app_tick;
    if (ctx->ptr_connected && ctx->ui) {
        float vx = 0.0f;
        float vy = 0.0f;
        ui_map_to_virtual(ctx->ui, ctx->ptr_x, ctx->ptr_y, &vx, &vy);
        pin.x_px = (int32_t)vx;
        pin.y_px = (int32_t)vy;
        pin.buttons = ctx->ptr_buttons;
        pin.wheel = ctx->ptr_wheel;
        pin.connected = 1u;
    }
    ctx->ptr_wheel = 0;
    in.struct_size = (uint32_t)sizeof(in);
    in.tick = (mt_tick_t)ctx->app_tick;
    in.hid = &hs;
    in.pointer = pin;
    in.cms_active = 0u;
    in.pad_connected = (hs.connected && !ctx->hid_keyboard_backend) ? 1u : 0u;
    in.window_focus = ctx->focus_lost ? 0u : 1u;
    if (ui_update(ctx->ui, &ctx->uist, &in) != UI_OK) {
        err_msg("MT-E-UI", "ui_update failed");
        return 0;
    }
    app_poll_ui_events(ctx);
    app_process_requests(ctx, gl_ready);
    app_poll_ui_events(ctx);
    if (ctx->quit_requested)
        return 1;
    if (g_cpu_prof.enabled) {
        pt = mt_app_now_ns();
        g_cpu_prof.t_ui_update_ns += pt - pq;
        pq = pt;
    }

    in_menu = app_menu_active(ctx);
    app_log_render_mode(ctx, in_menu, frame_no);
    app_hid_calibration_apply_state(ctx, 1);
    if (!app_build_ui_frame(ctx, width, height, gl_ready, &ui_present))
        return 0;
    if (g_cpu_prof.enabled) {
        pt = mt_app_now_ns();
        g_cpu_prof.t_ui_build_ns += pt - pq;
        pq = pt;
    }
    ctx->last_frame_menu = in_menu ? 1 : 0;
    if (in_menu) {
        ctx->menu_frames++;
        build_menu_frame(ctx, gl_ready, capture, ui_present, fd);
    } else {
        ctx->scene_frames++;
        if (!build_frame(ctx, width, height, dt_s, gl_ready, capture, ui_present, fd))
            return 0;
    }
    if (g_cpu_prof.enabled) {
        pt = mt_app_now_ns();
        g_cpu_prof.t_build_frame_ns += pt - pq;
        g_cpu_prof.t_frame_ns += pt - p0;
        g_cpu_prof.frames++;
    }
    return 1;
}

/* -------------------------------------------------------------- CLI/help */

static void usage(FILE *out) {
    fprintf(out,
            "usage: mt_app [--level <file.mtlvl>] [--preset <file|3|5|7>]\n"
            "              [--width W] [--height H] [--frames N]\n"
            "              [--headless | --smoke]\n"
            "              [--scenario "
            "none|stage4|stage4-bando|settings|settings-gfx|gfx-presets|calib|input|quit|"
            "select|snr|restart|dblclick|calreset|calblock|bindings|hotplug|hotplugcal|"
            "bf-bridge|bf-bridge-bg|bf-bridge-tabs|bf-bridge-save|loading]\n"
            "              [--settings <file>] [--calibration <file>] [--no-save] [--snr <dB>]\n"
            "              [--hid-profile <file>] [--hid-profile-out <file>]\n"
            "              [--input auto|synthetic|keyboard]\n"
            "              [--screenshot <out.png> [--force]] [--vsync 0|1]\n"
            "              [--window-mode window|borderless|fullscreen]\n"
            "              [--internal-scale <25..200>]\n"
            "              [--visibility off|contrast|presharp|contrast_presharp]\n"
            "              [--visibility-strength <0..2>]\n"
            "              [--visibility-contrast-strength <0..2>]\n"
            "              [--visibility-presharp-strength <0..2>]\n"
            "              [--osd-readable] [--throttle-us N] [--demo-sticks]\n"
            "              [--profile] [--profile-cpu]\n"
            "              [--bf-bridge-port <0..65535>] [--help]\n"
            "  --headless/--smoke: без окна и GL (smoke-проверка сборки кадра)\n"
            "  --scenario: детерминированный сценарий Stage 4 (UI/HID/OSD);\n"
            "         проверочные сценарии держат стики в центре\n"
            "  --throttle-us: газ сценариев 1000..2000 (по умолчанию %u — висение 5\")\n"
            "  --demo-sticks: явные демо-стики roll/pitch/yaw в проверочных сценариях\n"
            "  --bf-bridge-port: TCP-порт горячего моста Betaflight Configurator\n"
            "         (по умолчанию 5761; 0 — эфемерный; только betaflight-сборка)\n"
            "  --settings: settings_ui.json (по умолчанию settings_ui.json)\n"
            "  --calibration: settings_calibration.json (по умолчанию "
            "settings_calibration.json)\n"
            "  --snr: постоянный SNR видеотракта, дБ (-10..60, по умолчанию 40);\n"
            "         в полёте менять клавишами [ / ] или - / = (шаг 1 дБ)\n"
            "  --window-mode: режим окна независимо от пресетов (по умолчанию window;\n"
            "         синонимы: windowed, full; borderless/fullscreen снижают present-налог)\n"
            "  --internal-scale: внутренний масштаб RT в %% (25..200, по умолчанию 100);\n"
            "         не зависит от размера окна и качества; 125 = SSAA 1.25x (для True)\n"
            "  --visibility: source-res visibility prep в post_optics (по умолчанию off;\n"
            "         contrast+presharp — комбинация PO; применяется при internal-scale\n"
            "         25..99, на 100%%/SSAA — no-op; OSD/UI не затрагиваются)\n"
            "  --visibility-strength: сила 0..2 для выбранного режима (по умолчанию\n"
            "         contrast 1.5 / presharp 1.0; задаёт обе силы, если не переопределены)\n"
            "  --visibility-contrast-strength/--visibility-presharp-strength: раздельные\n"
            "         силы contrast/presharp 0..2 (переопределяют --visibility-strength)\n"
            "  --frames 0 (по умолчанию в окне без сценария): до закрытия окна\n",
            (unsigned)MT_APP_DEFAULT_THROTTLE_US);
}

static int resolve_preset_path(app_options *o) {
    if (o->preset_path && (strcmp(o->preset_path, "3") == 0 || strcmp(o->preset_path, "5") == 0 ||
                           strcmp(o->preset_path, "7") == 0)) {
        const char *name = NULL;
        if (strcmp(o->preset_path, "3") == 0)
            name = "drone_3_cinewhoop.json";
        if (strcmp(o->preset_path, "5") == 0)
            name = "drone_5_freestyle.json";
        if (strcmp(o->preset_path, "7") == 0)
            name = "drone_7_longrange.json";
        if (snprintf(o->preset_buf, sizeof(o->preset_buf), "%s/%s", MT_PRESETS_DIR, name) >=
            (int)sizeof(o->preset_buf)) {
            return 0;
        }
        o->preset_path = o->preset_buf;
    }
    return 1;
}

static int parse_double_arg(const char *s, double lo, double hi, double *out) {
    char *end = NULL;
    double v;
    if (!s || !*s || !out)
        return 0;
    v = strtod(s, &end);
    if (end == s || *end != '\0')
        return 0;
    if (!(v == v) || v < lo || v > hi)
        return 0;
    *out = v;
    return 1;
}

static const char *visibility_mode_name(app_visibility_mode m) {
    switch (m) {
    case APP_VIS_CONTRAST:
        return "contrast";
    case APP_VIS_PRESHARP:
        return "presharp";
    case APP_VIS_CONTRAST_PRESHARP:
        return "contrast_presharp";
    case APP_VIS_OFF:
    default:
        return "off";
    }
}

static int parse_visibility_mode(const char *s, app_visibility_mode *out) {
    if (strcmp(s, "off") == 0)
        *out = APP_VIS_OFF;
    else if (strcmp(s, "contrast") == 0)
        *out = APP_VIS_CONTRAST;
    else if (strcmp(s, "presharp") == 0)
        *out = APP_VIS_PRESHARP;
    else if (strcmp(s, "contrast_presharp") == 0)
        *out = APP_VIS_CONTRAST_PRESHARP;
    else
        return 0;
    return 1;
}

static double visibility_reported_strength(const app_options *o) {
    if (o->visibility_mode == APP_VIS_CONTRAST)
        return o->visibility_contrast_strength;
    if (o->visibility_mode == APP_VIS_PRESHARP)
        return o->visibility_presharp_strength;
    if (o->visibility_mode == APP_VIS_CONTRAST_PRESHARP)
        return o->visibility_contrast_strength;
    return 0.0;
}

static int parse_scenario(const char *s, app_scenario *out) {
    if (strcmp(s, "none") == 0)
        *out = SCEN_NONE;
    else if (strcmp(s, "stage4") == 0)
        *out = SCEN_STAGE4;
    else if (strcmp(s, "stage4-bando") == 0 || strcmp(s, "bando") == 0)
        *out = SCEN_STAGE4_BANDO;
    else if (strcmp(s, "settings") == 0)
        *out = SCEN_SETTINGS;
    else if (strcmp(s, "calib") == 0)
        *out = SCEN_CALIB;
    else if (strcmp(s, "input") == 0)
        *out = SCEN_INPUT;
    else if (strcmp(s, "quit") == 0)
        *out = SCEN_QUIT;
    else if (strcmp(s, "select") == 0)
        *out = SCEN_SELECT;
    else if (strcmp(s, "snr") == 0)
        *out = SCEN_SNR;
    else if (strcmp(s, "restart") == 0)
        *out = SCEN_RESTART;
    else if (strcmp(s, "dblclick") == 0)
        *out = SCEN_DBLCLICK;
    else if (strcmp(s, "settings-gfx") == 0 || strcmp(s, "settings_gfx") == 0)
        *out = SCEN_SETTINGS_GFX;
    else if (strcmp(s, "calreset") == 0)
        *out = SCEN_CALRESET;
    else if (strcmp(s, "calblock") == 0)
        *out = SCEN_CALBLOCK;
    else if (strcmp(s, "bindings") == 0)
        *out = SCEN_BINDINGS;
    else if (strcmp(s, "hotplug") == 0)
        *out = SCEN_HOTPLUG;
    else if (strcmp(s, "hotplugcal") == 0 || strcmp(s, "hotplug-cal") == 0)
        *out = SCEN_HOTPLUG_CAL;
    else if (strcmp(s, "bf-bridge") == 0)
        *out = SCEN_BF_BRIDGE;
    else if (strcmp(s, "bf-bridge-bg") == 0)
        *out = SCEN_BF_BRIDGE_BG;
    else if (strcmp(s, "bf-bridge-tabs") == 0)
        *out = SCEN_BF_BRIDGE_TABS;
    else if (strcmp(s, "bf-bridge-save") == 0)
        *out = SCEN_BF_BRIDGE_SAVE;
    else if (strcmp(s, "gfx-presets") == 0)
        *out = SCEN_GFX_PRESETS;
    else if (strcmp(s, "loading") == 0)
        *out = SCEN_LOADING;
    else
        return 0;
    return 1;
}

static int parse_input_mode(const char *s, app_input_mode *out) {
    if (strcmp(s, "auto") == 0)
        *out = APP_INPUT_AUTO;
    else if (strcmp(s, "synthetic") == 0)
        *out = APP_INPUT_SYNTHETIC;
    else if (strcmp(s, "keyboard") == 0)
        *out = APP_INPUT_KEYBOARD;
    else
        return 0;
    return 1;
}

/* --------------------------------------------------------------- setup UI */

static const char *settings_source_name(int source) {
    if (source == 1)
        return "loaded";
    if (source == 2)
        return "disabled";
    return "default";
}

static const char *hid_mode_name(const app_ctx *ctx) {
    if (ctx->hid_synthetic)
        return "synthetic";
    if (ctx->hid_keyboard_backend)
        return "keyboard";
    if (ctx->hid_opened)
        return "device";
    return "none";
}

static void app_apply_settings_to_options(app_ctx *ctx) {
    app_options *o = &ctx->opt;
    const ui_gfx_settings *g = &ctx->settings.gfx;
    if (!o->width_set && !o->height_set) {
        int rw = 1280, rh = 720;
        (void)ui_gfx_resolution_get(g->resolution_idx, &rw, &rh);
        o->width = rw;
        o->height = rh;
    }
    if (!o->window_mode_set)
        o->window_mode = (mt_app_window_mode)(g->window_mode % UI_GFX_WINDOW_COUNT);
    if (!o->vsync_set)
        o->vsync = g->vsync ? 1 : 0;
    if (!o->internal_scale_set) {
        int sc = (int)g->internal_scale_pct;
        if (sc < (int)UI_GFX_SCALE_MIN || sc > (int)UI_GFX_SCALE_MAX)
            sc = (int)UI_GFX_SCALE_MIN;
        o->internal_scale_pct = sc;
    }
    app_gfx_compute_visibility(ctx, g, 1);
    o->quality_current = (uint8_t)(g->quality % UI_GFX_QUALITY_COUNT);
    ctx->applied_gfx = *g;
    ctx->applied_vtx = ctx->settings.vtx;
    ctx->settings.s.hud_scale_pct = g->hud_scale_pct;
    ctx->settings.s.osd_alpha_pct = g->osd_alpha_pct;
    ctx->osd_palette_state = (uint32_t)g->osd_alpha_pct;
    ctx->scene.vl_cfg.feature_mask =
        mt_post_feature_mask((mt_post_profile)(g->quality % UI_GFX_QUALITY_COUNT));
    app_apply_camera_profile(ctx, g->camera_profile);
    app_gfx_log_applied(ctx, "init");
    app_gfx_log_notes(ctx);
}

static int setup_ui(app_ctx *ctx, int width, int height) {
    ui_config ucfg;
    char err[256];
    int disabled;
    int pid;
    int lid;

    disabled = (ctx->opt.no_save || (ctx->opt.headless && !ctx->opt.settings_explicit)) ? 1 : 0;
    app_settings_init(&ctx->settings, ctx->opt.settings_path, ctx->opt.hid_profile_out, disabled);
    app_settings_set_calibration_path(&ctx->settings, ctx->opt.calibration_path);
    (void)ui_config_defaults(&ucfg);
    ucfg.width = (uint32_t)(width > 0 ? width : 1280);
    ucfg.height = (uint32_t)(height > 0 ? height : 720);
    ucfg.lang = UI_LANG_RU;
    ucfg.flags = disabled ? (uint8_t)UI_CFG_NO_SAVE : 0u;
    ucfg.initial_screen = UI_SCREEN_MAIN;
    ucfg.osd_alpha_permille = 800u;
    ctx->ui = ui_create(&ucfg, NULL);
    if (!ctx->ui) {
        err_msg("MT-E-UI", "ui_create failed");
        return 0;
    }
    if (ui_state_init(ctx->ui, &ctx->uist) != UI_OK) {
        err_msg("MT-E-UI", "ui_state_init failed");
        return 0;
    }
    err[0] = '\0';
    if (app_settings_load(&ctx->settings, ctx->ui, &ctx->uist, err, sizeof(err)) < 0) {
        err_msg("MT-E-CONFIG", "settings load failed: %s", err);
        return 0;
    }
    ctx->gfx_first_run = ctx->settings.graphics_first_run;
    ctx->gfx_gpu_tier = UI_GPU_TIER_UNKNOWN;
    ctx->gfx_gpu_vendor[0] = '\0';
    ctx->gfx_gpu_renderer[0] = '\0';
    if (ctx->ui) {
        ui_gfx_set_first_run(ctx->ui, ctx->gfx_first_run);
        ui_gfx_set_gpu_info(ctx->ui, UI_GPU_TIER_UNKNOWN, "");
    }
    printf("mt_app: GFX_LOAD gfx_path=%s graphics_loaded=%d migrated=%d corrupt=%d first_run=%d "
           "warn=%s\n",
           ctx->settings.graphics_path[0] ? ctx->settings.graphics_path : "-",
           ctx->settings.graphics_loaded, ctx->settings.graphics_migrated,
           ctx->settings.graphics_corrupt, ctx->settings.graphics_first_run,
           ctx->settings.graphics_warn[0] ? ctx->settings.graphics_warn : "-");
    if (ctx->settings.graphics_warn[0] != '\0')
        printf("mt_app: GFX_WARN_LOAD text=%s\n", ctx->settings.graphics_warn);
    pid = preset_id_from_path(ctx->opt.preset_path);
    lid = level_id_from_path(ctx->opt.level_path);
    ctx->uist.drone_preset_id = (uint32_t)pid;
    ctx->uist.preset_cursor = (uint32_t)pid;
    ctx->uist.level_id = (uint32_t)lid;
    ctx->uist.level_cursor = (uint32_t)lid;
    ctx->ui_ready = 1;
    app_update_drone_info(ctx);
    app_apply_vtx_power(ctx);
    printf("mt_app: UI screen=%s settings=%s lang=%u preset=%d level=%d\n",
           ui_screen_id(ctx->uist.screen), settings_source_name(ctx->settings.source),
           (unsigned)ctx->settings.s.lang, pid, lid);
    return 1;
}

static int setup_scene_all(app_ctx *ctx) {
    char err[256];
    int rc;
    app_scene_defaults(ctx);
    rc = scene_load_level_mem(ctx, ctx->opt.level_path, 0);
    if (rc != 0)
        return rc;
    rc = scene_rebind(ctx, ctx->opt.preset_path, err, sizeof(err));
    if (rc != 0)
        return rc;
    return 0;
}

static uint32_t osd_nonblank_cells(const fc_osd_frame *f) {
    uint32_t n = 0u;
    int r;
    int c;
    if (!f)
        return 0u;
    for (r = 0; r < FC_OSD_ROWS; r++) {
        for (c = 0; c < FC_OSD_COLS; c++) {
            if (f->ch[r][c] != 0x20u && f->ch[r][c] != 0u)
                n++;
        }
    }
    return n;
}

static uint64_t osd_frame_hash(const fc_osd_frame *f) {
    uint64_t h = 1469598103934665603ull;
    int r;
    int c;
    if (!f)
        return 0ull;
    for (r = 0; r < FC_OSD_ROWS; r++) {
        for (c = 0; c < FC_OSD_COLS; c++) {
            h ^= (uint64_t)f->ch[r][c];
            h *= 1099511628211ull;
            h ^= (uint64_t)f->attr[r][c];
            h *= 1099511628211ull;
        }
    }
    return h;
}

static void print_summary(app_ctx *ctx, const char *mode, int width, int height, int frames,
                          double fps, double ms, int vsync_eff) {
    int hid_connected = 0;
    app_bf_bridge_info bfi;
    memset(&bfi, 0, sizeof(bfi));
    if (ctx->bf_bridge)
        app_bf_bridge_get_info(ctx->bf_bridge, &bfi);
    int gfx_rw = 1280, gfx_rh = 720;
    (void)ui_gfx_resolution_get(ctx->settings.gfx.resolution_idx, &gfx_rw, &gfx_rh);
    if (ctx->hid_ready) {
        mt_input_tick_sample ts;
        memset(&ts, 0, sizeof(ts));
        if (hid_get_last_sample(&ts) == 0 && (ts.flags & HID_TICK_VALID) != 0u &&
            (ts.flags & (HID_TICK_FAILSAFE | HID_TICK_DISCONNECTED)) == 0u) {
            hid_connected = 1;
        }
    }
    {
        const fc_osd_frame *ofr = ctx->sim.fc ? fc_osd_get(ctx->sim.fc) : NULL;
        uint8_t tune_zero = 1u;
        const uint8_t *tp = (const uint8_t *)&ctx->fcfg.tune;
        size_t ti;
        for (ti = 0u; ti < sizeof(ctx->fcfg.tune); ti++) {
            if (tp[ti] != 0u) {
                tune_zero = 0u;
                break;
            }
        }
        printf("mt_app: OK mode=%s window_mode=%s internal_scale_pct=%d visibility=%s "
               "visibility_strength=%.3f visibility_contrast_strength=%.3f "
               "visibility_presharp_strength=%.3f level=%s preset=%s "
               "width=%d height=%d frames=%d ticks=%llu "
               "flight_ticks=%llu menu_skip_ticks=%llu hid_ticks=%llu "
               "scene_frames=%u menu_frames=%u frame_scene=%d "
               "sim_time_s=%.3f cp_hash=0x%016llx fc_hash=0x%016llx snr_db=%.2f snr_fixed=%d "
               "snr_set_db=%.2f snr_manual=%u osd_font_rev=%u "
               "osd_font_loads=%u osd=%d osd_cells=%u osd_hash=0x%016llx osd_seq=%u osd_frames=%u "
               "spawn_y=%.4f pos_x=%.4f pos_y=%.4f pos_z=%.4f vel_y=%.4f flight_starts=%u "
               "respawns=%u crashes=%u nan=%u "
               "fc_gyro_model=%u fc_imu_mode=%u fc_loop_hz=%u fc_tune_zero=%u "
               "rc_roll_us=%u rc_pitch_us=%u rc_yaw_us=%u demo_sticks=%d ",
               mode, mt_app_window_mode_name(ctx->opt.window_mode), ctx->opt.internal_scale_pct,
               visibility_mode_name(ctx->opt.visibility_mode),
               visibility_reported_strength(&ctx->opt), ctx->opt.visibility_contrast_strength,
               ctx->opt.visibility_presharp_strength, ctx->opt.level_path, ctx->opt.preset_path,
               width, height, frames, (unsigned long long)ctx->sim.tick_count,
               (unsigned long long)ctx->flight_ticks, (unsigned long long)ctx->menu_skip_ticks,
               (unsigned long long)ctx->hid_ticks, (unsigned)ctx->scene_frames,
               (unsigned)ctx->menu_frames, ctx->last_frame_menu ? 0 : 1,
               (double)ctx->sim.tick_count / (double)MT_TICK_HZ,
               (unsigned long long)cp_state_hash(ctx->sim.world),
               (unsigned long long)fc_state_hash(ctx->sim.fc), (double)ctx->last_snr_db,
               ctx->scene.vl_cfg.snr_fixed ? 1 : 0, (double)ctx->scene.vl_cfg.snr_fixed_db,
               (unsigned)ctx->snr_manual_changes, (unsigned)ctx->last_font_rev,
               (unsigned)ctx->font_loads, ctx->font_loaded ? 1 : 0,
               (unsigned)osd_nonblank_cells(ofr), (unsigned long long)osd_frame_hash(ofr),
               (unsigned)(ofr ? ofr->seq : 0u), (unsigned)ctx->osd_frames,
               (double)ctx->desc.spawn_pos.y, (double)ctx->sim.st.pose.pos.x,
               (double)ctx->sim.st.pose.pos.y, (double)ctx->sim.st.pose.pos.z,
               (double)ctx->sim.st.pose.vel.y, (unsigned)ctx->flight_starts,
               (unsigned)ctx->respawn_count, (unsigned)ctx->crash_count,
               (unsigned)ctx->sim.nan_count, (unsigned)ctx->fcfg.gyro_model,
               (unsigned)ctx->fcfg.imu_mode, (unsigned)ctx->fcfg.loop_rate_hz, (unsigned)tune_zero,
               (unsigned)ctx->sim.rc.rc_us[0], (unsigned)ctx->sim.rc.rc_us[1],
               (unsigned)ctx->sim.rc.rc_us[3], ctx->opt.demo_sticks);
    }
    if (strcmp(mode, "window") == 0) {
        int vs = ctx->gl ? ctx->vsync_eff : vsync_eff;
        printf("vsync=%d draw_calls=%u triangles=%u scene_objects=%u vram_kb=%u fps=%.2f "
               "frame_ms=%.3f ",
               vs, (unsigned)ctx->stats.draw_calls, (unsigned)ctx->stats.triangles,
               (unsigned)ctx->stats.objects_drawn, (unsigned)ctx->stats.vram_estimate_kb, fps,
               ms);
    }
    printf(
        "scenario=%s ui_screen=%s ui_cmds=%u ui_quads=%u ui_texts=%u ui_lines=%u "
        "ui_text_bytes=%u ui_dropped=%u ui_hash=0x%016llx ui_requests=%u ui_quits=%u "
        "ui_frames=%llu ui_overflows=%u ui_preset=%u ui_focus=%u ui_scale=%.2f assets=%d "
        "gl_assets=%d "
        "asset_vram=%u settings_source=%s settings_lang=%u settings_units=%u "
        "settings_hud=%u settings_osd=%u settings_stick_mode=%u settings_indicators=%u "
        "settings_saved=%u hid_profile_saved=%u hid_profile_loaded=%u "
        "calibration_loaded=%d calibration_saved=%u "
        "cal_required=%d cal_valid=%d cal_blocked=%d cal_found=%d cal_shared=%d "
        "cal_center_warn=%d cal_blocked_ticks=%u cal_flight_blocked=%u cal_key=%s cal_kind=%s "
        "hid_mode=%s "
        "hid_connected=%d fc_armed=%d rc_thr_us=%u rc_arm_us=%u "
        "hid_hotplug_devices=%d hid_hotplug_selected=%d hid_hotplug_keyboard=%d "
        "hid_hotplug_manual_kb=%d hid_hotplug_events=%u hid_hotplug_switches=%u "
        "hid_device_loaded=%d hid_device_saved=%u hid_device_pref_kb=%d hid_device_path=%s "
        "gfx_quality=%u gfx_vsync=%u gfx_hud=%u gfx_osd=%u gfx_osd_mode=%u gfx_scanlines=%u "
        "gfx_crt=%u gfx_fps=%u gfx_window_mode=%s gfx_res=%dx%d osd_visible=%u "
        "gfx_preset=%s gfx_base=%s gfx_custom=%u gfx_scale=%d gfx_post=%u gfx_passes=%u "
        "gfx_effects=%u gfx_visibility=%s gfx_vis_contrast=%.3f gfx_vis_presharp=%.3f "
        "gfx_hud_scale=%u gfx_osd_alpha=%u gfx_camera=%u gfx_camera_hfov=%.2f "
        "gfx_gpu_tier=%s gfx_first_run=%u gfx_loaded=%d gfx_migrated=%d gfx_corrupt=%d "
        "gfx_saves=%u gfx_scene_hfov=%.2f "
        "vtx_power_dbm=%.1f vtx_preset_dbm=%.1f bf_pid_valid=%u bf_pid=%s bf_rates=%s "
        "bf_bridge=%s bf_bridge_port=%u bf_bridge_starts=%u bf_bridge_stops=%u "
        "bf_bridge_errors=%u bf_bridge_clients=%u\n",
        scenario_name(ctx->opt.scenario), ui_screen_id(ctx->uist.screen),
        (unsigned)ctx->ui_stats.cmds, (unsigned)ctx->ui_stats.quads, (unsigned)ctx->ui_stats.texts,
        (unsigned)ctx->ui_stats.lines, (unsigned)ctx->ui_stats.text_bytes,
        (unsigned)ctx->ui_stats.dropped, (unsigned long long)ctx->ui_stats.hash,
        (unsigned)ctx->ui_requests, (unsigned)ctx->ui_quits, (unsigned long long)ctx->ui_frames,
        (unsigned)ctx->ui_overflows, (unsigned)ctx->uist.preset_cursor, (unsigned)ctx->uist.focus,
        ctx->ui ? (double)ui_ui_scale(ctx->ui) : 0.0, ctx->assets.files_ok, ctx->assets.gl_uploaded,
        (unsigned)ctx->assets.vram_bytes, settings_source_name(ctx->settings.source),
        (unsigned)ctx->settings.s.lang, (unsigned)ctx->settings.s.units,
        (unsigned)ctx->settings.s.hud_scale_pct, (unsigned)ctx->settings.s.osd_alpha_pct,
        (unsigned)ctx->settings.s.stick_mode, (unsigned)ctx->settings.s.show_stick_indicators,
        (unsigned)ctx->settings.saves, (unsigned)ctx->settings.hid_saves, ctx->hid_profile_loaded,
        ctx->settings.calibration_loaded, (unsigned)ctx->settings.calibration_saves,
        ctx->hid_cal_required, ctx->hid_cal_valid, ctx->hid_cal_blocked,
        ctx->settings.calibration_found, ctx->hid_cal_shared, ctx->hid_cal_center_warn,
        (unsigned)ctx->hid_cal_blocked_ticks, (unsigned)ctx->hid_cal_flight_blocked,
        ctx->settings.calibration_key[0] ? ctx->settings.calibration_key : "-",
        ctx->settings.calibration_kind[0] ? ctx->settings.calibration_kind : "-",
        hid_mode_name(ctx), hid_connected, (ctx->sim.fcout.status_flags & FC_STATUS_ARMED) ? 1 : 0,
        (unsigned)ctx->sim.rc.rc_us[2], (unsigned)ctx->sim.rc.rc_us[4], ctx->hid_hotplug_devices,
        ctx->hid_hotplug_selected, ctx->hid_hotplug_keyboard, ctx->hid_hotplug_manual_kb,
        (unsigned)ctx->hid_hotplug_events, (unsigned)ctx->hid_hotplug_switches, ctx->hid_dev.loaded,
        (unsigned)ctx->hid_dev.saves, ctx->hid_dev.prefer_keyboard,
        ctx->hid_device_path[0] ? ctx->hid_device_path : "-",
        (unsigned)(ctx->settings.gfx.quality % 3u), (unsigned)(ctx->settings.gfx.vsync ? 1u : 0u),
        (unsigned)(ctx->settings.gfx.hud ? 1u : 0u), (unsigned)(ctx->settings.gfx.osd ? 1u : 0u),
        (unsigned)(ctx->settings.gfx.osd_readable ? 1u : 0u),
        (unsigned)((ctx->settings.gfx.post_effects & UI_GFX_POST_FX_CRT) ? 1u : 0u),
        (unsigned)((ctx->settings.gfx.post_effects & UI_GFX_POST_FX_CRT) ? 1u : 0u),
        (unsigned)(ctx->settings.s.show_fps ? 1u : 0u),
        ui_gfx_window_mode_name(ctx->settings.gfx.window_mode), gfx_rw, gfx_rh,
        (unsigned)ctx->last_osd_visible, ui_gfx_preset_name(ctx->settings.gfx.preset),
        ui_gfx_preset_name(ctx->settings.gfx.base_preset < 7u ? ctx->settings.gfx.base_preset : 0u),
        ctx->settings.gfx.preset == UI_GFX_PRESET_CUSTOM ? 1u : 0u,
        (int)ctx->settings.gfx.internal_scale_pct, (unsigned)ctx->settings.gfx.post_enabled,
        (unsigned)(ctx->settings.gfx.post_passes & UI_GFX_POST_PASS_ALL),
        (unsigned)(ctx->settings.gfx.post_effects & UI_GFX_POST_FX_ALL),
        ui_gfx_vis_mode_name(ctx->settings.gfx.vis_mode), (double)ctx->settings.gfx.vis_contrast,
        (double)ctx->settings.gfx.vis_presharp, (unsigned)ctx->settings.gfx.hud_scale_pct,
        (unsigned)ctx->settings.gfx.osd_alpha_pct, (unsigned)ctx->settings.gfx.camera_profile,
        (double)ctx->scene.lens.hfov_eff_deg, app_graphics_gpu_tier_name(ctx->gfx_gpu_tier),
        (unsigned)ctx->gfx_first_run, ctx->settings.graphics_loaded,
        ctx->settings.graphics_migrated, ctx->settings.graphics_corrupt,
        (unsigned)ctx->settings.graphics_saves, (double)ctx->scene.lens.hfov_eff_deg,
        (double)ctx->scene.vl_cfg.link.tx_power_dbm, (double)ctx->scene.pvl.tx_power_dbm,
        (unsigned)(ctx->bf_have_pid ? 1u : 0u), ctx->bf_have_pid ? ctx->bf_pid_str : "-",
        ctx->bf_have_rates ? ctx->bf_rates_str : "-",
        app_bf_bridge_state_name((app_bf_bridge_state)bfi.state),
        (unsigned)(bfi.running ? bfi.bound_port
                               : (ctx->bf_bridge_port ? ctx->bf_bridge_port : bfi.configured_port)),
        (unsigned)bfi.starts, (unsigned)bfi.stops, (unsigned)bfi.errors, (unsigned)bfi.clients);
}

/* --------------------------------------------------------------- main */

int main(int argc, char **argv) {
    app_ctx ctx;
    app_options *o;
    int rc = 1;
    int i;
    int platform_up = 0;
    int win_up = 0;
    int gl_up = 0;
    int rr_up = 0;
    int bind_up = 0;
    mt_app_window *win = NULL;
    mt_app_gl *gl = NULL;
    rr_gl_api api;
    rr_status rst;
    rr_config cfg;
    mt_status st;
    char merr[256];
    int vsync_eff = 0;

    setvbuf(stdout, NULL, _IONBF, 0);
    memset(&ctx, 0, sizeof(ctx));
    o = &ctx.opt;
    o->level_path = MT_DEFAULT_LEVEL;
    o->preset_path = MT_DEFAULT_PRESET;
    o->settings_path = MT_DEFAULT_SETTINGS;
    o->calibration_path = APP_DEFAULT_CALIBRATION_FILE;
    o->hid_profile_out = MT_DEFAULT_HID_PROFILE_OUT;
    o->frames = 0;
    o->frames_set = 0;
    o->width = 1280;
    o->height = 720;
    o->vsync = 1;
    o->osd_readable = 0;
    o->throttle_us = MT_APP_DEFAULT_THROTTLE_US;
    o->demo_sticks = 0;
    o->window_mode = MT_APP_WINDOW_WINDOW;
    o->internal_scale_pct = 100;
    o->bf_bridge_port = (int)APP_BF_BRIDGE_DEFAULT_PORT;
    o->visibility_mode = APP_VIS_OFF;
    o->visibility_strength = 0.0;
    o->visibility_contrast_strength = (double)RR__VIS_DEFAULT_CONTRAST;
    o->visibility_presharp_strength = (double)RR__VIS_DEFAULT_PRESHARP;
    o->scenario = SCEN_NONE;
    o->input_mode = APP_INPUT_AUTO;

    for (i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (strcmp(a, "--help") == 0 || strcmp(a, "-h") == 0) {
            usage(stdout);
            return 0;
        } else if (strcmp(a, "--headless") == 0) {
            o->headless = 1;
        } else if (strcmp(a, "--smoke") == 0) {
            o->smoke = 1;
            o->headless = 1;
        } else if (strcmp(a, "--level") == 0 && i + 1 < argc) {
            o->level_path = argv[++i];
        } else if (strcmp(a, "--preset") == 0 && i + 1 < argc) {
            o->preset_path = argv[++i];
        } else if (strcmp(a, "--width") == 0 && i + 1 < argc) {
            if (!parse_int_arg(argv[++i], 1, APP_MAX_DIM, &o->width)) {
                err_msg("MT-E-ARG", "--width expects 1..%d", APP_MAX_DIM);
                return 1;
            }
            o->width_set = 1;
        } else if (strcmp(a, "--height") == 0 && i + 1 < argc) {
            if (!parse_int_arg(argv[++i], 1, APP_MAX_DIM, &o->height)) {
                err_msg("MT-E-ARG", "--height expects 1..%d", APP_MAX_DIM);
                return 1;
            }
            o->height_set = 1;
        } else if (strcmp(a, "--frames") == 0 && i + 1 < argc) {
            if (!parse_int_arg(argv[++i], 0, 10000000, &o->frames)) {
                err_msg("MT-E-ARG", "--frames expects 0..10000000");
                return 1;
            }
            o->frames_set = 1;
        } else if (strcmp(a, "--screenshot") == 0 && i + 1 < argc) {
            o->screenshot_path = argv[++i];
        } else if (strcmp(a, "--force") == 0) {
            o->force = 1;
        } else if (strcmp(a, "--vsync") == 0 && i + 1 < argc) {
            if (!parse_int_arg(argv[++i], 0, 1, &o->vsync)) {
                err_msg("MT-E-ARG", "--vsync expects 0 or 1");
                return 1;
            }
            o->vsync_set = 1;
        } else if (strcmp(a, "--window-mode") == 0 && i + 1 < argc) {
            if (!mt_app_window_mode_parse(argv[++i], &o->window_mode)) {
                err_msg("MT-E-ARG", "--window-mode expects window|borderless|fullscreen "
                                    "(aliases: windowed, full)");
                return 1;
            }
            o->window_mode_set = 1;
        } else if (strcmp(a, "--internal-scale") == 0 && i + 1 < argc) {
            if (!parse_int_arg(argv[++i], 25, 200, &o->internal_scale_pct)) {
                err_msg("MT-E-ARG", "--internal-scale expects 25..200 (percent)");
                return 1;
            }
            o->internal_scale_set = 1;
        } else if (strcmp(a, "--visibility") == 0 && i + 1 < argc) {
            if (!parse_visibility_mode(argv[++i], &o->visibility_mode)) {
                err_msg("MT-E-ARG", "--visibility expects off|contrast|presharp|contrast_presharp");
                return 1;
            }
            o->visibility_mode_set = 1;
        } else if (strcmp(a, "--visibility-strength") == 0 && i + 1 < argc) {
            if (!parse_double_arg(argv[++i], 0.0, 2.0, &o->visibility_strength)) {
                err_msg("MT-E-ARG", "--visibility-strength expects 0..2");
                return 1;
            }
            o->visibility_strength_set = 1;
        } else if (strcmp(a, "--visibility-contrast-strength") == 0 && i + 1 < argc) {
            if (!parse_double_arg(argv[++i], 0.0, 2.0, &o->visibility_contrast_strength)) {
                err_msg("MT-E-ARG", "--visibility-contrast-strength expects 0..2");
                return 1;
            }
            o->visibility_contrast_set = 1;
        } else if (strcmp(a, "--visibility-presharp-strength") == 0 && i + 1 < argc) {
            if (!parse_double_arg(argv[++i], 0.0, 2.0, &o->visibility_presharp_strength)) {
                err_msg("MT-E-ARG", "--visibility-presharp-strength expects 0..2");
                return 1;
            }
            o->visibility_presharp_set = 1;
        } else if (strcmp(a, "--osd-readable") == 0) {
            o->osd_readable = 1;
        } else if (strcmp(a, "--throttle-us") == 0 && i + 1 < argc) {
            if (!parse_int_arg(argv[++i], 1000, 2000, &o->throttle_us)) {
                err_msg("MT-E-ARG", "--throttle-us expects 1000..2000");
                return 1;
            }
        } else if (strcmp(a, "--demo-sticks") == 0) {
            o->demo_sticks = 1;
        } else if (strcmp(a, "--scenario") == 0 && i + 1 < argc) {
            if (!parse_scenario(argv[++i], &o->scenario)) {
                err_msg("MT-E-ARG", "unknown --scenario: %s", argv[i]);
                return 1;
            }
        } else if (strcmp(a, "--settings") == 0 && i + 1 < argc) {
            o->settings_path = argv[++i];
            o->settings_explicit = 1;
        } else if (strcmp(a, "--calibration") == 0 && i + 1 < argc) {
            o->calibration_path = argv[++i];
        } else if (strcmp(a, "--no-save") == 0) {
            o->no_save = 1;
        } else if (strcmp(a, "--profile") == 0) {
            o->profile = 1;
        } else if (strcmp(a, "--profile-cpu") == 0) {
            o->profile_cpu = 1;
        } else if (strcmp(a, "--bf-bridge-port") == 0 && i + 1 < argc) {
            if (!parse_int_arg(argv[++i], 0, 65535, &o->bf_bridge_port)) {
                err_msg("MT-E-ARG", "--bf-bridge-port expects 0..65535");
                return 1;
            }
        } else if (strcmp(a, "--snr") == 0 && i + 1 < argc) {
            const char *sv = argv[++i];
            char *end = NULL;
            double v = strtod(sv, &end);
            if (end == sv || *end != '\0' ||
                !(v >= (double)MT_VL_SNR_FIXED_MIN_DB && v <= (double)MT_VL_SNR_FIXED_MAX_DB)) {
                err_msg("MT-E-ARG", "--snr expects %.0f..%.0f dB", (double)MT_VL_SNR_FIXED_MIN_DB,
                        (double)MT_VL_SNR_FIXED_MAX_DB);
                return 1;
            }
            o->snr_override_set = 1;
            o->snr_override_db = (float)v;
        } else if (strcmp(a, "--hid-profile") == 0 && i + 1 < argc) {
            o->hid_profile_path = argv[++i];
        } else if (strcmp(a, "--hid-profile-out") == 0 && i + 1 < argc) {
            o->hid_profile_out = argv[++i];
        } else if (strcmp(a, "--input") == 0 && i + 1 < argc) {
            if (!parse_input_mode(argv[++i], &o->input_mode)) {
                err_msg("MT-E-ARG", "unknown --input: %s", argv[i]);
                return 1;
            }
        } else {
            err_msg("MT-E-ARG", "unknown or incomplete argument: %s", a);
            return 1;
        }
    }
    if (o->visibility_strength_set) {
        if ((o->visibility_mode == APP_VIS_CONTRAST ||
             o->visibility_mode == APP_VIS_CONTRAST_PRESHARP) &&
            !o->visibility_contrast_set) {
            o->visibility_contrast_strength = o->visibility_strength;
        }
        if ((o->visibility_mode == APP_VIS_PRESHARP ||
             o->visibility_mode == APP_VIS_CONTRAST_PRESHARP) &&
            !o->visibility_presharp_set) {
            o->visibility_presharp_strength = o->visibility_strength;
        }
    }
    if (!o->hid_profile_path) {
        if (snprintf(o->hid_profile_buf, sizeof(o->hid_profile_buf), "%s/input_profile_elrs.json",
                     MT_PRESETS_DIR) >= (int)sizeof(o->hid_profile_buf)) {
            err_msg("MT-E-ARG", "hid profile path too long");
            return 1;
        }
        o->hid_profile_path = o->hid_profile_buf;
    }
    if (!resolve_preset_path(o)) {
        err_msg("MT-E-ARG", "preset path too long");
        return 1;
    }
    if ((uint64_t)(uint32_t)o->width * (uint64_t)(uint32_t)o->height > (uint64_t)APP_MAX_PIXELS) {
        err_msg("MT-E-ARG", "image %dx%d exceeds limit (%u pixels)", o->width, o->height,
                (unsigned)APP_MAX_PIXELS);
        return 1;
    }
    if (!o->frames_set) {
        if (o->scenario != SCEN_NONE)
            o->frames = scenario_default_frames(o->scenario);
        else if (o->headless)
            o->frames = 60;
    }
    if (o->headless && o->frames <= 0) {
        err_msg("MT-E-ARG", "--headless requires --frames >= 1");
        return 1;
    }
    if (o->screenshot_path) {
        if (o->headless) {
            err_msg("MT-E-ARG", "--screenshot requires a window/GL run");
            return 1;
        }
        if (!o->frames_set || o->frames <= 0) {
            err_msg("MT-E-ARG", "--screenshot requires --frames N (N > 0)");
            return 1;
        }
        if (!o->force && file_exists(o->screenshot_path)) {
            err_msg("MT-E-IO-EXISTS", "%s exists (use --force)", o->screenshot_path);
            return 3;
        }
    }

    mt_fp_env_init();
#ifdef MT_FC_BACKEND_BETAFLIGHT
    app_bf_nvm_configure(o);
#endif
    rc = setup_scene_all(&ctx);
    if (rc != 0)
        goto done;
    if (!setup_ui(&ctx, o->width, o->height)) {
        rc = 1;
        goto done;
    }
    /* T-098: настройки из settings_ui.json применяются до/при создании окна и
     * rr_init; явные CLI-опции имеют приоритет. */
    app_apply_settings_to_options(&ctx);

    /* T-102 (PP5, Q9): контроллер горячего моста Betaflight Configurator
     * (в cleanroom/stub-сборке недоступен и помечен в UI). */
    ctx.bf_bridge = app_bf_bridge_create((uint16_t)o->bf_bridge_port);
    if (!ctx.bf_bridge) {
        err_msg("MT-E-INTERNAL", "app_bf_bridge_create failed");
        rc = 4;
        goto done;
    }
    ctx.bf_bridge_port = (uint16_t)o->bf_bridge_port;
    app_bf_bridge_sync_ui(&ctx, (uint8_t)UI_BF_NOTICE_NONE);
    rc = app_hid_setup(&ctx, o->headless ? 0 : 1);
    if (rc != 0)
        goto done;
    if (o->scenario != SCEN_NONE)
        printf("mt_app: SCENARIO name=%s frames=%d\n", scenario_name(o->scenario), o->frames);

    if (o->headless) {
        int target = o->frames;
        int executed = 0;
        uint64_t acc = 0u;
        int f;
        if (app_ui_assets_load(&ctx.assets, MT_ASSETS_UI_DIR, 0, merr, sizeof(merr)) != 0) {
            err_msg("MT-E-IO", "UI assets: %s", merr);
            rc = 1;
            goto done;
        }
        app_ui_assets_apply_theme(&ctx.assets, ctx.ui);
        {
            app_profile prof;
            memset(&prof, 0, sizeof(prof));
            prof.enabled = o->profile;
            app_cpu_prof_reset(o->profile_cpu);
            for (f = 0; f < target; f++) {
                uint64_t steps;
                rr_frame_desc fd;
                app_profile_frame(&prof, mt_app_now_ns());
                app_apply_scenario_window_state(&ctx, f + 1);
                if (ctx.sim_minimized) {
                    /* T-147: свёрнутое окно — кадр не строится, но мост/FC
                     * обслуживаются фоново (как в оконном цикле). */
                    app_bg_service(&ctx, 8);
                    app_bf_service_ui_msp(&ctx);
                    mt_app_sleep_ms(10u);
                    executed++;
                    if (ctx.quit_requested)
                        break;
                    continue;
                }
                acc += APP_FRAME_NS_DEFAULT;
                steps = acc / APP_TICK_NS;
                acc %= APP_TICK_NS;
                if (steps > APP_MAX_STEPS_PER_FRAME)
                    steps = APP_MAX_STEPS_PER_FRAME;
                if (!app_process_frame(&ctx, f + 1, o->width, o->height, 0, 0, steps, 1.0f / 60.0f,
                                       &fd)) {
                    rc = 1;
                    goto done;
                }
                executed++;
                /* T-102: при активном TCP-мосте Configurator headless-цикл
                 * идёт в реальном темпе 60 Гц (клиент успевает подключиться). */
                if (ctx.bf_bridge && app_bf_bridge_is_running(ctx.bf_bridge))
                    mt_app_sleep_ms(16u);
                if (ctx.quit_requested)
                    break;
            }
            app_profile_print(&prof, o);
            app_cpu_prof_print();
        }
        print_summary(&ctx, "headless", o->width, o->height, executed, 0.0, 0.0, 0);
        rc = 0;
        goto done;
    }

    /* ---------------------------------------------------- window/GL path */
    if (!mt_app_sdl_available()) {
        const char *werr = mt_app_window_error();
        err_msg("MT-E-GL-UNAVAILABLE", "%s",
                (werr && werr[0]) ? werr : "SDL3 is not built (use --headless)");
        rc = 2;
        goto done;
    }
    st = mt_app_sdl_init();
    if (st != MT_OK) {
        err_msg("MT-E-GL-UNAVAILABLE", "SDL init failed: %s", mt_app_window_error());
        rc = 2;
        goto done;
    }
    platform_up = 1;
    st = mt_app_window_create_ex("FuckPV", o->width, o->height, o->window_mode, &win);
    if (st != MT_OK) {
        err_msg("MT-E-GL-UNAVAILABLE", "window create failed (%s): %s",
                mt_app_window_mode_name(o->window_mode), mt_app_window_error());
        rc = 2;
        goto done;
    }
    win_up = 1;
    ctx.win = win;
    {
        int dw = 0;
        int dh = 0;
        int req_w = o->width;
        int req_h = o->height;
        mt_app_window_drawable_size(win, &dw, &dh);
        if (dw <= 0 || dh <= 0) {
            err_msg("MT-E-GL-UNAVAILABLE", "window drawable size is %dx%d", dw, dh);
            rc = 2;
            goto done;
        }
        printf("mt_app: WINDOW mode=%s requested=%dx%d drawable=%dx%d\n",
               mt_app_window_mode_name(o->window_mode), req_w, req_h, dw, dh);
        o->width = dw;
        o->height = dh;
    }
    st = mt_app_gl_create(win, 2, 1, o->vsync, &gl);
    if (st != MT_OK) {
        err_msg("MT-E-GL-UNAVAILABLE", "GL context failed: %s", mt_app_window_error());
        rc = 2;
        goto done;
    }
    gl_up = 1;
    ctx.gl = gl;
    vsync_eff = mt_app_gl_vsync(gl);
    ctx.vsync_eff = vsync_eff;
    if (o->vsync && !vsync_eff) {
        fprintf(stderr, "warning: VSync requested but SDL_GL_SetSwapInterval failed "
                        "(continuing without VSync)\n");
    }
    rst = rr_gl_api_load(&api);
    if (rst != RR_OK) {
        err_msg("MT-E-GL-UNAVAILABLE", "GL API load failed: %s (%s)", rr_status_string(rst),
                rr_last_error());
        rc = (rst == RR_ERR_UNSUPPORTED || rst == RR_ERR_GL) ? 2 : 4;
        goto done;
    }
    printf("GL_VENDOR=%s\n",
           api.get_string(RR_GL_VENDOR) ? api.get_string(RR_GL_VENDOR) : "(null)");
    printf("GL_RENDERER=%s\n",
           api.get_string(RR_GL_RENDERER) ? api.get_string(RR_GL_RENDERER) : "(null)");
    printf("GL_VERSION=%s\n",
           api.get_string(RR_GL_VERSION) ? api.get_string(RR_GL_VERSION) : "(null)");
    printf("GLSL=%s\n", api.get_string(RR_GL_SHADING_LANGUAGE_VERSION)
                            ? api.get_string(RR_GL_SHADING_LANGUAGE_VERSION)
                            : "(null)");
    {
        const char *gv = api.get_string(RR_GL_VENDOR);
        const char *gr = api.get_string(RR_GL_RENDERER);
        snprintf(ctx.gfx_gpu_vendor, sizeof(ctx.gfx_gpu_vendor), "%s", gv ? gv : "");
        snprintf(ctx.gfx_gpu_renderer, sizeof(ctx.gfx_gpu_renderer), "%s", gr ? gr : "");
        ctx.gfx_gpu_tier = app_graphics_detect_gpu_tier(ctx.gfx_gpu_vendor, ctx.gfx_gpu_renderer);
        if (ctx.ui) {
            ui_gfx_set_gpu_info(ctx.ui, (uint8_t)ctx.gfx_gpu_tier, ctx.gfx_gpu_renderer);
            ui_gfx_set_first_run(ctx.ui, ctx.gfx_first_run);
        }
        printf("mt_app: GFX_GPU vendor=%s renderer=%s tier=%s\n",
               ctx.gfx_gpu_vendor[0] ? ctx.gfx_gpu_vendor : "-",
               ctx.gfx_gpu_renderer[0] ? ctx.gfx_gpu_renderer : "-",
               app_graphics_gpu_tier_name(ctx.gfx_gpu_tier));
        app_gfx_log_notes(&ctx);
    }
    rst = rr__core_bind_gl(&api);
    if (rst != RR_OK) {
        err_msg("MT-E-INTERNAL", "rr__core_bind_gl failed: %s (%s)", rr_status_string(rst),
                rr_last_error());
        rc = 4;
        goto done;
    }
    bind_up = 1;
    memset(&cfg, 0, sizeof(cfg));
    cfg.struct_size = (uint32_t)sizeof(cfg);
    cfg.window = NULL;
    cfg.gl = NULL;
    cfg.dialect = RR_SHADER_GLSL120;
    cfg.quality = (rr_quality)(ctx.settings.gfx.quality % 3u);
    cfg.flags = 0u;
    cfg.width = o->width;
    cfg.height = o->height;
    cfg.internal_scale_pct = o->internal_scale_pct;
    cfg.alloc = NULL;
    st = rr_init(&cfg);
    if (st != MT_OK) {
        err_msg("MT-E-RENDER", "rr_init failed: %s (%s)", rr_status_string((rr_status)st),
                rr_last_error());
        rc = 1;
        goto done;
    }
    rr_up = 1;
    ctx.rr_ready = 1;
    ctx.gl_ready_now = 1;
    app_gfx_apply_render(&ctx);
    app_gfx_log_applied(&ctx, "gl");
    st = rr_upload_level(ctx.level);
    if (st != MT_OK) {
        err_msg("MT-E-RENDER", "rr_upload_level failed: %s (%s)", rr_status_string((rr_status)st),
                rr_last_error());
        rc = 1;
        goto done;
    }
    ctx.scene.level_id = rr_level_id();
    if (ctx.scene.level_id == 0u) {
        err_msg("MT-E-RENDER", "rr_level_id returned 0 after upload");
        rc = 1;
        goto done;
    }
    st = rr_osd_set_mode(RR_OSD_SD);
    if (st != MT_OK) {
        err_msg("MT-E-RENDER", "rr_osd_set_mode failed: %s (%s)", rr_status_string((rr_status)st),
                rr_last_error());
        rc = 1;
        goto done;
    }
    rr_osd_set_layout(0.0f, 0.0f, (float)MT_FPV_RASTER_W / (float)FC_OSD_COLS,
                      (float)MT_FPV_RASTER_H / (float)FC_OSD_ROWS);
    app_apply_osd_palette(&ctx);
    ctx.osd_palette_state = (uint32_t)ctx.applied_gfx.osd_alpha_pct;
    rr_osd_set_enabled(ctx.applied_gfx.osd ? 1u : 0u);
    if (app_ui_assets_load(&ctx.assets, MT_ASSETS_UI_DIR, 1, merr, sizeof(merr)) != 0) {
        err_msg("MT-E-IO", "UI assets: %s", merr);
        rc = 1;
        goto done;
    }
    app_ui_assets_apply_theme(&ctx.assets, ctx.ui);

    {
        int target = o->frames;
        int target_set = o->frames_set;
        uint32_t rendered = 0u;
        uint64_t acc_ns = 0u;
        uint64_t last_ns = mt_app_now_ns();
        uint64_t first_ns = 0u;
        uint64_t last_frame_ns = 0u;
        int minimized = 0;
        int width = o->width;
        int height = o->height;
        int need_capture = 0;
        app_profile prof;

        memset(&prof, 0, sizeof(prof));
        prof.enabled = o->profile;
        app_cpu_prof_reset(o->profile_cpu);
        for (;;) {
            mt_app_events ev;
            uint64_t now;
            uint64_t dt_ns;
            uint64_t steps;
            rr_frame_desc fd;
            float dt_s;
            int is_capture;
            uint8_t ki;

            app_profile_frame(&prof, mt_app_now_ns());
            mt_app_window_poll(win, &ev);
            if (ev.quit)
                break;
            if (ev.focus_lost && o->scenario == SCEN_NONE)
                ctx.focus_lost = 1;
            if (ev.focus_gained) {
                ctx.focus_lost = 0;
                acc_ns = 0u;
                last_ns = mt_app_now_ns();
                if (ctx.ui)
                    ui_input_reset(ctx.ui);
            }
            for (ki = 0u; ki < ev.key_count; ki++) {
                app_push_key(&ctx, ev.keys[ki].code, ev.keys[ki].pressed, ev.keys[ki].repeat);
            }
            if (ev.pointer_connected) {
                ctx.ptr_connected = 1u;
                ctx.ptr_x = ev.pointer_x;
                ctx.ptr_y = ev.pointer_y;
                ctx.ptr_buttons = ev.pointer_buttons;
                if (ev.pointer_wheel != 0)
                    ctx.ptr_wheel = ev.pointer_wheel;
            }
            if (ev.minimized)
                minimized = 1;
            if (ev.restored)
                minimized = 0;
            if (ev.resize) {
                int dw = 0;
                int dh = 0;
                mt_app_window_drawable_size(win, &dw, &dh);
                if (dw > 0 && dh > 0 && (dw != width || dh != height)) {
                    st = rr_resize(dw, dh);
                    if (st != MT_OK) {
                        err_msg("MT-E-RENDER", "rr_resize %dx%d failed: %s (%s)", dw, dh,
                                rr_status_string((rr_status)st), rr_last_error());
                        rc = 1;
                        goto done;
                    }
                    width = dw;
                    height = dh;
                }
            }
            app_apply_scenario_window_state(&ctx, (int)(rendered + 1u));
            if (minimized || ctx.sim_minimized) {
                /* T-147: в свёрнутом окне продолжаем обслуживать мост и FC. */
                app_bg_service(&ctx, 8);
                app_bf_service_ui_msp(&ctx);
                mt_app_sleep_ms(10u);
                continue;
            }
            if (o->scenario != SCEN_NONE) {
                now = mt_app_now_ns();
                dt_ns = APP_FRAME_NS_DEFAULT;
                last_ns = now;
            } else {
                now = mt_app_now_ns();
                dt_ns = (now > last_ns) ? (now - last_ns) : 0u;
                last_ns = now;
                if (dt_ns > 250000000ull)
                    dt_ns = 250000000ull;
                if (ctx.focus_lost) {
                    dt_ns = 0u;
                    acc_ns = 0u;
                }
            }
            acc_ns += dt_ns;
            steps = acc_ns / APP_TICK_NS;
            if (steps > APP_MAX_STEPS_PER_FRAME) {
                steps = APP_MAX_STEPS_PER_FRAME;
                acc_ns = 0u;
            } else {
                acc_ns -= steps * APP_TICK_NS;
            }
            dt_s = (float)((double)dt_ns / 1000000000.0);
            is_capture = (o->screenshot_path && target_set && target > 0 &&
                          rendered + 1u == (uint32_t)target);
            if (!app_process_frame(&ctx, (int)(rendered + 1u), width, height, 1, is_capture, steps,
                                   dt_s, &fd)) {
                rc = 1;
                goto done;
            }
            if (ctx.ui)
                mt_app_window_set_cursor(win, ctx.uist.hover_id != 0u ? 1 : 0);
            if (ctx.quit_requested)
                break;
            {
                uint64_t r0 = g_cpu_prof.enabled ? mt_app_now_ns() : 0u;
                /* T-148: в меню сцена уровня не рендерится вовсе — только UI. */
                st = ctx.last_frame_menu ? rr_render_ui_only(&fd) : rr_render_frame(&fd);
                if (g_cpu_prof.enabled) {
                    uint64_t r1 = mt_app_now_ns();
                    g_cpu_prof.t_render_ns += r1 - r0;
                }
            }
            if (st != MT_OK) {
                err_msg("MT-E-RENDER", "%s failed: %s (%s)",
                        ctx.last_frame_menu ? "rr_render_ui_only" : "rr_render_frame",
                        rr_status_string((rr_status)st), rr_last_error());
                rc = 1;
                goto done;
            }
            if (is_capture)
                need_capture = 1;
            if (need_capture && o->screenshot_path) {
                if (!save_screenshot(o->screenshot_path, o->force, width, height)) {
                    rc = 1;
                    goto done;
                }
                need_capture = 0;
                printf("mt_app: SCREENSHOT path=%s width=%d height=%d frame=%u screen=%s\n",
                       o->screenshot_path, width, height, (unsigned)rendered + 1u,
                       ui_screen_id(ctx.uist.screen));
            }
            {
                uint64_t s0 = g_cpu_prof.enabled ? mt_app_now_ns() : 0u;
                mt_app_gl_swap(gl);
                if (g_cpu_prof.enabled) {
                    uint64_t s1 = mt_app_now_ns();
                    g_cpu_prof.t_swap_ns += s1 - s0;
                }
            }
            rendered++;
            if (rendered == 1u)
                first_ns = now;
            last_frame_ns = mt_app_now_ns();
            if (last_frame_ns > first_ns && rendered > 1u) {
                double elapsed = (double)(last_frame_ns - first_ns) / 1e9;
                if (elapsed > 0.0)
                    ctx.ui_fps_est = (uint32_t)((double)(rendered - 1u) / elapsed);
            }
            if (target_set && target > 0 && rendered >= (uint32_t)target) {
                break;
            }
            if (o->scenario != SCEN_NONE && !target_set && target > 0 &&
                rendered >= (uint32_t)target) {
                break;
            }
        }
        memset(&ctx.stats, 0, sizeof(ctx.stats));
        ctx.stats.struct_size = (uint32_t)sizeof(ctx.stats);
        rr_get_stats(&ctx.stats);
        {
            double elapsed_s = (last_frame_ns > first_ns && rendered > 1u)
                                   ? (double)(last_frame_ns - first_ns) / 1e9
                                   : 0.0;
            double fps = (elapsed_s > 0.0) ? (double)(rendered - 1u) / elapsed_s : 0.0;
            double ms = (rendered > 1u && elapsed_s > 0.0)
                            ? elapsed_s * 1000.0 / (double)(rendered - 1u)
                            : 0.0;
            app_profile_print(&prof, o);
            app_cpu_prof_print();
            print_summary(&ctx, "window", width, height, (int)rendered, fps, ms, vsync_eff);
        }
    }
    rc = 0;

done:
    app_load_cleanup(&ctx);
    if (rr_up)
        rr_shutdown();
    if (bind_up)
        rr__core_unbind_gl();
    if (gl_up)
        mt_app_gl_destroy(gl);
    if (win_up)
        mt_app_window_destroy(win);
    app_hid_shutdown(&ctx);
    if (platform_up)
        mt_app_sdl_shutdown();
    if (ctx.bf_bridge)
        app_bf_bridge_destroy(ctx.bf_bridge);
    if (ctx.ui)
        ui_destroy(ctx.ui);
    app_ui_assets_release(&ctx.assets);
    if (ctx.sim.fc)
        fc_destroy(ctx.sim.fc);
    if (ctx.sim.world)
        cp_destroy(ctx.sim.world);
    if (ctx.level)
        rr_level_free(ctx.level);
    free(ctx.level_bytes);
    return rc;
}
