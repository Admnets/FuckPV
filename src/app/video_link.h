/* video_link.h — прикладной радиотракт/VTX Stage 4 (T-082).
 *
 * Внутренний модуль приложения (НЕ include/mt_api): собирает параметры VTX/антенн
 * из пресета дрона, каждый кадр считает динамический SNR (mt_link_eval) по позе
 * дрона из cp_state и дому пилота = точке спавна уровня, окклюзию/Френель по
 * геометрии .mtlvl через rr_level_raycast и детерминированно переводит SNR в
 * mt_analog_params (mt_analog_from_link). Результат кладётся в rr_frame_desc.analog.
 *
 * T-096 (HR-002-2c, решение PO Q3, вариант C): по умолчанию включён
 * постоянный SNR (cfg->snr_fixed=1, snr_fixed_db=40 дБ) — окклюзия/стены/
 * дистанция/поляризация/multipath не роняют картинку (в частности, в бетонном
 * здании); SNR можно менять вручную прямо в полёте (mt_vl_set_fixed_snr/
 * mt_vl_adjust_fixed_snr). Физическая модель mt_link_eval сохраняется при
 * snr_fixed=0 (opt-in, прежние тесты физики).
 *
 * Контракт дома пилота (OQ-1, решение PO 2026-12-18): дом = точка спавна уровня.
 * Источник дома задаёт вызывающий один из helper'ов:
 *   - mt_vl_home_from_mtlvl() — SPWN-секция .mtlvl (kind=freestyle по умолчанию,
 *     fallback respawn/любой; кватернион transform.rotation трактуется как
 *     ориентация локальной GL-системы (-Z вперёд, +Y вверх) и переводится в
 *     FRD->world: q_world = q_spawn * q_canon);
 *   - mt_vl_home_from_cp_desc() — cp_desc.spawn_pos/spawn_rot (FRD->world;
 *     нулевой spawn_rot = канон (0.5,0.5,-0.5,0.5));
 *   - mt_vl_home_set_pose()/mt_vl_home_default() — явная поза.
 *
 * // thread: render/sim-side reader (не тик физики/FC) // deterministic: yes
 * // allocs: 0 // wall-clock: none (время/кадр передаёт вызывающий)
 */
#ifndef MT_APP_VIDEO_LINK_H
#define MT_APP_VIDEO_LINK_H

#include <stddef.h>
#include <stdint.h>

#include "mt_api/camera.h"
#include "mt_api/core_physics.h"
#include "mt_api/render_retro.h"
#include "mt_preset.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Вид спавна в .mtlvl SPWN (совпадает с mtlvl_build.py SPAWN_KIND). */
#define MT_VL_SPAWN_RACE       0u
#define MT_VL_SPAWN_FREESTYLE  1u
#define MT_VL_SPAWN_RESPAWN    2u
#define MT_VL_SPAWN_ANY        0xFFFFFFFFu

/* Источник дома пилота (диагностика mt_vl_home.source). */
#define MT_VL_HOME_SRC_NONE     0u
#define MT_VL_HOME_SRC_POSE     1u
#define MT_VL_HOME_SRC_CP_DESC  2u
#define MT_VL_HOME_SRC_MTLVL    3u

/* Дом пилота (наземная станция/VRX). rot — FRD->world; ось антенны — локальная +Z. */
typedef struct {
    mt_vec3  pos;
    mt_quat  rot;
    uint32_t kind;   /* 0 race, 1 freestyle, 2 respawn или MT_VL_SPAWN_ANY */
    uint32_t source; /* MT_VL_HOME_SRC_* */
} mt_vl_home;

/* T-096: вариант C — постоянный SNR с ручным изменением в полёте. */
#define MT_VL_SNR_FIXED_DEFAULT_DB 40.0f
#define MT_VL_SNR_FIXED_MIN_DB (-10.0f)
#define MT_VL_SNR_FIXED_MAX_DB 60.0f
#define MT_VL_SNR_FIXED_STEP_DB 1.0f

/* Конфигурация радиотракта: VTX/антенны (mt_link_desc) + пороги аналога. */
typedef struct {
    mt_link_desc link;
    mt_analog_tuning tuning;
    uint32_t feature_mask; /* 0 = все флаги; иначе analog.flags &= feature_mask */
    int snr_fixed;         /* 1 = вариант C: постоянный SNR; 0 = физика mt_link_eval */
    float snr_fixed_db;    /* SNR в режиме snr_fixed, дБ (-10..60) */
} mt_vl_config;

/* Caller-owned состояние между кадрами (AGC/freeze + счётчик кадров для noise_seed).
 * Сброс при старте уровня/реплея/смене пресета: mt_vl_state_init(). */
typedef struct {
    float    agc_state;    /* mt_analog_from_link: 0.70..1.40, init 1.0 */
    float    freeze_state; /* mt_analog_from_link: 0..max_freeze_s, init 0.0 */
    uint32_t frame_index;  /* детерминированный номер кадра для noise_seed */
    uint32_t reserved;
} mt_vl_state;

/* Результат одного обновления: диагностика радиолинка + параметры VTX-шейдера. */
typedef struct {
    mt_video_link    link;        /* snr_db, rx_power_dbm, flags, distance_m,
                                     obstruction, fade_db, ... */
    mt_analog_params analog;      /* mt_analog_from_link; кладётся в rr_frame_desc.analog */
    uint32_t         frame_index; /* номер кадра, использованный для noise_seed */
    uint32_t         ray_calls;   /* вызовов rr_level_raycast за кадр
                                     (0 без уровня; <= 1+fresnel_samples) */
    float            dt_s;        /* санитизированный dt, использованный для AGC/freeze */
} mt_vl_frame;

/* --- конфигурация ------------------------------------------------------- */

/* Дефолты 5" класса: 5800 МГц, 27 dBm (500 мВт), 2/2 dBi, кабель 0.5 дБ,
 * NF 4 дБ, полоса 8 МГц, snr_usable 6 дБ, pol_loss_linear 3 дБ,
 * multipath_gain 0.35, range_scale 0.35, fresnel_samples 4; tuning — mt_analog_defaults. */
void mt_vl_config_default(mt_vl_config* cfg);

/* Скопировать VTX/антенны из разобранного пресета (mt_preset_video_link) в cfg->link.
 * cfg->tuning, cfg->feature_mask, cfg->snr_fixed и cfg->snr_fixed_db не меняются
 * (вызвать mt_vl_config_default заранее). */
void mt_vl_config_apply_preset(mt_vl_config *cfg, const mt_preset_video_link *preset);

/* T-096 (вариант C): включить постоянный SNR и задать значение snr_db.
 * Значение санитизируется и ограничивается [MT_VL_SNR_FIXED_MIN_DB,
 * MT_VL_SNR_FIXED_MAX_DB]; нечисловое => MT_VL_SNR_FIXED_DEFAULT_DB. */
void mt_vl_set_fixed_snr(mt_vl_config *cfg, float snr_db);

/* Ручное изменение SNR в полёте: прибавить delta_db (clamp в диапазоне) и
 * включить режим постоянного SNR. Нечисловая delta игнорируется. */
void mt_vl_adjust_fixed_snr(mt_vl_config *cfg, float delta_db);

/* Инициализация состояния кадра (agc=1.0, freeze=0.0, frame_index=0). */
void mt_vl_state_init(mt_vl_state* st);

/* --- дом пилота (OQ-1: точка спавна уровня) ----------------------------- */

void mt_vl_home_default(mt_vl_home* home);

/* Задать явную позу; rot_frd_to_world == NULL или нулевой кватернион => канон FRD->world.
 * Возвращает 1 при успехе, 0 при NULL/нечисловых значениях. */
int mt_vl_home_set_pose(mt_vl_home* home, mt_vec3 pos, const mt_quat* rot_frd_to_world);

/* Дом из cp_desc: spawn_pos/spawn_rot (нулевой spawn_rot => канон FRD->world). */
mt_status mt_vl_home_from_cp_desc(const cp_desc* desc, mt_vl_home* out);

/* Дом из SPWN-секции .mtlvl. prefer_kind: MT_VL_SPAWN_ANY (freestyle -> respawn ->
 * любой), MT_VL_SPAWN_FREESTYLE, MT_VL_SPAWN_RESPAWN, MT_VL_SPAWN_RACE. Только чтение
 * буфера, без аллокаций. Возвращает MT_ERR_INVALID при некорректном файле/отсутствии
 * подходящего спавна. */
mt_status mt_vl_home_from_mtlvl(const void* mtlvl, size_t size, uint32_t prefer_kind,
                                mt_vl_home* out);

/* --- расчёт кадра ------------------------------------------------------- */

/* Только оценка радиолинка (без analog): mt_link_eval с окклюзией по level
 * (level == NULL => без окклюзии). В режиме snr_fixed=1 окклюзия не считается
 * (out_ray_calls=0), snr_db постоянный. Конфигурация/поза санитизируются: при
 * исправлении нечисловых/внедиапазонных полей возвращается MT_ERR_CONFIG, но
 * out всегда заполнен конечными значениями. out_ray_calls может быть NULL. */
mt_status mt_vl_eval_link(mt_video_link* out, const mt_vl_config* cfg,
                          const mt_vl_home* home, const mt_pose* drone_pose,
                          const rr_level_gpu* level, float sim_time_s,
                          uint32_t* out_ray_calls);

/* Полное обновление кадра: SNR/окклюзия/Френель/поляризация/multipath (в
 * snr_fixed=1 — постоянный snr_fixed_db без окклюзии, ray_calls=0) ->
 * mt_analog_from_link (с state->agc_state/freeze_state) -> noise_seed с номером
 * кадра -> опциональная маска feature_mask. dt_s — шаг кадра (с, clamp 0..10).
 * state->frame_index инкрементируется на каждый успешно посчитанный кадр.
 * NULL в обязательных аргументах => MT_ERR_INVALID; санитизация входов =>
 * MT_ERR_CONFIG при конечном заполненном out. */
mt_status mt_vl_update(mt_vl_state* st, const mt_vl_config* cfg,
                       const mt_vl_home* home, const cp_state* state,
                       const rr_level_gpu* level, float sim_time_s, float dt_s,
                       mt_vl_frame* out);

#ifdef __cplusplus
}
#endif

#endif /* MT_APP_VIDEO_LINK_H */
