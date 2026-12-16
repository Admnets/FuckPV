/* mtb_scene.c — .mtbs v1 loader and settings validation. */
#include "mtbake.h"
#include "mt_xxh64.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char* dup_str(const char* s) {
    size_t n = strlen(s);
    char* out = (char*)malloc(n + 1);
    if (!out) return NULL;
    memcpy(out, s, n + 1);
    return out;
}

void mtb_quality_profile(int quality, int* sun, int* ao, int* hero) {
    int s = 16, a = 32, h = 64;
    if (quality == MTB_QUALITY_FAST) { s = 8; a = 16; h = 0; }
    else if (quality == MTB_QUALITY_HIGH) { s = 32; a = 64; h = 128; }
    if (sun) *sun = s;
    if (ao) *ao = a;
    if (hero) *hero = h;
}

static void settings_defaults(MtbSettings* st) {
    memset(st, 0, sizeof(*st));
    st->level_id = NULL;
    st->sun_dir[0] = 0.0f; st->sun_dir[1] = 1.0f; st->sun_dir[2] = 0.0f;
    st->sun_color[0] = 1.0f; st->sun_color[1] = 1.0f; st->sun_color[2] = 1.0f;
    st->sun_intensity = 0.0f;
    st->sun_angular_radius_deg = 0.6f;
    st->sky_zenith[0] = 0.10f; st->sky_zenith[1] = 0.20f; st->sky_zenith[2] = 0.42f;
    st->sky_horizon[0] = 0.62f; st->sky_horizon[1] = 0.58f; st->sky_horizon[2] = 0.50f;
    st->sky_ground[0] = 0.16f; st->sky_ground[1] = 0.14f; st->sky_ground[2] = 0.12f;
    st->ambient_color[0] = 0.24f; st->ambient_color[1] = 0.27f; st->ambient_color[2] = 0.33f;
    st->ambient_intensity = 1.0f;
    st->page_size = 512;
    memcpy(st->format, "rgb565", 7);
    st->max_pages = 8;
    st->default_luxels_per_meter = 8.0f;
    st->overbright_scale = 2.0f;
    st->bounce = 1;
    st->quality = MTB_QUALITY_NORMAL;
    st->ao_radius_m = 2.0f;
    st->patch_size_m = 1.0f;
    st->bounce_radius_m = 30.0f;
    st->hero_share = 0.10f;
    st->hero_luxel_limit = 30000;
    st->no_hero = 0;
    st->jobs = 1;
    mtb_quality_profile(st->quality, &st->samples_sun, &st->samples_ao, &st->samples_hero);
}

/* --------------------------------------------------------------- JSON access */

static int get_num(const MtbJVal* obj, const char* key, const char* path,
                   int required, double minv, double maxv, double* out, MtbErr* err) {
    const MtbJVal* v = mtb_json_obj_get(obj, key);
    if (!v) {
        if (required) {
            mtb_err_set(err, 1, "MT-E-FORMAT", "settings JSON: missing required field '%s'", path);
            return 0;
        }
        return 1;
    }
    if (v->type != MTB_J_NUM) {
        mtb_err_set(err, 1, "MT-E-FORMAT", "settings JSON: '%s' must be a number (got %s)",
                    path, mtb_jtype_name(v->type));
        return 0;
    }
    if (!(v->num >= minv && v->num <= maxv)) {
        mtb_err_set(err, 1, "MT-E-FORMAT", "settings JSON: '%s' out of range", path);
        return 0;
    }
    *out = v->num;
    return 1;
}

static int get_int(const MtbJVal* obj, const char* key, const char* path,
                   int required, long long minv, long long maxv, int* out, MtbErr* err) {
    const MtbJVal* v = mtb_json_obj_get(obj, key);
    if (!v) {
        if (required) {
            mtb_err_set(err, 1, "MT-E-FORMAT", "settings JSON: missing required field '%s'", path);
            return 0;
        }
        return 1;
    }
    if (v->type != MTB_J_NUM) {
        mtb_err_set(err, 1, "MT-E-FORMAT", "settings JSON: '%s' must be an integer (got %s)",
                    path, mtb_jtype_name(v->type));
        return 0;
    }
    double d = v->num;
    long long ll = (long long)d;
    if ((double)ll != d) {
        mtb_err_set(err, 1, "MT-E-FORMAT", "settings JSON: '%s' must be an integer", path);
        return 0;
    }
    if (ll < minv || ll > maxv) {
        mtb_err_set(err, 1, "MT-E-FORMAT", "settings JSON: '%s' out of range", path);
        return 0;
    }
    *out = (int)ll;
    return 1;
}

static int get_str(const MtbJVal* obj, const char* key, const char* path,
                   const char** out, int* found, MtbErr* err) {
    const MtbJVal* v = mtb_json_obj_get(obj, key);
    if (!v) {
        if (found) *found = 0;
        return 1;
    }
    if (v->type != MTB_J_STR) {
        mtb_err_set(err, 1, "MT-E-FORMAT", "settings JSON: '%s' must be a string (got %s)",
                    path, mtb_jtype_name(v->type));
        return 0;
    }
    if (found) *found = 1;
    if (out) *out = v->str;
    return 1;
}

static int get_vec3(const MtbJVal* obj, const char* key, const char* path,
                    int required, double minv, double maxv, float out[3], int* found,
                    MtbErr* err) {
    if (found) *found = 0;
    const MtbJVal* v = mtb_json_obj_get(obj, key);
    if (!v) {
        if (required) {
            mtb_err_set(err, 1, "MT-E-FORMAT", "settings JSON: missing required field '%s'", path);
            return 0;
        }
        return 1;
    }
    if (v->type != MTB_J_ARR || v->count != 3) {
        mtb_err_set(err, 1, "MT-E-FORMAT", "settings JSON: '%s' must be an array of 3 numbers", path);
        return 0;
    }
    for (int i = 0; i < 3; i++) {
        if (v->items[i].type != MTB_J_NUM) {
            mtb_err_set(err, 1, "MT-E-FORMAT", "settings JSON: '%s[%d]' must be a number", path, i);
            return 0;
        }
        double d = v->items[i].num;
        if (!(d >= minv && d <= maxv)) {
            mtb_err_set(err, 1, "MT-E-FORMAT", "settings JSON: '%s[%d]' out of range", path, i);
            return 0;
        }
        out[i] = (float)d;
    }
    if (found) *found = 1;
    return 1;
}

static const MtbJVal* get_obj(const MtbJVal* root, const char* key, const char* path,
                              int* found, MtbErr* err) {
    if (found) *found = 0;
    const MtbJVal* v = mtb_json_obj_get(root, key);
    if (!v) return NULL;
    if (v->type != MTB_J_OBJ) {
        mtb_err_set(err, 1, "MT-E-FORMAT", "settings JSON: '%s' must be an object (got %s)",
                    path, mtb_jtype_name(v->type));
        return NULL;
    }
    if (found) *found = 1;
    return v;
}

static int parse_settings(MtbScene* scene, const char* json, size_t len, MtbErr* err) {
    MtbSettings* st = &scene->settings;
    settings_defaults(st);
    MtbJVal* root = mtb_json_parse(json, len, err);
    if (!root) return 0;
    if (root->type != MTB_J_OBJ) {
        mtb_err_set(err, 1, "MT-E-FORMAT", "settings JSON: root must be an object");
        mtb_json_free(root);
        return 0;
    }
    int ok = 1;
    const char* sval = NULL;
    int found = 0;

    if (ok && !get_str(root, "level_id", "settings.level_id", &sval, &found, err)) ok = 0;
    if (ok && found) {
        free(st->level_id);
        st->level_id = dup_str(sval);
        if (!st->level_id) {
            mtb_err_set(err, 4, "MT-E-INTERNAL", "out of memory");
            ok = 0;
        }
    }
    if (ok && !st->level_id) {
        st->level_id = dup_str("");
        if (!st->level_id) {
            mtb_err_set(err, 4, "MT-E-INTERNAL", "out of memory");
            ok = 0;
        }
    }

    /* optional mesh_uris[] aligned with the surface table order */
    if (ok) {
        const MtbJVal* mu = mtb_json_obj_get(root, "mesh_uris");
        if (mu) {
            if (mu->type != MTB_J_ARR) {
                mtb_err_set(err, 1, "MT-E-FORMAT", "settings JSON: 'settings.mesh_uris' must be an array");
                ok = 0;
            } else if (mu->count > 0) {
                st->mesh_uris = (char**)calloc(mu->count, sizeof(char*));
                if (!st->mesh_uris) {
                    mtb_err_set(err, 4, "MT-E-INTERNAL", "out of memory");
                    ok = 0;
                } else {
                    st->mesh_uri_count = mu->count;
                    for (size_t i = 0; ok && i < mu->count; i++) {
                        if (mu->items[i].type != MTB_J_STR) {
                            mtb_err_set(err, 1, "MT-E-FORMAT",
                                        "settings JSON: 'settings.mesh_uris[%llu]' must be a string",
                                        (unsigned long long)i);
                            ok = 0;
                            break;
                        }
                        st->mesh_uris[i] = dup_str(mu->items[i].str);
                        if (!st->mesh_uris[i]) {
                            mtb_err_set(err, 4, "MT-E-INTERNAL", "out of memory");
                            ok = 0;
                        }
                    }
                }
            }
        }
    }

    /* sun */
    if (ok) {
        int sun_found = 0;
        const MtbJVal* sun = get_obj(root, "sun", "settings.sun", &sun_found, err);
        if (!sun && err->code[0] != '\0') {
            ok = 0;
        } else if (sun_found || sun == NULL) {
            if (sun) {
                int dir_found = 0;
                if (!get_vec3(sun, "direction", "settings.sun.direction", 1,
                              -1000000.0, 1000000.0, st->sun_dir, &dir_found, err)) ok = 0;
                if (ok && !mtb_vec3_normalize(st->sun_dir)) {
                    mtb_err_set(err, 1, "MT-E-FORMAT",
                                "settings JSON: 'settings.sun.direction' is degenerate");
                    ok = 0;
                }
                if (ok) {
                    double d = 0.0;
                    if (!get_num(sun, "intensity", "settings.sun.intensity", 0, 0.0, 100000.0, &d, err)) ok = 0;
                    else if (mtb_json_obj_get(sun, "intensity")) st->sun_intensity = (float)d;
                    else st->sun_intensity = 1.0f;
                }
                if (ok) {
                    int cf = 0;
                    if (!get_vec3(sun, "color", "settings.sun.color", 0, 0.0, 100000.0,
                                  st->sun_color, &cf, err)) ok = 0;
                }
                if (ok) {
                    double d = 0.6;
                    if (!get_num(sun, "angular_radius_deg", "settings.sun.angular_radius_deg",
                                 0, 0.1, 10.0, &d, err)) ok = 0;
                    else st->sun_angular_radius_deg = (float)d;
                }
            } else {
                st->sun_intensity = 0.0f;
            }
        } else {
            ok = 0;
        }
    }

    /* sky */
    if (ok) {
        int sky_found = 0;
        const MtbJVal* sky = get_obj(root, "sky", "settings.sky", &sky_found, err);
        if (!sky && err->code[0] != '\0') {
            ok = 0;
        } else if (sky) {
            const char* kind = NULL;
            int kf = 0;
            if (!get_str(sky, "kind", "settings.sky.kind", &kind, &kf, err)) ok = 0;
            if (ok && kf && strcmp(kind, "gradient") != 0) {
                mtb_err_set(err, 1, "MT-E-FORMAT",
                            "settings JSON: unsupported sky.kind '%s' (slice 1 supports gradient)", kind);
                ok = 0;
            }
            if (ok) {
                int f = 0;
                if (!get_vec3(sky, "zenith_color", "settings.sky.zenith_color", 0, 0.0, 100000.0,
                              st->sky_zenith, &f, err)) ok = 0;
                if (ok && !get_vec3(sky, "horizon_color", "settings.sky.horizon_color", 0, 0.0, 100000.0,
                                    st->sky_horizon, &f, err)) ok = 0;
                if (ok && !get_vec3(sky, "ground_color", "settings.sky.ground_color", 0, 0.0, 100000.0,
                                    st->sky_ground, &f, err)) ok = 0;
            }
        } else if (sky_found) {
            ok = 0;
        }
    }

    /* ambient */
    if (ok) {
        int amb_found = 0;
        const MtbJVal* amb = get_obj(root, "ambient", "settings.ambient", &amb_found, err);
        if (!amb && err->code[0] != '\0') {
            ok = 0;
        } else if (amb) {
            int f = 0;
            if (!get_vec3(amb, "color", "settings.ambient.color", 0, 0.0, 100000.0,
                          st->ambient_color, &f, err)) ok = 0;
            if (ok) {
                double d = 0.0;
                if (!get_num(amb, "intensity", "settings.ambient.intensity", 0, 0.0, 100000.0, &d, err)) ok = 0;
                else if (mtb_json_obj_get(amb, "intensity")) st->ambient_intensity = (float)d;
            }
        } else if (amb_found) {
            ok = 0;
        }
    }

    /* lightmap */
    if (ok) {
        int lm_found = 0;
        const MtbJVal* lm = get_obj(root, "lightmap", "settings.lightmap", &lm_found, err);
        if (!lm && err->code[0] != '\0') {
            ok = 0;
        } else if (lm) {
            int iv = 0;
            if (!get_int(lm, "page_size", "settings.lightmap.page_size", 0, 256, 2048, &iv, err)) ok = 0;
            else if (mtb_json_obj_get(lm, "page_size")) {
                if (iv != 256 && iv != 512 && iv != 1024 && iv != 2048) {
                    mtb_err_set(err, 1, "MT-E-FORMAT",
                                "settings JSON: 'settings.lightmap.page_size' must be 256/512/1024/2048");
                    ok = 0;
                } else {
                    st->page_size = iv;
                }
            }
            if (ok) {
                const char* fmt = NULL;
                int ff = 0;
                if (!get_str(lm, "format", "settings.lightmap.format", &fmt, &ff, err)) ok = 0;
                else if (ff && strcmp(fmt, "rgb565") != 0) {
                    mtb_err_set(err, 1, "MT-E-FORMAT",
                                "settings JSON: unsupported lightmap.format '%s' (slice 1 supports rgb565)", fmt);
                    ok = 0;
                }
            }
            if (ok && !get_int(lm, "max_pages", "settings.lightmap.max_pages", 0,
                               1, MTB_MAX_PAGES, &st->max_pages, err)) ok = 0;
            if (ok) {
                double d = 8.0;
                if (!get_num(lm, "default_luxels_per_meter",
                             "settings.lightmap.default_luxels_per_meter",
                             0, 4.0, 32.0, &d, err)) ok = 0;
                else if (mtb_json_obj_get(lm, "default_luxels_per_meter"))
                    st->default_luxels_per_meter = (float)d;
            }
            if (ok) {
                double d = 2.0;
                if (!get_num(lm, "overbright_scale", "settings.lightmap.overbright_scale",
                             0, 1.0, 4.0, &d, err)) ok = 0;
                else if (mtb_json_obj_get(lm, "overbright_scale"))
                    st->overbright_scale = (float)d;
            }
            if (ok) {
                int b = 0;
                if (!get_int(lm, "bounce", "settings.lightmap.bounce", 0, 0, 2, &b, err)) ok = 0;
                else if (mtb_json_obj_get(lm, "bounce")) st->bounce = b;
            }
        } else if (lm_found) {
            ok = 0;
        }
    }

    /* bake */
    if (ok) {
        int bk_found = 0;
        const MtbJVal* bk = get_obj(root, "bake", "settings.bake", &bk_found, err);
        if (!bk && err->code[0] != '\0') {
            ok = 0;
        } else if (bk) {
            const char* q = NULL;
            int qf = 0;
            if (!get_str(bk, "quality", "settings.bake.quality", &q, &qf, err)) ok = 0;
            else if (qf) {
                if (strcmp(q, "fast") == 0) st->quality = MTB_QUALITY_FAST;
                else if (strcmp(q, "normal") == 0) st->quality = MTB_QUALITY_NORMAL;
                else if (strcmp(q, "high") == 0) st->quality = MTB_QUALITY_HIGH;
                else {
                    mtb_err_set(err, 1, "MT-E-FORMAT",
                                "settings JSON: 'settings.bake.quality' must be fast|normal|high");
                    ok = 0;
                }
            }
            double d = 0.0;
            if (ok && !get_num(bk, "hero_share", "settings.bake.hero_share", 0, 0.0, 1.0, &d, err)) ok = 0;
            else if (ok && mtb_json_obj_get(bk, "hero_share")) st->hero_share = (float)d;
            int iv = 0;
            if (ok && !get_int(bk, "hero_luxel_limit", "settings.bake.hero_luxel_limit", 0,
                               0, 100000000, &iv, err)) ok = 0;
            else if (ok && mtb_json_obj_get(bk, "hero_luxel_limit")) st->hero_luxel_limit = iv;
            if (ok) {
                d = 2.0;
                if (!get_num(bk, "ao_radius_m", "settings.bake.ao_radius_m", 0,
                             1e-4, 10000.0, &d, err)) ok = 0;
                else if (mtb_json_obj_get(bk, "ao_radius_m")) st->ao_radius_m = (float)d;
            }
            if (ok) {
                d = 1.0;
                if (!get_num(bk, "patch_size_m", "settings.bake.patch_size_m", 0,
                             1e-4, 10000.0, &d, err)) ok = 0;
                else if (mtb_json_obj_get(bk, "patch_size_m")) st->patch_size_m = (float)d;
            }
            if (ok) {
                d = 30.0;
                if (!get_num(bk, "bounce_radius_m", "settings.bake.bounce_radius_m", 0,
                             1e-4, 100000.0, &d, err)) ok = 0;
                else if (mtb_json_obj_get(bk, "bounce_radius_m")) st->bounce_radius_m = (float)d;
            }
        } else if (bk_found) {
            ok = 0;
        }
    }

    mtb_json_free(root);
    if (ok) {
        mtb_quality_profile(st->quality, &st->samples_sun, &st->samples_ao, &st->samples_hero);
    }
    return ok;
}

/* ------------------------------------------------------------------ file IO */

static int read_file(const char* path, uint8_t** out_data, size_t* out_size, MtbErr* err) {
    FILE* f = fopen(path, "rb");
    if (!f) {
        mtb_err_set(err, 3, "MT-E-IO-NOTFOUND", "cannot open scene '%s'", path);
        return 0;
    }
    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        mtb_err_set(err, 3, "MT-E-IO-NOTFOUND", "cannot seek scene '%s'", path);
        return 0;
    }
    long sz = ftell(f);
    if (sz < 0) {
        fclose(f);
        mtb_err_set(err, 3, "MT-E-IO-NOTFOUND", "cannot size scene '%s'", path);
        return 0;
    }
    if ((unsigned long long)sz > 536870912ULL) {
        fclose(f);
        mtb_err_set(err, 1, "MT-E-FORMAT", "scene file too large (%ld bytes)", sz);
        return 0;
    }
    if (fseek(f, 0, SEEK_SET) != 0) {
        fclose(f);
        mtb_err_set(err, 3, "MT-E-IO-NOTFOUND", "cannot rewind scene '%s'", path);
        return 0;
    }
    size_t size = (size_t)sz;
    uint8_t* data = (uint8_t*)malloc(size ? size : 1);
    if (!data) {
        fclose(f);
        mtb_err_set(err, 4, "MT-E-INTERNAL", "out of memory reading scene");
        return 0;
    }
    if (size > 0 && fread(data, 1, size, f) != size) {
        free(data);
        fclose(f);
        mtb_err_set(err, 3, "MT-E-IO-NOTFOUND", "cannot read scene '%s'", path);
        return 0;
    }
    fclose(f);
    *out_data = data;
    *out_size = size;
    return 1;
}

/* ---------------------------------------------- deterministic id sorting */

static int cmp_surface_idx(const MtbScene* sc, uint32_t a, uint32_t b) {
    uint32_t ia = sc->surfaces[a].surface_id;
    uint32_t ib = sc->surfaces[b].surface_id;
    if (ia < ib) return -1;
    if (ia > ib) return 1;
    if (a < b) return -1;
    if (a > b) return 1;
    return 0;
}

static void merge_sort_idx(const MtbScene* sc, uint32_t* arr, uint32_t* tmp,
                           uint32_t lo, uint32_t hi) {
    if (hi - lo <= 1) return;
    uint32_t mid = lo + (hi - lo) / 2;
    merge_sort_idx(sc, arr, tmp, lo, mid);
    merge_sort_idx(sc, arr, tmp, mid, hi);
    uint32_t i = lo, j = mid, k = lo;
    while (i < mid && j < hi) {
        if (cmp_surface_idx(sc, arr[i], arr[j]) <= 0) tmp[k++] = arr[i++];
        else tmp[k++] = arr[j++];
    }
    while (i < mid) tmp[k++] = arr[i++];
    while (j < hi) tmp[k++] = arr[j++];
    memcpy(arr + lo, tmp + lo, (size_t)(hi - lo) * sizeof(uint32_t));
}

static int find_surface(const MtbScene* sc, uint32_t id) {
    uint32_t lo = 0, hi = sc->surface_count;
    while (lo < hi) {
        uint32_t mid = lo + (hi - lo) / 2;
        uint32_t sid = sc->surfaces[sc->surface_order[mid]].surface_id;
        if (sid == id) return (int)mid;
        if (sid < id) lo = mid + 1;
        else hi = mid;
    }
    return -1;
}

int mtb_scene_load(const char* path, MtbScene* scene, MtbErr* err) {
    memset(scene, 0, sizeof(*scene));
    uint8_t* data = NULL;
    size_t size = 0;
    if (!read_file(path, &data, &size, err)) return 0;
    int ok = 0;
    do {
        if (size < 72) {
            mtb_err_set(err, 1, "MT-E-FORMAT", "scene too small (%llu bytes)",
                        (unsigned long long)size);
            break;
        }
        static const uint8_t magic[8] = { 'M', 'T', 'B', 'S', 0, 0, 0, 0 };
        if (memcmp(data, magic, 8) != 0) {
            mtb_err_set(err, 1, "MT-E-FORMAT", "bad .mtbs magic");
            break;
        }
        uint32_t version = mt_get_u32le(data + 8);
        uint32_t header_size = mt_get_u32le(data + 12);
        uint32_t surface_count = mt_get_u32le(data + 16);
        uint32_t tri_count = mt_get_u32le(data + 20);
        uint32_t json_bytes = mt_get_u32le(data + 24);
        uint32_t reserved = mt_get_u32le(data + 28);
        uint64_t source_hash = mt_get_u64le(data + 32);
        uint64_t input_hash = mt_get_u64le(data + 40);
        uint64_t settings_offset = mt_get_u64le(data + 48);
        uint64_t tri_offset = mt_get_u64le(data + 56);

        if (version != 1) {
            mtb_err_set(err, 1, "MT-E-FORMAT", "unsupported .mtbs version %u (expected 1)", version);
            break;
        }
        if (header_size != 64) {
            mtb_err_set(err, 1, "MT-E-FORMAT", "bad header_size %u (expected 64)", header_size);
            break;
        }
        if (reserved != 0) {
            mtb_err_set(err, 1, "MT-E-FORMAT", "header reserved field is non-zero");
            break;
        }
        if (settings_offset != 64) {
            mtb_err_set(err, 1, "MT-E-FORMAT", "settings_offset is %llu (expected 64)",
                        (unsigned long long)settings_offset);
            break;
        }
        if (input_hash == 0) {
            mtb_err_set(err, 1, "MT-E-FORMAT", "input_hash is zero");
            break;
        }
        uint64_t stored_hash = mt_get_u64le(data + size - 8);
        uint64_t calc_hash = mt_xxh64(data, size - 8, 0);
        if (stored_hash != calc_hash) {
            mtb_err_set(err, 1, "MT-E-FORMAT", "file_hash mismatch (stored 0x%016llx, computed 0x%016llx)",
                        (unsigned long long)stored_hash, (unsigned long long)calc_hash);
            break;
        }
        if (json_bytes == 0) {
            mtb_err_set(err, 1, "MT-E-FORMAT", "settings_json_bytes is zero");
            break;
        }
        uint64_t json_end = 64ULL + (uint64_t)json_bytes;
        if (json_end > (uint64_t)size - 8ULL) {
            mtb_err_set(err, 1, "MT-E-FORMAT", "settings JSON exceeds file bounds");
            break;
        }
        uint64_t json_padded = ((uint64_t)json_bytes + 15ULL) & ~15ULL;
        if (64ULL + json_padded > (uint64_t)size - 8ULL) {
            mtb_err_set(err, 1, "MT-E-FORMAT", "padded settings JSON exceeds file bounds");
            break;
        }
        for (uint64_t i = json_end; i < 64ULL + json_padded; i++) {
            if (data[i] != 0) {
                mtb_err_set(err, 1, "MT-E-FORMAT", "non-zero settings JSON padding");
                ok = -1;
                break;
            }
        }
        if (ok == -1) { ok = 0; break; }
        if (!parse_settings(scene, (const char*)(data + 64), json_bytes, err)) break;
        scene->source_hash = source_hash;
        scene->input_hash = input_hash;
        scene->settings.source_hash = source_hash;
        scene->settings.input_hash = input_hash;

        uint64_t surf_off = 64ULL + json_padded;
        uint64_t surf_bytes = (uint64_t)surface_count * 48ULL;
        if (surf_off + surf_bytes > (uint64_t)size - 8ULL) {
            mtb_err_set(err, 1, "MT-E-FORMAT", "surface table exceeds file bounds");
            break;
        }
        if ((tri_offset % 16ULL) != 0ULL) {
            mtb_err_set(err, 1, "MT-E-FORMAT", "tri_offset %llu is not 16-aligned",
                        (unsigned long long)tri_offset);
            break;
        }
        if (tri_offset < surf_off + surf_bytes) {
            mtb_err_set(err, 1, "MT-E-FORMAT", "tri_offset overlaps settings/surface table");
            break;
        }
        if (tri_offset > (uint64_t)size - 8ULL) {
            mtb_err_set(err, 1, "MT-E-FORMAT", "tri_offset exceeds file bounds");
            break;
        }
        for (uint64_t i = surf_off + surf_bytes; i < tri_offset; i++) {
            if (data[i] != 0) {
                mtb_err_set(err, 1, "MT-E-FORMAT", "non-zero gap before triangle table");
                ok = -1;
                break;
            }
        }
        if (ok == -1) { ok = 0; break; }

        uint64_t tri_bytes = (uint64_t)tri_count * 64ULL;
        if (tri_offset + tri_bytes > (uint64_t)size - 8ULL) {
            mtb_err_set(err, 1, "MT-E-FORMAT", "triangle table exceeds file bounds");
            break;
        }
        if (surface_count > 1000000u || tri_count > 20000000u) {
            mtb_err_set(err, 1, "MT-E-FORMAT", "surface/triangle count exceeds slice 1 limits");
            break;
        }
        scene->surfaces = (MtbSurface*)calloc(surface_count ? surface_count : 1, sizeof(MtbSurface));
        if (!scene->surfaces) {
            mtb_err_set(err, 4, "MT-E-INTERNAL", "out of memory");
            break;
        }
        scene->surface_count = surface_count;
        uint64_t chart_total = 0;
        int surf_fail = 0;
        for (uint32_t i = 0; i < surface_count; i++) {
            const uint8_t* p = data + surf_off + (uint64_t)i * 48ULL;
            MtbSurface* s = &scene->surfaces[i];
            s->surface_id = mt_get_u32le(p + 0);
            s->flags = mt_get_u32le(p + 4);
            for (int c = 0; c < 3; c++) s->albedo[c] = mt_get_f32le(p + 8 + c * 4);
            s->emissive = mt_get_f32le(p + 20);
            s->luxels_per_meter = mt_get_f32le(p + 24);
            s->tri_first = mt_get_u32le(p + 28);
            s->tri_count = mt_get_u32le(p + 32);
            s->chart_count = mt_get_u32le(p + 36);
            s->mode = MTB_FMT_BAKE;
            s->baked_chart = UINT32_MAX;
            s->page_id = -1;
            s->mesh_uri = "";
            if (i < scene->settings.mesh_uri_count && scene->settings.mesh_uris)
                s->mesh_uri = scene->settings.mesh_uris[i];
            if ((s->flags & ~MTB_SURF_FLAGS_KNOWN) != 0) {
                mtb_err_set(err, 1, "MT-E-FORMAT", "surface %u has unknown flag bits 0x%x",
                            s->surface_id, s->flags & ~MTB_SURF_FLAGS_KNOWN);
                surf_fail = 1;
                break;
            }
            if (!mtb_vec3_finite(s->albedo) || !mtb_f32_finite(s->emissive) ||
                !mtb_f32_finite(s->luxels_per_meter)) {
                mtb_err_set(err, 1, "MT-E-FORMAT", "surface %u has non-finite values", s->surface_id);
                surf_fail = 1;
                break;
            }
            for (int c = 0; c < 3; c++) {
                if (s->albedo[c] < 0.0f || s->albedo[c] > 10000.0f) {
                    mtb_err_set(err, 1, "MT-E-FORMAT", "surface %u albedo out of range", s->surface_id);
                    surf_fail = 1;
                    break;
                }
            }
            if (surf_fail) break;
            if (s->emissive < 0.0f || s->emissive > 10000.0f) {
                mtb_err_set(err, 1, "MT-E-FORMAT", "surface %u emissive out of range", s->surface_id);
                surf_fail = 1;
                break;
            }
            if (s->luxels_per_meter != 0.0f &&
                (s->luxels_per_meter < 0.25f || s->luxels_per_meter > 128.0f)) {
                mtb_err_set(err, 1, "MT-E-FORMAT", "surface %u luxels_per_meter out of range", s->surface_id);
                surf_fail = 1;
                break;
            }
            if ((uint64_t)s->tri_first + (uint64_t)s->tri_count > (uint64_t)tri_count) {
                mtb_err_set(err, 1, "MT-E-FORMAT", "surface %u triangle range out of bounds", s->surface_id);
                surf_fail = 1;
                break;
            }
            for (int k = 40; k < 48; k++) {
                if (p[k] != 0) {
                    mtb_err_set(err, 1, "MT-E-FORMAT", "surface %u padding is non-zero", s->surface_id);
                    surf_fail = 1;
                    break;
                }
            }
            if (surf_fail) break;
            chart_total += s->chart_count;
            if (chart_total > 20000000ULL) {
                mtb_err_set(err, 1, "MT-E-FORMAT", "chart table too large");
                surf_fail = 1;
                break;
            }
        }
        if (surf_fail) break;

        /* sort surface indices by surface_id and reject duplicates */
        scene->surface_order = (uint32_t*)malloc((surface_count ? surface_count : 1) * sizeof(uint32_t));
        uint32_t* tmp_idx = (uint32_t*)malloc((surface_count ? surface_count : 1) * sizeof(uint32_t));
        if (!scene->surface_order || !tmp_idx) {
            free(tmp_idx);
            mtb_err_set(err, 4, "MT-E-INTERNAL", "out of memory");
            break;
        }
        for (uint32_t i = 0; i < surface_count; i++) scene->surface_order[i] = i;
        merge_sort_idx(scene, scene->surface_order, tmp_idx, 0, surface_count);
        free(tmp_idx);
        int dup = 0;
        for (uint32_t i = 1; i < surface_count; i++) {
            if (scene->surfaces[scene->surface_order[i - 1]].surface_id ==
                scene->surfaces[scene->surface_order[i]].surface_id) {
                mtb_err_set(err, 1, "MT-E-FORMAT", "duplicate surface_id %u",
                            scene->surfaces[scene->surface_order[i]].surface_id);
                dup = 1;
                break;
            }
        }
        if (dup) break;

        /* triangles */
        uint64_t charts_off = tri_offset + tri_bytes;
        uint64_t charts_bytes = chart_total * 84ULL;
        if (charts_off + charts_bytes != (uint64_t)size - 8ULL) {
            mtb_err_set(err, 1, "MT-E-FORMAT",
                        "file size/layout mismatch (expected %llu bytes, got %llu)",
                        (unsigned long long)(charts_off + charts_bytes + 8ULL),
                        (unsigned long long)size);
            break;
        }
        scene->tris = (MtbTri*)calloc(tri_count ? tri_count : 1, sizeof(MtbTri));
        if (!scene->tris) {
            mtb_err_set(err, 4, "MT-E-INTERNAL", "out of memory");
            break;
        }
        scene->tri_count = tri_count;
        int tri_fail = 0;
        for (uint32_t i = 0; i < tri_count; i++) {
            const uint8_t* p = data + tri_offset + (uint64_t)i * 64ULL;
            MtbTri* t = &scene->tris[i];
            for (int v = 0; v < 3; v++) {
                for (int c = 0; c < 3; c++) t->p[v][c] = mt_get_f32le(p + v * 12 + c * 4);
            }
            for (int c = 0; c < 3; c++) t->n[c] = mt_get_f32le(p + 36 + c * 4);
            t->surface_id = mt_get_u32le(p + 48);
            t->mat_slot = (uint16_t)(p[52] | ((uint16_t)p[53] << 8));
            t->flags = (uint16_t)(p[54] | ((uint16_t)p[55] << 8));
            for (int k = 56; k < 64; k++) {
                if (p[k] != 0) {
                    mtb_err_set(err, 1, "MT-E-FORMAT", "triangle %u padding is non-zero", i);
                    tri_fail = 1;
                    break;
                }
            }
            if (tri_fail) break;
            for (int v = 0; v < 3; v++) {
                if (!mtb_vec3_finite(t->p[v])) {
                    mtb_err_set(err, 1, "MT-E-FORMAT", "triangle %u has non-finite position", i);
                    tri_fail = 1;
                    break;
                }
            }
            if (tri_fail) break;
            if (!mtb_vec3_finite(t->n)) {
                mtb_err_set(err, 1, "MT-E-FORMAT", "triangle %u has non-finite normal", i);
                tri_fail = 1;
                break;
            }
            int si = find_surface(scene, t->surface_id);
            if (si < 0) {
                mtb_err_set(err, 1, "MT-E-FORMAT", "triangle %u references unknown surface_id %u",
                            i, t->surface_id);
                tri_fail = 1;
                break;
            }
            t->surface_index = (uint32_t)si;
            if (!mtb_vec3_normalize(t->n)) {
                float e1[3] = { t->p[1][0] - t->p[0][0], t->p[1][1] - t->p[0][1], t->p[1][2] - t->p[0][2] };
                float e2[3] = { t->p[2][0] - t->p[0][0], t->p[2][1] - t->p[0][1], t->p[2][2] - t->p[0][2] };
                mtb_cross3(e1, e2, t->n);
                if (!mtb_vec3_normalize(t->n)) {
                    t->degenerate = 1;
                    t->n[0] = 0.0f; t->n[1] = 1.0f; t->n[2] = 0.0f;
                }
            }
        }
        if (tri_fail) break;

        /* validate surface triangle ranges partition the triangle table */
        uint8_t* seen = (uint8_t*)calloc(tri_count ? tri_count : 1, 1);
        if (!seen) {
            mtb_err_set(err, 4, "MT-E-INTERNAL", "out of memory");
            break;
        }
        int range_fail = 0;
        uint64_t covered = 0;
        for (uint32_t si = 0; si < surface_count; si++) {
            const MtbSurface* s = &scene->surfaces[si];
            for (uint32_t k = 0; k < s->tri_count; k++) {
                uint64_t ti = (uint64_t)s->tri_first + k;
                if (seen[ti]) {
                    mtb_err_set(err, 1, "MT-E-FORMAT", "overlapping surface triangle ranges");
                    range_fail = 1;
                    break;
                }
                seen[ti] = 1;
                covered++;
                if (scene->tris[ti].surface_id != s->surface_id) {
                    mtb_err_set(err, 1, "MT-E-FORMAT",
                                "triangle %llu surface_id does not match its surface range",
                                (unsigned long long)ti);
                    range_fail = 1;
                    break;
                }
            }
            if (range_fail) break;
        }
        free(seen);
        if (range_fail) break;
        if (covered != (uint64_t)tri_count) {
            mtb_err_set(err, 1, "MT-E-FORMAT", "some triangles are not owned by any surface");
            break;
        }

        /* charts */
        if (chart_total > 0) {
            scene->charts = (MtbChart*)calloc((size_t)chart_total, sizeof(MtbChart));
            if (!scene->charts) {
                mtb_err_set(err, 4, "MT-E-INTERNAL", "out of memory");
                break;
            }
        }
        scene->chart_count = (uint32_t)chart_total;
        uint32_t* per_surface_charts = (uint32_t*)calloc(surface_count ? surface_count : 1, sizeof(uint32_t));
        if (!per_surface_charts) {
            mtb_err_set(err, 4, "MT-E-INTERNAL", "out of memory");
            break;
        }
        int chart_fail = 0;
        for (uint64_t ci = 0; ci < chart_total; ci++) {
            const uint8_t* p = data + charts_off + ci * 84ULL;
            MtbChart* ch = &scene->charts[ci];
            ch->chart_id = mt_get_u32le(p + 0);
            ch->surface_id = mt_get_u32le(p + 4);
            ch->axis = mt_get_u32le(p + 8);
            for (int c = 0; c < 3; c++) ch->origin[c] = mt_get_f32le(p + 12 + c * 4);
            for (int c = 0; c < 3; c++) ch->axis_u[c] = mt_get_f32le(p + 24 + c * 4);
            for (int c = 0; c < 3; c++) ch->axis_v[c] = mt_get_f32le(p + 36 + c * 4);
            ch->min_p[0] = mt_get_f32le(p + 48);
            ch->min_p[1] = mt_get_f32le(p + 52);
            ch->extent_m[0] = mt_get_f32le(p + 56);
            ch->extent_m[1] = mt_get_f32le(p + 60);
            ch->density = mt_get_f32le(p + 64);
            ch->width_luxels = mt_get_u32le(p + 68);
            ch->height_luxels = mt_get_u32le(p + 72);
            ch->tri_first = mt_get_u32le(p + 76);
            ch->tri_count = mt_get_u32le(p + 80);
            ch->page_id = -1;
            ch->surface_index = UINT32_MAX;
            if (!mtb_vec3_finite(ch->origin) || !mtb_vec3_finite(ch->axis_u) ||
                !mtb_vec3_finite(ch->axis_v) || !mtb_f32_finite(ch->min_p[0]) ||
                !mtb_f32_finite(ch->min_p[1]) || !mtb_f32_finite(ch->extent_m[0]) ||
                !mtb_f32_finite(ch->extent_m[1]) || !mtb_f32_finite(ch->density)) {
                mtb_err_set(err, 1, "MT-E-FORMAT", "chart %llu has non-finite values",
                            (unsigned long long)ci);
                chart_fail = 1;
                break;
            }
            if (!mtb_vec3_normalize(ch->axis_u) || !mtb_vec3_normalize(ch->axis_v)) {
                mtb_err_set(err, 1, "MT-E-FORMAT", "chart %llu has degenerate basis",
                            (unsigned long long)ci);
                chart_fail = 1;
                break;
            }
            if (!(ch->density > 0.0f) || ch->density > 1000.0f) {
                mtb_err_set(err, 1, "MT-E-FORMAT", "chart %llu density out of range",
                            (unsigned long long)ci);
                chart_fail = 1;
                break;
            }
            if (ch->width_luxels == 0 || ch->height_luxels == 0 ||
                ch->width_luxels > 16384u || ch->height_luxels > 16384u ||
                (uint64_t)ch->width_luxels * (uint64_t)ch->height_luxels > 16777216ULL) {
                mtb_err_set(err, 1, "MT-E-FORMAT", "chart %llu dimensions out of range",
                            (unsigned long long)ci);
                chart_fail = 1;
                break;
            }
            int si = find_surface(scene, ch->surface_id);
            if (si < 0) {
                mtb_err_set(err, 1, "MT-E-FORMAT", "chart %llu references unknown surface_id %u",
                            (unsigned long long)ci, ch->surface_id);
                chart_fail = 1;
                break;
            }
            ch->surface_index = (uint32_t)si;
            const MtbSurface* s = &scene->surfaces[ch->surface_index];
            if ((uint64_t)ch->tri_first + (uint64_t)ch->tri_count > (uint64_t)tri_count ||
                ch->tri_count == 0) {
                mtb_err_set(err, 1, "MT-E-FORMAT", "chart %llu triangle range invalid",
                            (unsigned long long)ci);
                chart_fail = 1;
                break;
            }
            if (ch->tri_first < s->tri_first ||
                (uint64_t)ch->tri_first + (uint64_t)ch->tri_count > (uint64_t)s->tri_first + s->tri_count) {
                mtb_err_set(err, 1, "MT-E-FORMAT", "chart %llu triangle range outside its surface",
                            (unsigned long long)ci);
                chart_fail = 1;
                break;
            }
            for (uint32_t k = 0; k < ch->tri_count; k++) {
                if (scene->tris[(uint64_t)ch->tri_first + k].surface_id != ch->surface_id) {
                    mtb_err_set(err, 1, "MT-E-FORMAT", "chart %llu triangle surface mismatch",
                                (unsigned long long)ci);
                    chart_fail = 1;
                    break;
                }
            }
            if (chart_fail) break;
            per_surface_charts[ch->surface_index]++;
        }
        if (chart_fail) {
            free(per_surface_charts);
            break;
        }
        int count_fail = 0;
        for (uint32_t si = 0; si < surface_count; si++) {
            if (per_surface_charts[si] != scene->surfaces[si].chart_count) {
                mtb_err_set(err, 1, "MT-E-FORMAT",
                            "surface %u chart_count %u does not match chart table (%u)",
                            scene->surfaces[si].surface_id,
                            scene->surfaces[si].chart_count,
                            per_surface_charts[si]);
                count_fail = 1;
                break;
            }
        }
        free(per_surface_charts);
        if (count_fail) break;
        ok = 1;
    } while (0);
    free(data);
    if (!ok) {
        mtb_scene_free(scene);
        return 0;
    }
    return 1;
}

int mtb_scene_finalize(MtbScene* scene, MtbErr* err) {
    MtbSettings* st = &scene->settings;
    for (uint32_t i = 0; i < scene->surface_count; i++) {
        MtbSurface* s = &scene->surfaces[i];
        if (s->flags & (MTB_SURF_UNLIT | MTB_SURF_FLAT_MODE)) s->mode = MTB_FMT_FLAT;
        else if (s->flags & MTB_SURF_VERTEX_MODE) s->mode = MTB_FMT_VERTEX;
        else s->mode = MTB_FMT_BAKE;
        if (s->luxels_per_meter == 0.0f) s->luxels_per_meter = st->default_luxels_per_meter;
        s->baked_chart = UINT32_MAX;
        s->luxel_count = 0;
        s->page_id = -1;
        for (int k = 0; k < 4; k++) { s->rect_uv[k] = 0.0f; s->rect_luxels[k] = 0; }
        if (s->mode != MTB_FMT_BAKE) continue;
        if (s->chart_count == 0) {
            mtb_err_set(err, 1, "MT-E-FORMAT", "bake surface %u has no chart", s->surface_id);
            return 0;
        }
        if (s->chart_count > 1) {
            mtb_err_set(err, 1, "MT-E-FORMAT",
                        "bake surface %u has %u charts; mtbake slice 1 supports one chart per baked surface",
                        s->surface_id, s->chart_count);
            return 0;
        }
        for (uint32_t ci = 0; ci < scene->chart_count; ci++) {
            if (scene->charts[ci].surface_index == i) {
                s->baked_chart = ci;
                break;
            }
        }
        if (s->baked_chart == UINT32_MAX) {
            mtb_err_set(err, 1, "MT-E-FORMAT", "bake surface %u chart not found", s->surface_id);
            return 0;
        }
    }
    return 1;
}

void mtb_scene_free(MtbScene* scene) {
    if (!scene) return;
    if (scene->settings.level_id) free(scene->settings.level_id);
    if (scene->settings.mesh_uris) {
        for (size_t i = 0; i < scene->settings.mesh_uri_count; i++) free(scene->settings.mesh_uris[i]);
        free(scene->settings.mesh_uris);
    }
    free(scene->surfaces);
    free(scene->tris);
    free(scene->charts);
    free(scene->surface_order);
    memset(scene, 0, sizeof(*scene));
}

uint64_t mtb_lightmap_key(uint64_t input_hash) {
    uint64_t version_key = mt_xxh64("mtbake " MTB_VERSION, 12, 0);
    uint64_t mixed = input_hash ^ version_key;
    uint8_t le[8];
    for (int i = 0; i < 8; i++) le[i] = (uint8_t)((mixed >> (8 * i)) & 0xFFu);
    return mt_xxh64(le, 8, 0);
}
