/* include/mt_api/mt_log.h — минимальный платформенный лог (не для core-модулей). */
#ifndef MT_API_MT_LOG_H
#define MT_API_MT_LOG_H

#ifdef __cplusplus
extern "C" {
#endif

typedef enum { MT_LOG_DEBUG = 0, MT_LOG_INFO = 1, MT_LOG_WARN = 2, MT_LOG_ERROR = 3 } mt_log_level;

void mt_platform_log_set_level(mt_log_level level);
void mt_platform_log(mt_log_level level, const char* fmt, ...);

#ifdef __cplusplus
}
#endif

#endif /* MT_API_MT_LOG_H */
