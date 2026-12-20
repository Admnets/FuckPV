/* ui_ext.h — T-102: приватный (не публичный mt_api) канал mt_app -> ui_layer
 * для состояния горячего подключения Betaflight Configurator (PP5, Q9).
 * Публичный контракт include/mt_api/ui_layer.h не изменяется. */
#ifndef UI_EXT_H
#define UI_EXT_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct ui_ctx;

/* Коды ошибок моста для строки статуса (ui_ctx.bf_bridge_error). */
#define UI_BF_ERR_NONE 0u
#define UI_BF_ERR_PORT_BUSY 1u
#define UI_BF_ERR_GENERAL 2u

/* Локальное уведомление (тост на UI_TOAST_TICKS) о действии/ошибке. */
typedef enum {
    UI_BF_NOTICE_NONE = 0,
    UI_BF_NOTICE_STARTED = 1,
    UI_BF_NOTICE_STOPPED = 2,
    UI_BF_NOTICE_ERR_BUSY = 3,
    UI_BF_NOTICE_ERR_START = 4,
    UI_BF_NOTICE_ERR_UNAVAILABLE = 5
} ui_bf_notice;

/* Обновляет состояние моста на экране настроек «Дрон/VTX». notice != NONE
 * показывает уведомление на UI_TOAST_TICKS; port=0 сохраняет прежний/5761. */
void ui_bf_bridge_set_state(struct ui_ctx *ctx, uint8_t available, uint8_t running,
                            uint8_t error_code, uint16_t port, uint8_t notice);

#ifdef __cplusplus
}
#endif

#endif /* UI_EXT_H */
