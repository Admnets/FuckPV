/* mt_sim_main.c — headless-симулятор Stage 1: реплей .mtreplay v2, hash-лог, генерация
 * эталонных реплеев по детерминированным сценариям (free_fall/hover/step/terminal/crash).
 * Линкуется core_math + core_physics (реальный фасад) + fc_sitl(stub).
 * cp_desc: по умолчанию — захардкоженный пресет 5" freestyle (mt_default_desc);
 * с --preset <file> или --preset-name <3|5|7> — JSON-пресет через mt_preset (T-002).
 *
 * Сценарии детерминированы (без time/rand): вход ESC формируется по сценарию и состоянию,
 * а не из реплей-семплов. Входы на каждом тике:
 *   free_fall / terminal / crash — нулевой вход;
 *   hover  — замкнутый по вертикальной скорости контроллер газа (интегратор по -vy + P),
 *            стартовый газ 560 (пресет 5", как в test_core_physics.c);
 *   step   — hover 1 с, затем +12% общего газа на 0.5 с, затем возврат.
 */
#include "mt_api/mt_api.h"
#include "mt_api/core_math.h"
#include "mt_api/core_physics.h"
#include "mt_api/fc_sitl.h"
#include "mt_xxh64.h"
#include "mt_replay.h"
#include "mt_default_desc.h"
#include "mt_preset.h"
#include "mt_sim_fc.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_HASHES 100000u

#define SCEN_ARM_TICKS  2600u   /* 0.325 с нулевого газа с валидными кадрами (арминг ESC) */
#define SCEN_BASE_INIT  560.0f  /* стартовый газ (test_core_physics.c) */
#define SCEN_P_GAIN     120.0f  /* P вокруг целевой вертикальной скорости 0 */
#define SCEN_KI_STEP    0.010f  /* шаг интегратора по -vy */
#define SCEN_GAS_LO     48.0f
#define SCEN_GAS_HI     2047.0f
#define SCEN_HOVER_FC_THROTTLE_US 1256u  /* RC газ висения/компенсации просадки (T-004) */
/* T-014: RC газ сценария hover_bf (desktop Betaflight 4.5.1, 5" пресет). Подобран
 * по 60-с прогону с реальным FC (ICM42688P, FC_IMU_INTERNAL): 1242 мкс держат
 * высоту около стартовой (y ∈ [-26; +14] м, финал +12 м), без крашей/респавнов;
 * компенсирует просадку батареи. */
#define SCEN_HOVER_BF_THROTTLE_US 1242u

typedef enum {
    SC_FREE_FALL,
    SC_HOVER,
    SC_STEP,
    SC_TERMINAL,
    SC_CRASH,
    SC_HOVER_FC,
    SC_HOVER_BF
} scen_kind;

typedef struct {
    uint8_t  kind;
    uint32_t step_start;    /* SC_STEP: начало ступеньки (1 с = 8000 тиков) */
    uint32_t step_end;      /* SC_STEP: конец ступеньки (0.5 с -> 12000 тиков) */
    float    step_boost;    /* относительный прирост газа на ступеньке */
} scen_cfg;

typedef struct {
    float    base;
    float    step_gas_cmd;
    uint8_t  step_captured;
} scen_run;

static uint64_t scen_default_ticks(uint8_t kind) {
    switch (kind) {
        case SC_HOVER:    return 80000u;   /* 10 с */
        case SC_STEP:     return 32000u;   /* 4 с */
        case SC_TERMINAL: return 96000u;   /* 12 с */
        case SC_CRASH:    return 12000u;   /* 1.5 с */
        case SC_HOVER_FC: return 480000u;  /* 60 с, hover_60s (determinism_spec §7) */
        case SC_HOVER_BF: return 480000u;  /* 60 с, hover_60s на Betaflight (T-014) */
        case SC_FREE_FALL:
        default:          return 8000u;    /* 1 с (как было) */
    }
}

static scen_kind scen_parse(const char* name, scen_cfg* cfg) {
    if (!name) return SC_FREE_FALL;
    if (!strcmp(name, "free_fall")) return SC_FREE_FALL;
    if (!strcmp(name, "hover"))     return SC_HOVER;
    if (!strcmp(name, "step")) {
        cfg->step_start = 8000u;
        cfg->step_end = 12000u;
        cfg->step_boost = 1.12f;
        return SC_STEP;
    }
    if (!strcmp(name, "terminal"))  return SC_TERMINAL;
    if (!strcmp(name, "crash"))     return SC_CRASH;
#ifdef MT_FC_BACKEND_CLEANROOM
    if (!strcmp(name, "hover_fc"))  return SC_HOVER_FC;
#endif
#ifdef MT_FC_BACKEND_BETAFLIGHT
    if (!strcmp(name, "hover_bf"))  return SC_HOVER_BF;
#endif
    return (scen_kind)0xFFFFu; /* invalid */
}

static const char* scen_name(uint8_t kind) {
    switch (kind) {
        case SC_HOVER:    return "hover";
        case SC_STEP:     return "step";
        case SC_TERMINAL: return "terminal";
        case SC_CRASH:    return "crash";
        case SC_HOVER_FC: return "hover_fc";
        case SC_HOVER_BF: return "hover_bf";
        case SC_FREE_FALL:
        default:          return "free_fall";
    }
}

static void scen_fill_input(const scen_cfg* cfg, uint64_t gtick, const cp_state* st,
                            scen_run* r, cp_esc_input* out) {
    memset(out, 0, sizeof(*out));
    uint8_t kind = cfg->kind;
    if (kind == SC_FREE_FALL || kind == SC_TERMINAL || kind == SC_CRASH) return;

    /* hover / step: после армирующей паузы — контроллер вертикальной скорости */
    out->dshot_valid = 0x0Fu;
    if (gtick <= SCEN_ARM_TICKS) {
        for (int i = 0; i < 4; i++) out->dshot[i] = 0u;
        return;
    }
    float vy = st->pose.vel.y;
    if (kind == SC_STEP && gtick >= cfg->step_start && gtick < cfg->step_end) {
        if (!r->step_captured) {
            r->base += (-vy) * SCEN_KI_STEP;
            if (r->base < SCEN_GAS_LO) r->base = SCEN_GAS_LO;
            if (r->base > SCEN_GAS_HI) r->base = SCEN_GAS_HI;
            float gas = r->base - vy * SCEN_P_GAIN;
            if (gas < SCEN_GAS_LO) gas = SCEN_GAS_LO;
            if (gas > SCEN_GAS_HI) gas = SCEN_GAS_HI;
            r->step_gas_cmd = gas;
            r->step_captured = 1u;
        }
        float gs = r->step_gas_cmd * cfg->step_boost;
        if (gs > SCEN_GAS_HI) gs = SCEN_GAS_HI;
        uint16_t g = (uint16_t)gs;
        for (int i = 0; i < 4; i++) out->dshot[i] = g;
        return;
    }
    r->base += (-vy) * SCEN_KI_STEP;
    if (r->base < SCEN_GAS_LO) r->base = SCEN_GAS_LO;
    if (r->base > SCEN_GAS_HI) r->base = SCEN_GAS_HI;
    float gas = r->base - vy * SCEN_P_GAIN;
    if (gas < SCEN_GAS_LO) gas = SCEN_GAS_LO;
    if (gas > SCEN_GAS_HI) gas = SCEN_GAS_HI;
    uint16_t g = (uint16_t)gas;
    for (int i = 0; i < 4; i++) out->dshot[i] = g;
}

typedef struct {
    uint64_t tick;
    uint64_t hash;
    uint32_t nan;
} hash_rec;

static void print_usage(void) {
    printf("usage:\n"
           "  mt_sim --headless --replay <file.mtreplay> [--ticks N] [--hash-every K]\n"
           "         [--out hashes.txt] [--platform LABEL] [--scenario NAME] [--allow-nan]\n"
           "         [--preset <preset.json> | --preset-name <3|5|7>]\n"
           "  mt_sim --headless --gen-replay <file.mtreplay> [--ticks N] [--hash-every K]\n"
           "         [--seed S] [--config-hash H] [--level-hash H] [--scenario NAME]\n"
           "         [--preset <preset.json> | --preset-name <3|5|7>]\n"
#ifdef MT_FC_BACKEND_CLEANROOM
           "scenario: free_fall | hover | step | terminal | crash | hover_fc (default free_fall)\n");
#elif defined(MT_FC_BACKEND_BETAFLIGHT)
           "scenario: free_fall | hover | step | terminal | crash | hover_bf (default free_fall)\n");
#else
           "scenario: free_fall | hover | step | terminal | crash (default free_fall)\n");
#endif
}

static const char* preset_name_file(const char* name) {
    if (!name) return NULL;
    if (!strcmp(name, "3")) return "drone_3_cinewhoop.json";
    if (!strcmp(name, "5")) return "drone_5_freestyle.json";
    if (!strcmp(name, "7")) return "drone_7_longrange.json";
    return NULL;
}

static uint64_t sim_state_hash(const cp_world* w, const fc_ctx* fc) {
    uint64_t cp_h = cp_state_hash(w);
    if (!fc) return cp_h;
    return mt_sim_fc_combined_hash(cp_h, fc_state_hash(fc));
}

static int run_sim(uint8_t kind, const mt_replay_t* rep, uint64_t tick_count,
                   uint32_t hash_every, hash_rec* hashes, size_t* hash_count,
                   uint64_t* final_hash, uint64_t* final_nan, const cp_desc* preset) {
    cp_desc desc;
    if (preset) desc = *preset;
    else mt_default_desc(&desc);
    if (kind == SC_CRASH) {
        /* Площадка близко к спавну: контакт/удар за ~0.5 с. -1.5 м, чтобы энергия
         * удара (≈8 Дж) превысила crash_energy_j=6 Дж; auto_respawn=0, чтобы флаг
         * краша и impact_energy_j сохранялись в конце реплея. */
        desc.body.ground_y_m = -1.5f;
        desc.body.auto_respawn = 0u;
    }
    desc.master_seed = rep ? rep->master_seed : 1u;
    cp_world* w = cp_create(&desc, NULL);
    if (!w) return 1;
    cp_reset(w, &desc, rep ? rep->master_seed : 1u);

    int use_fc = (kind == SC_HOVER_FC || kind == SC_HOVER_BF);
    fc_ctx* fc = NULL;
    if (use_fc) {
        fc_config fcfg;
        mt_sim_fc_default_config(&desc, desc.master_seed, &fcfg);
#ifdef MT_FC_BACKEND_BETAFLIGHT
        if (kind == SC_HOVER_BF) {
            /* T-014: реалистичный IMU-путь — реальный чип ICM-42688P и полная
             * детерминированная модель шума/вибраций (FC_IMU_INTERNAL, T-015).
             * FC_GYRO_IDEAL отключил бы шум даже при INTERNAL. */
            fcfg.gyro_model = (uint8_t)FC_GYRO_ICM42688P;
        }
#endif
        char ferr[128];
        if (fc_validate_config(&fcfg, ferr, sizeof(ferr)) != 0) {
            fprintf(stderr, "fc config error: %s\n", ferr);
            cp_destroy(w);
            return 1;
        }
        fc = fc_create(&fcfg, NULL);
        if (!fc) {
            fprintf(stderr, "fc_create failed\n");
            cp_destroy(w);
            return 1;
        }
    }

    scen_cfg cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.kind = kind;
    if (kind == SC_STEP) { cfg.step_start = 8000u; cfg.step_end = 12000u; cfg.step_boost = 1.12f; }
    scen_run run;
    run.base = SCEN_BASE_INIT;
    run.step_captured = 0u;
    run.step_gas_cmd = 0.0f;

    size_t n = 0;
    uint64_t start = rep ? rep->start_tick : 0;
    uint32_t nan_total = 0;

    if (n < MAX_HASHES) {
        hashes[n].tick = start;
        hashes[n].hash = sim_state_hash(w, fc);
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
    cp_state st;
    cp_get_state(w, &st);

    fc_rc_input rc;
    fc_outputs fcout;
    memset(&rc, 0, sizeof(rc));
    memset(&fcout, 0, sizeof(fcout));
    uint8_t fc_have_out = 0u;
    uint64_t fc_tick = 0u;

    for (uint64_t i = 1; i <= tick_count; i++) {
        uint64_t gtick = start + i;
        if (use_fc) {
            /* Порядок тика MT (ADR-023, MASTER §5.1–5.2):
             * RC-ZOH -> cp_step(ESC от FC(T-1)) -> сенсоры -> fc_step -> хеш. */
            if (kind == SC_HOVER_BF) {
                mt_sim_fc_fill_rc_bf(fc_tick, (uint16_t)SCEN_HOVER_BF_THROTTLE_US, &rc);
            } else {
                mt_sim_fc_fill_rc(fc_tick, (uint16_t)SCEN_HOVER_FC_THROTTLE_US, &rc);
            }
            fc_set_rc(fc, &rc);
            memset(&in, 0, sizeof(in));
            if (fc_have_out) {
                for (int k = 0; k < 4; k++) in.dshot[k] = fcout.dshot[k];
                in.dshot_valid = 0x0Fu;
            }
            cp_step(w, &in, &st);
            fc_sensors fs;
            mt_sim_fc_fill_sensors(&st, fc_tick, &fs);
            fc_step(fc, &fs, &fcout);
            fc_have_out = 1u;
            fc_tick++;
        } else {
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
            (void)cur;
            scen_fill_input(&cfg, gtick, &st, &run, &in);
            cp_step(w, &in, &st);
        }
        if (st.nan_count > 0) nan_total += (uint32_t)st.nan_count;
        if (hash_every && (i % hash_every == 0)) {
            if (n < MAX_HASHES) {
                hashes[n].tick = gtick;
                hashes[n].hash = sim_state_hash(w, fc);
                hashes[n].nan = nan_total;
                n++;
            }
        }
    }
    *final_hash = sim_state_hash(w, fc);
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
    if (fc) fc_destroy(fc);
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
    const char* preset_path = NULL;
    const char* preset_name = NULL;
    char preset_buf[1024];

    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--headless")) headless = 1;
        else if (!strcmp(argv[i], "--replay") && i + 1 < argc) replay_path = argv[++i];
        else if (!strcmp(argv[i], "--gen-replay") && i + 1 < argc) gen_path = argv[++i];
        else if (!strcmp(argv[i], "--out") && i + 1 < argc) out_path = argv[++i];
        else if (!strcmp(argv[i], "--platform") && i + 1 < argc) platform = argv[++i];
        else if (!strcmp(argv[i], "--scenario") && i + 1 < argc) scenario = argv[++i];
        else if (!strcmp(argv[i], "--preset") && i + 1 < argc) preset_path = argv[++i];
        else if (!strcmp(argv[i], "--preset-name") && i + 1 < argc) preset_name = argv[++i];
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

    scen_cfg scfg;
    memset(&scfg, 0, sizeof(scfg));
    scen_kind kind = scen_parse(scenario, &scfg);
    if ((unsigned)kind == 0xFFFFu) {
        fprintf(stderr, "unknown scenario: %s\n", scenario);
        print_usage();
        return 2;
    }

    if (preset_name) {
        const char* fn = preset_name_file(preset_name);
        if (!fn) {
            fprintf(stderr, "unknown preset name: %s (use 3|5|7)\n", preset_name);
            print_usage();
            return 2;
        }
        int found = 0;
        const char* dirs[2] = { "presets", MT_PRESETS_DIR };
        for (int d = 0; d < 2 && !found; d++) {
            int w = snprintf(preset_buf, sizeof(preset_buf), "%s/%s", dirs[d], fn);
            if (w <= 0 || (size_t)w >= sizeof(preset_buf)) continue;
            FILE* tf = fopen(preset_buf, "rb");
            if (tf) {
                fclose(tf);
                preset_path = preset_buf;
                found = 1;
            }
        }
        if (!found) {
            fprintf(stderr, "preset file not found for --preset-name %s\n", preset_name);
            return 3;
        }
    }
    cp_desc preset_desc;
    int have_preset = 0;
    if (preset_path) {
        char perr[256];
        if (mt_preset_load_file(preset_path, &preset_desc, perr, sizeof(perr)) != MT_OK) {
            fprintf(stderr, "preset error (%s): %s\n", preset_path, perr);
            return 3;
        }
        have_preset = 1;
    }
    const cp_desc* preset_ptr = have_preset ? &preset_desc : NULL;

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
        rep.tick_count = ticks_override ? ticks_override : scen_default_ticks((uint8_t)kind);
        size_t hn = 0;
        uint64_t final_hash = 0, final_nan = 0;
        if (run_sim((uint8_t)kind, &rep, rep.tick_count, rep.hash_every, hashes, &hn,
                    &final_hash, &final_nan, preset_ptr)) {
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
        printf("wrote %s: scenario=%s ticks=%llu hashes=%zu final=0x%016llx\n", gen_path,
               scen_name((uint8_t)kind), (unsigned long long)rep.tick_count, hn,
               (unsigned long long)final_hash);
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
    if (run_sim((uint8_t)kind, &rep, ticks, every, hashes, &hn, &final_hash, &final_nan,
                preset_ptr)) {
        mt_replay_free(&rep); free(hashes); return 1;
    }
    if (rep.version == MT_REPLAY_VERSION_V1) rep.tick_count = ticks;
    int mismatch = 0;
    if (rep.manifest_count && have_preset) {
        fprintf(stderr, "note: --preset override active; replay manifest check skipped\n");
    } else if (rep.manifest_count) {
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