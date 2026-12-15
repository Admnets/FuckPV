/* include/mt_api/mt_api.h — версия публичного контракта mt_api. */
#ifndef MT_API_MT_API_H
#define MT_API_MT_API_H

#include "mt_api/mt_types.h"
#include "mt_api/mt_constants.h"

#ifdef __cplusplus
extern "C" {
#endif

#define MT_API_CONTRACT_VERSION MT_API_VERSION

const char* mt_api_version_string(void);   /* "1.0" */

#ifdef __cplusplus
}
#endif

#endif /* MT_API_MT_API_H */
