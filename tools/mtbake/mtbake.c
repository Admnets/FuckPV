/* mtbake.c — CLI entry point for the deterministic C11 lightmap baker (T-029). */
#include "mtbake.h"
#include "mt_xxh64.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void usage(FILE* out) {
    fprintf(out,
        "usage: mtbake --scene PATH --out DIR [--quality fast|normal|high]\n"
        "              [--bounce 0..2] [--jobs N] [--report PATH] [--no-hero] [--bench]\n"
        "       mtbake --version | --help\n"
        "\n"
        "Slice 1: bounce=0 only (bounce>0 is rejected with exit 1), single-threaded\n"
        "execution (--jobs is validated and recorded, bytes do not depend on it).\n");
}

static int fail(const MtbErr* err) {
    fprintf(stderr, "error: %s: %s\n",
            err->code[0] ? err->code : "MT-E-INTERNAL",
            err->message[0] ? err->message : "internal error");
    return err->exit_code ? err->exit_code : 4;
}

static int parse_int_arg(const char* s, int minv, int maxv, int* out) {
    if (!s || !*s) return 0;
    int neg = 0;
    const char* p = s;
    if (*p == '-') { neg = 1; p++; }
    else if (*p == '+') { p++; }
    if (!*p) return 0;
    long long v = 0;
    for (; *p; p++) {
        if (*p < '0' || *p > '9') return 0;
        v = v * 10 + (*p - '0');
        if (v > 1000000000LL) return 0;
    }
    if (neg) v = -v;
    if (v < (long long)minv || v > (long long)maxv) return 0;
    *out = (int)v;
    return 1;
}

static char* path_join(const char* dir, const char* name) {
    size_t dn = strlen(dir);
    size_t nn = strlen(name);
    int need_sep = (dn > 0 && dir[dn - 1] != '/' && dir[dn - 1] != '\\');
    char* out = (char*)malloc(dn + (size_t)need_sep + nn + 1);
    if (!out) return NULL;
    memcpy(out, dir, dn);
    size_t pos = dn;
    if (need_sep) out[pos++] = '/';
    memcpy(out + pos, name, nn + 1);
    return out;
}

int main(int argc, char** argv) {
    const char* scene_path = NULL;
    const char* out_dir = NULL;
    const char* report_path = NULL;
    int quality_cli = -1;
    int bounce_cli = 0;
    int bounce_value = 0;
    int jobs_cli = 0;
    int jobs_value = 1;
    int no_hero = 0;
    int bench = 0;

    for (int i = 1; i < argc; i++) {
        const char* a = argv[i];
        if (strcmp(a, "--help") == 0 || strcmp(a, "-h") == 0) {
            usage(stdout);
            return 0;
        } else if (strcmp(a, "--version") == 0) {
            printf("mtbake %s\n", MTB_VERSION);
            return 0;
        } else if (strcmp(a, "--no-hero") == 0) {
            no_hero = 1;
        } else if (strcmp(a, "--bench") == 0) {
            bench = 1;
        } else if (strcmp(a, "--scene") == 0 || strcmp(a, "--out") == 0 ||
                   strcmp(a, "--quality") == 0 || strcmp(a, "--bounce") == 0 ||
                   strcmp(a, "--jobs") == 0 || strcmp(a, "--report") == 0) {
            if (i + 1 >= argc) {
                MtbErr e;
                mtb_err_clear(&e);
                mtb_err_set(&e, 1, "MT-E-ARG", "missing value for %s", a);
                return fail(&e);
            }
            const char* v = argv[++i];
            if (strcmp(a, "--scene") == 0) scene_path = v;
            else if (strcmp(a, "--out") == 0) out_dir = v;
            else if (strcmp(a, "--report") == 0) report_path = v;
            else if (strcmp(a, "--quality") == 0) {
                if (strcmp(v, "fast") == 0) quality_cli = MTB_QUALITY_FAST;
                else if (strcmp(v, "normal") == 0) quality_cli = MTB_QUALITY_NORMAL;
                else if (strcmp(v, "high") == 0) quality_cli = MTB_QUALITY_HIGH;
                else {
                    MtbErr e;
                    mtb_err_clear(&e);
                    mtb_err_set(&e, 1, "MT-E-ARG",
                                "invalid --quality '%s' (expected fast|normal|high)", v);
                    return fail(&e);
                }
            } else if (strcmp(a, "--bounce") == 0) {
                int bv = 0;
                if (!parse_int_arg(v, 0, 2, &bv)) {
                    MtbErr e;
                    mtb_err_clear(&e);
                    mtb_err_set(&e, 1, "MT-E-ARG",
                                "invalid --bounce '%s' (expected 0..2)", v);
                    return fail(&e);
                }
                bounce_cli = 1;
                bounce_value = bv;
            } else if (strcmp(a, "--jobs") == 0) {
                int jv = 0;
                if (!parse_int_arg(v, 1, MTB_MAX_JOBS, &jv)) {
                    MtbErr e;
                    mtb_err_clear(&e);
                    mtb_err_set(&e, 1, "MT-E-ARG",
                                "invalid --jobs '%s' (expected 1..%d)", v, MTB_MAX_JOBS);
                    return fail(&e);
                }
                jobs_cli = 1;
                jobs_value = jv;
            }
        } else {
            MtbErr e;
            mtb_err_clear(&e);
            mtb_err_set(&e, 1, "MT-E-ARG", "unknown argument '%s'", a);
            return fail(&e);
        }
    }
    if (!scene_path || !out_dir) {
        MtbErr e;
        mtb_err_clear(&e);
        mtb_err_set(&e, 1, "MT-E-ARG", "required arguments: --scene PATH --out DIR");
        return fail(&e);
    }
    if (bounce_cli && bounce_value > 0) {
        MtbErr e;
        mtb_err_clear(&e);
        mtb_err_set(&e, 1, "MT-E-ARG",
                    "bounce=%d is not supported in mtbake slice 1 (only bounce=0)", bounce_value);
        return fail(&e);
    }

    MtbErr err;
    mtb_err_clear(&err);
    MtbScene scene;
    if (!mtb_scene_load(scene_path, &scene, &err)) {
        return fail(&err);
    }

    MtbSettings* st = &scene.settings;
    if (quality_cli >= 0) {
        st->quality = quality_cli;
        mtb_quality_profile(st->quality, &st->samples_sun, &st->samples_ao, &st->samples_hero);
    }
    if (bounce_cli) st->bounce = bounce_value;
    if (jobs_cli) st->jobs = jobs_value;
    st->no_hero = no_hero;
    st->bench = bench;
    if (st->no_hero) st->samples_hero = 0;

    if (st->bounce != 0) {
        mtb_err_set(&err, 1, bounce_cli ? "MT-E-ARG" : "MT-E-FORMAT",
                    "bounce=%d is not supported in mtbake slice 1 (only bounce=0)", st->bounce);
        mtb_scene_free(&scene);
        return fail(&err);
    }
    if (!mtb_scene_finalize(&scene, &err)) {
        mtb_scene_free(&scene);
        return fail(&err);
    }

    MtbBakeResult res;
    memset(&res, 0, sizeof(res));
    if (!mtb_pack_charts(&scene, &res, &err)) {
        mtb_bake_result_free(&res);
        mtb_scene_free(&scene);
        return fail(&err);
    }
    if (!mtb_bake_pages(&scene, &res, &err)) {
        mtb_bake_result_free(&res);
        mtb_scene_free(&scene);
        return fail(&err);
    }

    uint64_t total_page_bytes = 0;
    for (int i = 0; i < res.page_count; i++) {
        MtbPage* pg = &res.pages[i];
        size_t bytes = (size_t)pg->width * (size_t)pg->height * 2u;
        pg->hash = mt_xxh64(pg->data, bytes, 0);
        total_page_bytes += (uint64_t)bytes;
    }
    uint8_t* concat = (uint8_t*)malloc(total_page_bytes ? (size_t)total_page_bytes : 1);
    if (!concat) {
        mtb_err_set(&err, 4, "MT-E-INTERNAL", "out of memory hashing pages");
        mtb_bake_result_free(&res);
        mtb_scene_free(&scene);
        return fail(&err);
    }
    size_t off = 0;
    for (int i = 0; i < res.page_count; i++) {
        MtbPage* pg = &res.pages[i];
        size_t bytes = (size_t)pg->width * (size_t)pg->height * 2u;
        memcpy(concat + off, pg->data, bytes);
        off += bytes;
    }
    static const uint8_t empty_byte = 0;
    res.pages_hash = mt_xxh64(total_page_bytes ? concat : &empty_byte, (size_t)total_page_bytes, 0);
    free(concat);

    MtbJbuf lm_json;
    mtb_jb_init(&lm_json);
    if (!mtb_build_lm_index(&scene, &res, &lm_json, &err)) {
        mtb_jb_free(&lm_json);
        mtb_bake_result_free(&res);
        mtb_scene_free(&scene);
        return fail(&err);
    }
    uint64_t lm_hash = mt_xxh64(lm_json.data, lm_json.len, 0);
    uint64_t lm_size = (uint64_t)lm_json.len;

    enum { MTB_MAX_OUT = MTB_MAX_PAGES + 1 };
    if (res.page_count + 1 > MTB_MAX_OUT) {
        mtb_err_set(&err, 4, "MT-E-INTERNAL", "too many output entries");
        mtb_jb_free(&lm_json);
        mtb_bake_result_free(&res);
        mtb_scene_free(&scene);
        return fail(&err);
    }
    char pathbuf[MTB_MAX_OUT][64];
    const char* opaths[MTB_MAX_OUT];
    uint64_t osizes[MTB_MAX_OUT];
    uint64_t ohashes[MTB_MAX_OUT];
    size_t ocount = 0;
    for (int i = 0; i < res.page_count; i++) {
        MtbPage* pg = &res.pages[i];
        snprintf(pathbuf[ocount], sizeof(pathbuf[ocount]), "lightmaps/page_%03d.bin", pg->page_id);
        opaths[ocount] = pathbuf[ocount];
        osizes[ocount] = (uint64_t)pg->width * pg->height * 2u;
        ohashes[ocount] = pg->hash;
        ocount++;
    }
    opaths[ocount] = "lightmaps/lm_index.json";
    osizes[ocount] = lm_size;
    ohashes[ocount] = lm_hash;
    ocount++;

    MtbJbuf report_json;
    mtb_jb_init(&report_json);
    if (!mtb_build_bake_report(&scene, &res, opaths, osizes, ohashes, ocount,
                               &report_json, &err)) {
        mtb_jb_free(&report_json);
        mtb_jb_free(&lm_json);
        mtb_bake_result_free(&res);
        mtb_scene_free(&scene);
        return fail(&err);
    }

    int exit_code = 0;
    char* lm_dir = path_join(out_dir, "lightmaps");
    if (!lm_dir) {
        mtb_err_set(&err, 4, "MT-E-INTERNAL", "out of memory");
        exit_code = fail(&err);
        goto cleanup;
    }
    mtb_mkdir_p(out_dir);
    mtb_mkdir_p(lm_dir);
    for (int i = 0; i < res.page_count; i++) {
        MtbPage* pg = &res.pages[i];
        char fname[64];
        snprintf(fname, sizeof(fname), "page_%03d.bin", pg->page_id);
        char* fpath = path_join(lm_dir, fname);
        if (!fpath) {
            mtb_err_set(&err, 4, "MT-E-INTERNAL", "out of memory");
            exit_code = fail(&err);
            goto cleanup;
        }
        size_t bytes = (size_t)pg->width * (size_t)pg->height * 2u;
        if (!mtb_write_file_atomic(fpath, pg->data, bytes, &err)) {
            free(fpath);
            exit_code = fail(&err);
            goto cleanup;
        }
        free(fpath);
    }
    {
        char* lm_path = path_join(lm_dir, "lm_index.json");
        if (!lm_path) {
            mtb_err_set(&err, 4, "MT-E-INTERNAL", "out of memory");
            exit_code = fail(&err);
            goto cleanup;
        }
        if (!mtb_write_file_atomic(lm_path, lm_json.data, lm_json.len, &err)) {
            free(lm_path);
            exit_code = fail(&err);
            goto cleanup;
        }
        free(lm_path);
    }
    {
        char* rep_path = NULL;
        if (report_path) {
            rep_path = (char*)malloc(strlen(report_path) + 1);
            if (rep_path) memcpy(rep_path, report_path, strlen(report_path) + 1);
        } else {
            rep_path = path_join(out_dir, "bake_report.json");
        }
        if (!rep_path) {
            mtb_err_set(&err, 4, "MT-E-INTERNAL", "out of memory");
            exit_code = fail(&err);
            goto cleanup;
        }
        char rdir[1024];
        mtb_path_dirname(rep_path, rdir, sizeof(rdir));
        if (rdir[0]) mtb_mkdir_p(rdir);
        if (!mtb_write_file_atomic(rep_path, report_json.data, report_json.len, &err)) {
            free(rep_path);
            exit_code = fail(&err);
            goto cleanup;
        }
        free(rep_path);
    }
    printf("mtbake: OK pages=%d pages_hash=0x%016llx status=ok\n",
           res.page_count, (unsigned long long)res.pages_hash);
cleanup:
    free(lm_dir);
    mtb_jb_free(&report_json);
    mtb_jb_free(&lm_json);
    mtb_bake_result_free(&res);
    mtb_scene_free(&scene);
    return exit_code;
}
