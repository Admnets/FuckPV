/* SPDX-License-Identifier: GPL-3.0-or-later */
/* app_bf_bridge.c — T-102: горячий TCP/MSP-мост Betaflight Configurator
 * (см. app_bf_bridge.h). Реализация только для MT_FC_BACKEND_BETAFLIGHT;
 * в cleanroom/stub — недоступная заглушка без сетевых зависимостей. */
#include "app_bf_bridge.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef MT_FC_BACKEND_BETAFLIGHT

#include "fc_bridge_io.h"
#include "fc_bridge_transport.h"

#define APP_BF_BRIDGE_HOST "127.0.0.1"

struct app_bf_bridge {
    uint16_t configured_port;
    uint16_t bound_port;
    fc_transport *transport;
    fc_bridge_io *io;
    fc_ctx *fc;
    app_bf_bridge_state state;
    app_bf_bridge_err error;
    uint8_t client_connected;
    uint32_t starts;
    uint32_t stops;
    uint32_t errors;
    uint32_t clients;
    char detail[128];
};

static void bridge_set_detail(app_bf_bridge *b, const char *msg) {
    if (!b)
        return;
    snprintf(b->detail, sizeof(b->detail), "%s", msg ? msg : "");
}

static size_t bridge_recv_cb(void *user, const uint8_t *data, size_t len) {
    app_bf_bridge *b = (app_bf_bridge *)user;
    if (!b || !b->fc)
        return 0u;
    return fc_msp_rx(b->fc, data, len);
}

static size_t bridge_poll_cb(void *user, uint8_t *out, size_t cap) {
    app_bf_bridge *b = (app_bf_bridge *)user;
    if (!b || !b->fc)
        return 0u;
    return fc_msp_poll(b->fc, out, cap);
}

static void bridge_connect_cb(void *user) {
    app_bf_bridge *b = (app_bf_bridge *)user;
    /* Как fc_msp_bridge_on_connect: сброс состояния VCP/CLI при подключении. */
    if (b && b->fc)
        fc_msp_disconnect(b->fc);
}

static void bridge_disconnect_cb(void *user) {
    app_bf_bridge *b = (app_bf_bridge *)user;
    if (b && b->fc)
        fc_msp_disconnect(b->fc);
}

static void bridge_close(app_bf_bridge *b) {
    if (!b)
        return;
    if (b->io) {
        fc_bridge_io_destroy(b->io);
        b->io = NULL;
    }
    if (b->transport) {
        fc_transport_destroy(b->transport);
        b->transport = NULL;
    }
    b->client_connected = 0u;
}

app_bf_bridge *app_bf_bridge_create(uint16_t port) {
    app_bf_bridge *b = (app_bf_bridge *)malloc(sizeof(*b));
    if (!b)
        return NULL;
    memset(b, 0, sizeof(*b));
    b->configured_port = port;
    b->state = APP_BF_BRIDGE_STOPPED;
    b->error = APP_BF_BRIDGE_ERR_NONE;
    return b;
}

void app_bf_bridge_destroy(app_bf_bridge *b) {
    if (!b)
        return;
    if (b->io || b->transport) {
        if (b->fc)
            fc_msp_disconnect(b->fc);
        bridge_close(b);
    }
    free(b);
}

int app_bf_bridge_available(const app_bf_bridge *b) {
    (void)b;
    return 1;
}

int app_bf_bridge_is_running(const app_bf_bridge *b) {
    return (b && b->io && b->state == APP_BF_BRIDGE_RUNNING) ? 1 : 0;
}

int app_bf_bridge_start(app_bf_bridge *b, fc_ctx *fc, uint16_t *out_port) {
    char err[128];
    uint16_t bound = 0u;
    if (out_port)
        *out_port = 0u;
    if (!b)
        return -1;
    if (b->io || b->state == APP_BF_BRIDGE_RUNNING) {
        /* Уже запущен: состояние не меняем (мост продолжает работать). */
        return -2;
    }
    if (!fc) {
        b->state = APP_BF_BRIDGE_ERROR;
        b->error = APP_BF_BRIDGE_ERR_START;
        b->errors++;
        bridge_set_detail(b, "fc context is NULL");
        return -3;
    }
    err[0] = '\0';
    fc_transport *t =
        fc_transport_tcp_server(APP_BF_BRIDGE_HOST, b->configured_port, &bound, err, sizeof(err));
    if (!t) {
        b->state = APP_BF_BRIDGE_ERROR;
        b->error =
            (strstr(err, "bind") != NULL) ? APP_BF_BRIDGE_ERR_PORT_BUSY : APP_BF_BRIDGE_ERR_START;
        b->errors++;
        b->bound_port = 0u;
        bridge_set_detail(b, err[0] ? err : "transport error");
        return -3;
    }
    b->fc = fc;
    fc_bridge_io *io = fc_bridge_io_create_cb(t, b, bridge_recv_cb, bridge_poll_cb,
                                              bridge_connect_cb, bridge_disconnect_cb);
    if (!io) {
        fc_transport_destroy(t);
        b->state = APP_BF_BRIDGE_ERROR;
        b->error = APP_BF_BRIDGE_ERR_START;
        b->errors++;
        bridge_set_detail(b, "out of memory");
        return -3;
    }
    b->transport = t;
    b->io = io;
    b->bound_port = bound ? bound : b->configured_port;
    b->state = APP_BF_BRIDGE_RUNNING;
    b->error = APP_BF_BRIDGE_ERR_NONE;
    b->client_connected = 0u;
    b->starts++;
    bridge_set_detail(b, "");
    if (out_port)
        *out_port = b->bound_port;
    return 0;
}

int app_bf_bridge_stop(app_bf_bridge *b, fc_ctx *fc) {
    if (!b || (!b->io && !b->transport))
        return -1;
    if (fc)
        fc_msp_disconnect(fc);
    else if (b->fc)
        fc_msp_disconnect(b->fc);
    bridge_close(b);
    b->bound_port = 0u;
    b->state = APP_BF_BRIDGE_STOPPED;
    b->error = APP_BF_BRIDGE_ERR_NONE;
    b->stops++;
    bridge_set_detail(b, "");
    return 0;
}

int app_bf_bridge_service(app_bf_bridge *b, fc_ctx *fc) {
    int ev;
    if (!b || !b->io)
        return 0;
    if (fc)
        b->fc = fc;
    ev = fc_bridge_io_service(b->io, 0);
    if (ev & FC_IO_EV_CONNECTED) {
        b->clients++;
        b->client_connected = 1u;
    }
    if (ev & FC_IO_EV_DISCONNECTED) {
        b->client_connected = 0u;
    }
    if (ev & FC_IO_EV_ERROR) {
        /* Сбой транспорта: закрываем мост и оставляем состояние ошибки,
         * чтобы UI показал уведомление, а пилот мог переподключиться. */
        if (b->fc)
            fc_msp_disconnect(b->fc);
        bridge_close(b);
        b->bound_port = 0u;
        b->state = APP_BF_BRIDGE_ERROR;
        b->error = APP_BF_BRIDGE_ERR_TRANSPORT;
        b->errors++;
        bridge_set_detail(b, "transport error");
    }
    return ev;
}

void app_bf_bridge_on_fc_reset(app_bf_bridge *b, fc_ctx *fc) {
    if (!b)
        return;
    if (b->io)
        fc_bridge_io_drop_pending(b->io);
    if (fc)
        fc_msp_disconnect(fc);
    else if (b->fc)
        fc_msp_disconnect(b->fc);
}

void app_bf_bridge_get_info(const app_bf_bridge *b, app_bf_bridge_info *out) {
    if (!out)
        return;
    memset(out, 0, sizeof(*out));
    if (!b)
        return;
    out->state = (uint8_t)b->state;
    out->available = 1u;
    out->running = app_bf_bridge_is_running(b) ? 1u : 0u;
    out->error = (uint8_t)b->error;
    out->client_connected = b->client_connected;
    out->configured_port = b->configured_port;
    out->bound_port = b->bound_port;
    out->starts = b->starts;
    out->stops = b->stops;
    out->errors = b->errors;
    out->clients = b->clients;
    snprintf(out->detail, sizeof(out->detail), "%s", b->detail);
}

#else /* !MT_FC_BACKEND_BETAFLIGHT: cleanroom/stub — мост недоступен */

struct app_bf_bridge {
    uint16_t configured_port;
    app_bf_bridge_state state;
    app_bf_bridge_err error;
    uint32_t errors;
    char detail[128];
};

app_bf_bridge *app_bf_bridge_create(uint16_t port) {
    app_bf_bridge *b = (app_bf_bridge *)malloc(sizeof(*b));
    if (!b)
        return NULL;
    memset(b, 0, sizeof(*b));
    b->configured_port = port;
    b->state = APP_BF_BRIDGE_UNAVAILABLE;
    return b;
}

void app_bf_bridge_destroy(app_bf_bridge *b) {
    if (!b)
        return;
    free(b);
}

int app_bf_bridge_available(const app_bf_bridge *b) {
    (void)b;
    return 0;
}

int app_bf_bridge_is_running(const app_bf_bridge *b) {
    (void)b;
    return 0;
}

int app_bf_bridge_start(app_bf_bridge *b, fc_ctx *fc, uint16_t *out_port) {
    (void)fc;
    if (out_port)
        *out_port = 0u;
    if (!b)
        return -1;
    b->state = APP_BF_BRIDGE_UNAVAILABLE;
    b->error = APP_BF_BRIDGE_ERR_UNAVAILABLE;
    b->errors++;
    snprintf(b->detail, sizeof(b->detail), "Betaflight backend is required (cleanroom)");
    return -1;
}

int app_bf_bridge_stop(app_bf_bridge *b, fc_ctx *fc) {
    (void)b;
    (void)fc;
    return -1;
}

int app_bf_bridge_service(app_bf_bridge *b, fc_ctx *fc) {
    (void)b;
    (void)fc;
    return 0;
}

void app_bf_bridge_on_fc_reset(app_bf_bridge *b, fc_ctx *fc) {
    (void)b;
    (void)fc;
}

void app_bf_bridge_get_info(const app_bf_bridge *b, app_bf_bridge_info *out) {
    if (!out)
        return;
    memset(out, 0, sizeof(*out));
    if (!b)
        return;
    out->state = (uint8_t)APP_BF_BRIDGE_UNAVAILABLE;
    out->available = 0u;
    out->error = (uint8_t)b->error;
    out->configured_port = b->configured_port;
    out->errors = b->errors;
    snprintf(out->detail, sizeof(out->detail), "%s", b->detail);
}

#endif

const char *app_bf_bridge_state_name(app_bf_bridge_state s) {
    switch (s) {
    case APP_BF_BRIDGE_UNAVAILABLE:
        return "unavailable";
    case APP_BF_BRIDGE_STOPPED:
        return "stopped";
    case APP_BF_BRIDGE_RUNNING:
        return "running";
    case APP_BF_BRIDGE_ERROR:
        return "error";
    default:
        return "unknown";
    }
}

const char *app_bf_bridge_error_name(app_bf_bridge_err e) {
    switch (e) {
    case APP_BF_BRIDGE_ERR_NONE:
        return "none";
    case APP_BF_BRIDGE_ERR_UNAVAILABLE:
        return "unavailable";
    case APP_BF_BRIDGE_ERR_ALREADY:
        return "already_running";
    case APP_BF_BRIDGE_ERR_PORT_BUSY:
        return "port_busy";
    case APP_BF_BRIDGE_ERR_START:
        return "start_failed";
    case APP_BF_BRIDGE_ERR_TRANSPORT:
        return "transport_error";
    default:
        return "unknown";
    }
}
