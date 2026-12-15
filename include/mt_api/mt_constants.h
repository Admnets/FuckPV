/* include/mt_api/mt_constants.h — общие константы (R13: один источник, f-суффикс).
 * Математические константы (MT_PI_F, MT_GRAVITY_M_S2, ...) объявлены в core_math.h.
 */
#ifndef MT_API_MT_CONSTANTS_H
#define MT_API_MT_CONSTANTS_H

#include "mt_api/mt_types.h"

#ifdef __cplusplus
extern "C" {
#endif

#define MT_RHO_AIR_KG_M3    1.2249999046325683594f   /* 0x3F9CCCCD */
#define MT_SQRT2_F          1.41421353816986083984f  /* 0x3FB504F3 */
#define MT_EPS_F            1.1920928955078125e-07f  /* 0x34000000 */
#define MT_TICK_DT_S        (1.0f / 8000.0f)         /* 0x3903126F */

/* Профили (ADR-06): High 8k/8k, Medium 4k/4k, Low 2k/2k. */
#define MT_PROFILE_HIGH     2u
#define MT_PROFILE_MEDIUM   1u
#define MT_PROFILE_LOW      0u

#ifdef __cplusplus
}
#endif

#endif /* MT_API_MT_CONSTANTS_H */
