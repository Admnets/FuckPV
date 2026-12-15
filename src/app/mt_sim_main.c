/* mt_sim_main.c — headless-симулятор Stage 0: реплей .mtreplay v2, hash-лог, генерация
 * эталонного реплея free_fall. Линкуется только core_math + core_physics(stub) + fc_sitl(stub).
 */
#include "mt_api/mt_api.h"
#include "mt_api/core_math.h"
#include "mt_api/core_physics.h"
#include "mt_api/fc_sitl.h"
#include "mt_xxh64.h"
#include "mt_replay.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_HASHES 100000u

typedef struct {
    uint64_t tick;
    uint64_t hash;
    uint32_t nan;
} hash_rec;

static void print_usage(void) {
    printf("usage:\n"
           "  mt_sim --headless --replay <file.mtreplay> [--ticks N] [--hash-every K]\n"
           "         [--out hashes.txt] [--platform LABEL] [--scenario NAME] [--allow-nan]\n"
           "  mt_sim --headless --gen-replay <file.mtreplay> [--ticks N] [--hash-every K]\n"
           "         [--seed S] [--config-hash H] [--level-hash H]\n");
}

static int run_sim(const mt_replay_t* rep, uint64_t tick_count, uint32_t hash_every,
                   hash_rec* hashes, size_t* hash_count, uint64_t* final_hash, uint64_t* final_nan) {
    cp_desc desc;
    memset(&desc, 0, sizeof(desc));
    desc.struct_size = (uint32_t)sizeof(desc);
    desc.abi_version = CP_API_VERSION;
    desc.master_seed = rep ? rep->master_seed : 1u;
    cp_world* w = cp_create(&desc, NULL);
    if (!w) return 1;
    cp_reset(w, &desc, rep ? rep->master_seed : 1u);

    size_t n = 0;
    uint64_t start = rep ? rep->start_tick : 0;
    uint32_t nan_total = 0;

    if (n < MAX_HASHES) {
        hashes[n].tick = start;
        hashes[n].hash = cp_state_hash(w);
        hashes[n].nan = 0;
        n++;
    }

    uint64_t sample_idx = 0;
    mt_replay_sample cur;
    int have_sample = 0;
    if (rep && rep->sample_count) {
        mt_replay_sample_get(rep->samples_raw, 0, &cur);
        have_sample = 1;
        sample_idx = 0;
    }
    cp_esc_input in;
    memset(&in, 0, sizeof(in));
    cp_state st;

    for (uint64_t i = 1; i <= tick_count; i++) {
        uint64_t gtick = start + i;
        if (rep) {
            while (sample_idx + 1 < rep->sample_count) {
                mt_replay_sample next;
                mt_replay_sample_get(rep->samples_raw, sample_idx + 1, &next);
                if (next.tick <= gtick) {
                    sample_idx++;
                    cur = next;
                    have_sample = 1;
                } else break;
            }
            if (!have_sample && sample_idx < rep->sample_count) {
                mt_replay_sample_get(rep->samples_raw, sample_idx, &cur);
                have_sample = 1;
            }
        }
        (void)have_sample;
        cp_step(w, &in, &st);
        if (st.nan_count > 0) nan_total += (uint32_t)st.nan_count;
        if (hash_every && (i % hash_every == 0)) {
            if (n < MAX_HASHES) {
                hashes[n].tick = gtick;
                hashes[n].hash = cp_state_hash(w);
                hashes[n].nan = nan_total;
                n++;
            }
        }
    }
    *final_hash = cp_state_hash(w);
    *final_nan = nan_total;
    if (n == 0 || hashes[n - 1].tick != start + tick_count) {
        if (n < MAX_HASHES) {
            hashes[n].tick = start + tick_count;
            hashes[n].hash = *final_hash;
            hashes[n].nan = nan_total;
            n++;
        }
    }
    *hash_count = n;
    cp_destroy(w);
    return 0;
}

static int write_hashlog(const char* path, const char* scenario, const char* platform,
                         const mt_replay_t* rep, uint32_t hash_every, uint64_t ticks,
                         const hash_rec* hashes, size_t n) {
    FILE* f = path ? fopen(path, "wb") : stdout;
    if (!f) { fprintf(stderr, "cannot open output\n"); return 1; }
    fprintf(f, "# mt_hashes v2\n");
    fprintf(f, "# scenario=%s\n", scenario && scenario[0] ? scenario : "free_fall");
    fprintf(f, "# platform=%s\n", platform ? platform : "local");
    fprintf(f, "# replay_crc32=0x%08x\n", rep ? rep->file_crc32 : 0u);
    fprintf(f, "# config_hash=0x%016llx\n", (unsigned long long)(rep ? rep->config_hash : 0u));
    fprintf(f, "# profile=%s\n", (rep && rep->profile == 0) ? "low" : ((rep && rep->profile == 1) ? "medium" : "high"));
    fprintf(f, "# hash_every=%u\n", hash_every);
    fprintf(f, "# ticks=%llu\n", (unsigned long long)ticks);
    for (size_t i = 0; i < n; i++) {
        if (i + 1 == n && hashes[i].nan) {
            fprintf(f, "%llu 0x%016llx nan=%u\n", (unsigned long long)hashes[i].tick,
                    (unsigned long long)hashes[i].hash, hashes[i].nan);
        } else {
            fprintf(f, "%llu 0x%016llx\n", (unsigned long long)hashes[i].tick,
                    (unsigned long long)hashes[i].hash);
        }
    }
    if (f != stdout) fclose(f);
    return 0;
}

int main(int argc, char** argv) {
    int headless = 0;
    const char* replay_path = NULL;
    const char* gen_path = NULL;
    const char* out_path = NULL;
    const char* platform = "local";
    const char* scenario = "free_fall";
    uint64_t ticks_override = 0;
    uint32_t hash_every_override = 0;
    uint64_t seed = 1u;
    uint64_t config_hash = 0u, level_hash = 0u;
    int allow_nan = 0;

    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--headless")) headless = 1;
        else if (!strcmp(argv[i], "--replay") && i + 1 < argc) replay_path = argv[++i];
        else if (!strcmp(argv[i], "--gen-replay") && i + 1 < argc) gen_path = argv[++i];
        else if (!strcmp(argv[i], "--out") && i + 1 < argc) out_path = argv[++i];
        else if (!strcmp(argv[i], "--platform") && i + 1 < argc) platform = argv[++i];
        else if (!strcmp(argv[i], "--scenario") && i + 1 < argc) scenario = argv[++i];
        else if (!strcmp(argv[i], "--ticks") && i + 1 < argc) ticks_override = strtoull(argv[++i], NULL, 0);
        else if (!strcmp(argv[i], "--hash-every") && i + 1 < argc) hash_every_override = (uint32_t)strtoul(argv[++i], NULL, 0);
        else if (!strcmp(argv[i], "--seed") && i + 1 < argc) seed = strtoull(argv[++i], NULL, 0);
        else if (!strcmp(argv[i], "--config-hash") && i + 1 < argc) config_hash = strtoull(argv[++i], NULL, 0);
        else if (!strcmp(argv[i], "--level-hash") && i + 1 < argc) level_hash = strtoull(argv[++i], NULL, 0);
        else if (!strcmp(argv[i], "--allow-nan")) allow_nan = 1;
        else if (!strcmp(argv[i], "--help") || !strcmp(argv[i], "-h")) { print_usage(); return 0; }
        else { fprintf(stderr, "unknown arg: %s\n", argv[i]); print_usage(); return 2; }
    }
    (void)headless;

    mt_fp_env_init();
    hash_rec* hashes = (hash_rec*)malloc(sizeof(hash_rec) * MAX_HASHES);
    if (!hashes) return 1;

    if (gen_path) {
        mt_replay_t rep;
        memset(&rep, 0, sizeof(rep));
        rep.version = MT_REPLAY_VERSION_V2;
        rep.header_size = 96;
        rep.master_seed = seed;
        rep.config_hash = config_hash;
        rep.level_hash = level_hash;
        rep.physics_hz = 8000;
        rep.fc_hz = 8000;
        rep.profile = 2;
        rep.hash_every = hash_every_override ? hash_every_override : 100u;
        rep.sample_count = 0;
        rep.start_tick = 0;
        rep.tick_count = ticks_override ? ticks_override : 8000u;
        size_t hn = 0;
        uint64_t final_hash = 0, final_nan = 0;
        if (run_sim(&rep, rep.tick_count, rep.hash_every, hashes, &hn, &final_hash, &final_nan)) {
            free(hashes); return 1;
        }
        uint64_t* manifest = (uint64_t*)malloc(sizeof(uint64_t) * hn);
        if (!manifest) { free(hashes); return 1; }
        for (size_t i = 0; i < hn; i++) manifest[i] = hashes[i].hash;
        char err[128];
        if (mt_replay_write_v2(gen_path, &rep, NULL, manifest, hn, final_hash, err, sizeof(err))) {
            fprintf(stderr, "write replay failed: %s\n", err);
            free(manifest); free(hashes); return 1;
        }
        free(manifest);
        printf("wrote %s: ticks=%llu hashes=%zu final=0x%016llx\n", gen_path,
               (unsigned long long)rep.tick_count, hn, (unsigned long long)final_hash);
        free(hashes);
        return 0;
    }

    if (!replay_path) { print_usage(); free(hashes); return 2; }

    mt_replay_t rep;
    char err[128];
    if (mt_replay_load(replay_path, &rep, err, sizeof(err))) {
        fprintf(stderr, "replay error: %s\n", err);
        free(hashes);
        return 3;
    }
    uint64_t ticks = ticks_override ? ticks_override : rep.tick_count;
    uint32_t every = hash_every_override ? hash_every_override : (rep.hash_every ? rep.hash_every : 100u);
    if (rep.version == MT_REPLAY_VERSION_V1 && ticks_override == 0) {
        fprintf(stderr, "v1 replay requires --ticks\n");
        mt_replay_free(&rep); free(hashes); return 3;
    }
    size_t hn = 0;
    uint64_t final_hash = 0, final_nan = 0;
    if (run_sim(&rep, ticks, every, hashes, &hn, &final_hash, &final_nan)) {
        mt_replay_free(&rep); free(hashes); return 1;
    }
    if (rep.version == MT_REPLAY_VERSION_V1) rep.tick_count = ticks;
    int mismatch = 0;
    if (rep.manifest_count) {
        if (rep.manifest_count != (uint64_t)hn) {
            fprintf(stderr, "manifest count mismatch: replay=%llu computed=%zu\n",
                    (unsigned long long)rep.manifest_count, hn);
            mismatch = 1;
        }
        uint64_t m = rep.manifest_count < (uint64_t)hn ? rep.manifest_count : (uint64_t)hn;
        for (uint64_t i = 0; i < m; i++) {
            if (rep.manifest[i] != hashes[i].hash) {
                fprintf(stderr, "first hash mismatch at tick %llu: want 0x%016llx got 0x%016llx\n",
                        (unsigned long long)hashes[i].tick,
                        (unsigned long long)rep.manifest[i], (unsigned long long)hashes[i].hash);
                mismatch = 1;
                break;
            }
        }
        if (rep.final_hash && rep.final_hash != final_hash) {
            fprintf(stderr, "final hash mismatch: want 0x%016llx got 0x%016llx\n",
                    (unsigned long long)rep.final_hash, (unsigned long long)final_hash);
            mismatch = 1;
        }
    }
    if (final_nan && !allow_nan) { fprintf(stderr, "NaN detected (R14)\n"); mismatch = 1; }
    write_hashlog(out_path, scenario, platform, &rep, every, ticks, hashes, hn);
    if (!out_path) {
        fprintf(stderr, "final_hash=0x%016llx ticks=%llu hashes=%zu\n",
                (unsigned long long)final_hash, (unsigned long long)ticks, hn);
    }
    mt_replay_free(&rep);
    free(hashes);
    return mismatch ? 1 : 0;
}
