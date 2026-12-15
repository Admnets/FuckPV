/* SPDX-License-Identifier: GPL-3.0-or-later */
/* fc_betaflight.c — фасад модуля fc_sitl для desktop-бэкенда Betaflight 4.5.1
 * (ADR-025, T-005) за замороженным контрактом include/mt_api/fc_sitl.h
 * (ABI v2).
 *
 * Первый срез desktop-пути: библиотека fc_sitl_bf собрана из реальных
 * исходников Betaflight 4.5.1 (single-thread host-HAL: виртуальные часы,
 * PG-границы, lrintf-шим), а фасад определяет ВСЕ символы контракта.
 *
 * Виртуальная периферия (vSPI/IMU/OSD/Blackbox/MSP/CLI) в T-005 ещё не
 * подключена, поэтому реальный цикл Betaflight (scheduler/PID/микшер) в
 * fc_step не запускается: fc_step выполняет безопасное детерминированное
 * поведение по контракту (синхронизация тика, ARM/DISARM по AUX1 с
 * гистерезисом, нулевые моторы/DShot, без malloc/time/rand/libm в тике).
 * Подключение реального цикла Betaflight — следующие задачи (T-008+);
 * см. docs/handoff/fc_sitl.md.
 *
 * // thread: sim thread only (владелец — mt_app).
 * // deterministic: yes для заданных (config, seed, поток входов).
 */
#include "mt_api/fc_sitl.h"
#include "mt_api/core_math.h"

#include "bf_host/bf_host.h"

#include <string.h>

/* Разрешённые стандартные/math-символы объявлены явно (как в cleanroom):
 * check_deps запрещает <stdlib.h> в fc_sitl, mt_xxh64.h — приватный заголовок. */
extern void* malloc(size_t size);
extern void free(void* ptr);
extern uint64_t mt_xxh64(const void* data, size_t len, uint64_t seed);

/* Реальные объекты Betaflight 4.5.1 (build/version.o): ссылка в fc_create
 * гарантирует линковку upstream-ядра в исполняемый файл. */
extern const char* const targetName;
extern const char* const shortGitRevision;

#define FC_AUX_ARM_CH      4u      /* канал 5 (AUX1), 0-based            */
#define FC_AUX_ARM_HIGH    1700u   /* порог ARM                          */
#define FC_AUX_ARM_LOW     1300u   /* порог DISARM (гистерезис)          */

typedef struct {
    fc_rc_input rc;

    uint64_t tick_cur;
    uint64_t next_tick;
    uint64_t total_ticks;

    uint32_t loop_period;
    uint32_t loop_count;

    uint8_t  armed;
    uint8_t  arm_lock; /* после ресинхронизации тика: до AUX low */
    uint8_t  flight_mode;
    uint32_t status_flags;
    uint32_t arming_flags;

    float vbat;
    float ibat;
    uint32_t nan_count;
    uint32_t osd_seq;
    uint32_t bb_bytes_written;
    uint32_t seq_seen;
} bf_state;

struct fc_ctx {
    fc_config cfg;
    mt_alloc alloc;
    uint8_t has_alloc;
    bf_state st;
    fc_osd_frame osd;
    uint8_t osd_font[FC_OSD_FONT_BYTES];
};

static float bf_sanitize(fc_ctx* c, float x) {
    if (!mt_is_finite(x)) {
        if (c) c->st.nan_count++;
        return 0.0f;
    }
    return mt_flushf(x);
}

static void bf_clear_motors(bf_state* st) {
    /* В T-005 цикл Betaflight не запущен: моторы всегда 0. */
    (void)st;
}

static void bf_disarm_state(fc_ctx* c) {
    bf_state* st = &c->st;
    st->armed = 0u;
    bf_clear_motors(st);
}

static void bf_init_state(fc_ctx* c) {
    memset(&c->st, 0, sizeof(c->st));
    memset(&c->osd, 0, sizeof(c->osd));
    memset(c->osd_font, 0, sizeof(c->osd_font));

    bf_host_reset();

    uint32_t lr = c->cfg.loop_rate_hz;
    if (lr == 0u) lr = 8000u;
    c->st.loop_period = 8000u / lr;
    if (c->st.loop_period == 0u) c->st.loop_period = 1u;

    for (int i = 0; i < 16; i++) {
        c->st.rc.rc_us[i] = 1500u;
        c->st.rc.switch_state[i] = 0u;
    }
    c->st.rc.rc_us[2] = 1000u;  /* throttle min */
    c->st.rc.rc_us[FC_AUX_ARM_CH] = 1000u;  /* disarmed */
    c->st.rc.channel_count = 16u;

    c->st.armed = 0u;
    c->st.flight_mode = (uint8_t)FC_FLIGHT_MODE_DISARMED;
    c->st.status_flags = 0u;
    c->st.arming_flags = 1u; /* arm switch off */

    c->osd.mode = c->cfg.osd.mode;
    c->osd.cols = (c->cfg.osd.cols >= 1u && c->cfg.osd.cols <= FC_OSD_COLS)
                      ? c->cfg.osd.cols
                      : (uint8_t)FC_OSD_COLS;
    c->osd.rows = (c->cfg.osd.rows >= 1u && c->cfg.osd.rows <= FC_OSD_ROWS)
                      ? c->cfg.osd.rows
                      : (uint8_t)FC_OSD_ROWS;
    c->osd.seq = 0u;
    c->osd.blink_phase = 0u;
    c->osd.font_rev = 0u;
    {
        uint8_t flags = 0u;
        if (c->cfg.osd.video_system == (uint8_t)FC_VIDEO_PAL) flags |= FC_OSD_FLAG_PAL;
        if (c->cfg.osd.los) flags |= FC_OSD_FLAG_LOS;
        if (c->cfg.osd.invert) flags |= FC_OSD_FLAG_INVERT;
        c->osd.flags = flags;
    }
}

static void bf_set_err(char* err, size_t err_cap, const char* msg) {
    if (!err || err_cap == 0u) return;
    size_t n = strlen(msg);
    if (n >= err_cap) n = err_cap - 1u;
    memcpy(err, msg, n);
    err[n] = '\0';
}

int fc_validate_config(const fc_config* cfg, char* err, size_t err_cap) {
    if (err && err_cap) err[0] = '\0';
    if (!cfg) { bf_set_err(err, err_cap, "cfg is NULL"); return -1; }
    if (cfg->struct_size != (uint32_t)sizeof(fc_config)) {
        bf_set_err(err, err_cap, "struct_size mismatch"); return -1;
    }
    if (cfg->abi_version != FC_SITL_ABI_VERSION) {
        bf_set_err(err, err_cap, "abi_version mismatch"); return -1;
    }
    if (cfg->profile > (uint8_t)FC_PROFILE_HIGH) {
        bf_set_err(err, err_cap, "profile out of range"); return -1;
    }
    if (cfg->loop_rate_hz != 2000u && cfg->loop_rate_hz != 4000u &&
        cfg->loop_rate_hz != 8000u) {
        bf_set_err(err, err_cap, "loop_rate_hz must be 2000/4000/8000"); return -1;
    }
    if (cfg->gyro_model > (uint8_t)FC_GYRO_BMI270) {
        bf_set_err(err, err_cap, "gyro_model out of range"); return -1;
    }
    if (cfg->imu_mode > (uint8_t)FC_IMU_INTERNAL) {
        bf_set_err(err, err_cap, "imu_mode out of range"); return -1;
    }
    if (cfg->osd.mode > (uint8_t)FC_OSD_MODE_NONE) {
        bf_set_err(err, err_cap, "osd.mode out of range"); return -1;
    }
    if (cfg->osd.framerate_hz < 1u || cfg->osd.framerate_hz > 60u) {
        bf_set_err(err, err_cap, "osd.framerate_hz must be 1..60"); return -1;
    }
    if (cfg->osd.cols > FC_OSD_HD_COLS || cfg->osd.rows > FC_OSD_HD_ROWS) {
        bf_set_err(err, err_cap, "osd cols/rows out of range"); return -1;
    }
    if (cfg->bb.device > (uint8_t)FC_BB_DEVICE_SERIAL) {
        bf_set_err(err, err_cap, "bb.device out of range"); return -1;
    }
    if (cfg->rx.proto > (uint8_t)FC_RX_NONE) {
        bf_set_err(err, err_cap, "rx.proto out of range"); return -1;
    }
    if (cfg->board.cell_count > 6u) {
        bf_set_err(err, err_cap, "board.cell_count must be 1..6"); return -1;
    }
    if (cfg->board.motor_pole_pairs == 0u) {
        bf_set_err(err, err_cap, "board.motor_pole_pairs must be > 0"); return -1;
    }
    return 0;
}
fc_ctx* fc_create(const fc_config* cfg, const mt_alloc* alloc) {
    if (fc_validate_config(cfg, NULL, 0u) != 0) return NULL;
    if (!targetName || !shortGitRevision) return NULL;
    fc_ctx* c;
    uint8_t use_alloc = 0u;
    if (alloc && alloc->alloc) {
        c = (fc_ctx*)alloc->alloc(alloc->ctx, sizeof(fc_ctx), 8u);
        use_alloc = 1u;
    } else {
        c = (fc_ctx*)malloc(sizeof(fc_ctx));
    }
    if (!c) return NULL;
    memset(c, 0, sizeof(*c));
    c->cfg = *cfg;
    if (use_alloc) {
        c->alloc = *alloc;
        c->has_alloc = 1u;
    }
    bf_init_state(c);
    return c;
}

void fc_destroy(fc_ctx* c) {
    if (!c) return;
    if (c->has_alloc) {
        if (c->alloc.free) c->alloc.free(c->alloc.ctx, c);
        return;
    }
    free(c);
}

void fc_reset(fc_ctx* c, const fc_config* cfg) {
    if (!c) return;
    if (cfg) {
        if (fc_validate_config(cfg, NULL, 0u) != 0) return;
        c->cfg = *cfg;
    }
    bf_init_state(c);
}

void fc_set_rc(fc_ctx* c, const fc_rc_input* rc) {
    if (!c || !rc) return;
    c->st.rc = *rc;
}

void fc_step(fc_ctx* c, const fc_sensors* s, fc_outputs* out) {
    if (!c) return;
    fc_sensors zero;
    if (!s) {
        memset(&zero, 0, sizeof(zero));
        s = &zero;
    }
    bf_state* st = &c->st;

    uint64_t cur = s->tick;
    int resync = (cur != st->next_tick);
    if (resync) {
        bf_disarm_state(c);
        st->loop_count = 0u;
        st->arm_lock = 1u;
    }
    st->tick_cur = cur;
    st->next_tick = cur + 1u;
    st->total_ticks++;
    bf_host_set_tick(cur);

    /* ARM/DISARM по AUX1 с гистерезисом (как cleanroom). */
    uint16_t aux = st->rc.rc_us[FC_AUX_ARM_CH];
    if (aux <= FC_AUX_ARM_LOW) st->arm_lock = 0u;
    int armed = st->armed ? 1 : 0;
    if (st->arm_lock) armed = 0;
    else if (aux >= FC_AUX_ARM_HIGH) armed = 1;
    else if (aux <= FC_AUX_ARM_LOW) armed = 0;

    if (!armed) {
        bf_disarm_state(c);
        st->arming_flags = 1u;
    } else {
        st->armed = 1u;
        st->arming_flags = 0u;
    }

    st->loop_count++;
    if (st->loop_count >= st->loop_period) {
        st->loop_count = 0u;
    }

    /* OSD-кадр: пустой (без рендера контента; см. handoff). */
    {
        uint8_t phase = (uint8_t)((cur / 4000u) & 1u);
        if (phase != c->osd.blink_phase) {
            c->osd.blink_phase = phase;
            c->osd.seq++;
        }
        if (c->osd.seq != st->seq_seen) {
            st->seq_seen = c->osd.seq;
            st->osd_seq = c->osd.seq;
        }
    }

    st->vbat = bf_sanitize(c, s->vbat_v);
    st->ibat = bf_sanitize(c, s->ibat_a);

    st->status_flags = 0u;
    if (st->armed) st->status_flags |= FC_STATUS_ARMED;
    if (c->cfg.osd.mode != (uint8_t)FC_OSD_MODE_NONE && c->cfg.osd.los)
        st->status_flags |= FC_STATUS_OSD_LOS;
    st->flight_mode = st->armed ? (uint8_t)FC_FLIGHT_MODE_ARMED
                                : (uint8_t)FC_FLIGHT_MODE_DISARMED;

    if (!out) return;
    for (int i = 0; i < 4; i++) {
        out->dshot[i] = 0u;
        out->motor_cmd[i] = 0.0f;
        out->motor_rpm[i] = 0.0f;
    }
    out->osd = (c->cfg.osd.mode != (uint8_t)FC_OSD_MODE_NONE) ? &c->osd : NULL;
    out->msp_out = NULL;
    out->msp_len = 0u;
    out->bb_chunk = NULL;
    out->bb_len = 0u;
    out->status_flags = st->status_flags;
    out->arming_flags = st->arming_flags;
    out->osd_seq = st->osd_seq;
    out->bb_bytes_written = st->bb_bytes_written;
    out->tick_us = (uint32_t)(cur * 125u);
    out->bb_log_number = 0u;
    out->loop_rate_hz = (uint8_t)(c->cfg.loop_rate_hz / 1000u);
    out->flight_mode = st->flight_mode;
    out->vbat_v = st->vbat;
    out->ibat_a = st->ibat;
}

/* MSP / CLI: безопасные заглушки (реальный MSP/CLI — T-008+). */
size_t fc_msp_rx(fc_ctx* c, const uint8_t* in, size_t len) {
    (void)c;
    (void)in;
    (void)len;
    return 0u;
}

size_t fc_msp_poll(fc_ctx* c, uint8_t* out, size_t cap) {
    (void)c;
    (void)out;
    (void)cap;
    return 0u;
}

size_t fc_msp_tx_pending(const fc_ctx* c) {
    (void)c;
    return 0u;
}

void fc_msp_disconnect(fc_ctx* c) {
    (void)c;
}

/* Blackbox: безопасные заглушки. */
size_t fc_blackbox_read(fc_ctx* c, uint8_t* out, size_t cap) {
    (void)c;
    (void)out;
    (void)cap;
    return 0u;
}

int fc_blackbox_seek(fc_ctx* c, uint32_t addr) {
    (void)c;
    (void)addr;
    return 0;
}

uint32_t fc_blackbox_size(const fc_ctx* c) {
    (void)c;
    return 0u;
}

uint32_t fc_blackbox_capacity(const fc_ctx* c) {
    if (!c) return 0u;
    if (!c->cfg.bb.enabled) return 0u;
    return (uint32_t)c->cfg.bb.flash_kb * 1024u;
}

uint32_t fc_blackbox_flash_offset(const fc_ctx* c) {
    (void)c;
    return 0u;
}

void fc_blackbox_erase(fc_ctx* c) {
    (void)c;
}

/* OSD: пустой кадр + шрифт-буфер (без рендера; MAX7456/DP — T-008+). */
const fc_osd_frame* fc_osd_get(const fc_ctx* c) {
    if (!c) return NULL;
    if (c->cfg.osd.mode == (uint8_t)FC_OSD_MODE_NONE) return NULL;
    return &c->osd;
}

const uint8_t* fc_osd_font(const fc_ctx* c, size_t* out_size) {
    if (out_size) *out_size = 0u;
    if (!c) return NULL;
    if (c->cfg.osd.mode == (uint8_t)FC_OSD_MODE_NONE) return NULL;
    if (out_size) *out_size = FC_OSD_FONT_BYTES;
    return c->osd_font;
}

int fc_osd_upload_glyph(fc_ctx* c, uint8_t addr, const uint8_t glyph[FC_OSD_GLYPH_BYTES]) {
    if (!c || !glyph) return -1;
    memcpy(&c->osd_font[(size_t)addr * FC_OSD_GLYPH_BYTES], glyph, FC_OSD_GLYPH_BYTES);
    c->osd.font_rev++;
    return 0;
}

/* Интроспекция. */
typedef struct {
    uint8_t* p;
    size_t n;
} bf_hbuf;

static void hb_u8(bf_hbuf* b, uint8_t v) {
    b->p[b->n++] = v;
}

static void hb_u32(bf_hbuf* b, uint32_t v) {
    b->p[b->n++] = (uint8_t)(v & 0xFFu);
    b->p[b->n++] = (uint8_t)((v >> 8) & 0xFFu);
    b->p[b->n++] = (uint8_t)((v >> 16) & 0xFFu);
    b->p[b->n++] = (uint8_t)((v >> 24) & 0xFFu);
}

static void hb_u64(bf_hbuf* b, uint64_t v) {
    for (int i = 0; i < 8; i++) {
        b->p[b->n++] = (uint8_t)((v >> (8 * i)) & 0xFFu);
    }
}

static void hb_f32(bf_hbuf* b, float v) {
    hb_u32(b, mt_f32_bits(v));
}

uint64_t fc_state_hash(const fc_ctx* c) {
    if (!c) return 0u;
    uint8_t buf[256];
    bf_hbuf b;
    b.p = buf;
    b.n = 0u;

    hb_u64(&b, c->st.tick_cur);
    hb_u64(&b, c->st.total_ticks);
    hb_u32(&b, c->st.loop_count);
    hb_u8(&b, c->st.armed);
    hb_u8(&b, c->st.flight_mode);
    hb_u32(&b, c->st.status_flags);
    hb_u32(&b, c->st.arming_flags);
    hb_u8(&b, c->st.rc.channel_count);
    for (int i = 0; i < 16; i++) hb_u32(&b, (uint32_t)c->st.rc.rc_us[i]);
    for (int i = 0; i < 16; i++) hb_u8(&b, c->st.rc.switch_state[i]);
    hb_f32(&b, c->st.vbat);
    hb_f32(&b, c->st.ibat);
    hb_u32(&b, c->st.nan_count);
    hb_u32(&b, c->st.osd_seq);
    hb_u32(&b, c->st.bb_bytes_written);

    return mt_xxh64(buf, b.n, 0u);
}

void fc_get_stats(const fc_ctx* c, fc_stats* out) {
    if (!out) return;
    memset(out, 0, sizeof(*out));
    if (!c) return;
    out->loop_rate_hz = c->cfg.loop_rate_hz;
    out->bb_bytes = c->st.bb_bytes_written;
}

const char* fc_version_string(void) {
    return "fc_sitl 2.0 / Betaflight 4.5.1 (desktop host-HAL)";
}

uint32_t fc_abi_version(void) {
    return FC_SITL_ABI_VERSION;
}
