/* test_replay.c — тесты .mtreplay v2 (запись/чтение/CRC/сэмплы) и чтения v1 (AUDIT-001 A-004). */
#include "mt_replay.h"
#include "mt_xxh64.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails = 0;
#define CHECK(c, m) do { if (!(c)) { printf("FAIL: %s\n", m); fails++; } } while (0)

static void write_v1(const char* path) {
    uint8_t hdr[64];
    memset(hdr, 0, sizeof(hdr));
    memcpy(hdr, MT_REPLAY_MAGIC, 8);
    mt_put_u32le(hdr + 8, 1u);          /* version */
    mt_put_u32le(hdr + 12, 64u);        /* header_size */
    mt_put_u64le(hdr + 16, 0x1234ULL);  /* seed */
    mt_put_u64le(hdr + 24, 0xAAAAULL);  /* config hash */
    mt_put_u64le(hdr + 32, 0xBBBBULL);  /* level hash */
    mt_put_u32le(hdr + 40, 8000u);
    mt_put_u32le(hdr + 44, 8000u);
    mt_put_u64le(hdr + 48, 1u);         /* sample_count */
    mt_put_u64le(hdr + 56, 0u);         /* start_tick */
    uint8_t smp[48];
    memset(smp, 0, sizeof(smp));
    mt_put_u64le(smp, 10u);
    uint16_t v = 32767u;
    smp[8 + 2] = (uint8_t)(v & 0xFFu);
    smp[9 + 2] = (uint8_t)(v >> 8);
    mt_put_u32le(smp + 40, 0x5u);
    FILE* f = fopen(path, "wb");
    if (!f) return;
    if (fwrite(hdr, 1, 64, f) != 64u || fwrite(smp, 1, 48, f) != 48u) {
        fclose(f);
        return;
    }
    fclose(f);
}

int main(int argc, char** argv) {
    const char* dir = argc > 1 ? argv[1] : ".";
    char p2[512], p1[512], pbad[512];
    snprintf(p2, sizeof(p2), "%s/test_replay_v2.mtreplay", dir);
    snprintf(p1, sizeof(p1), "%s/test_replay_v1.mtreplay", dir);
    snprintf(pbad, sizeof(pbad), "%s/test_replay_bad.mtreplay", dir);

    mt_replay_sample samples[2];
    memset(samples, 0, sizeof(samples));
    samples[0].tick = 0;
    samples[0].ch[0] = 32767; samples[0].ch[1] = -32768; samples[0].ch[3] = 16384;
    samples[0].switches = 0x3u;
    samples[1].tick = 123;
    samples[1].ch[0] = -1000;
    uint64_t manifest[3] = { 0x1111ULL, 0x2222ULL, 0x3333ULL };

    mt_replay_t rep;
    memset(&rep, 0, sizeof(rep));
    rep.version = 2;
    rep.header_size = 96;
    rep.master_seed = 0xDEADBEEFULL;
    rep.config_hash = 0xCAFEULL;
    rep.level_hash = 0xBEEFULL;
    rep.physics_hz = 8000;
    rep.fc_hz = 8000;
    rep.profile = 2;
    rep.hash_every = 100;
    rep.sample_count = 2;
    rep.start_tick = 0;
    rep.tick_count = 8000;
    char err[128];
    CHECK(mt_replay_write_v2(p2, &rep, samples, manifest, 3, 0x9999ULL, err, sizeof(err)) == 0, "write v2");

    mt_replay_t ld;
    CHECK(mt_replay_load(p2, &ld, err, sizeof(err)) == 0, "load v2");
    CHECK(ld.version == 2 && ld.sample_count == 2 && ld.tick_count == 8000, "v2 header fields");
    CHECK(ld.file_crc32 != 0 && ld.header_crc32 != 0, "v2 CRCs stored");
    CHECK(ld.manifest_count == 3 && ld.manifest[2] == 0x3333ULL, "v2 manifest");
    CHECK(ld.final_hash == 0x9999ULL, "v2 final hash");
    mt_replay_sample s0, s1;
    mt_replay_sample_get(ld.samples_raw, 0, &s0);
    mt_replay_sample_get(ld.samples_raw, 1, &s1);
    CHECK(s0.tick == 0 && s0.ch[0] == 32767 && s0.ch[1] == -32768 && s0.ch[3] == 16384 && s0.switches == 3, "v2 sample 0");
    CHECK(s1.tick == 123 && s1.ch[0] == -1000, "v2 sample 1");
    mt_replay_free(&ld);

    /* corrupt a sample byte -> file_crc32 must fail */
    FILE* f = fopen(p2, "rb");
    CHECK(f != NULL, "reopen v2");
    if (f) {
        fseek(f, 0, SEEK_END);
        long sz = ftell(f);
        fseek(f, 0, SEEK_SET);
        uint8_t* buf = (uint8_t*)malloc((size_t)sz);
        CHECK(fread(buf, 1, (size_t)sz, f) == (size_t)sz, "reread v2");
        fclose(f);
        buf[120] ^= 0xFFu;
        f = fopen(pbad, "wb");
        CHECK(f != NULL, "open corrupted v2");
        if (f) {
            CHECK(fwrite(buf, 1, (size_t)sz, f) == (size_t)sz, "write corrupted v2");
            fclose(f);
        }
        free(buf);
        mt_replay_t bad;
        CHECK(mt_replay_load(pbad, &bad, err, sizeof(err)) != 0, "v2 corrupted file rejected");
    }

    /* v1 */
    write_v1(p1);
    mt_replay_t v1;
    CHECK(mt_replay_load(p1, &v1, err, sizeof(err)) == 0, "load v1");
    CHECK(v1.version == 1 && v1.sample_count == 1 && v1.master_seed == 0x1234ULL, "v1 header");
    mt_replay_sample vs;
    mt_replay_sample_get(v1.samples_raw, 0, &vs);
    CHECK(vs.tick == 10 && vs.ch[1] == 32767 && vs.switches == 5, "v1 sample");
    mt_replay_free(&v1);

    printf("%s (%d failures)\n", fails ? "RESULT: FAIL" : "RESULT: ALL OK", fails);
    return fails ? 1 : 0;
}
