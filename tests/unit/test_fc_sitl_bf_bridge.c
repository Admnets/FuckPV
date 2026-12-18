/* SPDX-License-Identifier: MIT */
/* test_fc_sitl_bf_bridge.c — T-019: автотест MSP-моста Betaflight Configurator.
 *
 * Проверяется (только сборка MT_FC_BACKEND=betaflight):
 *  - ядро моста: MSP API 1.46 / BTFL / 4.5.1 / SITL, CLI `#`, version/status/
 *    diff all, save (reboot), сброс парсера при disconnect, повторное подключение;
 *  - TCP loopback (реальные сокеты POSIX/Winsock2): частичные кадры MSP и
 *    CLI-команды, сборка ответа по частям, disconnect/reconnect;
 *  - отсутствие влияния MSP/CLI-трафика на fc_state_hash и sim_state_hash;
 *  - Blackbox .bbl в armed-режиме и его выгрузка (dump) для Blackbox Explorer.
 */
#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif

#include "mt_api/fc_sitl.h"
#include "fc_bridge_io.h"
#include "fc_bridge_transport.h"
#include "fc_msp_bridge.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
typedef SOCKET test_sock_t;
typedef int test_socklen_t;
#define TEST_SOCK_INVALID INVALID_SOCKET
static void test_sock_close(test_sock_t s) { closesocket(s); }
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
#include <sys/socket.h>
#include <unistd.h>
typedef int test_sock_t;
typedef socklen_t test_socklen_t;
#define TEST_SOCK_INVALID (-1)
static void test_sock_close(test_sock_t s) { close(s); }
static int test_sock_wouldblock(void) {
    return (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) ? 1 : 0;
}
static int test_sock_init(void) { return 0; }
#endif

static int fails = 0;
static int checks = 0;

#define CHECK(cond, msg)                                                       \
    do {                                                                       \
        checks++;                                                              \
        if (!(cond)) {                                                         \
            printf("FAIL: %s (%s:%d)\n", msg, __FILE__, __LINE__);             \
            fails++;                                                           \
        }                                                                      \
    } while (0)

static int contains(const char* hay, const char* needle) {
    return hay && needle && strstr(hay, needle) != NULL;
}

/* --- MSP v1 helpers --- */
static size_t msp_v1_request(uint8_t cmd, uint8_t* out) {
    out[0] = '$';
    out[1] = 'M';
    out[2] = '<';
    out[3] = 0u;
    out[4] = cmd;
    out[5] = (uint8_t)(0u ^ cmd);
    return 6u;
}

static size_t msp_v1_request_payload(uint8_t cmd, const uint8_t* payload,
                                     size_t plen, uint8_t* out) {
    out[0] = '$';
    out[1] = 'M';
    out[2] = '<';
    out[3] = (uint8_t)plen;
    out[4] = cmd;
    if (plen) memcpy(out + 5, payload, plen);
    uint8_t crc = 0u;
    for (size_t i = 3; i < 5 + plen; i++) crc ^= out[i];
    out[5 + plen] = crc;
    return 6u + plen;
}

static void fill_test_glyph(uint8_t glyph[54], uint32_t seed) {
    for (size_t i = 0; i < 54u; i++) {
        glyph[i] = (uint8_t)((i * 29u + seed * 17u + (seed >> 2)) & 0xFFu);
    }
}

/* 1 — кадр разобран, 0 — нужно больше байт, -1 — ошибка CRC/формата. */
static int msp_parse(const uint8_t* buf, size_t len, uint8_t* cmd,
                     uint8_t* payload, size_t* plen) {
    for (size_t i = 0; i + 6u <= len; i++) {
        if (buf[i] == '$' && buf[i + 1] == 'M' &&
            (buf[i + 2] == '>' || buf[i + 2] == '!')) {
            const size_t n = buf[i + 3];
            const size_t flen = 6u + n;
            if (i + flen > len) return 0;
            if (buf[i + 2] != '>') return -1;
            uint8_t crc = 0u;
            for (size_t k = i + 3; k < i + 5 + n; k++) crc ^= buf[k];
            if (crc != buf[i + 5 + n]) return -1;
            if (cmd) *cmd = buf[i + 4];
            if (plen) *plen = n;
            if (payload) memcpy(payload, buf + i + 5, n);
            return 1;
        }
    }
    return 0;
}

static int core_msp_call_payload(fc_msp_bridge* b, uint8_t cmd,
                                 const uint8_t* tx, size_t txlen,
                                 uint8_t* payload, size_t* plen) {
    uint8_t req[6 + 80];
    const size_t rlen = msp_v1_request_payload(cmd, tx, txlen, req);
    if (fc_msp_bridge_receive(b, req, rlen) != rlen) return 0;
    uint8_t rx[1024];
    size_t rxlen = 0u;
    for (int round = 0; round < 40; round++) {
        fc_msp_bridge_step(b, 20u);
        const size_t room = sizeof(rx) - rxlen;
        if (room > 0u) rxlen += fc_msp_bridge_poll(b, rx + rxlen, room);
        uint8_t rc = 0u;
        uint8_t pl[256];
        size_t n = 0u;
        const int pr = msp_parse(rx, rxlen, &rc, pl, &n);
        if (pr == 1) {
            if (rc != cmd) return 0;
            if (payload && n > 0u) memcpy(payload, pl, n);
            if (plen) *plen = n;
            return 1;
        }
        if (pr < 0) return 0;
    }
    return 0;
}

static int core_msp_call(fc_msp_bridge* b, uint8_t cmd, uint8_t* payload,
                         size_t* plen) {
    return core_msp_call_payload(b, cmd, NULL, 0u, payload, plen);
}

static int core_msp_char_write(fc_msp_bridge* b, uint8_t addr,
                               const uint8_t glyph[54]) {
    uint8_t payload[1 + 54];
    payload[0] = addr;
    memcpy(payload + 1, glyph, 54u);
    size_t n = 0u;
    return core_msp_call_payload(b, 87u, payload, sizeof(payload), NULL, &n) &&
           n == 0u;
}

static size_t core_collect(fc_msp_bridge* b, uint8_t* out, size_t cap,
                           int rounds) {
    size_t kept = 0u;
    for (int r = 0; r < rounds; r++) {
        fc_msp_bridge_step(b, 100u);
        for (;;) {
            if (kept + 1u >= cap) break;
            const size_t got = fc_msp_bridge_poll(b, out + kept, cap - 1u - kept);
            if (got == 0u) break;
            kept += got;
        }
    }
    if (cap > 0u) out[kept] = 0u;
    return kept;
}

static size_t core_cli_capture(fc_msp_bridge* b, const char* cmd,
                               uint8_t* out, size_t cap, int rounds) {
    if (cmd && cmd[0]) {
        const size_t n = strlen(cmd);
        if (fc_msp_bridge_receive(b, (const uint8_t*)cmd, n) != n) return 0u;
    }
    return core_collect(b, out, cap, rounds);
}

static void destroy_bridge(fc_msp_bridge* b) {
    fc_msp_bridge_destroy(b);
}

static void test_core_protocol(void) {
    printf("-- core: MSP/CLI handshake, diff all, save, disconnect/reconnect --\n");
    fc_msp_bridge_opts opts;
    fc_msp_bridge_opts_default(&opts);
    opts.master_seed = 1234u;
    fc_msp_bridge* b = fc_msp_bridge_create(&opts);
    CHECK(b != NULL, "core: bridge create");
    if (!b) return;
    fc_msp_bridge_step(b, 400u);

    uint8_t pl[256];
    size_t plen = 0u;
    CHECK(core_msp_call(b, 1u, pl, &plen), "core: MSP_API_VERSION reply");
    CHECK(plen == 3u && pl[0] == 0u && pl[1] == FC_SITL_API_MAJOR &&
          pl[2] == FC_SITL_API_MINOR, "core: API 1.46");
    memset(pl, 0, sizeof(pl));
    CHECK(core_msp_call(b, 2u, pl, &plen), "core: MSP_FC_VARIANT reply");
    CHECK(plen == 4u && memcmp(pl, "BTFL", 4) == 0, "core: variant BTFL");
    memset(pl, 0, sizeof(pl));
    CHECK(core_msp_call(b, 3u, pl, &plen), "core: MSP_FC_VERSION reply");
    CHECK(plen == 3u && pl[0] == 4u && pl[1] == 5u && pl[2] == 1u,
          "core: version 4.5.1");
    memset(pl, 0, sizeof(pl));
    CHECK(core_msp_call(b, 4u, pl, &plen), "core: MSP_BOARD_INFO reply");
    CHECK(plen >= 4u && memcmp(pl, "SITL", 4) == 0, "core: board SITL");

    uint8_t text[40000];
    size_t n = core_cli_capture(b, "#", text, sizeof(text), 12);
    CHECK(n > 0u && contains((char*)text, "Entering CLI Mode"),
          "core: CLI entered");
    n = core_cli_capture(b, "version\r\n", text, sizeof(text), 6);
    CHECK(contains((char*)text, "Betaflight") && contains((char*)text, "4.5.1"),
          "core: CLI version");
    n = core_cli_capture(b, "diff all\r\n", text, sizeof(text), 60);
    CHECK(n > 200u, "core: diff all non-trivial");
    CHECK(contains((char*)text, "board_name SITL"), "core: diff all board_name SITL");
    CHECK(contains((char*)text, "feature"), "core: diff all feature");
    CHECK(contains((char*)text, "serial"), "core: diff all serial");
    CHECK(contains((char*)text, "# master"), "core: diff all master");
    CHECK(contains((char*)text, "aux "), "core: diff all aux");
    CHECK(contains((char*)text, "profile 0"), "core: diff all profile 0");
    CHECK(contains((char*)text, "rateprofile 0"), "core: diff all rateprofile 0");
    CHECK(contains((char*)text, "save"), "core: diff all save section");
    n = core_cli_capture(b, "save\r\n", text, sizeof(text), 12);
    CHECK(n > 0u && (contains((char*)text, "saving") ||
                     contains((char*)text, "Saving") ||
                     contains((char*)text, "Rebooting")),
          "core: CLI save acknowledged");
    fc_msp_bridge_step(b, 50u);
    CHECK(fc_msp_bridge_reboot_pending(b), "core: save requests reboot");
    fc_msp_bridge_reboot(b);
    CHECK(!fc_msp_bridge_reboot_pending(b), "core: reboot clears request");
    CHECK(fc_msp_bridge_tick(b) == 0u, "core: reboot resets FC tick");
    fc_msp_bridge_step(b, 400u);
    memset(pl, 0, sizeof(pl));
    CHECK(core_msp_call(b, 1u, pl, &plen), "core: MSP after reboot");
    CHECK(plen == 3u && pl[1] == FC_SITL_API_MAJOR &&
          pl[2] == FC_SITL_API_MINOR, "core: API 1.46 after reboot");

    /* Частичный MSP-кадр + disconnect -> парсер сброшен. */
    const uint8_t partial[3] = { '$', 'M', '<' };
    CHECK(fc_msp_bridge_receive(b, partial, 3u) == 3u, "core: partial frame queued");
    fc_msp_bridge_on_disconnect(b);
    fc_msp_bridge_on_connect(b);
    memset(pl, 0, sizeof(pl));
    CHECK(core_msp_call(b, 1u, pl, &plen), "core: MSP after partial + reconnect");
    CHECK(plen == 3u && pl[1] == FC_SITL_API_MAJOR, "core: API after reconnect");
    destroy_bridge(b);
}

static void test_core_hash_invariant(void) {
    printf("-- core: MSP/CLI traffic does not affect fc/sim state hashes --\n");
    uint64_t fc_h[2] = { 0u, 0u };
    uint64_t sim_h[2] = { 0u, 0u };
    for (int with_traffic = 0; with_traffic < 2; with_traffic++) {
        fc_msp_bridge_opts opts;
        fc_msp_bridge_opts_default(&opts);
        opts.master_seed = 4242u;
        fc_msp_bridge* b = fc_msp_bridge_create(&opts);
        CHECK(b != NULL, "hash-inv: bridge create");
        if (!b) return;
        const uint64_t target = 24000u;
        while (fc_msp_bridge_tick(b) < 4000u) {
            uint64_t d = 4000u - fc_msp_bridge_tick(b);
            if (d > 40u) d = 40u;
            fc_msp_bridge_step(b, (uint32_t)d);
        }
        if (with_traffic) {
            fc_msp_bridge_on_connect(b);
            uint8_t pl[256];
            size_t plen = 0u;
            CHECK(core_msp_call(b, 1u, pl, &plen), "hash-inv: API_VERSION");
            CHECK(core_msp_call(b, 2u, pl, &plen), "hash-inv: FC_VARIANT");
            CHECK(core_msp_call(b, 101u, pl, &plen), "hash-inv: MSP_STATUS");
            uint8_t text[16000];
            size_t n = core_cli_capture(b, "#", text, sizeof(text), 12);
            CHECK(contains((char*)text, "Entering CLI Mode"), "hash-inv: CLI enter");
            n = core_cli_capture(b, "version\r\n", text, sizeof(text), 6);
            CHECK(contains((char*)text, "Betaflight"), "hash-inv: CLI version");
            n = core_cli_capture(b, "diff all\r\n", text, sizeof(text), 40);
            CHECK(n > 200u, "hash-inv: CLI diff all");
            fc_msp_bridge_on_disconnect(b);
            fc_msp_bridge_on_connect(b);
            CHECK(core_msp_call(b, 1u, pl, &plen), "hash-inv: API after reconnect");
            for (unsigned a = 0u; a < 4u; a++) {
                uint8_t g[54];
                fill_test_glyph(g, 0xA00u + a);
                CHECK(core_msp_char_write(b, (uint8_t)(0xA0u + a), g),
                      "hash-inv: MSP_OSD_CHAR_WRITE");
            }
            fc_msp_bridge_on_disconnect(b);
        }
        while (fc_msp_bridge_tick(b) < target) {
            uint64_t d = target - fc_msp_bridge_tick(b);
            if (d > 40u) d = 40u;
            fc_msp_bridge_step(b, (uint32_t)d);
        }
        CHECK(fc_msp_bridge_tick(b) == target, "hash-inv: same final tick");
        fc_h[with_traffic] = fc_msp_bridge_fc_hash(b);
        sim_h[with_traffic] = fc_msp_bridge_sim_hash(b);
        destroy_bridge(b);
    }
    CHECK(fc_h[0] != 0u && sim_h[0] != 0u, "hash-inv: non-zero hashes");
    CHECK(fc_h[0] == fc_h[1], "hash-inv: MSP/CLI does not change fc_state_hash");
    CHECK(sim_h[0] == sim_h[1], "hash-inv: MSP/CLI does not change sim_state_hash");
}

static void test_blackbox_dump(void) {
    printf("-- Blackbox: armed hover .bbl и dump для Blackbox Explorer --\n");
    fc_msp_bridge_opts opts;
    fc_msp_bridge_opts_default(&opts);
    opts.arm_sim = 1u;
    opts.master_seed = 42u;
    fc_msp_bridge* b = fc_msp_bridge_create(&opts);
    CHECK(b != NULL, "bbl: bridge create");
    if (!b) return;
    fc_msp_bridge_step(b, 12000u);
    const uint32_t sz = fc_msp_bridge_bbl_size(b);
    CHECK(sz > 500u, "bbl: blackbox log recorded when armed");
    const char* path = "fc_bridge_test.bbl";
    (void)remove(path);
    CHECK(fc_msp_bridge_dump_bbl(b, path) == 0, "bbl: dump returns 0");
    FILE* f = fopen(path, "rb");
    CHECK(f != NULL, "bbl: dump file exists");
    if (f) {
        uint8_t head[2048];
        const size_t got = fread(head, 1u, sizeof(head) - 1u, f);
        head[got] = 0u;
        CHECK(got > 0u && strstr((char*)head, "H Product:Blackbox") != NULL,
              "bbl: header has Blackbox product marker");
        CHECK(fseek(f, 0, SEEK_END) == 0 && ftell(f) == (long)sz,
              "bbl: dump file size matches blackbox size");
        fclose(f);
    }
    (void)remove(path);
    destroy_bridge(b);
}

/* --- TCP loopback --- */
static test_sock_t client_open(uint16_t port) {
    test_sock_t s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == TEST_SOCK_INVALID) return s;
    struct sockaddr_in a;
    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_port = htons(port);
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (connect(s, (struct sockaddr*)&a, (test_socklen_t)sizeof(a)) != 0) {
        test_sock_close(s);
        return TEST_SOCK_INVALID;
    }
#ifdef _WIN32
    u_long mode = 1;
    (void)ioctlsocket(s, FIONBIO, &mode);
#else
    const int fl = fcntl(s, F_GETFL, 0);
    if (fl >= 0) (void)fcntl(s, F_SETFL, fl | O_NONBLOCK);
#endif
    return s;
}

static void pump_step(fc_msp_bridge* b, fc_bridge_io* io, uint32_t ticks) {
    fc_msp_bridge_step(b, ticks);
    (void)fc_bridge_io_service(io, 0);
}

static int client_send_all(fc_msp_bridge* b, fc_bridge_io* io, test_sock_t s,
                           const uint8_t* data, size_t len) {
    size_t off = 0u;
    for (int guard = 0; guard < 20000 && off < len; guard++) {
        const int n = send(s, (const char*)(data + off), (int)(len - off), 0);
        if (n > 0) {
            off += (size_t)n;
            continue;
        }
        if (n < 0 && test_sock_wouldblock()) {
            pump_step(b, io, 40u);
            continue;
        }
        return -1;
    }
    return off == len ? 0 : -1;
}

/* >0 — прочитано; 0 — нет данных; -1 — ошибка; -2 — соединение закрыто. */
static int client_read(test_sock_t s, uint8_t* out, size_t cap) {
    const int n = recv(s, (char*)out, (int)cap, 0);
    if (n > 0) return n;
    if (n == 0) return -2;
    if (test_sock_wouldblock()) return 0;
    return -1;
}

static int service_until(fc_msp_bridge* b, fc_bridge_io* io, int wanted,
                         int max_ms) {
    int events = 0;
    for (int i = 0; i < max_ms; i++) {
        fc_msp_bridge_step(b, 8u);
        events |= fc_bridge_io_service(io, 1);
        if (events & wanted) return events;
    }
    return events;
}

static size_t tcp_collect_text(fc_msp_bridge* b, fc_bridge_io* io,
                               test_sock_t s, char* text, size_t cap,
                               const char* needle, int max_iter) {
    size_t kept = 0u;
    if (cap > 0u) text[0] = '\0';
    for (int i = 0; i < max_iter; i++) {
        fc_msp_bridge_step(b, 60u);
        (void)fc_bridge_io_service(io, 0);
        for (;;) {
            if (kept + 1u >= cap) break;
            const int n = client_read(s, (uint8_t*)text + kept, cap - 1u - kept);
            if (n > 0) kept += (size_t)n;
            else break;
        }
        text[kept] = '\0';
        if (needle && contains(text, needle)) break;
    }
    return kept;
}

static size_t tcp_collect_until(fc_msp_bridge* b, fc_bridge_io* io,
                                test_sock_t s, char* text, size_t cap,
                                const char* needle, int max_iter,
                                int* disconnected) {
    size_t kept = 0u;
    if (cap > 0u) text[0] = '\0';
    if (disconnected) *disconnected = 0;
    for (int i = 0; i < max_iter; i++) {
        fc_msp_bridge_step(b, 60u);
        const int ev = fc_bridge_io_service(io, 0);
        if (ev & (FC_IO_EV_DISCONNECTED | FC_IO_EV_ERROR)) {
            if (disconnected) *disconnected = 1;
        }
        for (;;) {
            if (kept + 1u >= cap) break;
            const int n = client_read(s, (uint8_t*)text + kept, cap - 1u - kept);
            if (n > 0) kept += (size_t)n;
            else {
                if (n == -2 && disconnected) *disconnected = 1;
                break;
            }
        }
        text[kept] = '\0';
        if (needle && contains(text, needle)) break;
        if (disconnected && *disconnected) break;
    }
    return kept;
}

static void test_tcp_cli_get_without_args(void) {
    printf("-- TCP loopback: CLI get without args regression, help, diff all, save --\n");
    CHECK(test_sock_init() == 0, "get: sockets init");
    fc_msp_bridge_opts opts;
    fc_msp_bridge_opts_default(&opts);
    opts.master_seed = 888u;
    fc_msp_bridge* b = fc_msp_bridge_create(&opts);
    CHECK(b != NULL, "get: bridge create");
    if (!b) return;
    char err[128];
    err[0] = '\0';
    uint16_t port = 0u;
    fc_transport* tr = fc_transport_tcp_server("127.0.0.1", 0u, &port, err, sizeof(err));
    CHECK(tr != NULL && port != 0u, "get: server listens on ephemeral port");
    if (!tr) { destroy_bridge(b); return; }
    fc_bridge_io* io = fc_bridge_io_create(tr, b);
    CHECK(io != NULL, "get: io create");
    if (!io) { fc_transport_destroy(tr); destroy_bridge(b); return; }
    fc_msp_bridge_step(b, 400u);

    test_sock_t c = client_open(port);
    CHECK(c != TEST_SOCK_INVALID, "get: client connects");
    if (c == TEST_SOCK_INVALID) {
        fc_bridge_io_destroy(io);
        fc_transport_destroy(tr);
        destroy_bridge(b);
        return;
    }
    int ev = service_until(b, io, FC_IO_EV_CONNECTED, 100);
    CHECK((ev & FC_IO_EV_CONNECTED) != 0, "get: server accepted client");

    static char text[131072];
    int disconnected = 0;
    CHECK(client_send_all(b, io, c, (const uint8_t*)"#", 1u) == 0,
          "get: send '#'");
    size_t n = tcp_collect_until(b, io, c, text, sizeof(text),
                                 "Entering CLI Mode", 200, &disconnected);
    CHECK(n > 0u && contains(text, "Entering CLI Mode"), "get: CLI entered");
    CHECK(!disconnected, "get: still connected after CLI enter");

    /* Регрессия T-054: `get` без аргумента перебирает весь valueTable.
     * Настройки незалинкованных PG (например, beeper_dshot_beacon_tone /
     * PG_BEEPER_CONFIG при USE_DSHOT) не должны разыменовывать NULL. */
    CHECK(client_send_all(b, io, c, (const uint8_t*)"get\n", 4u) == 0,
          "get: send CLI get without args");
    n = tcp_collect_until(b, io, c, text, sizeof(text),
                          "mid_rc = 1500", 600, &disconnected);
    CHECK(!disconnected, "get: no disconnect/crash on CLI get");
    CHECK(n > 1000u, "get: CLI get output non-trivial");
    CHECK(contains(text, "mid_rc = 1500"), "get: CLI get prints linked setting");
    CHECK(contains(text, "gyro_hardware_lpf = "),
          "get: CLI get prints first linked setting");

    /* После get CLI продолжает обрабатывать команды (команда завершилась). */
    CHECK(client_send_all(b, io, c, (const uint8_t*)"version\n", 8u) == 0,
          "get: send version after get");
    n = tcp_collect_until(b, io, c, text, sizeof(text),
                          "Betaflight", 600, &disconnected);
    CHECK(!disconnected, "get: still connected after get");
    CHECK(contains(text, "Betaflight") && contains(text, "4.5.1"),
          "get: CLI version after get");

    const char* unknown_cmd = "get not_a_setting_xyz\n";
    CHECK(client_send_all(b, io, c, (const uint8_t*)unknown_cmd,
                          strlen(unknown_cmd)) == 0,
          "get: send unknown setting name");
    n = tcp_collect_until(b, io, c, text, sizeof(text),
                          "INVALID NAME", 200, &disconnected);
    CHECK(!disconnected && contains(text, "INVALID NAME"),
          "get: unknown CLI setting returns CLI error");

    CHECK(client_send_all(b, io, c, (const uint8_t*)"help\n", 5u) == 0,
          "get: send help");
    n = tcp_collect_until(b, io, c, text, sizeof(text),
                          "get - get variable value", 300, &disconnected);
    CHECK(!disconnected && contains(text, "get - get variable value"),
          "get: CLI help lists get");

    CHECK(client_send_all(b, io, c, (const uint8_t*)"diff all\n", 9u) == 0,
          "get: send diff all");
    n = tcp_collect_until(b, io, c, text, sizeof(text),
                          "board_name SITL", 300, &disconnected);
    CHECK(!disconnected && contains(text, "board_name SITL"),
          "get: CLI diff all after get");

    CHECK(client_send_all(b, io, c, (const uint8_t*)"save\n", 5u) == 0,
          "get: send save");
    n = tcp_collect_until(b, io, c, text, sizeof(text),
                          "saving", 200, &disconnected);
    CHECK(!disconnected && (contains(text, "saving") || contains(text, "Saving")),
          "get: CLI save acknowledged");
    fc_msp_bridge_step(b, 50u);
    CHECK(fc_msp_bridge_reboot_pending(b), "get: save requests reboot");

    test_sock_close(c);
    fc_bridge_io_destroy(io);
    fc_transport_destroy(tr);
    destroy_bridge(b);
}

static void test_tcp_loopback(void) {
    printf("-- TCP loopback: partial MSP/CLI frames, disconnect, reconnect --\n");
    CHECK(test_sock_init() == 0, "tcp: sockets init");
    fc_msp_bridge_opts opts;
    fc_msp_bridge_opts_default(&opts);
    opts.master_seed = 777u;
    fc_msp_bridge* b = fc_msp_bridge_create(&opts);
    CHECK(b != NULL, "tcp: bridge create");
    if (!b) return;
    char err[128];
    err[0] = '\0';
    uint16_t port = 0u;
    fc_transport* tr = fc_transport_tcp_server("127.0.0.1", 0u, &port, err, sizeof(err));
    CHECK(tr != NULL && port != 0u, "tcp: server listens on ephemeral port");
    if (!tr) { destroy_bridge(b); return; }
    fc_bridge_io* io = fc_bridge_io_create(tr, b);
    CHECK(io != NULL, "tcp: io create");
    if (!io) { fc_transport_destroy(tr); destroy_bridge(b); return; }
    fc_msp_bridge_step(b, 400u);

    test_sock_t c1 = client_open(port);
    CHECK(c1 != TEST_SOCK_INVALID, "tcp: client 1 connects");
    int ev = service_until(b, io, FC_IO_EV_CONNECTED, 100);
    CHECK((ev & FC_IO_EV_CONNECTED) != 0, "tcp: server accepted client 1");

    /* MSP_API_VERSION, разбитый на две TCP-порции (частичный кадр). */
    uint8_t req[16];
    const size_t rlen = msp_v1_request(1u, req);
    CHECK(client_send_all(b, io, c1, req, 3u) == 0, "tcp: send partial MSP header");
    pump_step(b, io, 40u);
    CHECK(client_send_all(b, io, c1, req + 3u, rlen - 3u) == 0,
          "tcp: send rest of MSP frame");
    uint8_t rx[1024];
    size_t rxlen = 0u;
    uint8_t rcmd = 0u;
    uint8_t rpl[256];
    size_t rplen = 0u;
    int parsed = 0;
    for (int i = 0; i < 200 && !parsed; i++) {
        pump_step(b, io, 40u);
        if (rxlen < sizeof(rx)) {
            const int n = client_read(c1, rx + rxlen, sizeof(rx) - rxlen);
            if (n > 0) rxlen += (size_t)n;
        }
        const int pr = msp_parse(rx, rxlen, &rcmd, rpl, &rplen);
        if (pr > 0) parsed = 1;
        else if (pr < 0) break;
    }
    CHECK(parsed == 1, "tcp: MSP reply parsed");
    CHECK(rcmd == 1u && rplen == 3u && rpl[0] == 0u &&
          rpl[1] == FC_SITL_API_MAJOR && rpl[2] == FC_SITL_API_MINOR,
          "tcp: MSP_API_VERSION 1.46 reply");

    /* CLI по TCP: '#' -> prompt, затем version, разбитый на "ver" + "sion". */
    char text[8192];
    CHECK(client_send_all(b, io, c1, (const uint8_t*)"#", 1u) == 0,
          "tcp: send '#'");
    tcp_collect_text(b, io, c1, text, sizeof(text), "Entering CLI Mode", 120);
    CHECK(contains(text, "Entering CLI Mode"), "tcp: CLI entered");
    CHECK(client_send_all(b, io, c1, (const uint8_t*)"ver", 3u) == 0,
          "tcp: send partial CLI command");
    pump_step(b, io, 20u);
    CHECK(client_send_all(b, io, c1, (const uint8_t*)"sion\r\n", 6u) == 0,
          "tcp: send rest of CLI command");
    tcp_collect_text(b, io, c1, text, sizeof(text), "Betaflight", 200);
    CHECK(contains(text, "Betaflight") && contains(text, "4.5.1"),
          "tcp: CLI version response");

    /* Закрытие клиента в CLI -> DISCONNECTED, затем reconnect + MSP. */
    test_sock_close(c1);
    int ev2 = 0;
    for (int i = 0; i < 200; i++) {
        fc_msp_bridge_step(b, 8u);
        ev2 |= fc_bridge_io_service(io, 1);
        if (ev2 & FC_IO_EV_DISCONNECTED) break;
    }
    CHECK((ev2 & FC_IO_EV_DISCONNECTED) != 0, "tcp: disconnect detected");

    test_sock_t c2 = client_open(port);
    CHECK(c2 != TEST_SOCK_INVALID, "tcp: client 2 reconnects");
    ev = service_until(b, io, FC_IO_EV_CONNECTED, 100);
    CHECK((ev & FC_IO_EV_CONNECTED) != 0, "tcp: server accepted reconnect");
    rxlen = 0u;
    parsed = 0;
    rplen = 0u;
    memset(req, 0, sizeof(req));
    const size_t rlen2 = msp_v1_request(1u, req);
    CHECK(client_send_all(b, io, c2, req, rlen2) == 0, "tcp: reconnect MSP request");
    for (int i = 0; i < 200 && !parsed; i++) {
        pump_step(b, io, 40u);
        if (rxlen < sizeof(rx)) {
            const int n = client_read(c2, rx + rxlen, sizeof(rx) - rxlen);
            if (n > 0) rxlen += (size_t)n;
        }
        const int pr = msp_parse(rx, rxlen, &rcmd, rpl, &rplen);
        if (pr > 0) parsed = 1;
        else if (pr < 0) break;
    }
    CHECK(parsed == 1 && rcmd == 1u && rplen == 3u &&
          rpl[1] == FC_SITL_API_MAJOR && rpl[2] == FC_SITL_API_MINOR,
          "tcp: MSP API after reconnect");

    /* Частичный MSP-кадр + обрыв -> повторное подключение снова работает. */
    const uint8_t partial[3] = { '$', 'M', '<' };
    CHECK(client_send_all(b, io, c2, partial, 3u) == 0, "tcp: send partial then drop");
    pump_step(b, io, 20u);
    test_sock_close(c2);
    ev2 = 0;
    for (int i = 0; i < 200; i++) {
        fc_msp_bridge_step(b, 8u);
        ev2 |= fc_bridge_io_service(io, 1);
        if (ev2 & FC_IO_EV_DISCONNECTED) break;
    }
    CHECK((ev2 & FC_IO_EV_DISCONNECTED) != 0, "tcp: disconnect after partial frame");

    test_sock_t c3 = client_open(port);
    CHECK(c3 != TEST_SOCK_INVALID, "tcp: client 3 reconnects");
    ev = service_until(b, io, FC_IO_EV_CONNECTED, 100);
    CHECK((ev & FC_IO_EV_CONNECTED) != 0, "tcp: server accepted client 3");
    rxlen = 0u;
    parsed = 0;
    rplen = 0u;
    memset(req, 0, sizeof(req));
    const size_t rlen3 = msp_v1_request(2u, req);
    CHECK(client_send_all(b, io, c3, req, rlen3) == 0, "tcp: client 3 MSP request");
    for (int i = 0; i < 200 && !parsed; i++) {
        pump_step(b, io, 40u);
        if (rxlen < sizeof(rx)) {
            const int n = client_read(c3, rx + rxlen, sizeof(rx) - rxlen);
            if (n > 0) rxlen += (size_t)n;
        }
        const int pr = msp_parse(rx, rxlen, &rcmd, rpl, &rplen);
        if (pr > 0) parsed = 1;
        else if (pr < 0) break;
    }
    CHECK(parsed == 1 && rcmd == 2u && rplen == 4u && memcmp(rpl, "BTFL", 4) == 0,
          "tcp: MSP_FC_VARIANT after partial-frame reset");

    test_sock_close(c3);
    fc_bridge_io_destroy(io);
    fc_transport_destroy(tr);
    destroy_bridge(b);
}

static int tcp_msp_call_payload(fc_msp_bridge* b, fc_bridge_io* io,
                                test_sock_t s, uint8_t cmd, const uint8_t* tx,
                                size_t txlen, int split) {
    uint8_t req[6 + 80];
    const size_t rlen = msp_v1_request_payload(cmd, tx, txlen, req);
    if (split && rlen > 12u) {
        if (client_send_all(b, io, s, req, 12u) != 0) return 0;
        pump_step(b, io, 30u);
        if (client_send_all(b, io, s, req + 12u, rlen - 12u) != 0) return 0;
    } else if (client_send_all(b, io, s, req, rlen) != 0) {
        return 0;
    }
    uint8_t rx[512];
    size_t rxlen = 0u;
    for (int i = 0; i < 400; i++) {
        pump_step(b, io, 40u);
        for (;;) {
            if (rxlen >= sizeof(rx)) break;
            const int n = client_read(s, rx + rxlen, sizeof(rx) - rxlen);
            if (n > 0) rxlen += (size_t)n;
            else break;
        }
        uint8_t rc = 0u;
        uint8_t pl[128];
        size_t n = 0u;
        const int pr = msp_parse(rx, rxlen, &rc, pl, &n);
        if (pr == 1) return (rc == cmd && n == 0u) ? 1 : 0;
        if (pr < 0) return 0;
    }
    return 0;
}

static int bridge_frame_logo_codes(const fc_osd_frame* f) {
    if (!f) return 0;
    int n = 0;
    for (int y = 0; y < FC_OSD_ROWS; y++) {
        for (int x = 0; x < FC_OSD_COLS; x++) {
            if (f->ch[y][x] >= 160u) n++;
        }
    }
    return n;
}

static int bridge_frame_has_string(const fc_osd_frame* f, uint8_t row, int col,
                                   const char* s) {
    const int n = (int)strlen(s);
    if (!f || row >= f->rows || col < 0 || col + n > f->cols) return 0;
    for (int i = 0; i < n; i++) {
        if (f->ch[row][col + i] != (uint8_t)s[i]) return 0;
    }
    return 1;
}

static void test_tcp_osd_font_upload(void) {
    printf("-- TCP loopback: стартовая картинка + MSP_OSD_CHAR_WRITE (Configurator) --\n");
    CHECK(test_sock_init() == 0, "tcp osd: sockets init");
    fc_msp_bridge_opts opts;
    fc_msp_bridge_opts_default(&opts);
    opts.master_seed = 909u;
    opts.enable_blackbox = 0u;
    fc_msp_bridge* b = fc_msp_bridge_create(&opts);
    CHECK(b != NULL, "tcp osd: bridge create");
    if (!b) return;
    char err[128];
    err[0] = '\0';
    uint16_t port = 0u;
    fc_transport* tr = fc_transport_tcp_server("127.0.0.1", 0u, &port, err, sizeof(err));
    CHECK(tr != NULL && port != 0u, "tcp osd: server listens");
    if (!tr) { destroy_bridge(b); return; }
    fc_bridge_io* io = fc_bridge_io_create(tr, b);
    CHECK(io != NULL, "tcp osd: io create");
    if (!io) { fc_transport_destroy(tr); destroy_bridge(b); return; }
    fc_msp_bridge_step(b, 400u);
    test_sock_t c = client_open(port);
    CHECK(c != TEST_SOCK_INVALID, "tcp osd: client connects");
    if (c == TEST_SOCK_INVALID) {
        fc_bridge_io_destroy(io);
        fc_transport_destroy(tr);
        destroy_bridge(b);
        return;
    }
    int ev = service_until(b, io, FC_IO_EV_CONNECTED, 100);
    CHECK((ev & FC_IO_EV_CONNECTED) != 0, "tcp osd: server accepted client");

    /* Стартовая картинка: глифы 0xA0..0xFF и V4.5.1 в кадре FC. */
    int logo_seen = 0;
    int version_seen = 0;
    int max_codes = 0;
    for (int r = 0; r < 600 && !logo_seen; r++) {
        pump_step(b, io, 60u);
        const fc_osd_frame* f = fc_msp_bridge_osd_frame(b);
        const int cnt = bridge_frame_logo_codes(f);
        if (cnt > max_codes) max_codes = cnt;
        if (bridge_frame_has_string(f, 8u, 20, "V4.5.1")) version_seen = 1;
        /* MAX7456: код 0xFF (END_STRING) заменяется пробелом -> 95 кодов. */
        if (cnt >= 95) logo_seen = 1;
    }
    CHECK(logo_seen && max_codes >= 95, "tcp osd: startup logo codes 160..255 in frame");
    CHECK(version_seen, "tcp osd: startup V4.5.1 in frame");

    /* Фиксируем встроенный глиф 'A' до загрузки. */
    size_t fsz = 0u;
    const uint8_t* font = fc_msp_bridge_osd_font(b, &fsz);
    uint8_t builtin_a[54];
    memset(builtin_a, 0, sizeof(builtin_a));
    const int had_a = (font != NULL && fsz == (size_t)FC_OSD_FONT_BYTES);
    if (had_a) memcpy(builtin_a, font + (size_t)'A' * 54u, 54u);

    /* Загрузка блока логотипа 0xA0..0xFF по TCP (первый кадр разбит на части). */
    int acks = 0;
    int all_ok = 1;
    for (unsigned a = 0xA0u; a <= 0xFFu; a++) {
        uint8_t payload[1 + 54];
        fill_test_glyph(payload + 1, 0xB00u + a);
        payload[0] = (uint8_t)a;
        if (tcp_msp_call_payload(b, io, c, 87u, payload, sizeof(payload),
                                 a == 0xA0u)) {
            acks++;
        } else {
            all_ok = 0;
        }
    }
    CHECK(all_ok && acks == 96, "tcp osd: 96 MSP_OSD_CHAR_WRITE acknowledged");
    fc_msp_bridge_step(b, 200u);
    const fc_osd_frame* f = fc_msp_bridge_osd_frame(b);
    CHECK(f != NULL && f->font_rev == 96u,
          "tcp osd: font_rev 96 after logo block upload");
    font = fc_msp_bridge_osd_font(b, &fsz);
    CHECK(font != NULL && fsz == (size_t)FC_OSD_FONT_BYTES,
          "tcp osd: font size 13824 after upload");
    int block_ok = (font != NULL);
    for (unsigned a = 0xA0u; a <= 0xFFu && block_ok; a++) {
        uint8_t g[54];
        fill_test_glyph(g, 0xB00u + a);
        if (memcmp(font + (size_t)a * 54u, g, 54u) != 0) block_ok = 0;
    }
    CHECK(block_ok, "tcp osd: uploaded logo block in fc_osd_font()");
    CHECK(had_a && font != NULL &&
          memcmp(font + (size_t)'A' * 54u, builtin_a, 54u) == 0,
          "tcp osd: other builtin glyph untouched");
    CHECK(fc_msp_bridge_osd_frame(b) != NULL,
          "tcp osd: frame remains available after upload");

    test_sock_close(c);
    fc_bridge_io_destroy(io);
    fc_transport_destroy(tr);
    destroy_bridge(b);
}

int main(void) {
    setvbuf(stdout, NULL, _IONBF, 0);
    printf("== fc_sitl_bf MSP bridge test (T-019/T-078) ==\n");
    test_core_protocol();
    test_core_hash_invariant();
    test_blackbox_dump();
    test_tcp_loopback();
    test_tcp_cli_get_without_args();
    test_tcp_osd_font_upload();
    printf("== checks=%d fails=%d ==\n", checks, fails);
    return fails ? 1 : 0;
}
