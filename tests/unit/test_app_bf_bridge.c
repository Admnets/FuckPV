/* SPDX-License-Identifier: GPL-3.0-or-later */
/* test_app_bf_bridge.c — T-102: unit/e2e-тест горячего TCP/MSP-моста
 * Betaflight Configurator к живому fc_ctx приложения.
 *
 * cleanroom/stub-сборка: мост недоступен (available=0, start -> ошибка).
 * betaflight-сборка: реальный loopback TCP + MSP API/VARIANT, частичные
 * кадры, disconnect/reconnect, сброс VCP (on_fc_reset), stop/start,
 * «порт занят» и повторный запуск после освобождения порта, destroy при
 * активном мосте.
 */
#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif

#include "app_bf_bridge.h"

#ifdef MT_FC_BACKEND_BETAFLIGHT
#include "mt_api/fc_sitl.h"
#include "mt_api/core_physics.h"
#include "fc_sitl_ext.h"
#include "mt_default_desc.h"
#include "mt_sim_fc.h"

#include <string.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
typedef SOCKET test_sock_t;
typedef int test_socklen_t;
#define TEST_SOCK_INVALID INVALID_SOCKET
static void test_sock_close(test_sock_t s) {
    closesocket(s);
}
static int test_sock_wouldblock(void) {
    const int e = WSAGetLastError();
    return (e == WSAEWOULDBLOCK || e == WSAEINTR) ? 1 : 0;
}
static int test_sock_init(void) {
    WSADATA wsa;
    return WSAStartup(MAKEWORD(2, 2), &wsa) == 0 ? 0 : -1;
}
#else
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <unistd.h>
typedef int test_sock_t;
typedef socklen_t test_socklen_t;
#define TEST_SOCK_INVALID (-1)
static void test_sock_close(test_sock_t s) {
    close(s);
}
static int test_sock_wouldblock(void) {
    return (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) ? 1 : 0;
}
static int test_sock_init(void) {
    return 0;
}
#endif
#else
#include <string.h>
#endif

#include <stdio.h>

static int fails = 0;
static int checks = 0;

#define CHECK(cond, msg)                                                                           \
    do {                                                                                           \
        checks++;                                                                                  \
        if (!(cond)) {                                                                             \
            printf("FAIL: %s (%s:%d)\n", msg, __FILE__, __LINE__);                                 \
            fails++;                                                                               \
        }                                                                                          \
    } while (0)

#ifdef MT_FC_BACKEND_BETAFLIGHT

typedef struct {
    cp_desc desc;
    cp_world *world;
    fc_ctx *fc;
    fc_config fcfg;
    fc_rc_input rc;
    fc_sensors fs;
    fc_outputs fout;
    uint8_t have_out;
    uint64_t tick;
} test_env;

static int env_init(test_env *e) {
    memset(e, 0, sizeof(*e));
    mt_default_desc(&e->desc);
    e->world = cp_create(&e->desc, NULL);
    if (!e->world)
        return -1;
    cp_reset(e->world, &e->desc, e->desc.master_seed);
    mt_sim_fc_default_config(&e->desc, e->desc.master_seed, &e->fcfg);
    e->fcfg.msp.enabled = 1u;
    e->fcfg.msp.tx_ring = 32768u;
    e->fc = fc_create(&e->fcfg, NULL);
    if (!e->fc) {
        cp_destroy(e->world);
        e->world = NULL;
        return -1;
    }
    for (int i = 0; i < 16; i++)
        e->rc.rc_us[i] = 1500u;
    e->rc.rc_us[2] = 1000u;
    e->rc.rc_us[4] = 1000u;
    e->rc.channel_count = 16u;
    fc_set_rc(e->fc, &e->rc);
    return 0;
}

static void env_free(test_env *e) {
    if (e->fc)
        fc_destroy(e->fc);
    if (e->world)
        cp_destroy(e->world);
    e->fc = NULL;
    e->world = NULL;
}

static void env_step(test_env *e, uint32_t ticks, app_bf_bridge *b, int *events) {
    for (uint32_t i = 0; i < ticks; i++) {
        fc_set_rc(e->fc, &e->rc);
        cp_esc_input in;
        memset(&in, 0, sizeof(in));
        if (e->have_out) {
            for (int k = 0; k < 4; k++)
                in.dshot[k] = e->fout.dshot[k];
            in.dshot_valid = 0x0Fu;
        }
        cp_state st;
        cp_step(e->world, &in, &st);
        mt_sim_fc_fill_sensors(&st, e->tick, &e->fs);
        fc_step(e->fc, &e->fs, &e->fout);
        e->have_out = 1u;
        e->tick++;
        if (b && events && (e->tick % 16u) == 0u)
            *events |= app_bf_bridge_service(b, e->fc);
    }
}

static test_sock_t client_open(uint16_t port) {
    test_sock_t s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == TEST_SOCK_INVALID)
        return s;
    struct sockaddr_in a;
    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_port = htons(port);
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (connect(s, (struct sockaddr *)&a, (test_socklen_t)sizeof(a)) != 0) {
        test_sock_close(s);
        return TEST_SOCK_INVALID;
    }
    {
        const int one = 1;
#ifdef _WIN32
        (void)setsockopt(s, IPPROTO_TCP, TCP_NODELAY,
                         (const char *)&one, (test_socklen_t)sizeof(one));
#else
        (void)setsockopt(s, IPPROTO_TCP, TCP_NODELAY,
                         (const void *)&one, (test_socklen_t)sizeof(one));
#endif
    }
#ifdef _WIN32
    u_long mode = 1;
    (void)ioctlsocket(s, FIONBIO, &mode);
#else
    const int fl = fcntl(s, F_GETFL, 0);
    if (fl >= 0)
        (void)fcntl(s, F_SETFL, fl | O_NONBLOCK);
#endif
    return s;
}

static size_t msp_v1_request(uint8_t cmd, uint8_t *out) {
    out[0] = '$';
    out[1] = 'M';
    out[2] = '<';
    out[3] = 0u;
    out[4] = cmd;
    out[5] = (uint8_t)(0u ^ cmd);
    return 6u;
}

/* Ищет MSP v1 ответ ($M>) в буфере; возвращает 1 при валидном кадре. */
static int msp_find_reply(const uint8_t *buf, size_t len, uint8_t *cmd, uint8_t *payload,
                          size_t *plen) {
    for (size_t i = 0; i + 6u <= len; i++) {
        if (buf[i] == '$' && buf[i + 1] == 'M' && buf[i + 2] == '>') {
            const size_t n = buf[i + 3];
            if (i + 6u + n > len)
                return 0;
            uint8_t crc = 0u;
            for (size_t k = i + 3; k < i + 5u + n; k++)
                crc ^= buf[k];
            if (crc != buf[i + 5u + n])
                continue;
            if (cmd)
                *cmd = buf[i + 4];
            if (plen)
                *plen = n;
            if (payload)
                memcpy(payload, buf + i + 5u, n);
            return 1;
        }
    }
    return 0;
}

static int send_all(test_env *e, app_bf_bridge *b, int *events, test_sock_t s, const uint8_t *data,
                    size_t len) {
    size_t off = 0u;
    for (int guard = 0; guard < 20000 && off < len; guard++) {
        const int n = send(s, (const char *)(data + off), (int)(len - off), 0);
        if (n > 0) {
            off += (size_t)n;
            continue;
        }
        if (n < 0 && test_sock_wouldblock()) {
            env_step(e, 16u, b, events);
            continue;
        }
        return -1;
    }
    return off == len ? 0 : -1;
}

static int read_reply(test_env *e, app_bf_bridge *b, int *events, test_sock_t s, uint8_t want_cmd,
                      uint8_t *payload, size_t *plen) {
    uint8_t buf[2048];
    size_t kept = 0u;
    *plen = 0u;
    for (int round = 0; round < 400; round++) {
        env_step(e, 16u, b, events);
        for (;;) {
            if (kept >= sizeof(buf))
                break;
            const int n = recv(s, (char *)(buf + kept), (int)(sizeof(buf) - kept), 0);
            if (n > 0) {
                kept += (size_t)n;
                continue;
            }
            if (n < 0 && test_sock_wouldblock())
                break;
            break;
        }
        uint8_t got_cmd = 0u;
        if (msp_find_reply(buf, kept, &got_cmd, payload, plen) && got_cmd == want_cmd)
            return 1;
    }
    return 0;
}

static int pump_for_event(test_env *e, app_bf_bridge *b, int *events, int wanted) {
    for (int i = 0; i < 600; i++) {
        env_step(e, 16u, b, events);
        if (*events & wanted)
            return 1;
    }
    return 0;
}

static void test_betaflight_bridge(void) {
    printf("-- app_bf_bridge: loopback TCP/MSP, reconnect/reset, stop/start, busy port --\n");
    CHECK(test_sock_init() == 0, "sockets init");
    test_env env;
    CHECK(env_init(&env) == 0, "fc env init");
    if (!env.fc || !env.world)
        return;

    app_bf_bridge *b = app_bf_bridge_create(0u);
    CHECK(b != NULL, "bridge create");
    if (!b) {
        env_free(&env);
        return;
    }
    app_bf_bridge_info info;
    app_bf_bridge_get_info(b, &info);
    CHECK(info.available == 1 && info.running == 0 && info.state == APP_BF_BRIDGE_STOPPED,
          "bridge created stopped/available");
    CHECK(!app_bf_bridge_is_running(b), "not running before start");

    uint16_t port = 0u;
    CHECK(app_bf_bridge_start(b, env.fc, &port) == 0, "start ok");
    CHECK(port != 0u, "ephemeral port bound");
    CHECK(app_bf_bridge_is_running(b), "running after start");
    app_bf_bridge_get_info(b, &info);
    CHECK(info.state == APP_BF_BRIDGE_RUNNING && info.bound_port == port && info.starts == 1,
          "info running/port/starts");
    {
        uint16_t port_again = 123u;
        CHECK(app_bf_bridge_start(b, env.fc, &port_again) == -2, "second start -> already running");
        CHECK(port_again == 0u, "already-running start zeroes out_port");
    }
    CHECK(app_bf_bridge_is_running(b), "still running after already");
    env_step(&env, 400u, b, NULL);

    int events = 0;
    test_sock_t c = client_open(port);
    CHECK(c != TEST_SOCK_INVALID, "client connects");
    CHECK(pump_for_event(&env, b, &events, APP_BF_BRIDGE_EV_CONNECTED), "server accepts client");
    app_bf_bridge_get_info(b, &info);
    CHECK(info.clients == 1u && info.client_connected == 1u, "client counted/connected");

    /* T-147: ответ моста через фоновый fc_msp_service без тика симмуляции. */
    {
        uint8_t breq[8];
        uint8_t bpayload[256];
        size_t bplen = 0u;
        const size_t brlen = msp_v1_request(1u, breq);
        int bg_ok = 0;
        uint8_t bg_buf[1024];
        size_t bg_kept = 0u;
        CHECK(send_all(&env, b, &events, c, breq, brlen) == 0, "bg: send API");
        for (int round = 0; round < 200 && !bg_ok; round++) {
            (void)fc_msp_service(env.fc);
            (void)app_bf_bridge_service(b, env.fc);
            while (bg_kept < sizeof(bg_buf)) {
                const int n =
                    recv(c, (char*)(bg_buf + bg_kept), (int)(sizeof(bg_buf) - bg_kept), 0);
                if (n > 0) {
                    bg_kept += (size_t)n;
                    continue;
                }
                break;
            }
            uint8_t got_cmd = 0u;
            if (msp_find_reply(bg_buf, bg_kept, &got_cmd, bpayload, &bplen) && got_cmd == 1u)
                bg_ok = (bplen == 3u && bpayload[1] == FC_SITL_API_MAJOR);
        }
        CHECK(bg_ok, "bg: reply via fc_msp_service without env_step");
    }

    uint8_t req[8];
    uint8_t payload[256];
    size_t plen = 0u;
    size_t rlen = msp_v1_request(1u, req);
    CHECK(send_all(&env, b, &events, c, req, rlen) == 0, "send MSP_API_VERSION");
    CHECK(read_reply(&env, b, &events, c, 1u, payload, &plen), "MSP_API_VERSION reply");
    CHECK(plen == 3u && payload[0] == 0u && payload[1] == FC_SITL_API_MAJOR &&
              payload[2] == FC_SITL_API_MINOR,
          "API 1.46 payload");
    rlen = msp_v1_request(2u, req);
    CHECK(send_all(&env, b, &events, c, req, rlen) == 0, "send MSP_FC_VARIANT");
    CHECK(read_reply(&env, b, &events, c, 2u, payload, &plen), "MSP_FC_VARIANT reply");
    CHECK(plen == 4u && memcmp(payload, "BTFL", 4) == 0, "variant BTFL");

    /* Частичный кадр: первые 3 байта, пауза, остаток. */
    rlen = msp_v1_request(1u, req);
    CHECK(send_all(&env, b, &events, c, req, 3u) == 0, "send partial MSP header");
    env_step(&env, 64u, b, &events);
    CHECK(send_all(&env, b, &events, c, req + 3u, rlen - 3u) == 0, "send MSP tail");
    CHECK(read_reply(&env, b, &events, c, 1u, payload, &plen), "reply after partial frame");
    CHECK(plen == 3u && payload[1] == FC_SITL_API_MAJOR, "partial frame API ok");

    /* disconnect / reconnect */
    test_sock_close(c);
    events = 0;
    CHECK(pump_for_event(&env, b, &events, APP_BF_BRIDGE_EV_DISCONNECTED), "disconnect detected");
    app_bf_bridge_get_info(b, &info);
    CHECK(info.client_connected == 0u, "client_connected cleared");
    c = client_open(port);
    CHECK(c != TEST_SOCK_INVALID, "client reconnects");
    events = 0;
    CHECK(pump_for_event(&env, b, &events, APP_BF_BRIDGE_EV_CONNECTED), "reconnect accepted");
    app_bf_bridge_get_info(b, &info);
    CHECK(info.clients == 2u, "second client counted");

    /* Сброс VCP/очередей (reboot по CLI save/MSP) не ломает мост. */
    rlen = msp_v1_request(1u, req);
    CHECK(send_all(&env, b, &events, c, req, 3u) == 0, "send partial before fc reset");
    env_step(&env, 64u, b, &events); /* частичные байты дошли до парсера FC */
    app_bf_bridge_on_fc_reset(b, env.fc);
    rlen = msp_v1_request(1u, req);
    CHECK(send_all(&env, b, &events, c, req, rlen) == 0, "send MSP after fc reset");
    CHECK(read_reply(&env, b, &events, c, 1u, payload, &plen), "reply after fc reset");
    CHECK(plen == 3u && payload[1] == FC_SITL_API_MAJOR, "API after fc reset");
    test_sock_close(c);
    env_step(&env, 160u, b, &events);

    CHECK(app_bf_bridge_stop(b, env.fc) == 0, "stop ok");
    CHECK(!app_bf_bridge_is_running(b), "not running after stop");
    app_bf_bridge_get_info(b, &info);
    CHECK(info.state == APP_BF_BRIDGE_STOPPED && info.stops == 1u && info.bound_port == 0u,
          "info stopped/stops/bound_port=0");
    CHECK(app_bf_bridge_stop(b, env.fc) == -1, "second stop -> -1");
    app_bf_bridge_destroy(b);

    /* Порт занят + повторный запуск после освобождения. */
    app_bf_bridge *a = app_bf_bridge_create(0u);
    uint16_t busy_port = 0u;
    CHECK(a != NULL && app_bf_bridge_start(a, env.fc, &busy_port) == 0, "bridge A start");
    app_bf_bridge *b2 = app_bf_bridge_create(busy_port);
    uint16_t p2 = 0u;
    CHECK(app_bf_bridge_start(b2, env.fc, &p2) == -3, "busy port -> start error");
    app_bf_bridge_get_info(b2, &info);
    CHECK(info.state == APP_BF_BRIDGE_ERROR && info.error == APP_BF_BRIDGE_ERR_PORT_BUSY &&
              info.errors == 1u && strstr(info.detail, "bind") != NULL,
          "busy port info (port_busy)");
    CHECK(app_bf_bridge_stop(a, env.fc) == 0, "bridge A stop frees port");
    CHECK(app_bf_bridge_start(b2, env.fc, &p2) == 0 && p2 == busy_port,
          "bridge B restarts on freed port");
    CHECK(app_bf_bridge_stop(b2, env.fc) == 0, "bridge B stop");
    app_bf_bridge_destroy(a);
    app_bf_bridge_destroy(b2);

    /* destroy при активном мосте закрывает порт и не падает. */
    app_bf_bridge *c1 = app_bf_bridge_create(0u);
    uint16_t p3 = 0u;
    CHECK(c1 != NULL && app_bf_bridge_start(c1, env.fc, &p3) == 0, "bridge C start");
    app_bf_bridge_destroy(c1);
    app_bf_bridge *c2 = app_bf_bridge_create(p3);
    uint16_t p4 = 0u;
    CHECK(app_bf_bridge_start(c2, env.fc, &p4) == 0 && p4 == p3,
          "port freed by destroy while running");
    app_bf_bridge_destroy(c2);

    env_free(&env);
}

#else /* cleanroom/stub */

static void test_cleanroom_unavailable(void) {
    printf("-- app_bf_bridge: cleanroom/stub unavailable --\n");
    app_bf_bridge *b = app_bf_bridge_create(APP_BF_BRIDGE_DEFAULT_PORT);
    CHECK(b != NULL, "bridge create (stub)");
    if (!b)
        return;
    app_bf_bridge_info info;
    app_bf_bridge_get_info(b, &info);
    CHECK(info.available == 0u && info.running == 0u, "not available in cleanroom");
    CHECK(info.configured_port == 5761u, "default port 5761 reported");
    CHECK(!app_bf_bridge_available(b), "available() == 0");
    uint16_t port = 123u;
    CHECK(app_bf_bridge_start(b, NULL, &port) == -1, "start -> unavailable error");
    CHECK(port == 0u, "out_port zeroed");
    app_bf_bridge_get_info(b, &info);
    CHECK(info.state == APP_BF_BRIDGE_UNAVAILABLE && info.error == APP_BF_BRIDGE_ERR_UNAVAILABLE &&
              info.errors == 1u && strstr(info.detail, "cleanroom") != NULL,
          "unavailable info/detail");
    CHECK(app_bf_bridge_stop(b, NULL) == -1, "stop -> -1");
    CHECK(app_bf_bridge_service(b, NULL) == 0, "service -> 0");
    app_bf_bridge_on_fc_reset(b, NULL);
    CHECK(!app_bf_bridge_is_running(b), "never running");
    app_bf_bridge_destroy(b);
}

#endif

int main(void) {
    CHECK(strcmp(app_bf_bridge_state_name(APP_BF_BRIDGE_RUNNING), "running") == 0,
          "state name running");
    CHECK(strcmp(app_bf_bridge_state_name(APP_BF_BRIDGE_ERROR), "error") == 0, "state name error");
    CHECK(strcmp(app_bf_bridge_error_name(APP_BF_BRIDGE_ERR_PORT_BUSY), "port_busy") == 0,
          "error name port_busy");
    CHECK(strcmp(app_bf_bridge_error_name(APP_BF_BRIDGE_ERR_UNAVAILABLE), "unavailable") == 0,
          "error name unavailable");
    {
        app_bf_bridge *d = app_bf_bridge_create(APP_BF_BRIDGE_DEFAULT_PORT);
        CHECK(d != NULL, "create default");
        app_bf_bridge_destroy(d);
    }
#ifdef MT_FC_BACKEND_BETAFLIGHT
    test_betaflight_bridge();
#else
    test_cleanroom_unavailable();
#endif
    if (fails != 0) {
        printf("test_app_bf_bridge: %d failure(s) of %d checks\n", fails, checks);
        return 1;
    }
    printf("test_app_bf_bridge: OK (%d checks)\n", checks);
    return 0;
}
