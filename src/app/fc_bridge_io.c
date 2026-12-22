/* SPDX-License-Identifier: GPL-3.0-or-later */
/* fc_bridge_io.c — T-019: сессионный слой MSP-моста (см. fc_bridge_io.h). */
#include "fc_bridge_io.h"

#include <stdlib.h>
#include <string.h>

#define FC_IO_IN_CAP 16384u
#define FC_IO_OUT_CAP 65536u
#define FC_IO_CHUNK 2048u
#define FC_IO_TX_CHUNK 4096u

struct fc_bridge_io {
    fc_transport *transport;
    fc_msp_bridge *bridge;
    void *user;
    fc_io_receive_fn recv;
    fc_io_poll_fn poll;
    fc_io_event_fn on_connect;
    fc_io_event_fn on_disconnect;
    uint8_t in_buf[FC_IO_IN_CAP];
    size_t in_len;
    uint8_t out_buf[FC_IO_OUT_CAP];
    size_t out_len;
};

#ifndef FC_BRIDGE_IO_NO_LEGACY
static size_t io_bridge_receive(void *user, const uint8_t *data, size_t len) {
    return fc_msp_bridge_receive((fc_msp_bridge *)user, data, len);
}

static size_t io_bridge_poll(void *user, uint8_t *out, size_t cap) {
    return fc_msp_bridge_poll((fc_msp_bridge *)user, out, cap);
}

static void io_bridge_on_connect(void *user) {
    fc_msp_bridge_on_connect((fc_msp_bridge *)user);
}

static void io_bridge_on_disconnect(void *user) {
    fc_msp_bridge_on_disconnect((fc_msp_bridge *)user);
}
#endif

static void io_on_disconnect(fc_bridge_io *io) {
    if (io->on_disconnect)
        io->on_disconnect(io->user);
}

static void io_on_connect(fc_bridge_io *io) {
    if (io->on_connect)
        io->on_connect(io->user);
}

static size_t io_receive(fc_bridge_io *io, const uint8_t *data, size_t len) {
    if (!io->recv)
        return 0u;
    return io->recv(io->user, data, len);
}

static size_t io_poll(fc_bridge_io *io, uint8_t *out, size_t cap) {
    if (!io->poll)
        return 0u;
    return io->poll(io->user, out, cap);
}

static void io_disconnect(fc_bridge_io *io, int *events) {
    io_on_disconnect(io);
    io->in_len = 0u;
    io->out_len = 0u;
    *events |= FC_IO_EV_DISCONNECTED;
}

static void io_flush_input(fc_bridge_io *io, int *events) {
    while (io->in_len > 0u) {
        const size_t acc = io_receive(io, io->in_buf, io->in_len);
        if (acc == 0u)
            break;
        if (acc < io->in_len) {
            memmove(io->in_buf, io->in_buf + acc, io->in_len - acc);
        }
        io->in_len -= acc;
        *events |= FC_IO_EV_DATA;
    }
}

fc_bridge_io *fc_bridge_io_create_cb(fc_transport *t, void *user, fc_io_receive_fn recv,
                                     fc_io_poll_fn poll, fc_io_event_fn on_connect,
                                     fc_io_event_fn on_disconnect) {
    if (!t || !recv || !poll)
        return NULL;
    fc_bridge_io *io = (fc_bridge_io *)malloc(sizeof(*io));
    if (!io)
        return NULL;
    memset(io, 0, sizeof(*io));
    io->transport = t;
    io->user = user;
    io->recv = recv;
    io->poll = poll;
    io->on_connect = on_connect;
    io->on_disconnect = on_disconnect;
    if (fc_transport_connected(t)) {
        io_on_connect(io);
    }
    return io;
}

#ifndef FC_BRIDGE_IO_NO_LEGACY
fc_bridge_io *fc_bridge_io_create(fc_transport *t, fc_msp_bridge *b) {
    if (!t || !b)
        return NULL;
    fc_bridge_io *io = fc_bridge_io_create_cb(t, b, io_bridge_receive, io_bridge_poll,
                                              io_bridge_on_connect, io_bridge_on_disconnect);
    if (io)
        io->bridge = b;
    return io;
}
#endif

void fc_bridge_io_destroy(fc_bridge_io *io) {
    if (!io)
        return;
    free(io);
}

void fc_bridge_io_drop_pending(fc_bridge_io *io) {
    if (!io)
        return;
    io->in_len = 0u;
    io->out_len = 0u;
}

void fc_bridge_io_drop_input(fc_bridge_io *io) {
    if (!io)
        return;
    /* T-147: при reboot FC сбрасываем только входной буфер; недосланный
     * ответ («saving/Rebooting») остаётся в out_buf и уйдёт клиенту. */
    io->in_len = 0u;
}

int fc_bridge_io_service(fc_bridge_io *io, int timeout_ms) {
    if (!io || !io->transport || !io->recv || !io->poll)
        return FC_IO_EV_ERROR;
    int events = 0;
    const int w = fc_transport_wait(io->transport, timeout_ms);
    if (w == FC_TRANSPORT_ERROR)
        return FC_IO_EV_ERROR;
    if (w == FC_TRANSPORT_ACCEPTED) {
        io_on_connect(io);
        io->in_len = 0u;
        io->out_len = 0u;
        events |= FC_IO_EV_CONNECTED;
    }

    if (io->in_len > 0u)
        io_flush_input(io, &events);

    if (fc_transport_connected(io->transport)) {
        /* Чтение от клиента. */
        for (int iter = 0; iter < 8; iter++) {
            const size_t room = FC_IO_IN_CAP - io->in_len;
            if (room == 0u)
                break;
            size_t want = room;
            if (want > FC_IO_CHUNK)
                want = FC_IO_CHUNK;
            size_t got = 0u;
            const int r = fc_transport_read(io->transport, io->in_buf + io->in_len, want, &got);
            if (r < 0) {
                io_disconnect(io, &events);
                break;
            }
            if (r == 0)
                break;
            io->in_len += got;
            io_flush_input(io, &events);
            if (got < want)
                break;
        }
    }

    if (fc_transport_connected(io->transport)) {
        /* Ответы FC -> клиенту. */
        for (;;) {
            const size_t room = FC_IO_OUT_CAP - io->out_len;
            if (room == 0u)
                break;
            size_t want = room;
            if (want > FC_IO_TX_CHUNK)
                want = FC_IO_TX_CHUNK;
            const size_t got = io_poll(io, io->out_buf + io->out_len, want);
            if (got == 0u)
                break;
            io->out_len += got;
            events |= FC_IO_EV_DATA;
        }
        while (io->out_len > 0u) {
            size_t sent = 0u;
            const int r = fc_transport_write(io->transport, io->out_buf, io->out_len, &sent);
            if (r < 0) {
                io_disconnect(io, &events);
                break;
            }
            if (r == 0 || sent == 0u)
                break;
            if (sent < io->out_len) {
                memmove(io->out_buf, io->out_buf + sent, io->out_len - sent);
            }
            io->out_len -= sent;
        }
    }
    return events;
}
