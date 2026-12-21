/* SPDX-License-Identifier: GPL-3.0-or-later */
/* fc_msp_bridge.c — T-019: ядро MSP-моста (см. fc_msp_bridge.h).
 *
 * Тик повторяет порядок mt_sim (ADR-023, сценарий hover_bf):
 * RC-ZOH -> cp_step(ESC от FC(T-1)) -> сенсоры -> fc_step -> (хеш по запросу).
 * В тике нет аллокаций; MSP/CLI-трафик обрабатывается внутри fc_step
 * (фоновая задача TASK_SERIAL Betaflight), вне хеша состояния FC.
 */
#include "fc_msp_bridge.h"

#include "mt_api/core_physics.h"
#include "mt_default_desc.h"
#include "mt_sim_fc.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FC_BRIDGE_HOVER_THROTTLE_US MT_SIM_FC_HOVER_THROTTLE_US /* T-134: единый hover */
#define FC_BRIDGE_BB_SAMPLE_DIV     4u
#define FC_BRIDGE_FLASH_KB          16384u
#define FC_BRIDGE_MSP_TX_RING       32768u

struct fc_msp_bridge {
    fc_msp_bridge_opts opts;
    cp_desc desc;
    cp_world* world;
    fc_ctx* fc;
    fc_config fcfg;
    fc_rc_input rc;
    fc_sensors fs;
    fc_outputs fout;
    uint8_t have_out;
    uint64_t fc_tick;
};

void fc_msp_bridge_opts_default(fc_msp_bridge_opts* out) {
    if (!out) return;
    memset(out, 0, sizeof(*out));
    out->master_seed = 1u;
    out->arm_sim = 0u;
    out->enable_blackbox = 1u;
    out->enable_osd = 1u;
    out->enable_dshot = 1u;
    out->gyro_model = (uint8_t)FC_GYRO_ICM42688P;
}

static void bridge_fill_rc_disarmed(fc_rc_input* out) {
    memset(out, 0, sizeof(*out));
    for (int i = 0; i < 16; i++) out->rc_us[i] = 1500u;
    out->rc_us[2] = 1000u; /* throttle min */
    out->rc_us[4] = 1000u; /* AUX1: disarmed */
    out->channel_count = 16u;
}

fc_msp_bridge* fc_msp_bridge_create(const fc_msp_bridge_opts* opts) {
    fc_msp_bridge_opts o;
    if (opts) {
        o = *opts;
    } else {
        fc_msp_bridge_opts_default(&o);
    }
    if (o.master_seed == 0u) o.master_seed = 1u;
    if (o.gyro_model > (uint8_t)FC_GYRO_BMI270) {
        o.gyro_model = (uint8_t)FC_GYRO_ICM42688P;
    }

    fc_msp_bridge* b = (fc_msp_bridge*)malloc(sizeof(*b));
    if (!b) return NULL;
    memset(b, 0, sizeof(*b));
    b->opts = o;

    mt_default_desc(&b->desc);
    b->desc.master_seed = o.master_seed;

    b->world = cp_create(&b->desc, NULL);
    if (!b->world) {
        free(b);
        return NULL;
    }
    cp_reset(b->world, &b->desc, b->desc.master_seed);

    mt_sim_fc_default_config(&b->desc, b->desc.master_seed, &b->fcfg);
    b->fcfg.gyro_model = o.gyro_model;
    b->fcfg.msp.enabled = 1u;
    b->fcfg.msp.rx_ring = (uint16_t)FC_MSP_RX_RING_DEFAULT;
    b->fcfg.msp.tx_ring = (uint16_t)FC_BRIDGE_MSP_TX_RING;
    b->fcfg.osd.mode = o.enable_osd ? (uint8_t)FC_OSD_MODE_MAX7456
                                    : (uint8_t)FC_OSD_MODE_NONE;
    b->fcfg.osd.cols = (uint8_t)FC_OSD_COLS;
    b->fcfg.osd.rows = (uint8_t)FC_OSD_ROWS;
    b->fcfg.osd.video_system = (uint8_t)FC_VIDEO_PAL;
    b->fcfg.osd.framerate_hz = 12u;
    b->fcfg.bb.enabled = o.enable_blackbox ? 1u : 0u;
    b->fcfg.bb.device = o.enable_blackbox ? (uint8_t)FC_BB_DEVICE_FLASH
                                          : (uint8_t)FC_BB_DEVICE_NONE;
    b->fcfg.bb.sample_rate_div = (uint8_t)FC_BRIDGE_BB_SAMPLE_DIV;
    b->fcfg.bb.high_resolution = 1u;
    b->fcfg.bb.flash_kb = FC_BRIDGE_FLASH_KB;
    b->fcfg.enable_dshot_telemetry = o.enable_dshot ? 1u : 0u;
    b->fcfg.enable_rpm_filter = o.enable_dshot ? 1u : 0u;
    b->fcfg.rx.proto = (uint8_t)FC_RX_CRSF;
    b->fcfg.rx.rate_hz = 250u;
    b->fcfg.rx.baud = 420000u;
    b->fcfg.rx.channel_count = 16u;

    if (fc_validate_config(&b->fcfg, NULL, 0u) != 0) {
        cp_destroy(b->world);
        free(b);
        return NULL;
    }
    b->fc = fc_create(&b->fcfg, NULL);
    if (!b->fc) {
        cp_destroy(b->world);
        free(b);
        return NULL;
    }
    if (o.arm_sim) {
        mt_sim_fc_fill_rc_bf(0u, (uint16_t)FC_BRIDGE_HOVER_THROTTLE_US, &b->rc);
    } else {
        bridge_fill_rc_disarmed(&b->rc);
    }
    fc_set_rc(b->fc, &b->rc);
    return b;
}

void fc_msp_bridge_destroy(fc_msp_bridge* b) {
    if (!b) return;
    if (b->fc) fc_destroy(b->fc);
    if (b->world) cp_destroy(b->world);
    free(b);
}

void fc_msp_bridge_on_connect(fc_msp_bridge* b) {
    if (!b || !b->fc) return;
    fc_msp_disconnect(b->fc);
}

void fc_msp_bridge_on_disconnect(fc_msp_bridge* b) {
    if (!b || !b->fc) return;
    fc_msp_disconnect(b->fc);
}

size_t fc_msp_bridge_receive(fc_msp_bridge* b, const uint8_t* data, size_t len) {
    if (!b || !b->fc || !data || len == 0u) return 0u;
    return fc_msp_rx(b->fc, data, len);
}

size_t fc_msp_bridge_poll(fc_msp_bridge* b, uint8_t* out, size_t cap) {
    if (!b || !b->fc || !out || cap == 0u) return 0u;
    return fc_msp_poll(b->fc, out, cap);
}

void fc_msp_bridge_step(fc_msp_bridge* b, uint32_t ticks) {
    if (!b || !b->fc || !b->world) return;
    for (uint32_t i = 0; i < ticks; i++) {
        const uint64_t t = b->fc_tick;
        if (b->opts.arm_sim) {
            mt_sim_fc_fill_rc_bf(t, (uint16_t)FC_BRIDGE_HOVER_THROTTLE_US, &b->rc);
        }
        /* В disarmed-режиме RC-вход постоянный (заполнен при создании/reboot). */
        fc_set_rc(b->fc, &b->rc);

        cp_esc_input in;
        memset(&in, 0, sizeof(in));
        if (b->have_out) {
            for (int k = 0; k < 4; k++) in.dshot[k] = b->fout.dshot[k];
            in.dshot_valid = 0x0Fu;
        }
        cp_state st;
        cp_step(b->world, &in, &st);
        mt_sim_fc_fill_sensors(&st, t, &b->fs);
        fc_step(b->fc, &b->fs, &b->fout);
        b->have_out = 1u;
        b->fc_tick++;
    }
}

uint64_t fc_msp_bridge_tick(const fc_msp_bridge* b) {
    return b ? b->fc_tick : 0u;
}

uint64_t fc_msp_bridge_fc_hash(const fc_msp_bridge* b) {
    if (!b || !b->fc) return 0u;
    return fc_state_hash(b->fc);
}

uint64_t fc_msp_bridge_sim_hash(const fc_msp_bridge* b) {
    if (!b || !b->fc || !b->world) return 0u;
    return mt_sim_fc_combined_hash(cp_state_hash(b->world), fc_state_hash(b->fc));
}

int fc_msp_bridge_reboot_pending(const fc_msp_bridge* b) {
    if (!b || !b->have_out) return 0;
    return (b->fout.status_flags & FC_STATUS_REBOOT_REQUIRED) != 0u ? 1 : 0;
}

void fc_msp_bridge_reboot(fc_msp_bridge* b) {
    if (!b || !b->fc || !b->world) return;
    fc_msp_disconnect(b->fc);
    cp_reset(b->world, &b->desc, b->desc.master_seed);
    fc_reset(b->fc, &b->fcfg);
    memset(&b->fout, 0, sizeof(b->fout));
    memset(&b->fs, 0, sizeof(b->fs));
    b->have_out = 0u;
    b->fc_tick = 0u;
    if (b->opts.arm_sim) {
        mt_sim_fc_fill_rc_bf(0u, (uint16_t)FC_BRIDGE_HOVER_THROTTLE_US, &b->rc);
    } else {
        bridge_fill_rc_disarmed(&b->rc);
    }
    fc_set_rc(b->fc, &b->rc);
}

uint32_t fc_msp_bridge_bbl_size(const fc_msp_bridge* b) {
    if (!b || !b->fc) return 0u;
    return fc_blackbox_size(b->fc);
}

const fc_osd_frame* fc_msp_bridge_osd_frame(const fc_msp_bridge* b) {
    if (!b || !b->fc) return NULL;
    return fc_osd_get(b->fc);
}

const uint8_t* fc_msp_bridge_osd_font(const fc_msp_bridge* b, size_t* out_size) {
    if (out_size) *out_size = 0u;
    if (!b || !b->fc) return NULL;
    return fc_osd_font(b->fc, out_size);
}

int fc_msp_bridge_dump_bbl(fc_msp_bridge* b, const char* path) {
    if (!b || !b->fc || !path || path[0] == '\0') return -1;
    const uint32_t size = fc_blackbox_size(b->fc);
    FILE* f = fopen(path, "wb");
    if (!f) return -1;
    if (fc_blackbox_seek(b->fc, 0u) != 0 && size > 0u) {
        fclose(f);
        return -1;
    }
    uint8_t chunk[FC_BB_CHUNK_MAX];
    uint32_t total = 0u;
    for (;;) {
        const size_t got = fc_blackbox_read(b->fc, chunk, sizeof(chunk));
        if (got == 0u) break;
        if (fwrite(chunk, 1u, got, f) != got) {
            fclose(f);
            return -1;
        }
        total += (uint32_t)got;
        if (total >= size) break;
    }
    if (fclose(f) != 0) return -1;
    return (size == 0u || total == size) ? 0 : -1;
}
