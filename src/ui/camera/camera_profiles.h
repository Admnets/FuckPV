/* camera_profiles.h — модульный API профилей популярных аналоговых FPV-камер (T-069).
 *
 * Решения PO по OQ T-067 (см. docs/handoff/camera.md):
 *   OQ-A (гибрид): P3 RunCam Phoenix 2 SP V3 использует реальные типовые размеры
 *     сенсора 1/2.8" (5.37 x 4.04 мм), т.к. производитель публикует H/V раздельно;
 *     P1/P2/P4/P5 — эталон 1/3" (4.8 x 3.6 мм). Реальный формат сенсора и
 *     паспортные данные хранятся метаданными профиля.
 *   OQ-B: focal_mm всегда выводится mt_lens_solve() из hfov_deg и sensor_w_mm;
 *     паспортное f — только метаданные.
 *   k1/k2 — оценки T-067 (производители дисторсию не публикуют), k_source в
 *     метаданных; mt_cam_profile_fill_undistorted() даёт fallback k1=k2=0.
 *
 * Публичный контракт include/mt_api/camera.h не изменяется: профили — модульный
 * API (доступен потребителям модуля camera через src/ui/camera).
 */
#ifndef MT_CAMERA_PROFILES_H
#define MT_CAMERA_PROFILES_H

#include "mt_api/camera.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    MT_CAM_PROFILE_P1_RATEL2 = 0,
    MT_CAM_PROFILE_P2_PREDATOR5_M8 = 1,
    MT_CAM_PROFILE_P3_PHOENIX2_SP_V3_43 = 2,
    MT_CAM_PROFILE_P3_PHOENIX2_SP_V3_169 = 3,
    MT_CAM_PROFILE_P4_TOOTHLESS2_43 = 4,
    MT_CAM_PROFILE_P4_TOOTHLESS2_169 = 5,
    MT_CAM_PROFILE_P5_ANT = 6,
    MT_CAM_PROFILE_COUNT = 7
} mt_cam_profile_id;

/* Метаданные профиля (статические, только чтение) + входные поля линзы. */
typedef struct {
    mt_cam_profile_id id;
    const char* code;          /* "P1".."P5" (у 16:9-вариантов тот же код)      */
    const char* variant;       /* "4:3 STRETCH" | "16:9 CROP"                   */
    const char* id_str;        /* стабильный машинный id                         */
    const char* name;          /* человекочитаемое имя (латиница/бренд)          */
    const char* source_url;    /* источник параметров (T-067)                    */
    const char* sensor_format; /* паспортный формат сенсора, напр. "1/2.8\""    */
    float sensor_real_w_mm;    /* реальный типовой размер сенсора (метаданные)   */
    float sensor_real_h_mm;
    int sensor_tvl;
    const char* lens_mount;    /* "M12" | "M8"                                  */
    float focal_mm_phys;       /* паспортное f, мм (метаданные, не в solve)      */
    float spec_hfov_deg;       /* паспортные FOV (0 = не опубликовано)           */
    float spec_vfov_deg;
    float spec_dfov_deg;
    const char* spec_note;
    const char* k_source;      /* происхождение k1/k2 (оценка/дефолт)            */

    /* Входные параметры mt_lens_desc (focal_mm и FOV выводятся solve). */
    mt_lens_model model;
    float hfov_deg;
    float sensor_w_mm;         /* размеры сенсора для solve (OQ-A гибрид)        */
    float sensor_h_mm;
    float zoom;
    float k1, k2;
    float p1, p2;
    int aspect_mode;           /* MT_ASPECT_STRETCH | MT_ASPECT_CROP             */
} mt_cam_profile_info;

/* Количество профилей (P1, P2, P3 4:3, P3 16:9, P4 4:3, P4 16:9, P5). */
int mt_cam_profile_count(void);

/* Метаданные профиля; NULL при неверном id. */
const mt_cam_profile_info* mt_cam_profile_get_info(mt_cam_profile_id id);

/* Заполняет mt_lens_desc и вызывает mt_lens_solve(). */
mt_status mt_cam_profile_fill(mt_cam_profile_id id, mt_lens_desc* out);

/* Fallback без остаточной дисторсии: k1=k2=0 (p1/p2 и так 0). */
mt_status mt_cam_profile_fill_undistorted(mt_cam_profile_id id, mt_lens_desc* out);

#ifdef __cplusplus
}
#endif

#endif /* MT_CAMERA_PROFILES_H */

