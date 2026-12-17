/* fc_stub.c — детерминированная заглушка fc_sitl (Stage 0): газ 0, OSD пуст.
 * Заменяется реальной интеграцией Betaflight 4.5.1 на Stage 2.
 */
#include "mt_api/fc_sitl.h"
#include "mt_xxh64.h"
#include <stdlib.h>
#include <string.h>

struct fc_ctx {
    fc_config cfg;
    fc_rc_input rc;
    fc_osd_frame osd;
    fc_outputs out;
    uint8_t msp_out[256];
    uint8_t bb_chunk[256];
    uint64_t hash;
    fc_stats stats;
};

fc_ctx* fc_create(const fc_config* cfg, const mt_alloc* alloc) {
    fc_ctx* c;
    if (alloc && alloc->alloc) c = (fc_ctx*)alloc->alloc(alloc->ctx, sizeof(fc_ctx), 8);
    else c = (fc_ctx*)malloc(sizeof(fc_ctx));
    if (!c) return NULL;
    memset(c, 0, sizeof(*c));
    /* T-062/ADR-031: cfg.tune (нулевой у вызывающих) хранится как часть
     * fc_config; заглушка его не использует. */
    if (cfg) c->cfg = *cfg;
    for (int i = 0; i < 16; i++) c->rc.rc_us[i] = (i == 3) ? 1000u : 1500u;
    c->rc.channel_count = 16;
    c->hash = 0xCBF29CE484222325ULL;
    return c;
}
void fc_destroy(fc_ctx* c) { free(c); }
void fc_reset(fc_ctx* c, const fc_config* cfg) {
    if (!c) return;
    if (cfg) c->cfg = *cfg;
    memset(&c->osd, 0, sizeof(c->osd));
    c->hash = 0xCBF29CE484222325ULL;
}
int fc_validate_config(const fc_config* cfg, char* err, size_t err_cap) {
    if (err && err_cap) err[0] = '\0';
    if (!cfg) return 0;
    return 1;
}
void fc_set_rc(fc_ctx* c, const fc_rc_input* rc) {
    if (!c || !rc) return;
    c->rc = *rc;
}
void fc_step(fc_ctx* c, const fc_sensors* s, fc_outputs* out) {
    if (!c) return;
    (void)s;
    c->out.dshot[0] = c->out.dshot[1] = c->out.dshot[2] = c->out.dshot[3] = 0;
    for (int i = 0; i < 4; i++) { c->out.motor_cmd[i] = 0.0f; c->out.dshot[i] = 0; }
    c->out.osd = &c->osd;
    c->out.msp_out = NULL; c->out.msp_len = 0;
    c->out.bb_chunk = NULL; c->out.bb_len = 0;
    c->osd.seq++;
    c->hash ^= c->osd.seq; c->hash *= 0x100000001B3ULL;
    if (out) *out = c->out;
}
size_t fc_msp_rx(fc_ctx* c, const uint8_t* in, size_t len) { (void)c; (void)in; (void)len; return 0; }
size_t fc_msp_poll(fc_ctx* c, uint8_t* out, size_t cap) { (void)c; (void)out; (void)cap; return 0; }
size_t fc_msp_tx_pending(const fc_ctx* c) { (void)c; return 0; }
void fc_msp_disconnect(fc_ctx* c) { (void)c; }
size_t fc_blackbox_read(fc_ctx* c, uint8_t* out, size_t cap) { (void)c; (void)out; (void)cap; return 0; }
int fc_blackbox_seek(fc_ctx* c, uint32_t addr) { (void)c; (void)addr; return 0; }
uint32_t fc_blackbox_size(const fc_ctx* c) { (void)c; return 0; }
uint32_t fc_blackbox_capacity(const fc_ctx* c) { (void)c; return (uint32_t)FC_DEFAULT_FLASH_MB * 1024u * 1024u; }
uint32_t fc_blackbox_flash_offset(const fc_ctx* c) { (void)c; return 0; }
void fc_blackbox_erase(fc_ctx* c) { (void)c; }
const fc_osd_frame* fc_osd_get(const fc_ctx* c) { return c ? &c->osd : NULL; }
const uint8_t* fc_osd_font(const fc_ctx* c, size_t* out_size) { (void)c; if (out_size) *out_size = 0; return NULL; }
int fc_osd_upload_glyph(fc_ctx* c, uint8_t addr, const uint8_t glyph[FC_OSD_GLYPH_BYTES]) { (void)c; (void)addr; (void)glyph; return 0; }
uint64_t fc_state_hash(const fc_ctx* c) { return c ? c->hash : 0; }
void fc_get_stats(const fc_ctx* c, fc_stats* out) { if (out) { memset(out, 0, sizeof(*out)); (void)c; } }
const char* fc_version_string(void) { return "fc_sitl 2.0 stub (Stage 0)"; }
uint32_t fc_abi_version(void) { return FC_SITL_ABI_VERSION; }
