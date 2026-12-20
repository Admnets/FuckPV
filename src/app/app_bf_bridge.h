/* SPDX-License-Identifier: GPL-3.0-or-later */
/* app_bf_bridge.h — T-102: горячий TCP/MSP-мост Betaflight Configurator
 * (PP5, Q9) для betaflight-сборки mt_app.
 *
 * Поднимает слушающий TCP-сервер (127.0.0.1:5761 по умолчанию) и
 * пробрасывает MSP/CLI-трафик Configurator 10.x (tcp://127.0.0.1:5761)
 * в живой fc_ctx приложения через fc_msp_rx()/fc_msp_poll(). Транспорт и
 * сессионный слой — существующие fc_bridge_transport/fc_bridge_io (T-019).
 * В cleanroom/stub-сборке мост недоступен (available=0), start возвращает
 * ошибку APP_BF_BRIDGE_ERR_UNAVAILABLE.
 */
#ifndef APP_BF_BRIDGE_H
#define APP_BF_BRIDGE_H

#include <stdint.h>

#include "mt_api/fc_sitl.h"

#ifdef __cplusplus
extern "C" {
#endif

#define APP_BF_BRIDGE_DEFAULT_PORT 5761u

/* Биты событий app_bf_bridge_service() (совпадают с FC_IO_EV_*). */
#define APP_BF_BRIDGE_EV_CONNECTED 1
#define APP_BF_BRIDGE_EV_DISCONNECTED 2
#define APP_BF_BRIDGE_EV_DATA 4
#define APP_BF_BRIDGE_EV_ERROR 8

typedef enum {
    APP_BF_BRIDGE_UNAVAILABLE = 0,
    APP_BF_BRIDGE_STOPPED = 1,
    APP_BF_BRIDGE_RUNNING = 2,
    APP_BF_BRIDGE_ERROR = 3
} app_bf_bridge_state;

typedef enum {
    APP_BF_BRIDGE_ERR_NONE = 0,
    APP_BF_BRIDGE_ERR_UNAVAILABLE = 1,
    APP_BF_BRIDGE_ERR_ALREADY = 2,
    APP_BF_BRIDGE_ERR_PORT_BUSY = 3,
    APP_BF_BRIDGE_ERR_START = 4,
    APP_BF_BRIDGE_ERR_TRANSPORT = 5
} app_bf_bridge_err;

typedef struct {
    uint8_t state; /* app_bf_bridge_state */
    uint8_t available;
    uint8_t running;
    uint8_t error; /* app_bf_bridge_err */
    uint8_t client_connected;
    uint16_t configured_port;
    uint16_t bound_port;
    uint32_t starts;
    uint32_t stops;
    uint32_t errors;
    uint32_t clients;
    char detail[128];
} app_bf_bridge_info;

typedef struct app_bf_bridge app_bf_bridge;

/* Создаёт контроллер моста (TCP-сервер поднимается только в start()).
 * port=0 — эфемерный порт (для тестов), иначе 1..65535. */
app_bf_bridge *app_bf_bridge_create(uint16_t port);
void app_bf_bridge_destroy(app_bf_bridge *b);

int app_bf_bridge_available(const app_bf_bridge *b);
int app_bf_bridge_is_running(const app_bf_bridge *b);

/* Запуск моста к fc (важно: fcfg.msp.enabled должен быть 1).
 * 0 — запущен (out_port — фактический порт); -1 — недоступен/неверные
 * аргументы; -2 — уже запущен; -3 — ошибка (порт занят/сбой старта). */
int app_bf_bridge_start(app_bf_bridge *b, fc_ctx *fc, uint16_t *out_port);

/* Остановка моста (0 — остановлен; -1 — не был запущен). */
int app_bf_bridge_stop(app_bf_bridge *b, fc_ctx *fc);

/* Неблокирующее обслуживание транспорта (вызывать каждый кадр).
 * Возвращает битовую маску FC_IO_EV_* (0 — нет событий/не запущен). */
int app_bf_bridge_service(app_bf_bridge *b, fc_ctx *fc);

/* Сброс состояния VCP/очередей после fc_reset (reboot по CLI save/MSP). */
void app_bf_bridge_on_fc_reset(app_bf_bridge *b, fc_ctx *fc);

void app_bf_bridge_get_info(const app_bf_bridge *b, app_bf_bridge_info *out);
const char *app_bf_bridge_state_name(app_bf_bridge_state s);
const char *app_bf_bridge_error_name(app_bf_bridge_err e);

#ifdef __cplusplus
}
#endif

#endif /* APP_BF_BRIDGE_H */
