/* SPDX-License-Identifier: GPL-3.0-or-later */
/* fc_bridge_io.h — T-019: сессионный слой между транспортом и MSP-ядром.
 *
 * Читает байты клиента, подаёт в fc_msp_bridge_receive(), забирает ответы
 * fc_msp_bridge_poll() и отправляет клиенту; обрабатывает подключение,
 * отключение и повторное подключение, сохраняя недосланные байты.
 *
 * T-102: добавлен конструктор на колбэках — тот же сессионный слой
 * используется для горячего TCP/MSP-моста mt_app к его живому fc_ctx
 * (fc_msp_rx/fc_msp_poll) без собственного fc_msp_bridge.
 */
#ifndef FC_BRIDGE_IO_H
#define FC_BRIDGE_IO_H

#include <stddef.h>
#include <stdint.h>

#include "fc_bridge_transport.h"
#include "fc_msp_bridge.h"

#ifdef __cplusplus
extern "C" {
#endif

#define FC_IO_EV_CONNECTED 1
#define FC_IO_EV_DISCONNECTED 2
#define FC_IO_EV_DATA 4
#define FC_IO_EV_ERROR 8

typedef struct fc_bridge_io fc_bridge_io;

typedef size_t (*fc_io_receive_fn)(void *user, const uint8_t *data, size_t len);
typedef size_t (*fc_io_poll_fn)(void *user, uint8_t *out, size_t cap);
typedef void (*fc_io_event_fn)(void *user);

fc_bridge_io *fc_bridge_io_create(fc_transport *t, fc_msp_bridge *b);

/* T-102: сессионный слой с колбэками (recv/poll/on_connect/on_disconnect;
 * on_connect/on_disconnect могут быть NULL). Возвращает NULL при ошибке. */
fc_bridge_io *fc_bridge_io_create_cb(fc_transport *t, void *user, fc_io_receive_fn recv,
                                     fc_io_poll_fn poll, fc_io_event_fn on_connect,
                                     fc_io_event_fn on_disconnect);
void fc_bridge_io_destroy(fc_bridge_io *io);

/* Обслуживает транспорт (ожидание не дольше timeout_ms, приём/передача).
 * Возвращает битовую маску FC_IO_EV_*. */
int fc_bridge_io_service(fc_bridge_io *io, int timeout_ms);

/* Сбрасывает недосланные очереди (например, после эмуляции reboot FC). */
void fc_bridge_io_drop_pending(fc_bridge_io *io);

/* T-147: сбрасывает только принятые, но ещё не отданные в FC байты;
 * исходящий буфер (хвост ответа перед reboot) сохраняется. */
void fc_bridge_io_drop_input(fc_bridge_io *io);

#ifdef __cplusplus
}
#endif

#endif /* FC_BRIDGE_IO_H */
