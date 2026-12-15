/* mt_replay.h — чтение/запись .mtreplay v2 (канон Agent 08), чтение v1. */
#ifndef MT_REPLAY_H
#define MT_REPLAY_H

#include <stdint.h>
#include <stddef.h>

#define MT_REPLAY_MAGIC "MTREPLAY"
#define MT_REPLAY_VERSION_V1 1u
#define MT_REPLAY_VERSION_V2 2u
#define MT_REPLAY_FLAG_MANIFEST (1u << 0)
#define MT_REPLAY_FLAG_Q15      (1u << 1)

typedef struct {
    char     magic[8];
    uint32_t version;
    uint32_t header_size;
    uint64_t master_seed;
    uint64_t config_hash;
    uint64_t level_hash;
    uint32_t physics_hz;
    uint32_t fc_hz;
    uint32_t profile;
    uint32_t hash_every;
    uint64_t sample_count;
    uint64_t start_tick;
    uint64_t tick_count;
    uint32_t flags;
    uint32_t header_crc32;
    uint32_t file_crc32;
    uint32_t trailer_magic;
    uint64_t final_hash;
    uint64_t manifest_count;
    uint64_t* manifest;          /* malloc'ed, caller frees */
    uint8_t* samples_raw;        /* sample_count * 48, malloc'ed, caller frees */
    uint32_t nan_at_end;
} mt_replay_t;

typedef struct {
    uint64_t tick;
    int16_t  ch[16];
    uint32_t switches;
} mt_replay_sample;

/* Load + validate (v1 or v2). Returns 0 on success, nonzero on error (err message). */
int mt_replay_load(const char* path, mt_replay_t* out, char* err, size_t err_cap);
void mt_replay_free(mt_replay_t* r);

/* Write canonical v2 with manifest (flags = 1|2). Returns 0 on success. */
int mt_replay_write_v2(const char* path, const mt_replay_t* r,
                       const mt_replay_sample* samples,
                       const uint64_t* manifest, uint64_t manifest_count,
                       uint64_t final_hash, char* err, size_t err_cap);

/* Sample accessor from raw bytes. */
void mt_replay_sample_get(const uint8_t* raw, uint64_t index, mt_replay_sample* out);

#endif
