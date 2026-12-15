/* mt_replay.c — .mtreplay v2 reader/writer. Only LE explicit byte offsets. */
#include "mt_replay.h"
#include "mt_xxh64.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int read_file(const char* path, uint8_t** out_buf, size_t* out_size) {
    FILE* f = fopen(path, "rb");
    if (!f) return 1;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return 1; }
    long sz = ftell(f);
    if (sz < 0) { fclose(f); return 1; }
    if (fseek(f, 0, SEEK_SET) != 0) { fclose(f); return 1; }
    uint8_t* buf = (uint8_t*)malloc((size_t)sz + 1);
    if (!buf) { fclose(f); return 1; }
    size_t got = fread(buf, 1, (size_t)sz, f);
    fclose(f);
    if (got != (size_t)sz) { free(buf); return 1; }
    *out_buf = buf;
    *out_size = got;
    return 0;
}

static void set_err(char* err, size_t cap, const char* msg) {
    if (err && cap) {
        size_t n = strlen(msg);
        if (n >= cap) n = cap - 1;
        memcpy(err, msg, n);
        err[n] = '\0';
    }
}

int mt_replay_load(const char* path, mt_replay_t* out, char* err, size_t err_cap) {
    memset(out, 0, sizeof(*out));
    uint8_t* buf = NULL;
    size_t size = 0;
    if (read_file(path, &buf, &size)) { set_err(err, err_cap, "cannot read file"); return 1; }
    if (size < 112 || memcmp(buf, MT_REPLAY_MAGIC, 8) != 0) {
        set_err(err, err_cap, "bad magic or too small"); free(buf); return 1;
    }
    memcpy(out->magic, buf, 8);
    out->version = mt_get_u32le(buf + 8);
    out->header_size = mt_get_u32le(buf + 12);
    out->file_crc32 = 0;
    if (out->version == MT_REPLAY_VERSION_V2) {
        if (out->header_size != 96) { set_err(err, err_cap, "bad header_size"); free(buf); return 1; }
        if (size < 112) { set_err(err, err_cap, "file too small"); free(buf); return 1; }
        uint32_t hcrc = mt_get_u32le(buf + 88);
        out->header_crc32 = hcrc;
        if (hcrc != mt_crc32c(buf, 88)) { set_err(err, err_cap, "header_crc32 mismatch"); free(buf); return 1; }
        out->master_seed = mt_get_u64le(buf + 16);
        out->config_hash = mt_get_u64le(buf + 24);
        out->level_hash = mt_get_u64le(buf + 32);
        out->physics_hz = mt_get_u32le(buf + 40);
        out->fc_hz = mt_get_u32le(buf + 44);
        out->profile = mt_get_u32le(buf + 48);
        out->hash_every = mt_get_u32le(buf + 52);
        out->sample_count = mt_get_u64le(buf + 56);
        out->start_tick = mt_get_u64le(buf + 64);
        out->tick_count = mt_get_u64le(buf + 72);
        out->flags = mt_get_u32le(buf + 80);
        uint32_t trailer_magic = mt_get_u32le(buf + size - 4);
        if (trailer_magic != 0x4C52544Du) { set_err(err, err_cap, "bad trailer magic"); free(buf); return 1; }
        uint32_t fcrc = mt_get_u32le(buf + size - 8);
        if (fcrc != mt_crc32c(buf, size - 16)) { set_err(err, err_cap, "file_crc32 mismatch"); free(buf); return 1; }
        out->trailer_magic = trailer_magic;
        out->file_crc32 = fcrc;
        out->final_hash = mt_get_u64le(buf + size - 16);
        if (out->hash_every == 0) { set_err(err, err_cap, "hash_every=0"); free(buf); return 1; }
        if (out->tick_count == 0) { set_err(err, err_cap, "tick_count=0"); free(buf); return 1; }
        uint64_t need = 96u + out->sample_count * 48u;
        if (need + 16u > (uint64_t)size) { set_err(err, err_cap, "samples overflow"); free(buf); return 1; }
        size_t p = 96;
        if (out->sample_count) {
            out->samples_raw = (uint8_t*)malloc((size_t)out->sample_count * 48u);
            if (!out->samples_raw) { set_err(err, err_cap, "oom"); free(buf); return 1; }
            memcpy(out->samples_raw, buf + p, (size_t)out->sample_count * 48u);
        }
        p = (size_t)need;
        if (out->flags & MT_REPLAY_FLAG_MANIFEST) {
            if (p + 8 > size - 16) { set_err(err, err_cap, "manifest truncated"); mt_replay_free(out); free(buf); return 1; }
            uint64_t hc = mt_get_u64le(buf + p); p += 8;
            if (p + hc * 8u > size - 16) { set_err(err, err_cap, "manifest count overflow"); mt_replay_free(out); free(buf); return 1; }
            out->manifest_count = hc;
            if (hc) {
                out->manifest = (uint64_t*)malloc((size_t)hc * 8u);
                if (!out->manifest) { set_err(err, err_cap, "oom"); mt_replay_free(out); free(buf); return 1; }
                for (uint64_t i = 0; i < hc; i++) out->manifest[i] = mt_get_u64le(buf + p + i * 8u);
                p += (size_t)hc * 8u;
            }
        }
        if (p != size - 16) { set_err(err, err_cap, "unexpected trailing bytes"); mt_replay_free(out); free(buf); return 1; }
    } else if (out->version == MT_REPLAY_VERSION_V1) {
        if (out->header_size != 64 || size < 64) { set_err(err, err_cap, "bad v1 header"); free(buf); return 1; }
        out->master_seed = mt_get_u64le(buf + 16);
        out->config_hash = mt_get_u64le(buf + 24);
        out->level_hash = mt_get_u64le(buf + 32);
        out->physics_hz = mt_get_u32le(buf + 40);
        out->fc_hz = mt_get_u32le(buf + 44);
        out->sample_count = mt_get_u64le(buf + 48);
        out->start_tick = mt_get_u64le(buf + 56);
        out->hash_every = 100;
        out->flags = MT_REPLAY_FLAG_Q15;
        if (size < 64u + out->sample_count * 48u) { set_err(err, err_cap, "v1 samples truncated"); free(buf); return 1; }
        if (out->sample_count) {
            out->samples_raw = (uint8_t*)malloc((size_t)out->sample_count * 48u);
            if (!out->samples_raw) { set_err(err, err_cap, "oom"); free(buf); return 1; }
            memcpy(out->samples_raw, buf + 64, (size_t)out->sample_count * 48u);
        }
        /* v1 duration: hashes follow after samples if present; derive from final line if absent. */
        out->tick_count = 0;
        size_t p = 64u + (size_t)out->sample_count * 48u;
        if (p + 16 <= size) {
            uint64_t hc = mt_get_u64le(buf + p);
            if (p + 8 + hc * 8 + 8 == size) {
                out->manifest_count = hc;
                out->manifest = (uint64_t*)malloc((size_t)(hc ? hc : 1) * 8u);
                if (out->manifest) {
                    for (uint64_t i = 0; i < hc; i++) out->manifest[i] = mt_get_u64le(buf + p + 8 + i * 8u);
                    out->final_hash = mt_get_u64le(buf + p + 8 + hc * 8u);
                }
            }
        }
    } else {
        set_err(err, err_cap, "unsupported version");
        free(buf);
        return 1;
    }
    free(buf);
    return 0;
}

void mt_replay_free(mt_replay_t* r) {
    if (!r) return;
    free(r->manifest);
    free(r->samples_raw);
    memset(r, 0, sizeof(*r));
}

void mt_replay_sample_get(const uint8_t* raw, uint64_t index, mt_replay_sample* out) {
    const uint8_t* p = raw + index * 48u;
    out->tick = mt_get_u64le(p);
    for (int i = 0; i < 16; i++) {
        uint16_t u = (uint16_t)p[8 + i * 2] | ((uint16_t)p[9 + i * 2] << 8);
        out->ch[i] = (int16_t)u;
    }
    out->switches = mt_get_u32le(p + 40);
}

int mt_replay_write_v2(const char* path, const mt_replay_t* r,
                       const mt_replay_sample* samples,
                       const uint64_t* manifest, uint64_t manifest_count,
                       uint64_t final_hash, char* err, size_t err_cap) {
    uint64_t sample_count = r->sample_count;
    size_t total = 96u + (size_t)sample_count * 48u + 8u + (size_t)manifest_count * 8u + 16u;
    uint8_t* buf = (uint8_t*)calloc(1, total);
    if (!buf) { set_err(err, err_cap, "oom"); return 1; }
    memcpy(buf, MT_REPLAY_MAGIC, 8);
    mt_put_u32le(buf + 8, MT_REPLAY_VERSION_V2);
    mt_put_u32le(buf + 12, 96);
    mt_put_u64le(buf + 16, r->master_seed);
    mt_put_u64le(buf + 24, r->config_hash);
    mt_put_u64le(buf + 32, r->level_hash);
    mt_put_u32le(buf + 40, r->physics_hz ? r->physics_hz : 8000u);
    mt_put_u32le(buf + 44, r->fc_hz ? r->fc_hz : 8000u);
    mt_put_u32le(buf + 48, r->profile);
    mt_put_u32le(buf + 52, r->hash_every ? r->hash_every : 100u);
    mt_put_u64le(buf + 56, sample_count);
    mt_put_u64le(buf + 64, r->start_tick);
    mt_put_u64le(buf + 72, r->tick_count);
    mt_put_u32le(buf + 80, MT_REPLAY_FLAG_MANIFEST | MT_REPLAY_FLAG_Q15);
    mt_put_u32le(buf + 84, 0);
    mt_put_u32le(buf + 88, mt_crc32c(buf, 88));
    mt_put_u32le(buf + 92, 0);
    size_t p = 96;
    for (uint64_t i = 0; i < sample_count; i++) {
        mt_put_u64le(buf + p, samples[i].tick);
        for (int k = 0; k < 16; k++) {
            uint16_t u = (uint16_t)samples[i].ch[k];
            buf[p + 8 + k * 2] = (uint8_t)(u & 0xFFu);
            buf[p + 9 + k * 2] = (uint8_t)(u >> 8);
        }
        mt_put_u32le(buf + p + 40, samples[i].switches);
        mt_put_u32le(buf + p + 44, 0);
        p += 48;
    }
    mt_put_u64le(buf + p, manifest_count); p += 8;
    for (uint64_t i = 0; i < manifest_count; i++) { mt_put_u64le(buf + p, manifest[i]); p += 8; }
    mt_put_u64le(buf + p, final_hash); p += 8;
    mt_put_u32le(buf + p, mt_crc32c(buf, p - 8)); p += 4;
    mt_put_u32le(buf + p, 0x4C52544Du);
    FILE* f = fopen(path, "wb");
    if (!f) { free(buf); set_err(err, err_cap, "cannot write file"); return 1; }
    size_t wr = fwrite(buf, 1, total, f);
    fclose(f);
    free(buf);
    if (wr != total) { set_err(err, err_cap, "short write"); return 1; }
    return 0;
}
