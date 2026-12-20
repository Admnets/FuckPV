/* ui_bf_bridge.c — T-102: приватное состояние горячего подключения
 * Betaflight Configurator для экрана настроек «Дрон/VTX». */
#include "ui_internal.h"
#include "ui_ext.h"

void ui_bf_bridge_set_state(struct ui_ctx *ctx, uint8_t available, uint8_t running,
                            uint8_t error_code, uint16_t port, uint8_t notice) {
    if (!ctx)
        return;
    ctx->bf_bridge_available = available ? 1u : 0u;
    ctx->bf_bridge_running = running ? 1u : 0u;
    ctx->bf_bridge_error = error_code;
    /* Порт по умолчанию 5761 (APP_BF_BRIDGE_DEFAULT_PORT); 0 сохраняет прежний. */
    if (port != 0u)
        ctx->bf_bridge_port = port;
    else if (ctx->bf_bridge_port == 0u)
        ctx->bf_bridge_port = 5761u;
    if (notice != (uint8_t)UI_BF_NOTICE_NONE) {
        ctx->bf_bridge_notice = notice;
        ctx->bf_bridge_notice_until = ctx->now_tick + (mt_tick_t)UI_TOAST_TICKS;
    }
    ctx->bf_bridge_state_rev++;
}
