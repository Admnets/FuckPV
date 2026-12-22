/* SPDX-License-Identifier: MIT */
/* test_fc_sitl_bf_msp.c — T-013: MSP/CLI (Configurator-протокол + diff all),
 * CRSF RX (виртуальный приёмник на UART2), bidirectional DShot telemetry / RPM filter.
 * T-016 (AUDIT-006 A-001): воспроизводимый протокольный e2e-сценарий
 * Configurator'а с сохранением и побайтовой проверкой транскрипта
 * (tests/fixtures/bf_configurator_e2e_transcript.hex).
 *
 * Протокольный тест «как Configurator»: MSP-кадры собираются/разбираются
 * по спецификации Betaflight MSP v1 (реальный Configurator не запускается).
 */
#include "mt_api/fc_sitl.h"
#include "fc_sitl_ext.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern uint64_t bf_host_tick(void);
extern int bf_host_dshot_codec_test(uint16_t value12, uint16_t* decoded_out);
extern int bf_host_uart2_rx_push(const uint8_t* data, size_t len);
extern const char* bf_host_rx_provider_name(void);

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

static fc_config make_cfg(void) {
    fc_config c;
    memset(&c, 0, sizeof(c));
    c.struct_size = (uint32_t)sizeof(c);
    c.abi_version = FC_SITL_ABI_VERSION;
    c.master_seed = 12345u;
    c.profile = (uint8_t)FC_PROFILE_HIGH;
    c.gyro_model = (uint8_t)FC_GYRO_IDEAL;
    c.imu_mode = (uint8_t)FC_IMU_EXTERNAL;
    c.loop_rate_hz = (uint16_t)FC_LOOP_8K;
    c.imu.odr_hz = 8000u;
    c.imu.gyro_fsr_dps = 2000.0f;
    c.imu.accel_fsr_g = 16.0f;
    c.imu.temperature_c = 25.0f;
    c.osd.mode = (uint8_t)FC_OSD_MODE_MAX7456;
    c.osd.cols = (uint8_t)FC_OSD_COLS;
    c.osd.rows = (uint8_t)FC_OSD_ROWS;
    c.osd.video_system = (uint8_t)FC_VIDEO_PAL;
    c.osd.framerate_hz = 12u;
    c.bb.enabled = 1u;
    c.bb.device = (uint8_t)FC_BB_DEVICE_FLASH;
    c.bb.flash_kb = 16384u;
    c.msp.enabled = 1u;
    c.msp.rx_ring = (uint16_t)FC_MSP_RX_RING_DEFAULT;
    c.msp.tx_ring = 32768u;
    c.rx.proto = (uint8_t)FC_RX_CRSF;
    c.rx.rate_hz = 250u;
    c.rx.baud = 420000u;
    c.rx.channel_count = 16u;
    c.board.cell_count = 6u;
    c.board.motor_pole_pairs = 7u;
    c.board.flash_size_mb = 16u;
    return c;
}

static fc_rc_input make_rc(uint16_t thr, uint16_t roll, uint16_t pitch, uint16_t yaw,
                           uint16_t aux) {
    fc_rc_input r;
    memset(&r, 0, sizeof(r));
    for (int i = 0; i < 16; i++) r.rc_us[i] = 1500u;
    r.rc_us[0] = roll;
    r.rc_us[1] = pitch;
    r.rc_us[2] = thr;
    r.rc_us[3] = yaw;
    r.rc_us[4] = aux;
    r.channel_count = 16u;
    return r;
}

static fc_sensors make_sensors(uint64_t tick) {
    fc_sensors s;
    memset(&s, 0, sizeof(s));
    s.tick = tick;
    s.accel_m_s2.z = 9.80665f;
    s.vbat_v = 22.2f;
    s.ibat_a = 5.0f;
    s.valid_mask = FC_SENSOR_VALID_GYRO | FC_SENSOR_VALID_ACCEL |
                   FC_SENSOR_VALID_VBAT | FC_SENSOR_VALID_IBAT;
    return s;
}

static void run_ticks(fc_ctx* c, uint64_t* t, const fc_rc_input* rc, uint64_t n,
                      fc_outputs* out) {
    if (rc) fc_set_rc(c, rc);
    for (uint64_t i = 0; i < n; i++) {
        fc_sensors s = make_sensors(*t);
        fc_step(c, &s, out);
        (*t)++;
    }
}

/* --- MSP v1 --- */
static size_t msp_v1_request(uint8_t cmd, const uint8_t* payload, size_t plen,
                             uint8_t* out) {
    out[0] = '$';
    out[1] = 'M';
    out[2] = '<';
    out[3] = (uint8_t)plen;
    out[4] = cmd;
    if (plen) memcpy(out + 5, payload, plen);
    uint8_t crc = 0u;
    for (size_t i = 3; i < 5 + plen; i++) crc ^= out[i];
    out[5 + plen] = crc;
    return 6 + plen;
}

typedef struct {
    uint8_t cmd;
    uint8_t payload[256];
    size_t len;
} msp_reply;

static void poll_all(fc_ctx* c, uint8_t* buf, size_t cap, size_t* len) {
    if (*len >= cap) return;
    const size_t got = fc_msp_poll(c, buf + *len, cap - *len);
    *len += got;
}

static int msp_parse_v1(const uint8_t* buf, size_t len, msp_reply* out) {
    for (size_t i = 0; i + 6 <= len; i++) {
        if (buf[i] == '$' && buf[i + 1] == 'M' && (buf[i + 2] == '>' || buf[i + 2] == '!')) {
            const size_t plen = buf[i + 3];
            const size_t flen = 6u + plen;
            if (i + flen > len) return 0; /* need more bytes */
            if (buf[i + 2] != '>') return -1;
            uint8_t crc = 0u;
            for (size_t k = i + 3; k < i + 5 + plen; k++) crc ^= buf[k];
            if (crc != buf[i + 5 + plen]) return -1;
            out->cmd = buf[i + 4];
            out->len = plen;
            memcpy(out->payload, buf + i + 5, plen);
            return 1;
        }
    }
    return 0;
}

static int msp_call(fc_ctx* c, uint64_t* t, uint8_t cmd, const uint8_t* payload,
                    size_t plen, msp_reply* rep) {
    uint8_t req[6 + 256];
    const size_t rlen = msp_v1_request(cmd, payload, plen, req);
    if (fc_msp_rx(c, req, rlen) != rlen) return 0;
    fc_outputs out;
    memset(&out, 0, sizeof(out));
    fc_rc_input rc = make_rc(1000u, 1500u, 1500u, 1500u, 1000u);
    uint8_t rx[1024];
    size_t rxlen = 0u;
    for (int attempt = 0; attempt < 40; attempt++) {
        run_ticks(c, t, &rc, 20u, &out);
        poll_all(c, rx, sizeof(rx), &rxlen);
        int pr = msp_parse_v1(rx, rxlen, rep);
        if (pr > 0) {
            if (rep->cmd == cmd) return 1;
            return 0;
        }
    }
    return 0;
}

static int msp_call_bytewise(fc_ctx* c, uint64_t* t, uint8_t cmd, msp_reply* rep) {
    uint8_t req[6 + 16];
    const size_t rlen = msp_v1_request(cmd, NULL, 0u, req);
    if (fc_msp_rx(c, req, rlen) != rlen) return 0;
    fc_outputs out;
    memset(&out, 0, sizeof(out));
    fc_rc_input rc = make_rc(1000u, 1500u, 1500u, 1500u, 1000u);
    uint8_t rx[512];
    size_t rxlen = 0u;
    int saw_pending = 0;
    for (int attempt = 0; attempt < 30; attempt++) {
        run_ticks(c, t, &rc, 20u, &out);
        if (fc_msp_tx_pending(c) > 0u) saw_pending = 1;
        for (;;) {
            uint8_t b = 0u;
            if (fc_msp_poll(c, &b, 1u) != 1u) break;
            if (rxlen < sizeof(rx)) rx[rxlen++] = b;
            const int pr = msp_parse_v1(rx, rxlen, rep);
            if (pr > 0) return (rep->cmd == cmd) && saw_pending;
        }
    }
    return 0;
}

/* --- CLI text --- */
static size_t cli_collect(fc_ctx* c, uint64_t* t, uint8_t* out, size_t cap,
                          int ticks, int rounds) {
    size_t len = 0u;
    fc_outputs o;
    memset(&o, 0, sizeof(o));
    fc_rc_input rc = make_rc(1000u, 1500u, 1500u, 1500u, 1000u);
    for (int r = 0; r < rounds; r++) {
        run_ticks(c, t, &rc, (uint64_t)ticks, &o);
        poll_all(c, out, cap - 1, &len);
    }
    out[len] = '\0';
    return len;
}

static int contains(const char* hay, const char* needle) {
    return strstr(hay, needle) != NULL;
}

/* --- T-016 (A-001): байтовый транскрипт протокольного e2e Configurator'а --- */
#define TR_CAP (64u * 1024u)
static uint8_t g_tr[TR_CAP];
static size_t g_tr_len = 0u;
static int g_tr_overflow = 0;

static void tr_append(const uint8_t* p, size_t n) {
    if (!p || n == 0u) return;
    if (g_tr_len + n > TR_CAP) {
        g_tr_overflow = 1;
        n = TR_CAP - g_tr_len;
    }
    memcpy(g_tr + g_tr_len, p, n);
    g_tr_len += n;
}

static int msp_call_capture(fc_ctx* c, uint64_t* t, uint8_t cmd, msp_reply* rep) {
    uint8_t req[6 + 16];
    const size_t rlen = msp_v1_request(cmd, NULL, 0u, req);
    tr_append(req, rlen);
    if (fc_msp_rx(c, req, rlen) != rlen) return 0;
    fc_outputs out;
    memset(&out, 0, sizeof(out));
    fc_rc_input rc = make_rc(1000u, 1500u, 1500u, 1500u, 1000u);
    uint8_t rx[1024];
    size_t rxlen = 0u;
    for (int attempt = 0; attempt < 40; attempt++) {
        run_ticks(c, t, &rc, 20u, &out);
        poll_all(c, rx, sizeof(rx), &rxlen);
        const int pr = msp_parse_v1(rx, rxlen, rep);
        if (pr > 0) {
            if (rep->cmd != cmd) return 0;
            size_t start = 0u;
            for (; start + 6u <= rxlen; start++) {
                if (rx[start] == '$' && rx[start + 1] == 'M' &&
                    (rx[start + 2] == '>' || rx[start + 2] == '!')) {
                    break;
                }
            }
            if (start + 6u > rxlen) return 0;
            const size_t flen = 6u + (size_t)rx[start + 3];
            if (start + flen > rxlen) return 0;
            tr_append(rx + start, flen);
            return 1;
        }
    }
    return 0;
}

static size_t cli_capture(fc_ctx* c, uint64_t* t, const char* cmd,
                          uint8_t* text, size_t cap, int rounds) {
    if (cmd && cmd[0]) {
        const size_t clen = strlen(cmd);
        tr_append((const uint8_t*)cmd, clen);
        if (fc_msp_rx(c, (const uint8_t*)cmd, clen) != clen) return 0u;
    }
    size_t kept = 0u;
    fc_outputs o;
    memset(&o, 0, sizeof(o));
    fc_rc_input rc = make_rc(1000u, 1500u, 1500u, 1500u, 1000u);
    uint8_t chunk[2048];
    for (int r = 0; r < rounds; r++) {
        run_ticks(c, t, &rc, 100u, &o);
        for (;;) {
            const size_t n = fc_msp_poll(c, chunk, sizeof(chunk));
            if (n == 0u) break;
            tr_append(chunk, n);
            if (text && cap > 1u && kept + 1u < cap) {
                size_t room = cap - 1u - kept;
                const size_t cp = n < room ? n : room;
                memcpy(text + kept, chunk, cp);
                kept += cp;
            }
        }
    }
    if (text && cap > 0u) text[kept] = '\0';
    return kept;
}

static int load_fixture_hex(const char* path, uint8_t* out, size_t cap, size_t* outlen) {
    FILE* f = fopen(path, "rb");
    if (!f) return -1;
    char line[4096];
    size_t olen = 0u;
    int hi = -1;
    while (fgets(line, (int)sizeof(line), f)) {
        if (line[0] == '#') continue;
        for (const char* p = line; *p; ++p) {
            const char ch = *p;
            if (ch == '\r' || ch == '\n' || ch == ' ' || ch == '\t') continue;
            int v;
            if (ch >= '0' && ch <= '9') v = ch - '0';
            else if (ch >= 'a' && ch <= 'f') v = ch - 'a' + 10;
            else if (ch >= 'A' && ch <= 'F') v = ch - 'A' + 10;
            else { fclose(f); return -2; }
            if (hi < 0) {
                hi = v;
            } else {
                if (olen >= cap) { fclose(f); return -3; }
                out[olen++] = (uint8_t)((hi << 4) | v);
                hi = -1;
            }
        }
    }
    fclose(f);
    if (hi >= 0) return -2;
    *outlen = olen;
    return 0;
}

/* Нормализация compile-time штампа сборки (`__DATE__ / __TIME__` в `version`/
 * `diff all` выводе Betaflight): фикстура должна быть воспроизводима между
 * сборками/платформами, поэтому сам штамп заменяется на <BUILD_DATE_TIME>,
 * остальные байты транскрипта сохраняются побайтово. */
static void tr_normalize_build_stamps(void) {
    static const char prefix[] = "# Betaflight / SITL (SITL) 4.5.1 ";
    static const char suffix[] = " (4.5.1) MSP API:";
    static const char repl[] = "<BUILD_DATE_TIME>";
    const size_t plen = strlen(prefix);
    const size_t slen = strlen(suffix);
    const size_t rlen = strlen(repl);
    size_t scan = 0u;
    while (scan + plen <= g_tr_len) {
        size_t i = scan;
        while (i + plen <= g_tr_len && memcmp(g_tr + i, prefix, plen) != 0) i++;
        if (i + plen > g_tr_len) break;
        const size_t stamp = i + plen;
        size_t j = stamp;
        while (j + slen <= g_tr_len && memcmp(g_tr + j, suffix, slen) != 0) j++;
        if (j + slen > g_tr_len) break;
        const size_t oldlen = j - stamp;
        if (rlen <= oldlen) {
            memmove(g_tr + stamp + rlen, g_tr + j, g_tr_len - j);
            memcpy(g_tr + stamp, repl, rlen);
            g_tr_len = g_tr_len - oldlen + rlen;
        }
        scan = stamp + (rlen <= oldlen ? rlen : oldlen);
    }
}

static int write_fixture_hex(const char* path) {
    FILE* f = fopen(path, "wb");
    if (!f) return -1;
    fprintf(f, "# bf_configurator_e2e_transcript.hex — T-016 / AUDIT-006 A-001\n");
    fprintf(f, "# Byte transcript (requests + responses, MSP v1 frames and CLI text)\n");
    fprintf(f, "# of the protocol-level Configurator e2e scenario in\n");
    fprintf(f, "# tests/unit/test_fc_sitl_bf_msp.c::test_configurator_e2e.\n");
    fprintf(f, "# Hex bytes; whitespace and lines starting with '#' are ignored.\n");
    for (size_t i = 0; i < g_tr_len; i++) {
        fprintf(f, "%02x", (unsigned)g_tr[i]);
        if ((i + 1u) % 32u == 0u) fputc('\n', f);
    }
    if (g_tr_len % 32u != 0u) fputc('\n', f);
    fclose(f);
    return 0;
}

static void test_msp_cli(void) {
    printf("-- MSP handshake + CLI (diff all) --\n");
    fc_config cfg = make_cfg();
    fc_ctx* c = fc_create(&cfg, NULL);
    CHECK(c != NULL, "msp cli: fc_create");
    if (!c) return;
    uint64_t t = 0u;
    fc_outputs out;
    memset(&out, 0, sizeof(out));
    fc_rc_input rc = make_rc(1000u, 1500u, 1500u, 1500u, 1000u);

    /* прогрев: калибровка/сеть/задачи */
    run_ticks(c, &t, &rc, 400u, &out);

    msp_reply rep;
    memset(&rep, 0, sizeof(rep));
    CHECK(msp_call(c, &t, 1, NULL, 0, &rep), "MSP_API_VERSION reply");
    CHECK(rep.len == 3, "MSP_API_VERSION len 3");
    if (rep.len == 3) {
        CHECK(rep.payload[0] == 0u, "MSP_API_VERSION protocol 0");
        CHECK(rep.payload[1] == FC_SITL_API_MAJOR, "MSP_API_VERSION major 1");
        CHECK(rep.payload[2] == FC_SITL_API_MINOR, "MSP_API_VERSION minor 46");
    }

    CHECK(msp_call(c, &t, 2, NULL, 0, &rep), "MSP_FC_VARIANT reply");
    CHECK(rep.len == 4 && memcmp(rep.payload, "BTFL", 4) == 0, "MSP_FC_VARIANT BTFL");

    CHECK(msp_call(c, &t, 3, NULL, 0, &rep), "MSP_FC_VERSION reply");
    CHECK(rep.len == 3 && rep.payload[0] == 4u && rep.payload[1] == 5u &&
          rep.payload[2] == 1u, "MSP_FC_VERSION 4.5.1");

    CHECK(msp_call(c, &t, 4, NULL, 0, &rep), "MSP_BOARD_INFO reply");
    CHECK(rep.len >= 4 && memcmp(rep.payload, "SITL", 4) == 0, "MSP_BOARD_INFO SITL");

    CHECK(msp_call(c, &t, 101, NULL, 0, &rep), "MSP_STATUS reply");
    CHECK(rep.len >= 8, "MSP_STATUS non-empty");

    memset(&rep, 0, sizeof(rep));
    CHECK(msp_call_bytewise(c, &t, 1, &rep), "MSP reply streams byte-by-byte (partial poll)");
    CHECK(rep.len == 3 && rep.payload[1] == FC_SITL_API_MAJOR &&
          rep.payload[2] == FC_SITL_API_MINOR, "bytewise API_VERSION valid");

    /* частичный MSP-кадр + disconnect -> парсер сброшен */
    const uint8_t partial[3] = { '$', 'M', '<' };
    CHECK(fc_msp_rx(c, partial, 3u) == 3u, "partial MSP frame queued");
    fc_msp_disconnect(c);
    memset(&rep, 0, sizeof(rep));
    CHECK(msp_call(c, &t, 1, NULL, 0, &rep), "MSP works after disconnect + partial frame");
    CHECK(rep.len == 3 && rep.payload[1] == FC_SITL_API_MAJOR, "API_VERSION after parser reset");

    /* CLI через '#' */
    const uint8_t hash = '#';
    CHECK(fc_msp_rx(c, &hash, 1u) == 1u, "CLI '#': accepted");
    uint8_t text[40000];
    size_t n = cli_collect(c, &t, text, sizeof(text), 100, 12);
    if (!contains((char*)text, "Entering CLI Mode")) {
        printf("CLI enter output (%zu): %.*s\n", n, (int)(n > 500 ? 500 : n), text);
    }
    CHECK(contains((char*)text, "Entering CLI Mode"), "CLI entered");
    CHECK(contains((char*)text, "# "), "CLI prompt");
    run_ticks(c, &t, &rc, 2u, &out);
    CHECK((out.status_flags & FC_STATUS_MSP_CONNECTED) != 0u,
          "MSP connected status flag set");

    const char* version_cmd = "version\r\n";
    CHECK(fc_msp_rx(c, (const uint8_t*)version_cmd, strlen(version_cmd)) == strlen(version_cmd),
          "CLI version rx");
    n = cli_collect(c, &t, text, sizeof(text), 100, 3);
    CHECK(contains((char*)text, "Betaflight") && contains((char*)text, "4.5.1"),
          "CLI version betaflight 4.5.1");

    const char* status_cmd = "status\r\n";
    CHECK(fc_msp_rx(c, (const uint8_t*)status_cmd, strlen(status_cmd)) == strlen(status_cmd),
          "CLI status rx");
    n = cli_collect(c, &t, text, sizeof(text), 100, 3);
    CHECK(contains((char*)text, "Board") || contains((char*)text, "SITL") ||
          contains((char*)text, "Gyro"), "CLI status non-empty");

    const char* get_cmd = "get mid_rc\r\n";
    CHECK(fc_msp_rx(c, (const uint8_t*)get_cmd, strlen(get_cmd)) == strlen(get_cmd),
          "CLI get rx");
    n = cli_collect(c, &t, text, sizeof(text), 100, 3);
    CHECK(contains((char*)text, "mid_rc") && contains((char*)text, "1500"),
          "CLI get mid_rc = 1500");

    const char* pid_cmd = "get p_pitch\r\n";
    CHECK(fc_msp_rx(c, (const uint8_t*)pid_cmd, strlen(pid_cmd)) == strlen(pid_cmd),
          "CLI get p_pitch rx");
    n = cli_collect(c, &t, text, sizeof(text), 100, 3);
    CHECK(contains((char*)text, "p_pitch = "), "CLI get p_pitch = <value>");

    const char* mixer_cmd = "mixer\r\n";
    CHECK(fc_msp_rx(c, (const uint8_t*)mixer_cmd, strlen(mixer_cmd)) == strlen(mixer_cmd),
          "CLI mixer rx");
    n = cli_collect(c, &t, text, sizeof(text), 100, 3);
    CHECK(contains((char*)text, "Mixer:"), "CLI mixer reports current mixer");

    const char* diff_cmd = "diff all\r\n";
    CHECK(fc_msp_rx(c, (const uint8_t*)diff_cmd, strlen(diff_cmd)) == strlen(diff_cmd),
          "CLI diff all rx");
    n = cli_collect(c, &t, text, sizeof(text), 120, 8);
    /* доп. догон, если вывод ещё идёт */
    for (int k = 0; k < 10 && n + 1000 < sizeof(text); k++) {
        size_t add = cli_collect(c, &t, text + n, sizeof(text) - n, 80, 2);
        n += add;
        if (fc_msp_tx_pending(c) == 0u) break;
    }
    printf("diff all bytes=%zu\n", n);
    if (n < 200) printf("DIFF OUTPUT: %s\n", (char*)text);
    CHECK(n > 200u, "diff all non-trivial length");
    CHECK(contains((char*)text, "board_name SITL"), "diff all: board_name SITL");
    CHECK(contains((char*)text, "feature"), "diff all: feature lines");
    CHECK(contains((char*)text, "serial"), "diff all: serial lines");
    CHECK(contains((char*)text, "# master"), "diff all: master section");
    CHECK(contains((char*)text, "set") || contains((char*)text, "master"), "diff all: settings");
    CHECK(contains((char*)text, "aux "), "diff all: aux (ARM mode)");
    CHECK(contains((char*)text, "profile 0"), "diff all: profile section");
    CHECK(contains((char*)text, "rateprofile 0"), "diff all: rateprofile section");
    CHECK(contains((char*)text, "save"), "diff all: ends with save");
    CHECK(contains((char*)text, "# "), "diff all finishes with prompt");

    /* disconnect + повторное подключение */
    fc_msp_disconnect(c);
    CHECK(fc_msp_tx_pending(c) == 0u, "disconnect clears tx ring");
    CHECK(fc_msp_poll(c, text, 16u) == 0u, "poll after disconnect empty");
    const uint8_t again_hash = '#';
    CHECK(fc_msp_rx(c, &again_hash, 1u) == 1u, "reconnect '#' accepted");
    n = cli_collect(c, &t, text, sizeof(text), 100, 12);
    CHECK(contains((char*)text, "Entering CLI Mode"), "reconnect enters CLI again");
    const char* ver2 = "version\r\n";
    CHECK(fc_msp_rx(c, (const uint8_t*)ver2, strlen(ver2)) == strlen(ver2), "reconnect version rx");
    n = cli_collect(c, &t, text, sizeof(text), 100, 3);
    CHECK(contains((char*)text, "Betaflight"), "reconnect CLI works");

    /* выход из CLI обратно в MSP */
    fc_msp_disconnect(c);
    CHECK(msp_call(c, &t, 1, NULL, 0, &rep), "MSP works after CLI disconnect");
    CHECK(rep.len == 3 && rep.payload[1] == FC_SITL_API_MAJOR &&
          rep.payload[2] == FC_SITL_API_MINOR, "API_VERSION after reconnect");

    fc_stats st;
    fc_get_stats(c, &st);
    CHECK(st.msp_rx_bytes > 0u && st.msp_tx_bytes > 0u && st.msp_dropped == 0u,
          "MSP stats rx/tx bytes counted, dropped 0");
    fc_destroy(c);
}

/* --- T-013: CRSF RX (CRC + каналы + ARM/оси) --- */
static float moment_roll(const fc_outputs* o) {
    return (o->motor_cmd[1] + o->motor_cmd[2]) - (o->motor_cmd[0] + o->motor_cmd[3]);
}
static float moment_pitch(const fc_outputs* o) {
    return (o->motor_cmd[0] + o->motor_cmd[2]) - (o->motor_cmd[1] + o->motor_cmd[3]);
}
static float moment_yaw(const fc_outputs* o) {
    return (o->motor_cmd[0] + o->motor_cmd[1]) - (o->motor_cmd[2] + o->motor_cmd[3]);
}
static int outputs_finite(const fc_outputs* o) {
    for (int i = 0; i < 4; i++) {
        if (!isfinite(o->motor_cmd[i]) || !isfinite(o->motor_rpm[i])) return 0;
        if (o->motor_cmd[i] < 0.0f || o->motor_cmd[i] > 1.0f) return 0;
        if (o->dshot[i] > 2047u) return 0;
    }
    return isfinite(o->vbat_v) && isfinite(o->ibat_a);
}

static uint8_t crc8_dvb_s2_byte(uint8_t crc, uint8_t a) {
    crc ^= a;
    for (int i = 0; i < 8; i++) {
        crc = (crc & 0x80u) ? (uint8_t)((crc << 1) ^ 0xD5u) : (uint8_t)(crc << 1);
    }
    return crc;
}

static void crsf_bad_frame(uint8_t out[26]) {
    out[0] = 0xC8u; /* CRSF_ADDRESS_FLIGHT_CONTROLLER */
    out[1] = 24u;
    out[2] = 0x16u; /* RC_CHANNELS_PACKED */
    for (int i = 3; i < 25; i++) out[i] = 0x55u;
    uint8_t crc = crc8_dvb_s2_byte(0u, out[2]);
    for (int i = 0; i < 22; i++) crc = crc8_dvb_s2_byte(crc, out[3 + i]);
    out[25] = (uint8_t)(crc ^ 0x01u); /* намеренно неверный CRC */
}

static void test_crsf_rx(void) {
    printf("-- CRSF RX: CRC/каналы/ARM/газ/оси --\n");
    fc_config cfg = make_cfg();
    cfg.osd.mode = (uint8_t)FC_OSD_MODE_NONE;
    cfg.bb.enabled = 0u;
    cfg.msp.enabled = 0u;
    cfg.enable_dshot_telemetry = 0u;
    cfg.enable_rpm_filter = 0u;
    cfg.rx.proto = (uint8_t)FC_RX_CRSF;
    cfg.rx.rate_hz = 250u;
    cfg.rx.baud = 420000u;
    cfg.rx.channel_count = 16u;

    CHECK(strcmp(bf_host_rx_provider_name(), "CRSF") == 0, "rx provider name CRSF");
    fc_ctx* c = fc_create(&cfg, NULL);
    CHECK(c != NULL, "crsf: fc_create");
    if (!c) return;
    uint64_t t = 0u;
    fc_outputs out;
    memset(&out, 0, sizeof(out));
    fc_rc_input rc = make_rc(1000u, 1500u, 1500u, 1500u, 1000u);
    run_ticks(c, &t, &rc, 5000u, &out);
    rc = make_rc(1000u, 1500u, 1500u, 1500u, 2000u);
    run_ticks(c, &t, &rc, 500u, &out);
    CHECK(out.flight_mode == (uint8_t)FC_FLIGHT_MODE_ARMED, "CRSF ARM by AUX1");
    CHECK((out.status_flags & FC_STATUS_ARMED) != 0u, "CRSF status ARMED");
    CHECK(out.arming_flags == 0u, "CRSF arming flags cleared");

    rc = make_rc(1500u, 1500u, 1500u, 1500u, 2000u);
    run_ticks(c, &t, &rc, 500u, &out);
    float avg = 0.25f * (out.motor_cmd[0] + out.motor_cmd[1] +
                         out.motor_cmd[2] + out.motor_cmd[3]);
    CHECK(avg > 0.3f && avg < 0.7f, "CRSF throttle 1500 -> motors ~0.5");

    rc = make_rc(1500u, 1700u, 1500u, 1500u, 2000u);
    run_ticks(c, &t, &rc, 400u, &out);
    CHECK(moment_roll(&out) > 0.10f, "CRSF roll stick right -> left motors higher");
    rc = make_rc(1500u, 1500u, 1700u, 1500u, 2000u);
    run_ticks(c, &t, &rc, 400u, &out);
    CHECK(moment_pitch(&out) < -0.10f, "CRSF pitch stick high -> rear motors higher (nose down)");
    rc = make_rc(1500u, 1500u, 1500u, 1700u, 2000u);
    run_ticks(c, &t, &rc, 400u, &out);
    CHECK(moment_yaw(&out) > 0.05f, "CRSF yaw stick right -> FR+RL higher");

    /* битый CRC между кадрами: приёмник игнорирует кадр, связь/ARM не рвутся */
    rc = make_rc(1500u, 1500u, 1500u, 1500u, 2000u);
    run_ticks(c, &t, &rc, 200u, &out);
    while ((t % 32u) != 10u) {
        run_ticks(c, &t, &rc, 1u, &out);
    }
    uint8_t bad[26];
    crsf_bad_frame(bad);
    CHECK(bf_host_uart2_rx_push(bad, sizeof(bad)) == (int)sizeof(bad), "CRSF bad frame injected");
    run_ticks(c, &t, &rc, 5u, &out);
    CHECK(out.flight_mode == (uint8_t)FC_FLIGHT_MODE_ARMED, "CRSF bad CRC ignored: still armed");
    CHECK(out.motor_cmd[0] > 0.0f && outputs_finite(&out), "CRSF bad CRC ignored: motors finite");
    run_ticks(c, &t, &rc, 40u, &out);
    CHECK(out.flight_mode == (uint8_t)FC_FLIGHT_MODE_ARMED, "CRSF recovered after bad frame");
    fc_destroy(c);
}

/* --- T-013: bidir DShot telemetry / RPM filter --- */
static void run_ticks_esc(fc_ctx* c, uint64_t* t, const fc_rc_input* rc, uint64_t n,
                          const float erpm[4], const float temp[4], fc_outputs* out) {
    if (rc) fc_set_rc(c, rc);
    for (uint64_t i = 0; i < n; i++) {
        fc_sensors s = make_sensors(*t);
        if (erpm) {
            for (int k = 0; k < 4; k++) s.esc_erpm[k] = erpm[k];
        }
        if (temp) {
            for (int k = 0; k < 4; k++) s.esc_temp_c[k] = temp[k];
        }
        s.valid_mask |= FC_SENSOR_VALID_RPM | FC_SENSOR_VALID_TEMP;
        fc_step(c, &s, out);
        (*t)++;
    }
}

static int g_alloc_count = 0;
static int g_alloc_in_tick = 0;
static int g_in_tick = 0;
static void* t_alloc(void* ctx, size_t size, size_t align) {
    (void)ctx; (void)align;
    g_alloc_count++;
    if (g_in_tick) g_alloc_in_tick++;
    return malloc(size);
}
static void t_free(void* ctx, void* ptr) {
    (void)ctx;
    free(ptr);
}

typedef struct {
    uint64_t hash;
    float rpm[4];
    float cmd[4];
    uint8_t armed;
    int ok;
} dshot_run;

static dshot_run run_dshot_once(int telemetry, int rpm_filter,
                                const float erpm[4], const float temp[4],
                                int with_alloc) {
    dshot_run res;
    memset(&res, 0, sizeof(res));
    fc_config cfg = make_cfg();
    cfg.osd.mode = (uint8_t)FC_OSD_MODE_NONE;
    cfg.bb.enabled = 0u;
    cfg.msp.enabled = 0u;
    cfg.enable_dshot_telemetry = telemetry ? 1u : 0u;
    cfg.enable_rpm_filter = rpm_filter ? 1u : 0u;
    cfg.rx.proto = (uint8_t)FC_RX_CRSF;
    cfg.rx.rate_hz = 250u;
    cfg.board.motor_pole_pairs = 7u;

    mt_alloc al;
    memset(&al, 0, sizeof(al));
    al.alloc = t_alloc;
    al.free = t_free;
    fc_ctx* c = fc_create(&cfg, with_alloc ? &al : NULL);
    if (!c) return res;
    uint64_t t = 0u;
    fc_outputs out;
    memset(&out, 0, sizeof(out));
    fc_rc_input rc = make_rc(1000u, 1500u, 1500u, 1500u, 1000u);
    if (with_alloc) g_in_tick = 1;
    run_ticks_esc(c, &t, &rc, 5000u, erpm, temp, &out);
    rc = make_rc(1000u, 1500u, 1500u, 1500u, 2000u);
    run_ticks_esc(c, &t, &rc, 500u, erpm, temp, &out);
    rc = make_rc(1500u, 1500u, 1500u, 1500u, 2000u);
    run_ticks_esc(c, &t, &rc, 500u, erpm, temp, &out);
    if (with_alloc) g_in_tick = 0;

    res.hash = fc_state_hash(c);
    for (int i = 0; i < 4; i++) {
        res.rpm[i] = out.motor_rpm[i];
        res.cmd[i] = out.motor_cmd[i];
    }
    res.armed = out.flight_mode == (uint8_t)FC_FLIGHT_MODE_ARMED;
    res.ok = 1;
    fc_destroy(c);
    return res;
}

static int approx_rpm(float got, float want) {
    const float diff = fabsf(got - want);
    const float tol = 30.0f + 0.015f * fabsf(want);
    return diff <= tol;
}

static void test_dshot_telemetry(void) {
    printf("-- bidir DShot telemetry / RPM filter --\n");
    /* GCR/CRC кодек: roundtrip 12-битных значений */
    static const uint16_t vals[] = { 0x001u, 0x0FFu, 0x123u, 0x3FFu, 0x555u, 0x7FFu, 0xAA5u, 0x0FFFu };
    for (size_t i = 0; i < sizeof(vals) / sizeof(vals[0]); i++) {
        uint16_t dec = 0u;
        const int rc = bf_host_dshot_codec_test(vals[i], &dec);
        CHECK(rc == 0 && dec == (vals[i] & 0x0FFFu), "DShot GCR/CRC codec roundtrip");
    }

    static const float erpm[4] = { 35000.0f, 42000.0f, 28000.0f, 49000.0f };
    static const float temp[4] = { 42.0f, 43.0f, 44.0f, 45.0f };
    static const float temp2[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
    const float pole_pairs = 7.0f;

    dshot_run a = run_dshot_once(1, 1, erpm, temp, 1);
    dshot_run b = run_dshot_once(1, 1, erpm, temp, 0);
    CHECK(a.ok && b.ok, "dshot: create/run");
    CHECK(a.armed && b.armed, "dshot telemetry active -> ARM works");
    CHECK(a.hash == b.hash, "dshot + RPM filter deterministic 2x hash");
    for (int i = 0; i < 4; i++) {
        CHECK(a.rpm[i] == b.rpm[i], "dshot deterministic motor_rpm");
        CHECK(isfinite(a.rpm[i]), "dshot motor_rpm finite");
        const float want = erpm[i] / pole_pairs;
        if (!approx_rpm(a.rpm[i], want)) {
            printf("rpm[%d]=%.1f want %.1f\n", i, (double)a.rpm[i], (double)want);
        }
        CHECK(approx_rpm(a.rpm[i], want), "motor_rpm = eRPM / pole_pairs");
        CHECK(a.cmd[i] > 0.0f && a.cmd[i] <= 1.0f, "dshot armed cmd in (0..1]");
    }
    CHECK(a.rpm[0] != a.rpm[1] && a.rpm[1] != a.rpm[2] && a.rpm[2] != a.rpm[3],
          "motor_rpm order follows contract motors");
    CHECK(g_alloc_in_tick == 0, "dshot: zero allocations inside fc_step");

    /* температура/телеметрия входят в fc_state_hash: одинаковый прогон, другие temp -> другой hash */
    dshot_run c = run_dshot_once(1, 1, erpm, temp2, 0);
    CHECK(c.ok && c.armed, "dshot temp2 run");
    CHECK(c.hash != a.hash, "dshot telemetry temp included in fc_state_hash");

    /* telemetry disabled: motor_rpm == 0, esc_erpm не влияет на hash */
    dshot_run d = run_dshot_once(0, 0, erpm, temp, 0);
    dshot_run e = run_dshot_once(0, 0, temp2, temp2, 0);
    CHECK(d.ok && e.ok, "dshot disabled runs");
    for (int i = 0; i < 4; i++) {
        CHECK(d.rpm[i] == 0.0f && e.rpm[i] == 0.0f, "telemetry disabled -> motor_rpm == 0");
    }
    CHECK(d.hash == e.hash, "telemetry disabled -> esc_erpm excluded from hash");
    CHECK(d.hash != a.hash, "telemetry enabled changes hash/state");
}

/* --- T-013: MSP/CLI трафик не меняет fc_state_hash --- */
static uint64_t run_hash_seq(int with_msp, int* msp_bytes) {
    fc_config cfg = make_cfg();
    cfg.osd.mode = (uint8_t)FC_OSD_MODE_NONE;
    cfg.bb.enabled = 0u;
    cfg.msp.enabled = 1u;
    cfg.msp.rx_ring = (uint16_t)FC_MSP_RX_RING_DEFAULT;
    cfg.msp.tx_ring = 32768u;
    cfg.enable_dshot_telemetry = 0u;
    cfg.enable_rpm_filter = 0u;
    cfg.rx.proto = (uint8_t)FC_RX_CRSF;
    cfg.rx.rate_hz = 250u;
    fc_ctx* c = fc_create(&cfg, NULL);
    if (!c) return 0u;
    uint64_t t = 0u;
    fc_outputs out;
    memset(&out, 0, sizeof(out));
    fc_rc_input rc = make_rc(1000u, 1500u, 1500u, 1500u, 1000u);
    fc_set_rc(c, &rc);
    uint8_t rxbuf[2048];
    size_t rxbytes = 0u;
    if (with_msp) {
        const uint8_t hash = '#';
        msp_reply rep;
        memset(&rep, 0, sizeof(rep));
        CHECK(msp_call(c, &t, 1, NULL, 0u, &rep), "hash-inv: MSP API_VERSION during run");
        CHECK(rep.len == 3 && rep.payload[1] == FC_SITL_API_MAJOR, "hash-inv: API reply valid");
        CHECK(fc_msp_rx(c, &hash, 1u) == 1u, "hash-inv: CLI '#' accepted");
        run_ticks(c, &t, &rc, 1200u, &out);
        poll_all(c, rxbuf, sizeof(rxbuf), &rxbytes);
        const char* cmd = "version\r\ndiff all\r\n";
        CHECK(fc_msp_rx(c, (const uint8_t*)cmd, strlen(cmd)) == strlen(cmd), "hash-inv: CLI cmds rx");
        run_ticks(c, &t, &rc, 1200u, &out);
        if (rxbytes < sizeof(rxbuf)) poll_all(c, rxbuf, sizeof(rxbuf), &rxbytes);
        fc_msp_disconnect(c);
        CHECK(fc_msp_poll(c, rxbuf, 16u) == 0u, "hash-inv: disconnect clears tx");
        rxbytes += 1u; /* чтобы отличить ветку с MSP в статистике */
    }
    const uint64_t target = 4000u;
    if (t < target) run_ticks(c, &t, &rc, target - t, &out);
    const uint64_t h = fc_state_hash(c);
    if (msp_bytes) {
        fc_stats st;
        fc_get_stats(c, &st);
        *msp_bytes = (int)(st.msp_rx_bytes + st.msp_tx_bytes);
    }
    fc_destroy(c);
    (void)rxbytes;
    return h;
}

static void test_msp_hash_invariant(void) {
    printf("-- MSP/CLI не меняет fc_state_hash --\n");
    int bytes0 = 0, bytes1 = 0;
    const uint64_t h0 = run_hash_seq(0, &bytes0);
    const uint64_t h1 = run_hash_seq(1, &bytes1);
    CHECK(h0 != 0u && h1 != 0u, "hash-inv: hashes non-zero");
    CHECK(h0 == h1, "MSP/CLI traffic does not change fc_state_hash");
    CHECK(bytes0 == 0 && bytes1 > 0, "MSP stats reflect traffic");
}

static void test_msp_ring_and_stats(void) {
    printf("-- MSP ring overflow/connect/disconnect --\n");
    fc_config cfg = make_cfg();
    cfg.osd.mode = (uint8_t)FC_OSD_MODE_NONE;
    cfg.bb.enabled = 0u;
    cfg.msp.enabled = 1u;
    cfg.msp.rx_ring = 64u;
    cfg.msp.tx_ring = 1024u;
    cfg.enable_dshot_telemetry = 0u;
    cfg.enable_rpm_filter = 0u;
    fc_ctx* c = fc_create(&cfg, NULL);
    CHECK(c != NULL, "ring: fc_create");
    if (!c) return;
    uint8_t data[200];
    memset(data, 0xAA, sizeof(data));
    const size_t acc = fc_msp_rx(c, data, sizeof(data));
    CHECK(acc > 0u && acc < sizeof(data), "fc_msp_rx accepts partial when RX ring full");
    fc_stats st;
    fc_get_stats(c, &st);
    CHECK(st.msp_rx_bytes == (uint32_t)acc, "stats msp_rx_bytes");
    CHECK(st.msp_dropped == (uint32_t)(sizeof(data) - acc), "stats msp_dropped");
    fc_msp_disconnect(c);
    CHECK(fc_msp_tx_pending(c) == 0u, "disconnect clears tx pending");
    CHECK(fc_msp_poll(c, data, sizeof(data)) == 0u, "poll after disconnect 0");
    CHECK(fc_msp_rx(c, data, 1u) == 1u, "rx works after disconnect");
    fc_destroy(c);
}

/* --- T-016 (A-001): протокольный e2e-сценарий Configurator'а и транскрипт --- */
static void test_configurator_e2e(const char* fixture_path, int emit) {
    printf("-- Configurator protocol e2e (MSP handshake, CLI, save, reconnect) --\n");
    g_tr_len = 0u;
    g_tr_overflow = 0;
    fc_config cfg = make_cfg();
    fc_ctx* c = fc_create(&cfg, NULL);
    CHECK(c != NULL, "e2e: fc_create");
    if (!c) return;
    uint64_t t = 0u;
    fc_outputs out;
    memset(&out, 0, sizeof(out));
    fc_rc_input rc = make_rc(1000u, 1500u, 1500u, 1500u, 1000u);
    run_ticks(c, &t, &rc, 400u, &out);

    /* 1. MSP handshake, как делает Configurator при подключении. */
    msp_reply rep;
    memset(&rep, 0, sizeof(rep));
    CHECK(msp_call_capture(c, &t, 1, &rep), "e2e: MSP_API_VERSION");
    CHECK(rep.len == 3 && rep.payload[0] == 0u &&
          rep.payload[1] == FC_SITL_API_MAJOR &&
          rep.payload[2] == FC_SITL_API_MINOR, "e2e: MSP API 1.46");
    memset(&rep, 0, sizeof(rep));
    CHECK(msp_call_capture(c, &t, 2, &rep), "e2e: MSP_FC_VARIANT");
    CHECK(rep.len == 4 && memcmp(rep.payload, "BTFL", 4) == 0, "e2e: FC_VARIANT BTFL");
    memset(&rep, 0, sizeof(rep));
    CHECK(msp_call_capture(c, &t, 3, &rep), "e2e: MSP_FC_VERSION");
    CHECK(rep.len == 3 && rep.payload[0] == 4u && rep.payload[1] == 5u &&
          rep.payload[2] == 1u, "e2e: FC_VERSION 4.5.1");
    memset(&rep, 0, sizeof(rep));
    CHECK(msp_call_capture(c, &t, 4, &rep), "e2e: MSP_BOARD_INFO");
    CHECK(rep.len >= 4 && memcmp(rep.payload, "SITL", 4) == 0, "e2e: board SITL");
    memset(&rep, 0, sizeof(rep));
    CHECK(msp_call_capture(c, &t, 101, &rep), "e2e: MSP_STATUS");
    CHECK(rep.len >= 8, "e2e: MSP_STATUS payload");

    /* 2. Вход в CLI (в BF 4.5.1 Configurator шлёт '#') и команды. */
    uint8_t text[40000];
    size_t n = cli_capture(c, &t, "#", text, sizeof(text), 30);
    CHECK(n > 0u && contains((char*)text, "Entering CLI Mode"), "e2e: CLI entered");
    n = cli_capture(c, &t, "version\r\n", text, sizeof(text), 30);
    CHECK(contains((char*)text, "Betaflight") && contains((char*)text, "4.5.1"),
          "e2e: CLI version 4.5.1");
    n = cli_capture(c, &t, "status\r\n", text, sizeof(text), 30);
    CHECK(contains((char*)text, "Board") || contains((char*)text, "SITL") ||
          contains((char*)text, "Gyro"), "e2e: CLI status");
    n = cli_capture(c, &t, "diff all\r\n", text, sizeof(text), 40);
    printf("e2e diff all bytes=%zu\n", n);
    CHECK(n > 200u, "e2e: diff all non-trivial");
    CHECK(contains((char*)text, "board_name SITL"), "e2e: diff all board_name SITL");
    CHECK(contains((char*)text, "feature"), "e2e: diff all feature");
    CHECK(contains((char*)text, "serial"), "e2e: diff all serial");
    CHECK(contains((char*)text, "# master"), "e2e: diff all # master");
    CHECK(contains((char*)text, "aux "), "e2e: diff all aux");
    CHECK(contains((char*)text, "profile 0"), "e2e: diff all profile 0");
    CHECK(contains((char*)text, "rateprofile 0"), "e2e: diff all rateprofile 0");
    CHECK(contains((char*)text, "save"), "e2e: diff all save section");

    /* 3. save: CLI подтверждает сохранение и запрашивает reboot. */
    n = cli_capture(c, &t, "save\r\n", text, sizeof(text), 30);
    CHECK(n > 0u && (contains((char*)text, "saving") ||
                     contains((char*)text, "Saving") ||
                     contains((char*)text, "Rebooting")), "e2e: CLI save acknowledged");
    run_ticks(c, &t, &rc, 50u, &out);
    CHECK((out.status_flags & FC_STATUS_REBOOT_REQUIRED) != 0u,
          "e2e: save requests reboot (REBOOT_REQUIRED)");

    /* 4. Разрыв связи и повторное подключение Configurator'а. */
    fc_msp_disconnect(c);
    run_ticks(c, &t, &rc, 50u, &out);
    CHECK((out.status_flags & FC_STATUS_MSP_CONNECTED) == 0u, "e2e: disconnected");
    CHECK(fc_msp_poll(c, text, 16u) == 0u, "e2e: tx ring empty after disconnect");
    memset(&rep, 0, sizeof(rep));
    CHECK(msp_call_capture(c, &t, 1, &rep), "e2e: reconnect MSP_API_VERSION");
    CHECK(rep.len == 3 && rep.payload[1] == FC_SITL_API_MAJOR &&
          rep.payload[2] == FC_SITL_API_MINOR, "e2e: API after reconnect");
    memset(&rep, 0, sizeof(rep));
    CHECK(msp_call_capture(c, &t, 2, &rep), "e2e: reconnect MSP_FC_VARIANT");
    CHECK(rep.len == 4 && memcmp(rep.payload, "BTFL", 4) == 0, "e2e: variant after reconnect");
    n = cli_capture(c, &t, "#", text, sizeof(text), 30);
    CHECK(contains((char*)text, "Entering CLI Mode"), "e2e: reconnect enters CLI");
    n = cli_capture(c, &t, "version\r\n", text, sizeof(text), 30);
    CHECK(contains((char*)text, "Betaflight"), "e2e: reconnect CLI version");
    fc_msp_disconnect(c);
    run_ticks(c, &t, &rc, 50u, &out);

    fc_stats st;
    fc_get_stats(c, &st);
    CHECK(st.msp_dropped == 0u, "e2e: no dropped MSP bytes");
    CHECK(g_tr_overflow == 0, "e2e: transcript within capacity");
    tr_normalize_build_stamps();
    printf("e2e transcript bytes=%zu\n", g_tr_len);

    if (emit) {
        CHECK(write_fixture_hex(fixture_path) == 0, "e2e: transcript fixture written");
    } else if (fixture_path && fixture_path[0]) {
        static uint8_t exp[TR_CAP];
        size_t elen = 0u;
        const int rl = load_fixture_hex(fixture_path, exp, sizeof(exp), &elen);
        CHECK(rl == 0, "e2e: fixture readable (hex)");
        if (rl == 0) {
            CHECK(elen == g_tr_len, "e2e: transcript length matches fixture");
            const int same = (elen == g_tr_len) && (memcmp(exp, g_tr, g_tr_len) == 0);
            if (!same) {
                const size_t lim = elen < g_tr_len ? elen : g_tr_len;
                size_t d = 0u;
                while (d < lim && exp[d] == g_tr[d]) d++;
                printf("e2e transcript mismatch at byte %zu (expected %zu, got %zu)\n",
                       d, elen, g_tr_len);
            }
            CHECK(same, "e2e: byte transcript matches fixture");
        }
    }
    fc_destroy(c);
}

/* --- T-147: фоновая обработка MSP/CLI без тика fc_step --- */
static void test_bg_service_no_step(void) {
    printf("-- T-147: фоновая обработка MSP/CLI без fc_step --\n");
    fc_config cfg = make_cfg();
    fc_ctx* c = fc_create(&cfg, NULL);
    CHECK(c != NULL, "bg: fc_create");
    if (!c) return;
    uint64_t t = 0u;
    fc_outputs out;
    memset(&out, 0, sizeof(out));
    fc_rc_input rc = make_rc(1000u, 1500u, 1500u, 1500u, 1000u);
    run_ticks(c, &t, &rc, 200u, &out);

    uint8_t req[16];
    size_t rlen = msp_v1_request(1u, NULL, 0u, req);
    CHECK(fc_msp_rx(c, req, rlen) == rlen, "bg: MSP_API_VERSION rx");
    uint8_t rx[1024];
    size_t rxlen = 0u;
    msp_reply rep;
    memset(&rep, 0, sizeof(rep));
    int got = 0;
    for (int i = 0; i < 8 && !got; i++) {
        (void)fc_msp_service(c);
        poll_all(c, rx, sizeof(rx), &rxlen);
        const int pr = msp_parse_v1(rx, rxlen, &rep);
        if (pr > 0 && rep.cmd == 1u) got = 1;
    }
    CHECK(got && rep.len == 3u && rep.payload[1] == FC_SITL_API_MAJOR,
          "bg: MSP reply without fc_step");

    CHECK(fc_msp_rx(c, (const uint8_t*)"#", 1u) == 1u, "bg: CLI '#' rx");
    char text[8192];
    size_t textlen = 0u;
    uint8_t chunk[1024];
    for (int i = 0; i < 20; i++) {
        (void)fc_msp_service(c);
        for (;;) {
            const size_t n = fc_msp_poll(c, chunk, sizeof(chunk));
            if (n == 0u) break;
            if (textlen + n < sizeof(text) - 1u) {
                memcpy(text + textlen, chunk, n);
                textlen += n;
            }
        }
    }
    text[textlen] = '\0';
    CHECK(contains(text, "Entering CLI Mode"), "bg: CLI entered without fc_step");
    const char* vcmd = "version\r\n";
    CHECK(fc_msp_rx(c, (const uint8_t*)vcmd, strlen(vcmd)) == strlen(vcmd),
          "bg: CLI version tx");
    textlen = 0u;
    for (int i = 0; i < 30; i++) {
        (void)fc_msp_service(c);
        for (;;) {
            const size_t n = fc_msp_poll(c, chunk, sizeof(chunk));
            if (n == 0u) break;
            if (textlen + n < sizeof(text) - 1u) {
                memcpy(text + textlen, chunk, n);
                textlen += n;
            }
        }
    }
    text[textlen] = '\0';
    CHECK(contains(text, "Betaflight") && contains(text, "4.5.1"),
          "bg: CLI version without fc_step");
    fc_destroy(c);
}

/* --- T-147: CLI save/reboot и сохранение настроек BF Configurator --- */
typedef struct {
    uint8_t data[32768];
    size_t len;
    int valid;
} test_nvm_store;

static int test_nvm_load_cb(void* user, uint8_t* out, size_t cap, size_t* out_len) {
    test_nvm_store* s = (test_nvm_store*)user;
    if (!s || !s->valid || !out || !out_len || s->len > cap) return 0;
    memcpy(out, s->data, s->len);
    *out_len = s->len;
    return 1;
}

static int test_nvm_store_cb(void* user, const uint8_t* data, size_t len) {
    test_nvm_store* s = (test_nvm_store*)user;
    if (!s || !data || len == 0u || len > sizeof(s->data)) return -1;
    memcpy(s->data, data, len);
    s->len = len;
    s->valid = 1;
    return 0;
}

static size_t cli_cmd(fc_ctx* c, uint64_t* t, const char* cmd, uint8_t* out, size_t cap) {
    if (cmd && cmd[0]) {
        const size_t n = strlen(cmd);
        if (fc_msp_rx(c, (const uint8_t*)cmd, n) != n) return 0u;
    }
    return cli_collect(c, t, out, cap, 100, 25);
}

static void test_save_reboot_persist(void) {
    printf("-- T-147: CLI save/reboot и сохранение NVM (reboot/restart) --\n");
    test_nvm_store store;
    memset(&store, 0, sizeof(store));
    fc_nvm_backend be;
    be.user = &store;
    be.load = test_nvm_load_cb;
    be.store = test_nvm_store_cb;
    fc_nvm_set_backend(&be);

    fc_config cfg = make_cfg();
    fc_ctx* c = fc_create(&cfg, NULL);
    CHECK(c != NULL, "nvm: fc_create");
    if (!c) {
        fc_nvm_set_backend(NULL);
        return;
    }
    uint64_t t = 0u;
    fc_outputs out;
    memset(&out, 0, sizeof(out));
    fc_rc_input rc = make_rc(1000u, 1500u, 1500u, 1500u, 1000u);
    run_ticks(c, &t, &rc, 400u, &out);

    uint8_t text[16384];
    size_t n = cli_cmd(c, &t, "#", text, sizeof(text));
    CHECK(n > 0u && contains((char*)text, "Entering CLI Mode"), "nvm: CLI entered");
    n = cli_cmd(c, &t, "set p_pitch = 77\r\n", text, sizeof(text));
    CHECK(n > 0u, "nvm: CLI set p_pitch");
    n = cli_cmd(c, &t, "save\r\n", text, sizeof(text));
    CHECK(n > 0u && (contains((char*)text, "saving") ||
                     contains((char*)text, "Rebooting")),
          "nvm: CLI save acknowledged");
    run_ticks(c, &t, &rc, 50u, &out);
    CHECK((out.status_flags & FC_STATUS_REBOOT_REQUIRED) != 0u,
          "nvm: save requests reboot");
    CHECK(store.valid && store.len > 0u, "nvm: backend snapshot stored on save");

    /* Reboot FC (fc_reset) — настройка должна подняться из NVM. */
    t = 0u;
    fc_reset(c, &cfg);
    run_ticks(c, &t, &rc, 400u, &out);
    n = cli_cmd(c, &t, "#", text, sizeof(text));
    CHECK(n > 0u && contains((char*)text, "Entering CLI Mode"), "nvm: CLI after reboot");
    n = cli_cmd(c, &t, "get p_pitch\r\n", text, sizeof(text));
    CHECK(n > 0u && contains((char*)text, "p_pitch") && contains((char*)text, "77"),
          "nvm: p_pitch persisted across reboot");
    fc_destroy(c);

    /* Перезапуск приложения (новый fc_ctx, cold boot) с тем же backend. */
    fc_ctx* c2 = fc_create(&cfg, NULL);
    CHECK(c2 != NULL, "nvm: fc_create after restart");
    if (c2) {
        t = 0u;
        memset(&out, 0, sizeof(out));
        run_ticks(c2, &t, &rc, 400u, &out);
        n = cli_cmd(c2, &t, "#", text, sizeof(text));
        CHECK(n > 0u && contains((char*)text, "Entering CLI Mode"),
              "nvm: CLI after restart");
        n = cli_cmd(c2, &t, "get p_pitch\r\n", text, sizeof(text));
        CHECK(n > 0u && contains((char*)text, "p_pitch") && contains((char*)text, "77"),
              "nvm: p_pitch persisted across restart");
        fc_destroy(c2);
    }
    fc_nvm_set_backend(NULL);
    {
        fc_ctx* c3 = fc_create(&cfg, NULL);
        CHECK(c3 != NULL, "nvm: fc_create after backend clear");
        if (c3) {
            t = 0u;
            memset(&out, 0, sizeof(out));
            run_ticks(c3, &t, &rc, 400u, &out);
            n = cli_cmd(c3, &t, "#", text, sizeof(text));
            CHECK(n > 0u && contains((char*)text, "Entering CLI Mode"),
                  "nvm: CLI after backend clear");
            n = cli_cmd(c3, &t, "get p_pitch\r\n", text, sizeof(text));
            CHECK(contains((char*)text, "p_pitch") && !contains((char*)text, "77"),
                  "nvm: defaults restored after backend clear");
            fc_destroy(c3);
        }
    }
}

int main(int argc, char** argv) {
    setvbuf(stdout, NULL, _IONBF, 0);
    const char* arg = argc > 1 ? argv[1] : NULL;
    const int emit = (arg != NULL && strcmp(arg, "--emit") == 0);
    const char* fixture = emit ? (argc > 2 ? argv[2] : NULL) : arg;
    printf("== fc_sitl_bf MSP/CLI/CRSF/DShot test (T-013, T-016) ==\n");
    test_msp_cli();
    test_msp_ring_and_stats();
    test_crsf_rx();
    test_dshot_telemetry();
    test_msp_hash_invariant();
    test_bg_service_no_step();
    test_save_reboot_persist();
    if (emit && fixture == NULL) {
        printf("FAIL: --emit requires output path\n");
        return 2;
    }
    test_configurator_e2e(fixture, emit);
    printf("== checks=%d fails=%d ==\n", checks, fails);
    return fails ? 1 : 0;
}
