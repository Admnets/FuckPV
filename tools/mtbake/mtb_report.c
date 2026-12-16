/* mtb_report.c — deterministic JSON reports (lm_index / bake_report) and IO. */
#include "mtbake.h"
#include "mt_xxh64.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <direct.h>
#else
#include <sys/stat.h>
#include <sys/types.h>
#endif

static const char* quality_name(int q) {
    if (q == MTB_QUALITY_FAST) return "fast";
    if (q == MTB_QUALITY_HIGH) return "high";
    return "normal";
}

static const char* mode_name(int m) {
    if (m == MTB_FMT_VERTEX) return "vertex";
    if (m == MTB_FMT_FLAT) return "flat";
    return "bake";
}

static void kv_key(MtbJbuf* b, int level, int* first, const char* key) {
    if (!*first) mtb_jb_puts(b, ",\n");
    else *first = 0;
    for (int i = 0; i < level * 2; i++) mtb_jb_putc(b, ' ');
    mtb_jb_put_str(b, key);
    mtb_jb_putc(b, ':');
    mtb_jb_putc(b, ' ');
}

static void indent(MtbJbuf* b, int level) {
    for (int i = 0; i < level * 2; i++) mtb_jb_putc(b, ' ');
}

static void emit_float_array(MtbJbuf* b, const float* v, int n) {
    mtb_jb_putc(b, '[');
    for (int i = 0; i < n; i++) {
        if (i) mtb_jb_puts(b, ", ");
        mtb_jb_put_float_r6(b, v[i], 1);
    }
    mtb_jb_putc(b, ']');
}

static void emit_int_array(MtbJbuf* b, const int32_t* v, int n) {
    mtb_jb_putc(b, '[');
    for (int i = 0; i < n; i++) {
        if (i) mtb_jb_puts(b, ", ");
        mtb_jb_put_int(b, (long long)v[i]);
    }
    mtb_jb_putc(b, ']');
}

int mtb_build_lm_index(MtbScene* scene, const MtbBakeResult* res,
                       MtbJbuf* out, MtbErr* err) {
    const MtbSettings* st = &scene->settings;
    MtbJbuf body;
    mtb_jb_init(&body);
    int first = 1;
    kv_key(&body, 1, &first, "schema"); mtb_jb_put_str(&body, "mt_lm_index-1.0");
    kv_key(&body, 1, &first, "format_version"); mtb_jb_put_str(&body, "1.0");
    kv_key(&body, 1, &first, "level_id"); mtb_jb_put_str(&body, st->level_id ? st->level_id : "");
    kv_key(&body, 1, &first, "source_hash"); mtb_jb_put_hash(&body, scene->source_hash);
    kv_key(&body, 1, &first, "input_hash"); mtb_jb_put_hash(&body, scene->input_hash);
    kv_key(&body, 1, &first, "lightmap_key"); mtb_jb_put_hash(&body, mtb_lightmap_key(scene->input_hash));
    kv_key(&body, 1, &first, "page_size"); mtb_jb_put_int(&body, st->page_size);
    kv_key(&body, 1, &first, "format"); mtb_jb_put_str(&body, "rgb565");
    int q8 = (int)(st->overbright_scale * 256.0f + 0.5f);
    kv_key(&body, 1, &first, "overbright_scale_q8"); mtb_jb_put_int(&body, q8);
    kv_key(&body, 1, &first, "pages_hash"); mtb_jb_put_hash(&body, res->pages_hash);

    kv_key(&body, 1, &first, "pages");
    mtb_jb_puts(&body, "[");
    for (int i = 0; i < res->page_count; i++) {
        const MtbPage* pg = &res->pages[i];
        if (i) mtb_jb_puts(&body, ",");
        mtb_jb_puts(&body, "\n");
        indent(&body, 2);
        mtb_jb_puts(&body, "{\n");
        int f2 = 1;
        kv_key(&body, 3, &f2, "page_id"); mtb_jb_put_int(&body, pg->page_id);
        kv_key(&body, 3, &f2, "file");
        char fname[64];
        snprintf(fname, sizeof(fname), "page_%03d.bin", pg->page_id);
        mtb_jb_put_str(&body, fname);
        kv_key(&body, 3, &f2, "width"); mtb_jb_put_u64(&body, pg->width);
        kv_key(&body, 3, &f2, "height"); mtb_jb_put_u64(&body, pg->height);
        kv_key(&body, 3, &f2, "format"); mtb_jb_put_int(&body, 0);
        kv_key(&body, 3, &f2, "size_bytes");
        mtb_jb_put_u64(&body, (uint64_t)pg->width * pg->height * 2u);
        kv_key(&body, 3, &f2, "hash"); mtb_jb_put_hash(&body, pg->hash);
        mtb_jb_puts(&body, "\n");
        indent(&body, 2);
        mtb_jb_puts(&body, "}");
    }
    if (res->page_count > 0) { mtb_jb_puts(&body, "\n"); indent(&body, 1); }
    mtb_jb_puts(&body, "]");

    kv_key(&body, 1, &first, "surfaces");
    mtb_jb_puts(&body, "[");
    int first_surf = 1;
    for (uint32_t oi = 0; oi < scene->surface_count; oi++) {
        const MtbSurface* s = &scene->surfaces[scene->surface_order[oi]];
        if (!first_surf) mtb_jb_puts(&body, ",");
        first_surf = 0;
        mtb_jb_puts(&body, "\n");
        indent(&body, 2);
        mtb_jb_puts(&body, "{\n");
        int f2 = 1;
        kv_key(&body, 3, &f2, "surface_id"); mtb_jb_put_u64(&body, s->surface_id);
        kv_key(&body, 3, &f2, "mode"); mtb_jb_put_str(&body, mode_name(s->mode));
        kv_key(&body, 3, &f2, "page_id");
        if (s->mode == MTB_FMT_BAKE) mtb_jb_put_int(&body, s->page_id);
        else mtb_jb_puts(&body, "null");
        kv_key(&body, 3, &f2, "rect_uv");
        if (s->mode == MTB_FMT_BAKE) emit_float_array(&body, s->rect_uv, 4);
        else mtb_jb_puts(&body, "null");
        kv_key(&body, 3, &f2, "rect_luxels");
        if (s->mode == MTB_FMT_BAKE) emit_int_array(&body, s->rect_luxels, 4);
        else mtb_jb_puts(&body, "null");
        kv_key(&body, 3, &f2, "luxels_per_meter");
        mtb_jb_put_float_r6(&body, s->luxels_per_meter, 1);
        kv_key(&body, 3, &f2, "luxel_count");
        mtb_jb_put_u64(&body, s->mode == MTB_FMT_BAKE ? s->luxel_count : 0);
        mtb_jb_puts(&body, "\n");
        indent(&body, 2);
        mtb_jb_puts(&body, "}");
    }
    if (!first_surf) { mtb_jb_puts(&body, "\n"); indent(&body, 1); }
    mtb_jb_puts(&body, "]");
    if (body.oom) {
        mtb_jb_free(&body);
        mtb_err_set(err, 4, "MT-E-INTERNAL", "out of memory building lm_index");
        return 0;
    }
    MtbJbuf final;
    mtb_jb_init(&final);
    mtb_jb_puts(&final, "{\n");
    mtb_jb_putn(&final, body.data, body.len);
    mtb_jb_puts(&final, "\n}\n");
    mtb_jb_free(&body);
    if (final.oom) {
        mtb_jb_free(&final);
        mtb_err_set(err, 4, "MT-E-INTERNAL", "out of memory building lm_index");
        return 0;
    }
    *out = final;
    return 1;
}

int mtb_build_bake_report(MtbScene* scene, const MtbBakeResult* res,
                          const char* const* output_paths,
                          const uint64_t* output_sizes,
                          const uint64_t* output_hashes,
                          size_t output_count,
                          MtbJbuf* out, MtbErr* err) {
    const MtbSettings* st = &scene->settings;
    MtbJbuf body;
    mtb_jb_init(&body);
    int first = 1;
    kv_key(&body, 1, &first, "schema"); mtb_jb_put_str(&body, "mt_bake_report-1.0");
    kv_key(&body, 1, &first, "format_version"); mtb_jb_put_str(&body, "1.0");

    kv_key(&body, 1, &first, "tool");
    mtb_jb_puts(&body, "{\n");
    {
        int f = 1;
        kv_key(&body, 2, &f, "name"); mtb_jb_put_str(&body, "mtbake");
        kv_key(&body, 2, &f, "version"); mtb_jb_put_str(&body, MTB_VERSION);
        kv_key(&body, 2, &f, "implementation"); mtb_jb_put_str(&body, "c11");
        mtb_jb_puts(&body, "\n");
        indent(&body, 1);
        mtb_jb_puts(&body, "}");
    }

    kv_key(&body, 1, &first, "subject");
    mtb_jb_puts(&body, "{\n");
    {
        int f = 1;
        kv_key(&body, 2, &f, "level_id"); mtb_jb_put_str(&body, st->level_id ? st->level_id : "");
        kv_key(&body, 2, &f, "source_hash"); mtb_jb_put_hash(&body, scene->source_hash);
        kv_key(&body, 2, &f, "input_hash"); mtb_jb_put_hash(&body, scene->input_hash);
        kv_key(&body, 2, &f, "lightmap_key"); mtb_jb_put_hash(&body, mtb_lightmap_key(scene->input_hash));
        mtb_jb_puts(&body, "\n");
        indent(&body, 1);
        mtb_jb_puts(&body, "}");
    }

    kv_key(&body, 1, &first, "settings");
    mtb_jb_puts(&body, "{\n");
    {
        int f = 1;
        kv_key(&body, 2, &f, "quality"); mtb_jb_put_str(&body, quality_name(st->quality));
        kv_key(&body, 2, &f, "page_size"); mtb_jb_put_int(&body, st->page_size);
        kv_key(&body, 2, &f, "format"); mtb_jb_put_str(&body, "rgb565");
        kv_key(&body, 2, &f, "overbright_scale"); mtb_jb_put_float_r6(&body, st->overbright_scale, 1);
        kv_key(&body, 2, &f, "bounce"); mtb_jb_put_int(&body, st->bounce);
        kv_key(&body, 2, &f, "luxels_per_meter_default");
        mtb_jb_put_float_r6(&body, st->default_luxels_per_meter, 1);
        kv_key(&body, 2, &f, "samples_sun"); mtb_jb_put_int(&body, st->samples_sun);
        kv_key(&body, 2, &f, "samples_ao"); mtb_jb_put_int(&body, st->samples_ao);
        kv_key(&body, 2, &f, "samples_hero"); mtb_jb_put_int(&body, st->samples_hero);
        kv_key(&body, 2, &f, "ao_radius_m"); mtb_jb_put_float_r6(&body, st->ao_radius_m, 1);
        kv_key(&body, 2, &f, "patch_size_m"); mtb_jb_put_float_r6(&body, st->patch_size_m, 1);
        kv_key(&body, 2, &f, "dilate_texels"); mtb_jb_put_int(&body, MTB_DILATE_TEXELS);
        kv_key(&body, 2, &f, "jobs"); mtb_jb_put_int(&body, st->jobs);
        mtb_jb_puts(&body, "\n");
        indent(&body, 1);
        mtb_jb_puts(&body, "}");
    }

    kv_key(&body, 1, &first, "pages");
    mtb_jb_puts(&body, "[");
    for (int i = 0; i < res->page_count; i++) {
        const MtbPage* pg = &res->pages[i];
        if (i) mtb_jb_puts(&body, ",");
        mtb_jb_puts(&body, "\n");
        indent(&body, 2);
        mtb_jb_puts(&body, "{\n");
        int f = 1;
        kv_key(&body, 3, &f, "page_id"); mtb_jb_put_int(&body, pg->page_id);
        kv_key(&body, 3, &f, "width"); mtb_jb_put_u64(&body, pg->width);
        kv_key(&body, 3, &f, "height"); mtb_jb_put_u64(&body, pg->height);
        kv_key(&body, 3, &f, "format"); mtb_jb_put_str(&body, "rgb565");
        kv_key(&body, 3, &f, "size_bytes");
        mtb_jb_put_u64(&body, (uint64_t)pg->width * pg->height * 2u);
        kv_key(&body, 3, &f, "rects"); mtb_jb_put_u64(&body, pg->rects);
        kv_key(&body, 3, &f, "utilization");
        double cells = (double)pg->width * (double)pg->height;
        double util = cells > 0.0 ? (double)pg->used_cells / cells : 0.0;
        if (util < 0.0) util = 0.0;
        if (util > 1.0) util = 1.0;
        mtb_jb_put_float_r6(&body, (float)util, 1);
        kv_key(&body, 3, &f, "hash"); mtb_jb_put_hash(&body, pg->hash);
        mtb_jb_puts(&body, "\n");
        indent(&body, 2);
        mtb_jb_puts(&body, "}");
    }
    if (res->page_count > 0) { mtb_jb_puts(&body, "\n"); indent(&body, 1); }
    mtb_jb_puts(&body, "]");

    kv_key(&body, 1, &first, "surfaces");
    mtb_jb_puts(&body, "[");
    int first_surf = 1;
    for (uint32_t oi = 0; oi < scene->surface_count; oi++) {
        const MtbSurface* s = &scene->surfaces[scene->surface_order[oi]];
        if (!first_surf) mtb_jb_puts(&body, ",");
        first_surf = 0;
        mtb_jb_puts(&body, "\n");
        indent(&body, 2);
        mtb_jb_puts(&body, "{\n");
        int f = 1;
        kv_key(&body, 3, &f, "surface_id"); mtb_jb_put_u64(&body, s->surface_id);
        kv_key(&body, 3, &f, "mesh"); mtb_jb_put_str(&body, s->mesh_uri ? s->mesh_uri : "");
        kv_key(&body, 3, &f, "mode"); mtb_jb_put_str(&body, mode_name(s->mode));
        kv_key(&body, 3, &f, "page_id");
        if (s->mode == MTB_FMT_BAKE) mtb_jb_put_int(&body, s->page_id);
        else mtb_jb_puts(&body, "null");
        kv_key(&body, 3, &f, "rect_uv");
        if (s->mode == MTB_FMT_BAKE) emit_float_array(&body, s->rect_uv, 4);
        else mtb_jb_puts(&body, "null");
        kv_key(&body, 3, &f, "luxels_per_meter");
        mtb_jb_put_float_r6(&body, s->luxels_per_meter, 1);
        kv_key(&body, 3, &f, "luxel_count");
        mtb_jb_put_u64(&body, s->mode == MTB_FMT_BAKE ? s->luxel_count : 0);
        mtb_jb_puts(&body, "\n");
        indent(&body, 2);
        mtb_jb_puts(&body, "}");
    }
    if (!first_surf) { mtb_jb_puts(&body, "\n"); indent(&body, 1); }
    mtb_jb_puts(&body, "]");

    kv_key(&body, 1, &first, "patches");
    mtb_jb_puts(&body, "{\n");
    {
        int f = 1;
        kv_key(&body, 2, &f, "count"); mtb_jb_put_u64(&body, res->patch_count);
        kv_key(&body, 2, &f, "sun_rays"); mtb_jb_put_u64(&body, res->rays_sun);
        kv_key(&body, 2, &f, "ao_rays"); mtb_jb_put_u64(&body, res->rays_ao);
        kv_key(&body, 2, &f, "bounce_patch_pairs"); mtb_jb_put_u64(&body, res->bounce_patch_pairs);
        kv_key(&body, 2, &f, "bounce_hero_rays"); mtb_jb_put_u64(&body, res->bounce_hero_rays);
        kv_key(&body, 2, &f, "total_rays"); mtb_jb_put_u64(&body, res->total_rays);
        mtb_jb_puts(&body, "\n");
        indent(&body, 1);
        mtb_jb_puts(&body, "}");
    }

    kv_key(&body, 1, &first, "stats");
    mtb_jb_puts(&body, "{\n");
    {
        int f = 1;
        kv_key(&body, 2, &f, "luxels_total"); mtb_jb_put_u64(&body, res->luxels_total);
        kv_key(&body, 2, &f, "luxels_hero"); mtb_jb_put_u64(&body, res->luxels_hero);
        kv_key(&body, 2, &f, "triangles_raycast"); mtb_jb_put_u64(&body, res->triangles_raycast);
        kv_key(&body, 2, &f, "bvh_nodes"); mtb_jb_put_u64(&body, res->bvh_nodes);
        kv_key(&body, 2, &f, "pages_used"); mtb_jb_put_int(&body, res->page_count);
        kv_key(&body, 2, &f, "pages_limit"); mtb_jb_put_int(&body, res->pages_limit);
        mtb_jb_puts(&body, "\n");
        indent(&body, 1);
        mtb_jb_puts(&body, "}");
    }

    kv_key(&body, 1, &first, "status"); mtb_jb_put_str(&body, "ok");
    kv_key(&body, 1, &first, "errors"); mtb_jb_puts(&body, "[]");

    kv_key(&body, 1, &first, "outputs");
    mtb_jb_puts(&body, "[");
    for (size_t i = 0; i < output_count; i++) {
        if (i) mtb_jb_puts(&body, ",");
        mtb_jb_puts(&body, "\n");
        indent(&body, 2);
        mtb_jb_puts(&body, "{\n");
        int f = 1;
        kv_key(&body, 3, &f, "path"); mtb_jb_put_str(&body, output_paths[i]);
        kv_key(&body, 3, &f, "size_bytes"); mtb_jb_put_u64(&body, output_sizes[i]);
        kv_key(&body, 3, &f, "hash"); mtb_jb_put_hash(&body, output_hashes[i]);
        mtb_jb_puts(&body, "\n");
        indent(&body, 2);
        mtb_jb_puts(&body, "}");
    }
    if (output_count > 0) { mtb_jb_puts(&body, "\n"); indent(&body, 1); }
    mtb_jb_puts(&body, "]");

    kv_key(&body, 1, &first, "pages_hash"); mtb_jb_put_hash(&body, res->pages_hash);

    if (body.oom) {
        mtb_jb_free(&body);
        mtb_err_set(err, 4, "MT-E-INTERNAL", "out of memory building bake report");
        return 0;
    }
    MtbJbuf core;
    mtb_jb_init(&core);
    mtb_jb_puts(&core, "{\n");
    mtb_jb_putn(&core, body.data, body.len);
    mtb_jb_puts(&core, "\n}\n");
    if (core.oom) {
        mtb_jb_free(&core);
        mtb_jb_free(&body);
        mtb_err_set(err, 4, "MT-E-INTERNAL", "out of memory building bake report");
        return 0;
    }
    uint64_t rhash = mt_xxh64(core.data, core.len, 0);
    MtbJbuf final;
    mtb_jb_init(&final);
    mtb_jb_puts(&final, "{\n");
    mtb_jb_putn(&final, body.data, body.len);
    mtb_jb_puts(&final, ",\n");
    indent(&final, 1);
    mtb_jb_puts(&final, "\"report_hash\": ");
    mtb_jb_put_hash(&final, rhash);
    mtb_jb_puts(&final, "\n}\n");
    mtb_jb_free(&core);
    mtb_jb_free(&body);
    if (final.oom) {
        mtb_jb_free(&final);
        mtb_err_set(err, 4, "MT-E-INTERNAL", "out of memory building bake report");
        return 0;
    }
    *out = final;
    return 1;
}

int mtb_write_file_atomic(const char* path, const void* data, size_t len, MtbErr* err) {
    size_t n = strlen(path);
    char* tmp = (char*)malloc(n + 5);
    if (!tmp) {
        mtb_err_set(err, 4, "MT-E-INTERNAL", "out of memory");
        return 0;
    }
    memcpy(tmp, path, n);
    memcpy(tmp + n, ".tmp", 5);
    FILE* f = fopen(tmp, "wb");
    if (!f) {
        free(tmp);
        mtb_err_set(err, 3, "MT-E-IO-WRITE", "cannot create '%s'", path);
        return 0;
    }
    if (len > 0 && fwrite(data, 1, len, f) != len) {
        fclose(f);
        remove(tmp);
        free(tmp);
        mtb_err_set(err, 3, "MT-E-IO-WRITE", "cannot write '%s'", path);
        return 0;
    }
    if (fclose(f) != 0) {
        remove(tmp);
        free(tmp);
        mtb_err_set(err, 3, "MT-E-IO-WRITE", "cannot close '%s'", path);
        return 0;
    }
#ifdef _WIN32
    remove(path);
#endif
    if (rename(tmp, path) != 0) {
        remove(tmp);
        free(tmp);
        mtb_err_set(err, 3, "MT-E-IO-WRITE", "cannot replace '%s'", path);
        return 0;
    }
    free(tmp);
    return 1;
}

static int mkdir_one(const char* p) {
#ifdef _WIN32
    return _mkdir(p);
#else
    return mkdir(p, 0755);
#endif
}

int mtb_mkdir_p(const char* path) {
    if (!path || !*path) return 1;
    size_t len = strlen(path);
    char* tmp = (char*)malloc(len + 1);
    if (!tmp) return 0;
    memcpy(tmp, path, len + 1);
    for (size_t i = 1; i < len; i++) {
        char c = tmp[i];
        if (c == '/' || c == '\\') {
            if (i == 2 && tmp[1] == ':') continue;
            tmp[i] = '\0';
            if (tmp[0] != '\0') (void)mkdir_one(tmp);
            tmp[i] = c;
        }
    }
    (void)mkdir_one(tmp);
    free(tmp);
    return 1;
}

void mtb_path_dirname(const char* path, char* out, size_t out_cap) {
    if (!out || out_cap == 0) return;
    out[0] = '\0';
    if (!path) return;
    size_t n = strlen(path);
    size_t last = (size_t)-1;
    for (size_t i = 0; i < n; i++) {
        if (path[i] == '/' || path[i] == '\\') last = i;
    }
    if (last == (size_t)-1) return;
    size_t m = last;
    if (m == 0) m = 1;
    if (m >= out_cap) m = out_cap - 1;
    memcpy(out, path, m);
    out[m] = '\0';
}
