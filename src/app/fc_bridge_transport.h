/* SPDX-License-Identifier: GPL-3.0-or-later */
/* fc_bridge_transport.h — T-019: транспорт MSP-моста (TCP-сервер и serial).
 *
 * TCP: POSIX sockets (Linux x86_64) и Winsock2 (Windows x86_64, ws2_32).
 * Serial: POSIX termios / Win32 COM-порт (например, пара com0com на Windows
 * или PTY от socat на Linux).
 */
#ifndef FC_BRIDGE_TRANSPORT_H
#define FC_BRIDGE_TRANSPORT_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct fc_transport fc_transport;

#define FC_TRANSPORT_TIMEOUT  0
#define FC_TRANSPORT_EVENT    1
#define FC_TRANSPORT_ACCEPTED 2
#define FC_TRANSPORT_ERROR    (-1)

/* Слушающий TCP-сервер на host:port (port=0 — эфемерный порт).
 * Реальный порт возвращается в bound_port. Возвращает NULL при ошибке. */
fc_transport* fc_transport_tcp_server(const char* host, uint16_t port,
                                      uint16_t* bound_port,
                                      char* err, size_t err_cap);

/* Открытый serial/COM-порт (raw 8N1). */
fc_transport* fc_transport_serial(const char* device, uint32_t baud,
                                  char* err, size_t err_cap);

void fc_transport_destroy(fc_transport* t);

int fc_transport_connected(const fc_transport* t);

/* Ожидание события до timeout_ms:
 *  FC_TRANSPORT_EVENT    — данные/состояние готовы;
 *  FC_TRANSPORT_ACCEPTED — принят новый TCP-клиент (подключение);
 *  FC_TRANSPORT_TIMEOUT  — таймаут;
 *  FC_TRANSPORT_ERROR    — ошибка транспорта. */
int fc_transport_wait(fc_transport* t, int timeout_ms);

/* Неблокирующее чтение: 1 — got>0; 0 — нет данных; -1 — разрыв/ошибка
 * (для TCP клиент закрыт, listen-сокет продолжает работать). */
int fc_transport_read(fc_transport* t, uint8_t* buf, size_t cap, size_t* got);

/* Неблокирующая запись: 1 — sent>0; 0 — буфер занят/нет клиента;
 * -1 — разрыв/ошибка (для TCP клиент закрыт). */
int fc_transport_write(fc_transport* t, const uint8_t* buf, size_t len, size_t* sent);

#ifdef __cplusplus
}
#endif

#endif /* FC_BRIDGE_TRANSPORT_H */
