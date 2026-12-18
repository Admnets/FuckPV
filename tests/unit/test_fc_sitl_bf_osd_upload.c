/* SPDX-License-Identifier: MIT */
/* test_fc_sitl_bf_osd_upload.c — T-078: загрузка OSD-шрифтов/стартовых
 * картинок через путь Betaflight Configurator (только betaflight-бэкенд).
 *
 * Проверяется:
 *  - стартовая картинка/логотип: коды глифов 0xA0..0xFF (24x4 = 96) и строка
 *    "V4.5.1" из osdCompleteInitialization() попадают в fc_osd_frame в режимах
 *    MAX7456 (VRAM) и MSP_DP (канва), затем сменяются элементами OSD;
 *  - путь Configurator: MSP_OSD_CHAR_WRITE (MSP v1, payload [addr, 54 Б]) ->
 *    displayWriteFontCharacter -> max7456WriteNvm -> NVM виртуального MAX7456;
 *    после fc_step буфер fc_osd_font() синхронизируется с NVM и font_rev
 *    увеличивается (детерминированно, вне fc_state_hash);
 *  - блок логотипа 0xA0..0xFF и все 256 глифов подряд без переполнений/сбоев;
 *  - частичная загрузка сохраняет остальные встроенные глифы (NVM стартует со
 *    встроенного шрифта); API fc_osd_upload_glyph не даёт двойного font_rev;
 *  - MSP_DP: API fc_osd_upload_glyph обновляет шрифт/font_rev;
 *  - fc_state_hash не зависит от загружаемого шрифта и MSP_OSD_CHAR_WRITE.
 */
#include "mt_api/fc_sitl.h"
#include "bf_host.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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

static fc_config make_cfg(uint8_t osd_mode) {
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
    c.osd.mode = osd_mode;
    c.osd.cols = (uint8_t)FC_OSD_COLS;
    c.osd.rows = (uint8_t)FC_OSD_ROWS;
    c.osd.video_system = (uint8_t)FC_VIDEO_PAL;
    c.osd.framerate_hz = 12u;
    c.bb.enabled = 0u;
    c.bb.device = (uint8_t)FC_BB_DEVICE_NONE;
    c.bb.flash_kb = 16384u;
    c.msp.enabled = 1u;
    c.msp.rx_ring = (uint16_t)FC_MSP_RX_RING_DEFAULT;
    c.msp.tx_ring = 32768u;
    c.rx.proto = (uint8_t)FC_RX_CRSF;
    c.rx.rate_hz = 250u;
    c.rx.channel_count = 16u;
    c.board.cell_count = 6u;
    c.board.motor_pole_pairs = 7u;
    c.board.gyro_spi_bus = 1u;
    c.board.osd_spi_bus = 2u;
    c.board.flash_spi_bus = 3u;
    c.board.flash_size_mb = 16u;
    c.bus.gyro_spi_hz = 24000000u;
    c.bus.osd_spi_hz = 10000000u;
    c.bus.flash_spi_hz = 24000000u;
    return c;
}

static fc_rc_input make_rc(void) {
    fc_rc_input r;
    memset(&r, 0, sizeof(r));
    for (int i = 0; i < 16; i++) r.rc_us[i] = 1500u;
    r.rc_us[2] = 1000u;
    r.rc_us[4] = 1000u;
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

static void step_ticks(fc_ctx* c, uint64_t* t, uint32_t n, fc_outputs* out) {
    fc_rc_input rc = make_rc();
    fc_set_rc(c, &rc);
    for (uint32_t i = 0; i < n; i++) {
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
    return 6u + plen;
}

typedef struct {
    uint8_t cmd;
    int error;
    uint8_t payload[256];
    size_t len;
} msp_reply_t;

static int msp_parse_v1(const uint8_t* buf, size_t len, msp_reply_t* out) {
    for (size_t i = 0; i + 6 <= len; i++) {
        if (buf[i] == '$' && buf[i + 1] == 'M' &&
            (buf[i + 2] == '>' || buf[i + 2] == '!')) {
            const size_t plen = buf[i + 3];
            const size_t flen = 6u + plen;
            if (i + flen > len) return 0;
            uint8_t crc = 0u;
            for (size_t k = i + 3; k < i + 5 + plen; k++) crc ^= buf[k];
            if (crc != buf[i + 5 + plen]) return -1;
            out->cmd = buf[i + 4];
            out->len = plen;
            out->error = (buf[i + 2] == '!') ? 1 : 0;
            if (plen) memcpy(out->payload, buf + i + 5, plen);
            return 1;
        }
    }
    return 0;
}

static int msp_call(fc_ctx* c, uint64_t* t, uint8_t cmd, const uint8_t* payload,
                    size_t plen, msp_reply_t* rep) {
    uint8_t req[6 + 80];
    const size_t rlen = msp_v1_request(cmd, payload, plen, req);
    if (fc_msp_rx(c, req, rlen) != rlen) return 0;
    fc_outputs out;
    memset(&out, 0, sizeof(out));
    fc_rc_input rc = make_rc();
    fc_set_rc(c, &rc);
    uint8_t rx[1024];
    size_t rxlen = 0u;
    for (int attempt = 0; attempt < 40; attempt++) {
        for (int k = 0; k < 20; k++) {
            fc_sensors s = make_sensors(*t);
            fc_step(c, &s, &out);
            (*t)++;
        }
        if (rxlen < sizeof(rx)) {
            rxlen += fc_msp_poll(c, rx + rxlen, sizeof(rx) - rxlen);
        }
        const int pr = msp_parse_v1(rx, rxlen, rep);
        if (pr > 0) return rep->cmd == cmd ? 1 : 0;
        if (pr < 0) return 0;
    }
    return 0;
}

static int msp_char_write(fc_ctx* c, uint64_t* t, uint8_t addr,
                          const uint8_t glyph[FC_OSD_GLYPH_BYTES]) {
    uint8_t payload[1 + FC_OSD_GLYPH_BYTES];
    payload[0] = addr;
    memcpy(payload + 1, glyph, FC_OSD_GLYPH_BYTES);
    msp_reply_t rep;
    memset(&rep, 0, sizeof(rep));
    if (!msp_call(c, t, 87u /* MSP_OSD_CHAR_WRITE */, payload,
                  sizeof(payload), &rep)) {
        return -1;
    }
    if (rep.error || rep.len != 0u) return -1;
    return 0;
}

static void fill_glyph(uint8_t glyph[FC_OSD_GLYPH_BYTES], uint32_t seed) {
    for (size_t i = 0; i < FC_OSD_GLYPH_BYTES; i++) {
        glyph[i] = (uint8_t)((i * 37u + seed * 53u + (seed >> 3)) & 0xFFu);
    }
}

static int frame_has_string(const fc_osd_frame* f, uint8_t row, int col,
                            const char* s) {
    const int n = (int)strlen(s);
    if (!f || row >= f->rows || col < 0 || col + n > f->cols) return 0;
    for (int i = 0; i < n; i++) {
        if (f->ch[row][col + i] != (uint8_t)s[i]) return 0;
    }
    return 1;
}

static int frame_count_codes_160_255(const fc_osd_frame* f) {
    if (!f) return 0;
    int n = 0;
    for (int y = 0; y < FC_OSD_ROWS; y++) {
        for (int x = 0; x < FC_OSD_COLS; x++) {
            if (f->ch[y][x] >= 160u) n++;
        }
    }
    return n;
}

/* --- стартовая картинка/логотип --- */
static void test_startup_logo(uint8_t mode, const char* name) {
    printf("-- стартовая картинка %s: коды 160..255 + V4.5.1 --\n", name);
    fc_config cfg = make_cfg(mode);
    fc_ctx* c = fc_create(&cfg, NULL);
    CHECK(c != NULL, "logo: create");
    if (!c) return;
    uint64_t t = 0;
    fc_outputs out;
    memset(&out, 0, sizeof(out));
    fc_rc_input rc = make_rc();
    fc_set_rc(c, &rc);

    int max_logo = 0;
    int version_seen = 0;
    uint32_t first_logo_tick = 0u;
    uint32_t logo_ticks = 0u;
    uint32_t rev_bumped = 0u;
    int frame_ok = 1;
    for (uint32_t i = 0; i < 64000u; i++) {
        fc_sensors s = make_sensors(t++);
        fc_step(c, &s, &out);
        const fc_osd_frame* f = fc_osd_get(c);
        if (!f || out.osd != f || f->mode != mode ||
            f->cols != FC_OSD_COLS || f->rows != FC_OSD_ROWS) {
            frame_ok = 0;
        }
        if (f && f->font_rev != 0u) rev_bumped = 1u;
        const int n = frame_count_codes_160_255(f);
        if (n > 0) {
            if (first_logo_tick == 0u) first_logo_tick = i;
            logo_ticks++;
        }
        if (n > max_logo) max_logo = n;
        if (f && frame_has_string(f, 8u, 20, "V4.5.1")) version_seen = 1;
    }
    /* В MAX7456 код 0xFF зарезервирован (END_STRING) и драйвер заменяет его
     * пробелом при выводе в VRAM — в кадре 95 глифов (0xA0..0xFE); в MSP_DP
     * передаются все 96 кодов (0xA0..0xFF). */
    const int expected_codes = (mode == (uint8_t)FC_OSD_MODE_MAX7456) ? 95 : 96;
    CHECK(frame_ok, "logo: frame metadata stable");
    CHECK(max_logo >= expected_codes,
          "logo: glyph codes 0xA0..0xFF in frame (MAX7456: 95, 0xFF->space)");
    CHECK(version_seen, "logo: V4.5.1 string in frame");
    CHECK(first_logo_tick < 32000u, "logo: appears within first 4 s (32k ticks)");
    CHECK(!rev_bumped, "logo: font_rev stays 0 (builtin font untouched)");
    printf("   logo: first_tick=%u logo_ticks=%u max_codes=%d\n",
           (unsigned)first_logo_tick, (unsigned)logo_ticks, max_logo);

    /* После стартового экрана логотип сменяется элементами OSD. */
    const fc_osd_frame* late = fc_osd_get(c);
    CHECK(late == NULL || frame_count_codes_160_255(late) < expected_codes,
          "logo: replaced by OSD elements later");
    fc_destroy(c);
}

/* --- путь Configurator: MSP_OSD_CHAR_WRITE -> драйвер -> NVM -> fc_osd_font --- */
static void test_msp_char_write_max7456(void) {
    printf("-- MSP_OSD_CHAR_WRITE (MAX7456): синхронизация NVM -> fc_osd_font/font_rev --\n");
    fc_config cfg = make_cfg((uint8_t)FC_OSD_MODE_MAX7456);
    fc_ctx* c = fc_create(&cfg, NULL);
    CHECK(c != NULL, "msp write: create");
    if (!c) return;
    uint64_t t = 0;
    fc_outputs out;
    memset(&out, 0, sizeof(out));
    step_ticks(c, &t, 1000u, &out);

    size_t fsz = 0u;
    const uint8_t* font = fc_osd_font(c, &fsz);
    CHECK(font != NULL && fsz == FC_OSD_FONT_BYTES, "msp write: font 13824");
    static uint8_t builtin[FC_OSD_FONT_BYTES];
    if (font) memcpy(builtin, font, sizeof(builtin));
    const fc_osd_frame* fr = fc_osd_get(c);
    CHECK(fr != NULL && fr->font_rev == 0u, "msp write: initial font_rev 0");

    /* NVM виртуального MAX7456 инициализирована встроенным шрифтом. */
    int nvm_init_ok = 1;
    uint8_t tmp[FC_OSD_GLYPH_BYTES];
    for (unsigned a = 0u; a < FC_OSD_GLYPH_COUNT; a++) {
        if (bf_host_vspi_osd_read_nvm((uint8_t)a, tmp) != 0 ||
            memcmp(tmp, builtin + (size_t)a * FC_OSD_GLYPH_BYTES,
                   FC_OSD_GLYPH_BYTES) != 0) {
            nvm_init_ok = 0;
            break;
        }
    }
    CHECK(nvm_init_ok, "msp write: virtual MAX7456 NVM initialized with builtin font");

    /* Один глиф: 0x41. */
    uint8_t glyph[FC_OSD_GLYPH_BYTES];
    fill_glyph(glyph, 0x41u);
    CHECK(msp_char_write(c, &t, 0x41u, glyph) == 0, "msp write: 0x41 ack");
    fr = fc_osd_get(c);
    CHECK(fr != NULL && fr->font_rev == 1u, "msp write: font_rev bumped to 1");
    font = fc_osd_font(c, &fsz);
    CHECK(font != NULL &&
          memcmp(font + (size_t)0x41u * FC_OSD_GLYPH_BYTES, glyph,
                 FC_OSD_GLYPH_BYTES) == 0,
          "msp write: fc_osd_font reflects uploaded 0x41");
    CHECK(font != NULL &&
          memcmp(font + (size_t)0x40u * FC_OSD_GLYPH_BYTES,
                 builtin + (size_t)0x40u * FC_OSD_GLYPH_BYTES,
                 FC_OSD_GLYPH_BYTES) == 0,
          "msp write: neighbouring glyph 0x40 intact");
    CHECK(bf_host_vspi_osd_read_nvm(0x41u, tmp) == 0 &&
          memcmp(tmp, glyph, FC_OSD_GLYPH_BYTES) == 0,
          "msp write: glyph stored in MAX7456 NVM");

    /* Повторная запись того же содержимого не меняет font_rev. */
    CHECK(msp_char_write(c, &t, 0x41u, glyph) == 0, "msp write: same glyph ack");
    fr = fc_osd_get(c);
    CHECK(fr != NULL && fr->font_rev == 1u,
          "msp write: identical glyph does not bump font_rev");
    step_ticks(c, &t, 200u, &out);
    fr = fc_osd_get(c);
    CHECK(fr != NULL && fr->font_rev == 1u,
          "msp write: no duplicate bump on subsequent steps");

    /* Блок стартовой картинки/логотипа 0xA0..0xFF (96 глифов). */
    int block_ok = 1;
    for (unsigned a = 0xA0u; a <= 0xFFu; a++) {
        uint8_t g[FC_OSD_GLYPH_BYTES];
        fill_glyph(g, 0x100u + a);
        if (msp_char_write(c, &t, (uint8_t)a, g) != 0) block_ok = 0;
    }
    CHECK(block_ok, "msp write: logo block 0xA0..0xFF (96 glyphs) accepted");
    fr = fc_osd_get(c);
    CHECK(fr != NULL && fr->font_rev == 1u + 96u,
          "msp write: font_rev incremented for logo block");
    font = fc_osd_font(c, &fsz);
    int block_font_ok = (font != NULL);
    for (unsigned a = 0xA0u; a <= 0xFFu && block_font_ok; a++) {
        uint8_t g[FC_OSD_GLYPH_BYTES];
        fill_glyph(g, 0x100u + a);
        if (memcmp(font + (size_t)a * FC_OSD_GLYPH_BYTES, g,
                   FC_OSD_GLYPH_BYTES) != 0) {
            block_font_ok = 0;
        }
    }
    CHECK(block_font_ok, "msp write: font buffer holds logo block glyphs");
    CHECK(font != NULL &&
          memcmp(font + (size_t)'0' * FC_OSD_GLYPH_BYTES,
                 builtin + (size_t)'0' * FC_OSD_GLYPH_BYTES,
                 FC_OSD_GLYPH_BYTES) == 0,
          "msp write: untouched ASCII glyphs preserved");
    fc_destroy(c);

    /* Все 256 глифов подряд (без переполнений/падений). */
    c = fc_create(&cfg, NULL);
    CHECK(c != NULL, "msp write all: create");
    if (c) {
        t = 0;
        memset(&out, 0, sizeof(out));
        step_ticks(c, &t, 1000u, &out);
        int all_ok = 1;
        for (unsigned a = 0u; a < FC_OSD_GLYPH_COUNT; a++) {
            uint8_t g[FC_OSD_GLYPH_BYTES];
            fill_glyph(g, 0x200u + a);
            if (msp_char_write(c, &t, (uint8_t)a, g) != 0) all_ok = 0;
        }
        CHECK(all_ok, "msp write all: 256 glyphs accepted");
        fr = fc_osd_get(c);
        CHECK(fr != NULL && fr->font_rev == 256u,
              "msp write all: font_rev 256");
        font = fc_osd_font(c, &fsz);
        int all_font_ok = (font != NULL && fsz == FC_OSD_FONT_BYTES);
        for (unsigned a = 0u; a < FC_OSD_GLYPH_COUNT && all_font_ok; a++) {
            uint8_t g[FC_OSD_GLYPH_BYTES];
            fill_glyph(g, 0x200u + a);
            if (memcmp(font + (size_t)a * FC_OSD_GLYPH_BYTES, g,
                       FC_OSD_GLYPH_BYTES) != 0) {
                all_font_ok = 0;
            }
        }
        CHECK(all_font_ok, "msp write all: font buffer matches all 256 glyphs");
        int nvm_all_ok = 1;
        for (unsigned a = 0u; a < FC_OSD_GLYPH_COUNT; a++) {
            uint8_t g[FC_OSD_GLYPH_BYTES];
            fill_glyph(g, 0x200u + a);
            if (bf_host_vspi_osd_read_nvm((uint8_t)a, tmp) != 0 ||
                memcmp(tmp, g, FC_OSD_GLYPH_BYTES) != 0) {
                nvm_all_ok = 0;
                break;
            }
        }
        CHECK(nvm_all_ok, "msp write all: NVM matches all 256 glyphs");
        fc_destroy(c);
    }
}

/* --- API fc_osd_upload_glyph и MSP_DP --- */
static void test_api_upload_and_mspdp(void) {
    printf("-- fc_osd_upload_glyph: MAX7456 (без двойного font_rev) и MSP_DP --\n");
    fc_config cfg = make_cfg((uint8_t)FC_OSD_MODE_MAX7456);
    fc_ctx* c = fc_create(&cfg, NULL);
    CHECK(c != NULL, "api max create");
    if (c) {
        uint64_t t = 0;
        fc_outputs out;
        memset(&out, 0, sizeof(out));
        step_ticks(c, &t, 200u, &out);
        uint8_t g[FC_OSD_GLYPH_BYTES];
        fill_glyph(g, 0x333u);
        CHECK(fc_osd_upload_glyph(c, 0x20u, g) == 0, "api max upload ok");
        CHECK(fc_osd_get(c)->font_rev == 1u, "api max: font_rev 1 immediately");
        uint8_t nvm[FC_OSD_GLYPH_BYTES];
        CHECK(bf_host_vspi_osd_read_nvm(0x20u, nvm) == 0 &&
              memcmp(nvm, g, sizeof(nvm)) == 0,
              "api max: glyph written to NVM via driver");
        step_ticks(c, &t, 200u, &out);
        CHECK(fc_osd_get(c)->font_rev == 1u,
              "api max: sync does not double-bump font_rev");
        uint8_t g2[FC_OSD_GLYPH_BYTES];
        fill_glyph(g2, 0x444u);
        CHECK(fc_osd_upload_glyph(c, 0x20u, g2) == 0, "api max upload #2 ok");
        CHECK(fc_osd_get(c)->font_rev == 2u, "api max: font_rev 2 after change");
        step_ticks(c, &t, 100u, &out);
        size_t fsz = 0u;
        const uint8_t* font = fc_osd_font(c, &fsz);
        CHECK(font != NULL &&
              memcmp(font + (size_t)0x20u * FC_OSD_GLYPH_BYTES, g2,
                     FC_OSD_GLYPH_BYTES) == 0,
              "api max: font reflects second upload");
        fc_destroy(c);
    }

    cfg = make_cfg((uint8_t)FC_OSD_MODE_MSP_DP);
    c = fc_create(&cfg, NULL);
    CHECK(c != NULL, "api dp create");
    if (c) {
        uint64_t t = 0;
        fc_outputs out;
        memset(&out, 0, sizeof(out));
        step_ticks(c, &t, 200u, &out);
        const fc_osd_frame* fr = fc_osd_get(c);
        CHECK(fr != NULL && fr->font_rev == 0u, "api dp: font_rev 0 initially");
        uint8_t g[FC_OSD_GLYPH_BYTES];
        fill_glyph(g, 0x555u);
        CHECK(fc_osd_upload_glyph(c, 0xA0u, g) == 0, "api dp upload ok");
        fr = fc_osd_get(c);
        CHECK(fr != NULL && fr->font_rev == 1u, "api dp: font_rev 1");
        size_t fsz = 0u;
        const uint8_t* font = fc_osd_font(c, &fsz);
        CHECK(font != NULL && fsz == FC_OSD_FONT_BYTES &&
              memcmp(font + (size_t)0xA0u * FC_OSD_GLYPH_BYTES, g,
                     FC_OSD_GLYPH_BYTES) == 0,
              "api dp: font reflects glyph 0xA0");
        uint8_t nvm[FC_OSD_GLYPH_BYTES];
        CHECK(bf_host_vspi_osd_read_nvm(0xA0u, nvm) != 0,
              "api dp: no MAX7456 NVM in MSP_DP mode");
        /* 256 API-загрузок подряд. */
        for (unsigned a = 0u; a < FC_OSD_GLYPH_COUNT; a++) {
            fill_glyph(g, 0x600u + a);
            CHECK(fc_osd_upload_glyph(c, (uint8_t)a, g) == 0,
                  "api dp upload 256");
        }
        fr = fc_osd_get(c);
        CHECK(fr != NULL && fr->font_rev == 1u + 256u,
              "api dp: font_rev 257 after 256 uploads");
        fc_destroy(c);
    }
}

/* --- fc_state_hash не зависит от содержимого загружаемого шрифта/MSP --- */
static uint64_t run_upload_hash(uint32_t seed) {
    fc_config cfg = make_cfg((uint8_t)FC_OSD_MODE_MAX7456);
    fc_ctx* c = fc_create(&cfg, NULL);
    if (!c) return 0u;
    uint64_t t = 0;
    fc_outputs out;
    memset(&out, 0, sizeof(out));
    step_ticks(c, &t, 1000u, &out);
    for (unsigned a = 0u; a < 8u; a++) {
        uint8_t g[FC_OSD_GLYPH_BYTES];
        fill_glyph(g, seed + a);
        (void)msp_char_write(c, &t, (uint8_t)(0x30u + a), g);
    }
    while (t < 8000u) {
        fc_sensors s = make_sensors(t++);
        fc_step(c, &s, &out);
    }
    const uint64_t h = fc_state_hash(c);
    fc_destroy(c);
    return h;
}

static void test_hash_independent_of_font(void) {
    printf("-- fc_state_hash не зависит от загружаемого шрифта/MSP_OSD_CHAR_WRITE --\n");
    const uint64_t h1 = run_upload_hash(0x700u);
    const uint64_t h2 = run_upload_hash(0x900u);
    CHECK(h1 != 0u && h2 != 0u, "hash font: non-zero");
    CHECK(h1 == h2, "hash font: identical hashes for different uploaded glyphs");
}

int main(void) {
    setvbuf(stdout, NULL, _IONBF, 0);
    printf("== fc_sitl_bf OSD font/upload test (Betaflight 4.5.1, T-078) ==\n");
    test_startup_logo((uint8_t)FC_OSD_MODE_MAX7456, "MAX7456");
    test_startup_logo((uint8_t)FC_OSD_MODE_MSP_DP, "MSP_DP");
    test_msp_char_write_max7456();
    test_api_upload_and_mspdp();
    test_hash_independent_of_font();
    printf("== checks=%d fails=%d ==\n", checks, fails);
    if (fails == 0) printf("ALL TESTS PASSED\n");
    return fails ? 1 : 0;
}
