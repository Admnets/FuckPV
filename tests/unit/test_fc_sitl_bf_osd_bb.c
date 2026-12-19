/* SPDX-License-Identifier: MIT */
/* test_fc_sitl_bf_osd_bb.c — desktop Betaflight 4.5.1: OSD MAX7456 и
 * Blackbox/W25Q128/flashfs (.bbl) поверх vSPI (T-012).
 *
 * Проверяется:
 *  - OSD NONE: NULL-кадр/шрифт; MAX7456: реальный рендер Betaflight (режим,
 *    батарея, таймер, RSSI) в VRAM виртуального MAX7456, seq/флаги, встроенный
 *    оригинальный шрифт 13824 Б (ASCII + OSD-символы, MIT), upload glyph
 *    (буфер + NVM MAX7456);
 *  - MSP DisplayPort: реальный displayport_msp.c (MSP_DISPLAYPORT-кадры через
 *    mspSerialPush на host-захват), канва 30x16, attr/флаги, переключение
 *    MAX7456 <-> MSP_DP через fc_reset;
 *  - W25Q128 capacity по cfg.bb.flash_kb (16384/8192/4096): JEDEC, размер
 *    flashfs, запись/чтение/erase на границе;
 *  - H Firmware date в .bbl детерминирована ("Dec 16 2026 00:00:00");
 *  - регистры MAX7456 через vSPI (OSDM=0x1B, STAT, CMAL/тип, RB0, VRAM
 *    DMAH/DMAL/DMDI/DMM, сброс VM0);
 *  - W25Q128 через vSPI: JEDEC 0xEF4018, status, page program/read,
 *    block/sector/chip erase;
 *  - Blackbox: arm+полёт -> .bbl поток (H Product/Field I/P/S),
 *    bb_chunk/bb_len/bb_bytes_written/bb_log_number, seek/erase/capacity,
 *    детерминизм 2x прогона (fc_state_hash, байты .bbl и OSD-кадр),
 *    0 аллокаций в тике, без NaN/крашей.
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

static fc_config make_cfg(uint8_t osd_mode, uint8_t video_sys, uint8_t bb_en,
                          uint32_t flash_kb, uint8_t sample_div, uint8_t high_res) {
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
    c.osd.video_system = video_sys;
    c.osd.framerate_hz = 12u;
    c.bb.enabled = bb_en;
    c.bb.device = 1u; /* FC_BB_DEVICE_FLASH */
    c.bb.sample_rate_div = sample_div;
    c.bb.high_resolution = high_res;
    c.bb.flash_kb = flash_kb;
    c.msp.rx_ring = (uint16_t)FC_MSP_RX_RING_DEFAULT;
    c.msp.tx_ring = (uint16_t)FC_MSP_TX_RING_DEFAULT;
    c.rx.proto = (uint8_t)FC_RX_CRSF;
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

static fc_rc_input make_rc(uint16_t thr, uint16_t aux) {
    fc_rc_input r;
    memset(&r, 0, sizeof(r));
    for (int i = 0; i < 16; i++) r.rc_us[i] = 1500u;
    r.rc_us[2] = thr;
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

static void step_ticks(fc_ctx* c, uint64_t* t, const fc_rc_input* rc,
                       uint32_t n, fc_outputs* out) {
    if (rc) fc_set_rc(c, rc);
    for (uint32_t i = 0; i < n; i++) {
        fc_sensors s = make_sensors(*t);
        fc_step(c, &s, out);
        (*t)++;
    }
}

static int outputs_finite(const fc_outputs* o) {
    for (int i = 0; i < 4; i++) {
        if (!isfinite(o->motor_cmd[i]) || !isfinite(o->motor_rpm[i])) return 0;
        if (o->motor_cmd[i] < 0.0f || o->motor_cmd[i] > 1.0f) return 0;
        if (o->dshot[i] > 2047u) return 0;
    }
    return isfinite(o->vbat_v) && isfinite(o->ibat_a);
}

static int glyph_nonzero(const uint8_t* glyph, size_t len) {
    for (size_t i = 0; i < len; i++) if (glyph[i] != 0u) return 1;
    return 0;
}

static int font_pixels_valid(const uint8_t* font, size_t len) {
    for (size_t i = 0; i < len; i++) {
        uint8_t b = font[i];
        for (int s = 0; s < 8; s += 2) {
            uint8_t code = (uint8_t)((b >> s) & 3u);
            if (code != 0u && code != 1u && code != 2u) return 0;
        }
    }
    return 1;
}

static int glyph_has_code(const uint8_t* glyph, size_t len, uint8_t want) {
    for (size_t i = 0; i < len; i++) {
        uint8_t b = glyph[i];
        for (int s = 0; s < 8; s += 2) {
            if (((b >> s) & 3u) == want) return 1;
        }
    }
    return 0;
}

static int glyph_all_code(const uint8_t* glyph, size_t len, uint8_t want) {
    for (size_t i = 0; i < len; i++) {
        uint8_t b = glyph[i];
        for (int s = 0; s < 8; s += 2) {
            if (((b >> s) & 3u) != want) return 0;
        }
    }
    return 1;
}

static int frame_has_string(const fc_osd_frame* f, uint8_t row, int col, const char* s) {
    int n = (int)strlen(s);
    if (!f || row >= f->rows || col + n > f->cols) return 0;
    for (int i = 0; i < n; i++) {
        if (f->ch[row][col + i] != (uint8_t)s[i]) return 0;
    }
    return 1;
}

static int frame_row_has_digit(const fc_osd_frame* f, uint8_t row) {
    if (!f || row >= FC_OSD_ROWS) return 0;
    for (int x = 0; x < FC_OSD_COLS; x++) {
        uint8_t ch = f->ch[row][x];
        if (ch >= (uint8_t)'0' && ch <= (uint8_t)'9') return 1;
    }
    return 0;
}

static int frame_row_has_colon(const fc_osd_frame* f, uint8_t row) {
    if (!f || row >= FC_OSD_ROWS) return 0;
    for (int x = 0; x < FC_OSD_COLS; x++) {
        if (f->ch[row][x] == (uint8_t)':') return 1;
    }
    return 0;
}

static const uint8_t* find_bytes(const uint8_t* hay, size_t n, const char* needle) {
    const size_t m = strlen(needle);
    if (m == 0 || n < m) return NULL;
    for (size_t i = 0; i + m <= n; i++) {
        if (memcmp(&hay[i], needle, m) == 0) return &hay[i];
    }
    return NULL;
}

static int arm_sequence(fc_ctx* c, uint64_t* t, fc_outputs* out) {
    fc_rc_input rc = make_rc(1000u, 1000u);
    step_ticks(c, t, &rc, 5000u, out);
    rc = make_rc(1000u, 2000u);
    step_ticks(c, t, &rc, 500u, out);
    rc = make_rc(1600u, 2000u);
    step_ticks(c, t, &rc, 500u, out);
    return out->flight_mode == (uint8_t)FC_FLIGHT_MODE_ARMED;
}

/* --------------------------------------------------------------------- */
/* OSD                                                                   */
/* --------------------------------------------------------------------- */

static void test_osd_none(void) {
    printf("-- OSD NONE: NULL-кадр и шрифт --\n");
    fc_config cfg = make_cfg((uint8_t)FC_OSD_MODE_NONE, (uint8_t)FC_VIDEO_PAL, 0u, 16384u, 4u, 1u);
    fc_ctx* c = fc_create(&cfg, NULL);
    CHECK(c != NULL, "osd none create");
    if (!c) return;
    CHECK(fc_osd_get(c) == NULL, "osd none: fc_osd_get NULL");
    size_t sz = 123u;
    CHECK(fc_osd_font(c, &sz) == NULL, "osd none: fc_osd_font NULL");
    CHECK(sz == 0u, "osd none: font size 0");
    uint64_t t = 0;
    fc_outputs out;
    memset(&out, 0, sizeof(out));
    fc_rc_input rc = make_rc(1000u, 1000u);
    step_ticks(c, &t, &rc, 20u, &out);
    CHECK(out.osd == NULL, "osd none: out.osd NULL");
    CHECK(out.osd_seq == 0u, "osd none: osd_seq 0");
    fc_destroy(c);
}

static void test_osd_max7456_basic(void) {
    printf("-- OSD MAX7456: кадр/шрифт/upload glyph/NVM --\n");
    fc_config cfg = make_cfg((uint8_t)FC_OSD_MODE_MAX7456, (uint8_t)FC_VIDEO_PAL, 0u, 16384u, 4u, 1u);
    fc_ctx* c = fc_create(&cfg, NULL);
    CHECK(c != NULL, "osd max7456 create");
    if (!c) return;
    const fc_osd_frame* f = fc_osd_get(c);
    CHECK(f != NULL, "osd max7456: frame non-null");
    if (f) {
        CHECK(f->mode == (uint8_t)FC_OSD_MODE_MAX7456, "osd max7456: mode");
        CHECK(f->cols == FC_OSD_COLS && f->rows == FC_OSD_ROWS, "osd max7456: 30x16");
        CHECK((f->flags & FC_OSD_FLAG_PAL) != 0u, "osd max7456: PAL flag");
        CHECK((f->flags & FC_OSD_FLAG_LOS) == 0u, "osd max7456: no LOS");
    }
    size_t fsz = 0u;
    const uint8_t* font = fc_osd_font(c, &fsz);
    CHECK(font != NULL, "osd max7456: font non-null");
    CHECK(fsz == FC_OSD_FONT_BYTES && fsz == 13824u, "osd max7456: font 13824 bytes");
    CHECK(font != NULL && glyph_has_code(font, fsz, 2u),
          "osd max7456: builtin font has white strokes (code 2)");
    CHECK(font != NULL && glyph_all_code(font + (size_t)' ' * FC_OSD_GLYPH_BYTES,
                                         FC_OSD_GLYPH_BYTES, 1u),
          "osd max7456: space glyph fully transparent (code 1)");
    CHECK(font != NULL && glyph_has_code(font + (size_t)'0' * FC_OSD_GLYPH_BYTES,
                                         FC_OSD_GLYPH_BYTES, 2u) &&
          glyph_has_code(font + (size_t)'1' * FC_OSD_GLYPH_BYTES, FC_OSD_GLYPH_BYTES, 2u) &&
          glyph_has_code(font + (size_t)'A' * FC_OSD_GLYPH_BYTES, FC_OSD_GLYPH_BYTES, 2u) &&
          glyph_has_code(font + (size_t)'a' * FC_OSD_GLYPH_BYTES, FC_OSD_GLYPH_BYTES, 2u) &&
          glyph_has_code(font + 0x01u * FC_OSD_GLYPH_BYTES, FC_OSD_GLYPH_BYTES, 2u),
          "osd max7456: digits/letters/OSD symbol glyphs have white strokes (code 2)");
    CHECK(font != NULL &&
          memcmp(font + (size_t)'0' * FC_OSD_GLYPH_BYTES,
                 font + (size_t)'1' * FC_OSD_GLYPH_BYTES, FC_OSD_GLYPH_BYTES) != 0,
          "osd max7456: font glyphs distinct (0 vs 1)");
    CHECK(font != NULL && font_pixels_valid(font, fsz),
          "osd max7456: glyph MAX7456 pixel codes 0/1/2 only (no 3)");
    CHECK(font != NULL &&
          glyph_has_code(font, fsz, 1u) &&
          glyph_has_code(font, fsz, 0u) &&
          glyph_has_code(font, fsz, 2u),
          "osd max7456: font has transparent (1), outline (0) and white (2) pixels");
    CHECK(font != NULL &&
          glyph_has_code(font + (size_t)'A' * FC_OSD_GLYPH_BYTES,
                         FC_OSD_GLYPH_BYTES, 2u) &&
          glyph_has_code(font + (size_t)'A' * FC_OSD_GLYPH_BYTES,
                         FC_OSD_GLYPH_BYTES, 0u) &&
          glyph_has_code(font + (size_t)'A' * FC_OSD_GLYPH_BYTES,
                         FC_OSD_GLYPH_BYTES, 1u) &&
          glyph_has_code(font + (size_t)'0' * FC_OSD_GLYPH_BYTES,
                         FC_OSD_GLYPH_BYTES, 2u) &&
          glyph_has_code(font + (size_t)'0' * FC_OSD_GLYPH_BYTES,
                         FC_OSD_GLYPH_BYTES, 0u) &&
          glyph_has_code(font + (size_t)'0' * FC_OSD_GLYPH_BYTES,
                         FC_OSD_GLYPH_BYTES, 1u),
          "osd max7456: 'A'/'0' glyphs contain white 2, outline 0, transparent 1");
    size_t fsz2 = 0u;
    const uint8_t* font2 = fc_osd_font(c, &fsz2);
    CHECK(font != NULL && font2 == font && fsz2 == fsz, "osd max7456: font pointer/size deterministic");
    static uint8_t font_copy[FC_OSD_FONT_BYTES];
    if (font) memcpy(font_copy, font, fsz);

    uint8_t glyph[FC_OSD_GLYPH_BYTES];
    for (size_t i = 0; i < sizeof(glyph); i++) glyph[i] = (uint8_t)(i * 3u + 1u);
    uint8_t glyph_40[FC_OSD_GLYPH_BYTES];
    if (font) memcpy(glyph_40, font + 0x40u * FC_OSD_GLYPH_BYTES, sizeof(glyph_40));
    const uint32_t rev0 = f ? f->font_rev : 0u;
    CHECK(fc_osd_upload_glyph(c, 0x41u, glyph) == 0, "upload glyph returns 0");
    f = fc_osd_get(c);
    CHECK(f != NULL && f->font_rev == rev0 + 1u, "upload glyph bumps font_rev");
    CHECK(font != NULL && memcmp(&font[0x41u * FC_OSD_GLYPH_BYTES], glyph, sizeof(glyph)) == 0,
          "upload glyph copied into font buffer");
    CHECK(font != NULL && memcmp(&font[0x40u * FC_OSD_GLYPH_BYTES], glyph_40, sizeof(glyph_40)) == 0,
          "other glyph untouched");
    uint8_t nvm[54];
    memset(nvm, 0, sizeof(nvm));
    CHECK(bf_host_vspi_osd_read_nvm(0x41u, nvm) == 0, "read MAX7456 NVM hook");
    CHECK(memcmp(nvm, glyph, sizeof(glyph)) == 0, "glyph written to MAX7456 NVM via driver");
    /* Детерминизм шрифта между независимыми экземплярами (снимок до upload). */
    {
        fc_destroy(c);
        fc_ctx* c2 = fc_create(&cfg, NULL);
        size_t fsz3 = 0u;
        const uint8_t* font3 = fc_osd_font(c2, &fsz3);
        CHECK(font3 != NULL && fsz3 == fsz && memcmp(font3, font_copy, fsz) == 0,
              "osd max7456: builtin font deterministic across contexts");
        fc_destroy(c2);
    }
}

static void test_osd_max7456_registers(void) {
    printf("-- MAX7456 регистры через vSPI --\n");
    fc_config cfg = make_cfg((uint8_t)FC_OSD_MODE_MAX7456, (uint8_t)FC_VIDEO_PAL, 0u, 16384u, 4u, 1u);
    fc_ctx* c = fc_create(&cfg, NULL);
    CHECK(c != NULL, "max7456 reg create");
    if (!c) return;
    uint8_t v = 0u;
    CHECK(bf_host_vspi_osd_read_reg(0x0Cu, &v) == 0 && v == 0x1Bu, "OSDM reads 0x1B");
    CHECK(bf_host_vspi_osd_read_reg(0xA0u, &v) == 0 && (v & 0x01u) != 0u && (v & 0x06u) == 0u,
          "STAT PAL set, NTSC/LOS clear");
    CHECK(bf_host_vspi_osd_read_reg(0x0Au, &v) == 0 && (v & 0x40u) == 0u, "CMAL CA8=0 -> MAX7456 type");
    CHECK(bf_host_vspi_osd_write_reg(0x10u, 0x0Au) == 0, "write RB0");
    CHECK(bf_host_vspi_osd_read_reg(0x10u, &v) == 0 && v == 0x0Au, "read RB0 back");
    CHECK(bf_host_vspi_osd_write_reg(0x10u, 0x33u) == 0, "write RB0 #2");
    CHECK(bf_host_vspi_osd_read_reg(0x10u, &v) == 0 && v == 0x33u, "read RB0 back #2");

    bf_host_osd_info before;
    bf_host_osd_info_get(&before);
    CHECK(before.present && before.detected, "MAX7456 present/detected");
    CHECK(before.vram[0] == 0x20u, "VRAM init spaces");
    CHECK(bf_host_vspi_osd_write_reg(0x04u, 0x01u) == 0, "DMM auto-inc");
    CHECK(bf_host_vspi_osd_write_reg(0x05u, 0x00u) == 0, "DMAH 0");
    CHECK(bf_host_vspi_osd_write_reg(0x06u, 0x00u) == 0, "DMAL 0");
    CHECK(bf_host_vspi_osd_write_reg(0x07u, (uint8_t)'H') == 0, "DMDI H");
    CHECK(bf_host_vspi_osd_write_reg(0x07u, (uint8_t)'i') == 0, "DMDI i");
    CHECK(bf_host_vspi_osd_write_reg(0x07u, 0xFFu) == 0, "DMDI END_STRING");
    bf_host_osd_info after;
    bf_host_osd_info_get(&after);
    CHECK(after.vram[0] == (uint8_t)'H', "VRAM[0] via DMAH/DMAL/DMDI auto-inc");
    CHECK(after.vram[1] == (uint8_t)'i', "VRAM[1] auto-inc");
    CHECK(after.vram[2] == 0x20u, "END_STRING stops write");
    CHECK(after.reg_writes > before.reg_writes, "reg write counter grows");
    CHECK(bf_host_vspi_osd_read_burst(0x10u, &v, 1) == 0, "read burst helper");

    CHECK(bf_host_vspi_osd_write_reg(0x00u, 0x02u) == 0, "VM0 soft reset");
    CHECK(bf_host_vspi_osd_read_reg(0x00u, &v) == 0 && v == 0u, "VM0 reset bit self-clears");
    bf_host_osd_info reset_info;
    bf_host_osd_info_get(&reset_info);
    CHECK(reset_info.vram[0] == 0x20u, "soft reset clears VRAM to spaces");
    fc_destroy(c);
}

static void test_osd_flags_ntsc_and_mspdp(void) {
    printf("-- OSD LOS/NTSC/MSP_DP --\n");
    /* LOS */
    {
        fc_config cfg = make_cfg((uint8_t)FC_OSD_MODE_MAX7456, (uint8_t)FC_VIDEO_PAL, 0u, 16384u, 4u, 1u);
        cfg.osd.los = 1u;
        fc_ctx* c = fc_create(&cfg, NULL);
        CHECK(c != NULL, "los create");
        if (c) {
            uint64_t t = 0;
            fc_outputs out;
            memset(&out, 0, sizeof(out));
            fc_rc_input rc = make_rc(1000u, 1000u);
            step_ticks(c, &t, &rc, 5u, &out);
            const fc_osd_frame* f = fc_osd_get(c);
            CHECK(f != NULL && (f->flags & FC_OSD_FLAG_LOS) != 0u, "frame LOS flag");
            CHECK((out.status_flags & FC_STATUS_OSD_LOS) != 0u, "status OSD_LOS bit");
            uint8_t stat = 0u;
            CHECK(bf_host_vspi_osd_read_reg(0xA0u, &stat) == 0 && (stat & 0x04u) != 0u,
                  "MAX7456 STAT LOS bit");
            fc_destroy(c);
        }
    }
    /* NTSC */
    {
        fc_config cfg = make_cfg((uint8_t)FC_OSD_MODE_MAX7456, (uint8_t)FC_VIDEO_NTSC, 0u, 16384u, 4u, 1u);
        fc_ctx* c = fc_create(&cfg, NULL);
        CHECK(c != NULL, "ntsc create");
        if (c) {
            uint64_t t = 0;
            fc_outputs out;
            memset(&out, 0, sizeof(out));
            fc_rc_input rc = make_rc(1000u, 1000u);
            step_ticks(c, &t, &rc, 5u, &out);
            const fc_osd_frame* f = fc_osd_get(c);
            CHECK(f != NULL && f->rows == 13u && f->cols == 30u, "NTSC frame rows 13");
            CHECK(f != NULL && (f->flags & FC_OSD_FLAG_PAL) == 0u, "NTSC: PAL flag clear");
            uint8_t stat = 0u;
            CHECK(bf_host_vspi_osd_read_reg(0xA0u, &stat) == 0 && (stat & 0x02u) != 0u &&
                  (stat & 0x01u) == 0u, "MAX7456 STAT NTSC");
            fc_destroy(c);
        }
    }
    /* MSP DisplayPort: реальный displayport_msp.c -> MSP_DISPLAYPORT-кадры */
    {
        fc_config cfg = make_cfg((uint8_t)FC_OSD_MODE_MSP_DP, (uint8_t)FC_VIDEO_PAL, 0u, 16384u, 4u, 1u);
        fc_ctx* c = fc_create(&cfg, NULL);
        CHECK(c != NULL, "msp dp create");
        if (c) {
            uint64_t t = 0;
            fc_outputs out;
            memset(&out, 0, sizeof(out));
            fc_rc_input rc = make_rc(1000u, 1000u);
            step_ticks(c, &t, &rc, 10u, &out);
            const fc_osd_frame* f = fc_osd_get(c);
            CHECK(f != NULL, "msp dp: frame non-null");
            if (f) {
                CHECK(f->mode == (uint8_t)FC_OSD_MODE_MSP_DP, "msp dp: mode");
                CHECK(f->cols == FC_OSD_COLS && f->rows == FC_OSD_ROWS, "msp dp: 30x16");
                CHECK((f->flags & FC_OSD_FLAG_PAL) != 0u, "msp dp: PAL flag");
                CHECK((f->flags & FC_OSD_FLAG_HD) == 0u, "msp dp: HD flag clear");
            }
            CHECK(out.osd == f, "msp dp: out.osd points to frame");
            bf_host_osd_info info;
            bf_host_osd_info_get(&info);
            CHECK(info.dp_active == 1u, "msp dp: host capture active");
            CHECK(info.dp_frames > 0u && info.dp_write_strings > 0u,
                  "msp dp: real displayport_msp frames (draw/write_string)");
            CHECK(info.dp_bad_frames == 0u, "msp dp: no malformed MSP frames");
            size_t fsz = 0u;
            const uint8_t* font = fc_osd_font(c, &fsz);
            CHECK(font != NULL && fsz == FC_OSD_FONT_BYTES &&
                  glyph_has_code(font, fsz, 2u) && font_pixels_valid(font, fsz),
                  "msp dp: font 13824 valid (codes 0/1/2, white present)");

            CHECK(arm_sequence(c, &t, &out), "msp dp: armed");
            rc = make_rc(1600u, 2000u);
            fc_set_rc(c, &rc);
            int saw_nonzero = 0, saw_letter = 0, saw_digit = 0, saw_colon = 0;
            int saw_air = 0, attr_ok = 1, frame_ok = 1;
            for (uint32_t i = 0; i < 120000u; i++) {
                fc_sensors s = make_sensors(t++);
                fc_step(c, &s, &out);
                if ((i % 50u) != 0u) continue;
                f = fc_osd_get(c);
                if (!f || out.osd != f || f->mode != (uint8_t)FC_OSD_MODE_MSP_DP ||
                    f->cols != FC_OSD_COLS || f->rows != FC_OSD_ROWS ||
                    (f->flags & FC_OSD_FLAG_PAL) == 0u) {
                    frame_ok = 0;
                    continue;
                }
                for (int y = 0; y < FC_OSD_ROWS; y++) {
                    for (int x = 0; x < FC_OSD_COLS; x++) {
                        uint8_t ch = f->ch[y][x];
                        uint8_t at = f->attr[y][x];
                        if (ch != 0u) saw_nonzero = 1;
                        if ((ch >= (uint8_t)'A' && ch <= (uint8_t)'Z') ||
                            (ch >= (uint8_t)'a' && ch <= (uint8_t)'z')) saw_letter = 1;
                        if (ch >= (uint8_t)'0' && ch <= (uint8_t)'9') saw_digit = 1;
                        if (ch == (uint8_t)':') saw_colon = 1;
                        if ((at & FC_OSD_ATTR_VERSION) != 0u ||
                            (at & (uint8_t)(~0x43u & 0xFFu)) != 0u) attr_ok = 0;
                    }
                }
                if (frame_has_string(f, 1u, 1, "AIR")) saw_air = 1;
            }
            CHECK(frame_ok, "msp dp live: frame metadata/flags stable");
            CHECK(saw_nonzero, "msp dp live: canvas contains non-space chars");
            CHECK(saw_letter, "msp dp live: letters rendered (flight mode)");
            CHECK(saw_digit, "msp dp live: digits rendered (battery/timer)");
            CHECK(saw_colon, "msp dp live: timer colon rendered");
            CHECK(saw_air, "msp dp live: row 1 shows AIR (OSD_FLYMODE)");
            CHECK(attr_ok, "msp dp live: attr layout (bit7=0, bit6 blink, bits1:0 font)");
            bf_host_osd_info_get(&info);
            CHECK(info.dp_bad_frames == 0u && info.dp_frames > 10u,
                  "msp dp live: many valid MSP_DP frames, none malformed");
            const uint32_t seq0 = out.osd_seq;
            step_ticks(c, &t, &rc, 4005u, &out);
            CHECK(out.osd_seq > seq0, "msp dp: seq changes on 2Hz blink phase");
            fc_destroy(c);
        }

        /* Детерминизм кадра MSP_DP между двумя независимыми прогонами
         * (Betaflight-бэкенд глобальный: экземпляры только последовательно). */
        fc_osd_frame frame_a;
        int have_a = 0;
        memset(&frame_a, 0, sizeof(frame_a));
        for (int run = 0; run < 2; run++) {
            fc_ctx* cx = fc_create(&cfg, NULL);
            CHECK(cx != NULL, "msp dp det: create");
            if (!cx) continue;
            uint64_t tx = 0;
            fc_outputs ox;
            memset(&ox, 0, sizeof(ox));
            fc_rc_input rc0 = make_rc(1000u, 1000u);
            CHECK(arm_sequence(cx, &tx, &ox), "msp dp det: armed");
            rc0 = make_rc(1600u, 2000u);
            fc_set_rc(cx, &rc0);
            step_ticks(cx, &tx, &rc0, 20000u, &ox);
            const fc_osd_frame* fx = fc_osd_get(cx);
            CHECK(fx != NULL, "msp dp det: frame");
            if (fx) {
                if (run == 0) {
                    frame_a = *fx;
                    have_a = 1;
                    CHECK(glyph_nonzero(&fx->ch[0][0], sizeof(fx->ch)),
                          "msp dp det: frame has rendered content");
                } else if (have_a) {
                    CHECK(memcmp(frame_a.ch, fx->ch, sizeof(fx->ch)) == 0 &&
                          memcmp(frame_a.attr, fx->attr, sizeof(fx->attr)) == 0 &&
                          frame_a.seq == fx->seq && frame_a.flags == fx->flags &&
                          frame_a.mode == fx->mode && frame_a.cols == fx->cols &&
                          frame_a.rows == fx->rows,
                          "msp dp det: identical frame across runs");
                }
            }
            fc_destroy(cx);
        }
    }
    /* NTSC MSP_DP: 30x13, PAL flag clear */
    {
        fc_config cfg = make_cfg((uint8_t)FC_OSD_MODE_MSP_DP, (uint8_t)FC_VIDEO_NTSC, 0u, 16384u, 4u, 1u);
        fc_ctx* c = fc_create(&cfg, NULL);
        CHECK(c != NULL, "msp dp ntsc create");
        if (c) {
            uint64_t t = 0;
            fc_outputs out;
            memset(&out, 0, sizeof(out));
            fc_rc_input rc = make_rc(1000u, 1000u);
            step_ticks(c, &t, &rc, 50u, &out);
            const fc_osd_frame* f = fc_osd_get(c);
            CHECK(f != NULL && f->rows == 13u && f->cols == 30u, "msp dp ntsc: 30x13");
            CHECK(f != NULL && (f->flags & FC_OSD_FLAG_PAL) == 0u, "msp dp ntsc: PAL clear");
            fc_destroy(c);
        }
    }
}

static void test_osd_mode_switch(void) {
    printf("-- переключение MAX7456 <-> MSP_DP (fc_reset) --\n");
    fc_config cfg_max = make_cfg((uint8_t)FC_OSD_MODE_MAX7456, (uint8_t)FC_VIDEO_PAL, 0u, 16384u, 4u, 1u);
    fc_config cfg_dp = make_cfg((uint8_t)FC_OSD_MODE_MSP_DP, (uint8_t)FC_VIDEO_PAL, 0u, 16384u, 4u, 1u);
    fc_ctx* c = fc_create(&cfg_max, NULL);
    CHECK(c != NULL, "switch create");
    if (!c) return;
    uint64_t t = 0;
    fc_outputs out;
    memset(&out, 0, sizeof(out));
    fc_rc_input rc = make_rc(1000u, 1000u);
    step_ticks(c, &t, &rc, 200u, &out);
    const fc_osd_frame* f = fc_osd_get(c);
    CHECK(f != NULL && f->mode == (uint8_t)FC_OSD_MODE_MAX7456, "switch: start MAX7456");
    bf_host_osd_info info;
    bf_host_osd_info_get(&info);
    CHECK(info.present == 1u && info.dp_active == 0u, "switch: MAX7456 model active");

    fc_reset(c, &cfg_dp);
    step_ticks(c, &t, &rc, 400u, &out);
    f = fc_osd_get(c);
    CHECK(f != NULL && f->mode == (uint8_t)FC_OSD_MODE_MSP_DP &&
          f->cols == FC_OSD_COLS && f->rows == FC_OSD_ROWS, "switch: MAX7456 -> MSP_DP");
    bf_host_osd_info_get(&info);
    CHECK(info.dp_active == 1u && info.dp_frames > 0u, "switch: MSP_DP capture active");

    fc_reset(c, &cfg_max);
    step_ticks(c, &t, &rc, 200u, &out);
    f = fc_osd_get(c);
    CHECK(f != NULL && f->mode == (uint8_t)FC_OSD_MODE_MAX7456 &&
          f->cols == FC_OSD_COLS && f->rows == FC_OSD_ROWS, "switch: MSP_DP -> MAX7456");
    bf_host_osd_info_get(&info);
    CHECK(info.dp_active == 0u, "switch: MSP_DP capture cleared");
    size_t fsz = 0u;
    const uint8_t* font = fc_osd_font(c, &fsz);
    CHECK(font != NULL && fsz == FC_OSD_FONT_BYTES &&
          glyph_has_code(font, fsz, 2u) && font_pixels_valid(font, fsz),
          "switch: builtin font intact");
    fc_destroy(c);
}

static void test_osd_live_render(void) {
    printf("-- OSD MAX7456 живой рендер Betaflight (режим/батарея/таймер/RSSI) --\n");
    fc_config cfg = make_cfg((uint8_t)FC_OSD_MODE_MAX7456, (uint8_t)FC_VIDEO_PAL, 0u, 16384u, 4u, 1u);
    fc_ctx* c = fc_create(&cfg, NULL);
    CHECK(c != NULL, "osd live create");
    if (!c) return;
    uint64_t t = 0;
    fc_outputs out;
    memset(&out, 0, sizeof(out));
    CHECK(arm_sequence(c, &t, &out), "osd live: armed");
    fc_rc_input rc = make_rc(1600u, 2000u);
    fc_set_rc(c, &rc);

    int saw_nonzero = 0;
    int saw_letter = 0;
    int saw_digit = 0;
    int saw_colon = 0;
    int saw_mode_row = 0;
    int saw_volt_row = 0;
    int saw_full_frame = 0;
    int finite_ok = 1;
    uint32_t seq_changes = 0u;
    uint32_t last_seq = out.osd_seq;
    uint32_t max_nonzero = 0u;

    for (uint32_t i = 0; i < 200000u; i++) {
        fc_sensors s = make_sensors(t++);
        fc_step(c, &s, &out);
        if ((i % 25u) != 0u) continue;
        if (!outputs_finite(&out)) finite_ok = 0;
        if (out.osd_seq != last_seq) {
            seq_changes++;
            last_seq = out.osd_seq;
        }
        const fc_osd_frame* f = fc_osd_get(c);
        if (!f) continue;
        uint32_t nz = 0u;
        for (int y = 0; y < FC_OSD_ROWS; y++) {
            for (int x = 0; x < FC_OSD_COLS; x++) {
                uint8_t ch = f->ch[y][x];
                if (ch != 0u) nz++;
                if ((ch >= (uint8_t)'A' && ch <= (uint8_t)'Z') ||
                    (ch >= (uint8_t)'a' && ch <= (uint8_t)'z')) saw_letter = 1;
                if (ch >= (uint8_t)'0' && ch <= (uint8_t)'9') saw_digit = 1;
                if (ch == (uint8_t)':') saw_colon = 1;
            }
        }
        if (nz > max_nonzero) max_nonzero = nz;
        if (nz > 0u) saw_nonzero = 1;
        if (frame_has_string(f, 1u, 1, "AIR")) saw_mode_row = 1;
        if (frame_row_has_digit(f, 2u)) saw_volt_row = 1;
        if (frame_has_string(f, 1u, 1, "AIR") && frame_row_has_digit(f, 2u) &&
            frame_row_has_colon(f, 3u)) {
            saw_full_frame = 1;
        }
        if (f->mode != (uint8_t)FC_OSD_MODE_MAX7456 || f->cols != FC_OSD_COLS ||
            f->rows != FC_OSD_ROWS || (f->flags & FC_OSD_FLAG_PAL) == 0u ||
            out.osd != f) {
            finite_ok = 0;
        }
    }
    CHECK(finite_ok, "osd live: outputs finite, out.osd == fc_osd_get");
    CHECK(saw_nonzero, "osd live: frame contains non-zero BF chars");
    CHECK(saw_letter, "osd live: letters rendered (flight mode)");
    CHECK(saw_digit, "osd live: digits rendered (battery/timer/RSSI)");
    CHECK(saw_colon, "osd live: timer colon rendered");
    CHECK(saw_mode_row, "osd live: row 1 shows AIR (OSD_FLYMODE)");
    CHECK(saw_volt_row, "osd live: row 2 shows battery voltage digits");
    CHECK(saw_full_frame, "osd live: complete frame with mode+battery+timer");
    CHECK(seq_changes >= 3u, "osd live: seq changes during flight");
    CHECK(max_nonzero > 10u, "osd live: frame substantially filled");
    (void)max_nonzero;
    fc_destroy(c);
}

/* --------------------------------------------------------------------- */
/* W25Q128 / Blackbox                                                    */
/* --------------------------------------------------------------------- */

static void test_flash_vspi_registers(void) {
    printf("-- W25Q128 vSPI: JEDEC/status/page program/read/erase --\n");
    fc_config cfg = make_cfg((uint8_t)FC_OSD_MODE_NONE, (uint8_t)FC_VIDEO_PAL, 1u, 16384u, 4u, 1u);
    fc_ctx* c = fc_create(&cfg, NULL);
    CHECK(c != NULL, "flash reg create");
    if (!c) return;
    CHECK(bf_host_flash_size_bytes() == 16u * 1024u * 1024u, "W25Q128 16 MiB model");

    uint8_t tx[12], rx[12];
    memset(rx, 0, sizeof(rx));
    tx[0] = 0x9Fu; tx[1] = 0u; tx[2] = 0u; tx[3] = 0u;
    CHECK(bf_host_flash_raw_cmd(tx, rx, 4) == 0, "RDID raw cmd");
    CHECK(rx[1] == 0xEFu && rx[2] == 0x40u && rx[3] == 0x18u, "JEDEC ID 0xEF4018");

    uint8_t stx[2] = { 0x05u, 0x00u };
    uint8_t srx[2] = { 0xFFu, 0xFFu };
    CHECK(bf_host_flash_raw_cmd(stx, srx, 2) == 0 && srx[1] == 0x00u, "status WIP=0");

    uint8_t wel[1] = { 0x06u };
    CHECK(bf_host_flash_raw_cmd(wel, NULL, 1) == 0, "write enable");
    uint8_t pg[8] = { 0x02u, 0x00u, 0x08u, 0x00u, 0xDEu, 0xADu, 0xBEu, 0xEFu };
    CHECK(bf_host_flash_raw_cmd(pg, NULL, 8) == 0, "page program");
    uint8_t rd_cmd[4] = { 0x03u, 0x00u, 0x08u, 0x00u };
    uint8_t rd_dummy[4] = { 0u, 0u, 0u, 0u };
    uint8_t rd_rx[4] = { 0u, 0u, 0u, 0u };
    CHECK(bf_host_flash_raw_cmd2(rd_cmd, 4, rd_dummy, rd_rx, 4) == 0, "read raw cmd");
    CHECK(rd_rx[0] == 0xDEu && rd_rx[1] == 0xADu && rd_rx[2] == 0xBEu && rd_rx[3] == 0xEFu,
          "read back programmed bytes");
    /* соседний байт не тронут (0xFF) */
    uint8_t rd_cmd2[4] = { 0x03u, 0x00u, 0x08u, 0x10u };
    uint8_t rd_rx2[1] = { 0u };
    uint8_t rd_d2[1] = { 0u };
    CHECK(bf_host_flash_raw_cmd2(rd_cmd2, 4, rd_d2, rd_rx2, 1) == 0 && rd_rx2[0] == 0xFFu,
          "erased neighbour is 0xFF");

    /* 64KB block erase 0xD8 (команда m25p16 SECTOR_ERASE) */
    uint8_t be[4] = { 0xD8u, 0x00u, 0x00u, 0x00u };
    CHECK(bf_host_flash_raw_cmd(be, NULL, 4) == 0, "64KB block erase");
    uint8_t rd_rx3[4] = { 0u, 0u, 0u, 0u };
    CHECK(bf_host_flash_raw_cmd2(rd_cmd, 4, rd_dummy, rd_rx3, 4) == 0, "read after block erase");
    CHECK(rd_rx3[0] == 0xFFu && rd_rx3[3] == 0xFFu, "block erased to 0xFF");

    /* 4KB sector erase 0x20 */
    uint8_t pg2[8] = { 0x02u, 0x00u, 0x10u, 0x00u, 0x11u, 0x22u, 0x33u, 0x44u };
    CHECK(bf_host_flash_raw_cmd(pg2, NULL, 8) == 0, "page program at 0x1000");
    uint8_t se[4] = { 0x20u, 0x00u, 0x10u, 0x00u };
    CHECK(bf_host_flash_raw_cmd(se, NULL, 4) == 0, "4KB sector erase");
    uint8_t rd_cmd3[4] = { 0x03u, 0x00u, 0x10u, 0x00u };
    uint8_t rd_rx4[2] = { 0u, 0u };
    uint8_t rd_d4[2] = { 0u, 0u };
    CHECK(bf_host_flash_raw_cmd2(rd_cmd3, 4, rd_d4, rd_rx4, 2) == 0 &&
          rd_rx4[0] == 0xFFu && rd_rx4[1] == 0xFFu, "4KB sector erased");

    /* chip erase 0xC7 */
    uint8_t pg3[8] = { 0x02u, 0x01u, 0x00u, 0x00u, 0x01u, 0x02u, 0x03u, 0x04u };
    CHECK(bf_host_flash_raw_cmd(pg3, NULL, 8) == 0, "page program at 0x10000");
    uint8_t ce[1] = { 0xC7u };
    CHECK(bf_host_flash_raw_cmd(ce, NULL, 1) == 0, "chip erase");
    uint8_t rd_cmd4[4] = { 0x03u, 0x01u, 0x00u, 0x00u };
    uint8_t rd_rx5[2] = { 0u, 0u };
    uint8_t rd_d5[2] = { 0u, 0u };
    CHECK(bf_host_flash_raw_cmd2(rd_cmd4, 4, rd_d5, rd_rx5, 2) == 0 &&
          rd_rx5[0] == 0xFFu && rd_rx5[1] == 0xFFu, "chip erase");
    fc_destroy(c);
}

static void test_flash_capacity_config(void) {
    printf("-- W25Q capacity по cfg.bb.flash_kb (16384/8192/4096) --\n");
    static const uint32_t sizes_kb[3] = { 16384u, 8192u, 4096u };
    static const uint8_t jedec_cap[3] = { 0x18u, 0x17u, 0x16u };
    for (int i = 0; i < 3; i++) {
        const uint32_t kb = sizes_kb[i];
        const uint32_t size = kb * 1024u;
        fc_config cfg = make_cfg((uint8_t)FC_OSD_MODE_NONE, (uint8_t)FC_VIDEO_PAL,
                                 1u, kb, 4u, 1u);
        fc_ctx* c = fc_create(&cfg, NULL);
        CHECK(c != NULL, "flash cap create");
        if (!c) continue;
        CHECK(bf_host_flash_size_bytes() == size, "flash cap: model size == flash_kb*1024");
        CHECK(fc_blackbox_capacity(c) == size, "flash cap: capacity == flash_kb*1024");
        CHECK(fc_blackbox_seek(c, size) == 0, "flash cap: seek exact capacity ok");
        CHECK(fc_blackbox_seek(c, size + 1u) != 0, "flash cap: seek past capacity error");

        uint8_t tx[4] = { 0x9Fu, 0u, 0u, 0u };
        uint8_t rx[4] = { 0u, 0u, 0u, 0u };
        CHECK(bf_host_flash_raw_cmd(tx, rx, 4) == 0, "flash cap: RDID");
        CHECK(rx[1] == 0xEFu && rx[2] == 0x40u && rx[3] == jedec_cap[i],
              "flash cap: JEDEC matches capacity");

        /* Запись в последнюю страницу флеша и чтение обратно. */
        const uint32_t page = size - 256u;
        uint8_t pg[8] = { 0x02u, (uint8_t)(page >> 16), (uint8_t)(page >> 8),
                          (uint8_t)page, 0xA5u, 0x5Au, 0x12u, 0x34u };
        CHECK(bf_host_flash_raw_cmd(pg, NULL, 8) == 0, "flash cap: page program at last page");
        uint8_t rd[4] = { 0x03u, (uint8_t)(page >> 16), (uint8_t)(page >> 8), (uint8_t)page };
        uint8_t dmy[4] = { 0u, 0u, 0u, 0u };
        uint8_t out[4] = { 0u, 0u, 0u, 0u };
        CHECK(bf_host_flash_raw_cmd2(rd, 4, dmy, out, 4) == 0, "flash cap: read last page");
        CHECK(out[0] == 0xA5u && out[1] == 0x5Au && out[2] == 0x12u && out[3] == 0x34u,
              "flash cap: last page data matches");

        /* Адресация замыкается на логический размер (24-bit адрес). */
        if (size <= 8u * 1024u * 1024u) {
            uint8_t pg0[8] = { 0x02u, 0x00u, 0x01u, 0x00u, 0x77u, 0x66u, 0x55u, 0x44u };
            CHECK(bf_host_flash_raw_cmd(pg0, NULL, 8) == 0, "flash cap: program at 0x100");
            const uint32_t alias = size + 0x100u;
            uint8_t rd_a[4] = { 0x03u, (uint8_t)(alias >> 16), (uint8_t)(alias >> 8),
                                (uint8_t)alias };
            uint8_t out_a[2] = { 0u, 0u };
            uint8_t dmy_a[2] = { 0u, 0u };
            CHECK(bf_host_flash_raw_cmd2(rd_a, 4, dmy_a, out_a, 2) == 0 &&
                  out_a[0] == 0x77u && out_a[1] == 0x66u,
                  "flash cap: address wraps at logical size");
        }

        /* Стирание последнего 4KB сектора. */
        const uint32_t sec = size - 4096u;
        uint8_t se[4] = { 0x20u, (uint8_t)(sec >> 16), (uint8_t)(sec >> 8), (uint8_t)sec };
        CHECK(bf_host_flash_raw_cmd(se, NULL, 4) == 0, "flash cap: sector erase last 4KB");
        uint8_t rd2[4] = { 0x03u, (uint8_t)(sec >> 16), (uint8_t)(sec >> 8), (uint8_t)sec };
        uint8_t out2[4] = { 0u, 0u, 0u, 0u };
        CHECK(bf_host_flash_raw_cmd2(rd2, 4, dmy, out2, 4) == 0 &&
              out2[0] == 0xFFu && out2[1] == 0xFFu && out2[2] == 0xFFu && out2[3] == 0xFFu,
              "flash cap: sector erased to 0xFF");

        if (i == 2) {
            /* Blackbox/flashfs видит тот же размер: лог пишется, erase сбрасывает. */
            uint64_t t = 0;
            fc_outputs o;
            memset(&o, 0, sizeof(o));
            CHECK(arm_sequence(c, &t, &o), "flash cap 4096: armed");
            fc_rc_input rc = make_rc(1600u, 2000u);
            step_ticks(c, &t, &rc, 2000u, &o);
            rc = make_rc(1000u, 1000u);
            step_ticks(c, &t, &rc, 400u, &o);
            const uint32_t sz = fc_blackbox_size(c);
            CHECK(sz > 500u && sz < size, "flash cap 4096: blackbox log within capacity");
            CHECK(fc_blackbox_capacity(c) == size, "flash cap 4096: capacity unchanged");
            fc_blackbox_erase(c);
            CHECK(fc_blackbox_size(c) == 0u, "flash cap 4096: erase -> size 0");
            CHECK(fc_blackbox_capacity(c) == size, "flash cap 4096: capacity after erase");
        }
        fc_destroy(c);
    }
    /* Детерминизм: два экземпляра с одной ёмкостью видят одинаковый размер/JEDEC. */
    fc_config cfg = make_cfg((uint8_t)FC_OSD_MODE_NONE, (uint8_t)FC_VIDEO_PAL, 1u, 8192u, 4u, 1u);
    uint32_t sz_a = 0u, sz_b = 0u;
    uint8_t ida[4] = { 0x9Fu, 0, 0, 0 };
    uint8_t rxa[4] = { 0, 0, 0, 0 };
    uint8_t rx_b[4] = { 0, 0, 0, 0 };
    int ok_a = 0, ok_b = 0;
    for (int run = 0; run < 2; run++) {
        fc_ctx* c = fc_create(&cfg, NULL);
        if (run == 0) {
            ok_a = (c != NULL);
            sz_a = bf_host_flash_size_bytes();
            (void)bf_host_flash_raw_cmd(ida, rxa, 4);
        } else {
            ok_b = (c != NULL);
            sz_b = bf_host_flash_size_bytes();
            (void)bf_host_flash_raw_cmd(ida, rx_b, 4);
        }
        if (c) fc_destroy(c);
    }
    CHECK(ok_a && ok_b && sz_a == sz_b && sz_a == 8192u * 1024u &&
          memcmp(rxa, rx_b, 4) == 0, "flash cap: deterministic across instances");
}

static void test_blackbox_api_and_header(void) {
    printf("-- Blackbox: arm+полёт, .bbl заголовок, seek/erase/capacity --\n");
    fc_config cfg = make_cfg((uint8_t)FC_OSD_MODE_NONE, (uint8_t)FC_VIDEO_PAL, 1u, 16384u, 4u, 1u);
    fc_ctx* c = fc_create(&cfg, NULL);
    CHECK(c != NULL, "bb create");
    if (!c) return;
    CHECK(fc_blackbox_capacity(c) == 16384u * 1024u, "bb capacity flash_kb*1024");
    CHECK(fc_blackbox_size(c) == 0u, "bb size 0 at create");
    CHECK(fc_blackbox_flash_offset(c) == 0u, "bb flash offset 0");
    uint8_t tmp[16];
    CHECK(fc_blackbox_read(c, tmp, sizeof(tmp)) == 0u, "bb read empty -> 0");
    CHECK(fc_blackbox_seek(c, 0u) == 0, "bb seek 0 -> 0");
    CHECK(fc_blackbox_seek(c, fc_blackbox_capacity(c) + 1u) != 0, "bb seek past capacity -> error");

    uint64_t t = 0;
    fc_outputs out;
    memset(&out, 0, sizeof(out));
    fc_rc_input rc = make_rc(1000u, 1000u);
    step_ticks(c, &t, &rc, 5000u, &out);
    rc = make_rc(1000u, 2000u);
    step_ticks(c, &t, &rc, 500u, &out);
    CHECK(out.flight_mode == (uint8_t)FC_FLIGHT_MODE_ARMED, "bb armed");
    rc = make_rc(1600u, 2000u);
    fc_set_rc(c, &rc);

    int saw_chunk = 0;
    int saw_active = 0;
    int finite_ok = 1;
    uint8_t first_chunk[FC_BB_CHUNK_MAX];
    size_t first_chunk_len = 0u;
    uint32_t first_chunk_off = 0u;
    uint32_t total_chunks = 0u;
    uint32_t last_written = 0u;
    for (uint32_t i = 0; i < 40000u; i++) {
        const uint32_t before = fc_blackbox_size(c);
        fc_sensors s = make_sensors(t++);
        fc_step(c, &s, &out);
        last_written = out.bb_bytes_written;
        if (out.bb_log_number != 1u) finite_ok = 0;
        if ((i % 50u) != 0u) continue;
        if (!outputs_finite(&out)) finite_ok = 0;
        if ((out.status_flags & FC_STATUS_BLACKBOX_ACTIVE) != 0u) saw_active = 1;
        if (out.bb_chunk != NULL && out.bb_len > 0u && out.bb_len <= FC_BB_CHUNK_MAX) {
            saw_chunk = 1;
            total_chunks++;
            if (first_chunk_len == 0u) {
                first_chunk_len = out.bb_len;
                memcpy(first_chunk, out.bb_chunk, first_chunk_len);
                first_chunk_off = before;
            }
        }
    }
    CHECK(finite_ok, "bb flight: finite outputs, log number 1, active flag");
    CHECK(saw_active, "bb flight: BLACKBOX_ACTIVE while armed");
    CHECK(saw_chunk, "bb flight: bb_chunk/bb_len produced");
    CHECK(total_chunks > 0u, "bb flight: chunks observed");
    CHECK(last_written > 1000u, "bb flight: bb_bytes_written > 1000");
    CHECK(fc_blackbox_size(c) == last_written, "bb size == bb_bytes_written");

    /* Дизарм: штатное завершение лога и flush */
    fc_rc_input rc_low = make_rc(1000u, 1000u);
    step_ticks(c, &t, &rc_low, 1000u, &out);
    CHECK(out.flight_mode == (uint8_t)FC_FLIGHT_MODE_DISARMED, "bb disarmed");
    const uint32_t size = fc_blackbox_size(c);
    CHECK(size > 1000u, "bb final size > 1000");
    CHECK(out.bb_bytes_written == size, "bb out.bb_bytes_written == size after disarm");
    CHECK(out.bb_log_number == 1u, "bb log number 1");

    /* Чтение .bbl потока */
    static uint8_t bbl[2u * 1024u * 1024u];
    CHECK(fc_blackbox_seek(c, 0u) == 0, "bb seek 0");
    size_t total = 0u;
    for (;;) {
        if (total >= sizeof(bbl)) break;
        size_t n = fc_blackbox_read(c, bbl + total, sizeof(bbl) - total);
        if (n == 0u) break;
        total += n;
    }
    CHECK(total == (size_t)size, "bb read total == size");
    CHECK(total > 1000u, "bb .bbl non-trivial");
    CHECK(find_bytes(bbl, total, "H Product:Blackbox flight data recorder by Nicholas Sherlock") != NULL,
          ".bbl header: H Product:Blackbox ...");
    CHECK(find_bytes(bbl, total, "H Data version:2") != NULL, ".bbl header: Data version:2");
    CHECK(find_bytes(bbl, total, "H Field I name:loopIteration") != NULL,
          ".bbl header: I fields");
    CHECK(find_bytes(bbl, total, "H Field P predictor:") != NULL, ".bbl header: P fields");
    CHECK(find_bytes(bbl, total, "H Field S name:flightModeFlags") != NULL,
          ".bbl header: S fields");
    CHECK(find_bytes(bbl, total, "H Firmware type:Cleanflight") != NULL, ".bbl firmware header");
    CHECK(find_bytes(bbl, total, "H Firmware revision:Betaflight 4.5.1") != NULL,
          ".bbl firmware revision 4.5.1");
    CHECK(find_bytes(bbl, total, "H looptime:125") != NULL, ".bbl looptime header");
    CHECK(find_bytes(bbl, total, "H P ratio:") != NULL, ".bbl P ratio header");
    CHECK(find_bytes(bbl, total, "H Firmware date:Dec 16 2026 00:00:00") != NULL,
          ".bbl firmware date deterministic (T-018)");

    /* bb_chunk соответствует данным .bbl по смещению */
    if (first_chunk_len > 0u && (size_t)first_chunk_off + first_chunk_len <= total) {
        CHECK(memcmp(first_chunk, bbl + first_chunk_off, first_chunk_len) == 0,
              "bb_chunk matches .bbl bytes at its offset");
    } else {
        CHECK(0, "bb_chunk offset valid within .bbl");
    }

    /* seek/read */
    uint8_t b16[16];
    CHECK(fc_blackbox_seek(c, 0u) == 0, "seek 0 #2");
    CHECK(fc_blackbox_read(c, b16, 16u) == 16u && memcmp(b16, bbl, 16u) == 0,
          "seek(0) read 16 == head");
    CHECK(fc_blackbox_seek(c, size - 8u) == 0, "seek size-8");
    CHECK(fc_blackbox_read(c, b16, 16u) == 8u && memcmp(b16, bbl + size - 8u, 8u) == 0,
          "read tail");
    CHECK(fc_blackbox_read(c, b16, 16u) == 0u, "read at end -> 0");
    CHECK(fc_blackbox_seek(c, size) == 0, "seek exact size");
    CHECK(fc_blackbox_read(c, b16, 16u) == 0u, "read at size -> 0");

    fc_stats stats;
    fc_get_stats(c, &stats);
    CHECK(stats.bb_bytes == size, "stats.bb_bytes == size");

    /* erase */
    fc_blackbox_erase(c);
    CHECK(fc_blackbox_size(c) == 0u, "bb erase -> size 0");
    CHECK(fc_blackbox_seek(c, 0u) == 0, "bb seek 0 after erase");
    CHECK(fc_blackbox_read(c, b16, 16u) == 0u, "bb read after erase -> 0");
    CHECK(fc_blackbox_capacity(c) == 16384u * 1024u, "capacity unchanged after erase");
    uint8_t rd_cmd[4] = { 0x03u, 0x00u, 0x00u, 0x00u };
    uint8_t rd_d[1] = { 0u };
    uint8_t rd_r[1] = { 0u };
    CHECK(bf_host_flash_raw_cmd2(rd_cmd, 4, rd_d, rd_r, 1) == 0 && rd_r[0] == 0xFFu,
          "erased flash byte is 0xFF");
    fc_destroy(c);
}

/* Детерминированный прогон OSD+BB: hash, OSD-кадр, байты .bbl */
typedef struct {
    uint64_t hash;
    fc_osd_frame osd;
    size_t bbl_len;
} det_result;

static uint8_t g_det_bbl_a[2u * 1024u * 1024u];
static uint8_t g_det_bbl_b[2u * 1024u * 1024u];

static int run_combined_det(det_result* res, uint8_t* bbl_out, size_t bbl_cap) {
    fc_config cfg = make_cfg((uint8_t)FC_OSD_MODE_MAX7456, (uint8_t)FC_VIDEO_PAL, 1u, 16384u, 4u, 1u);
    fc_ctx* c = fc_create(&cfg, NULL);
    if (!c) return 0;
    uint64_t t = 0;
    fc_outputs out;
    memset(&out, 0, sizeof(out));
    int armed = arm_sequence(c, &t, &out);
    fc_rc_input rc = make_rc(1600u, 2000u);
    step_ticks(c, &t, &rc, 30000u, &out);
    rc = make_rc(1000u, 1000u);
    step_ticks(c, &t, &rc, 800u, &out);
    res->hash = fc_state_hash(c);
    const fc_osd_frame* f = fc_osd_get(c);
    if (f) res->osd = *f;
    else memset(&res->osd, 0, sizeof(res->osd));
    uint32_t size = fc_blackbox_size(c);
    if (size > bbl_cap) size = (uint32_t)bbl_cap;
    fc_blackbox_seek(c, 0u);
    size_t total = 0u;
    for (;;) {
        size_t n = fc_blackbox_read(c, bbl_out + total, bbl_cap - total);
        if (n == 0u) break;
        total += n;
        if (total >= bbl_cap) break;
    }
    res->bbl_len = total;
    fc_destroy(c);
    return armed;
}

static void test_determinism_combined(void) {
    printf("-- детерминизм OSD+BB: 2 прогона (hash/.bbl/OSD-кадр) --\n");
    det_result r1, r2;
    memset(&r1, 0, sizeof(r1));
    memset(&r2, 0, sizeof(r2));
    CHECK(run_combined_det(&r1, g_det_bbl_a, sizeof(g_det_bbl_a)), "det run 1 armed");
    CHECK(run_combined_det(&r2, g_det_bbl_b, sizeof(g_det_bbl_b)), "det run 2 armed");
    CHECK(r1.hash != 0u && r1.hash == r2.hash, "det: identical fc_state_hash");
    CHECK(r1.bbl_len > 1000u && r1.bbl_len == r2.bbl_len, "det: identical .bbl length");
    CHECK(r1.bbl_len == r2.bbl_len &&
          memcmp(g_det_bbl_a, g_det_bbl_b, r1.bbl_len) == 0, "det: identical .bbl bytes");
    CHECK(memcmp(r1.osd.ch, r2.osd.ch, sizeof(r1.osd.ch)) == 0 &&
          memcmp(r1.osd.attr, r2.osd.attr, sizeof(r1.osd.attr)) == 0 &&
          r1.osd.seq == r2.osd.seq && r1.osd.flags == r2.osd.flags &&
          r1.osd.mode == r2.osd.mode && r1.osd.cols == r2.osd.cols &&
          r1.osd.rows == r2.osd.rows, "det: identical OSD frame");
    CHECK(memcmp(g_det_bbl_a, g_det_bbl_b, 12) == 0 &&
          memcmp(g_det_bbl_a, "H Product:Bl", 12) == 0, "det: .bbl starts with H Product");
}

/* 0 аллокаций в тике (OSD+BB активны) */
static int g_alloc_calls = 0;
static int g_free_calls = 0;
static int g_alloc_in_tick = 0;
static int g_in_tick = 0;

static void* bb_test_alloc(void* ctx, size_t size, size_t align) {
    (void)ctx;
    (void)align;
    g_alloc_calls++;
    if (g_in_tick) g_alloc_in_tick++;
    return malloc(size);
}

static void bb_test_free(void* ctx, void* ptr) {
    (void)ctx;
    g_free_calls++;
    if (g_in_tick) g_alloc_in_tick++;
    free(ptr);
}

static void test_no_alloc_in_tick(void) {
    printf("-- 0 аллокаций в тике (OSD MAX7456 + BB) --\n");
    fc_config cfg = make_cfg((uint8_t)FC_OSD_MODE_MAX7456, (uint8_t)FC_VIDEO_PAL, 1u, 16384u, 4u, 1u);
    mt_alloc al;
    memset(&al, 0, sizeof(al));
    al.alloc = bb_test_alloc;
    al.free = bb_test_free;
    g_alloc_calls = 0;
    g_free_calls = 0;
    g_alloc_in_tick = 0;
    fc_ctx* c = fc_create(&cfg, &al);
    CHECK(c != NULL, "alloc test create");
    if (!c) return;
    CHECK(g_alloc_calls == 1, "alloc called once in create");
    uint64_t t = 0;
    fc_outputs out;
    memset(&out, 0, sizeof(out));
    g_in_tick = 1;
    int armed = arm_sequence(c, &t, &out);
    fc_rc_input rc = make_rc(1600u, 2000u);
    step_ticks(c, &t, &rc, 4000u, &out);
    (void)fc_blackbox_size(c);
    (void)fc_osd_get(c);
    g_in_tick = 0;
    CHECK(armed, "alloc test armed");
    CHECK(out.bb_bytes_written > 0u, "alloc test bb wrote data");
    CHECK(g_alloc_in_tick == 0, "zero allocations inside fc_step (OSD+BB)");
    fc_destroy(c);
    CHECK(g_free_calls == 1, "free called once in destroy");
}

int main(void) {
    printf("== fc_sitl_bf OSD/Blackbox test (Betaflight 4.5.1, T-012/T-018) ==\n");
    test_osd_none();
    test_osd_max7456_basic();
    test_osd_max7456_registers();
    test_osd_flags_ntsc_and_mspdp();
    test_osd_mode_switch();
    test_osd_live_render();
    test_flash_vspi_registers();
    test_flash_capacity_config();
    test_blackbox_api_and_header();
    test_determinism_combined();
    test_no_alloc_in_tick();
    printf("== checks=%d fails=%d ==\n", checks, fails);
    if (fails == 0) printf("ALL TESTS PASSED\n");
    return fails ? 1 : 0;
}
