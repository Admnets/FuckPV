/* app_graphics.c — settings_graphics.json (T-114). */
#include "app_graphics.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void ag_err(char *err, size_t cap, const char *msg) {
    if (err && cap > 0u)
        snprintf(err, cap, "%s", msg ? msg : "");
}

static void ag_warn(char *warn, size_t cap, const char *msg) {
    if (warn && cap > 0u)
        snprintf(warn, cap, "%s", msg ? msg : "");
}

static int ag_append(char *buf, size_t cap, size_t *pos, const char *s) {
    size_t n;
    if (!buf || !pos || !s || cap == 0u)
        return -1;
    n = strlen(s);
    if (*pos + n + 1u > cap)
        return -1;
    memcpy(buf + *pos, s, n);
    *pos += n;
    buf[*pos] = '\0';
    return 0;
}

static int ag_append_fmt(char *buf, size_t cap, size_t *pos, const char *fmt, int v) {
    char tmp[64];
    snprintf(tmp, sizeof(tmp), fmt, v);
    return ag_append(buf, cap, pos, tmp);
}

static int ag_append_fmt_f(char *buf, size_t cap, size_t *pos, const char *fmt, double v) {
    char tmp[64];
    snprintf(tmp, sizeof(tmp), fmt, v);
    return ag_append(buf, cap, pos, tmp);
}

static int ag_append_fmt_s(char *buf, size_t cap, size_t *pos, const char *fmt, const char *v) {
    char tmp[64];
    snprintf(tmp, sizeof(tmp), fmt, v);
    return ag_append(buf, cap, pos, tmp);
}

/* --------------------------------------------------------- JSON helpers */

static const char *ag_skip_spaces(const char *p) {
    while (p && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n'))
        p++;
    return p;
}

/* Находит значение top-level/объекта по ключу "key" (первое вхождение в
 * пределах переданного фрагмента). Возвращает указатель на значение или NULL. */
static const char *ag_find_key(const char *obj, const char *key) {
    char pat[64];
    const char *p;
    size_t klen;
    if (!obj || !key)
        return NULL;
    klen = strlen(key);
    if (klen + 3u > sizeof(pat))
        return NULL;
    snprintf(pat, sizeof(pat), "\"%s\"", key);
    p = strstr(obj, pat);
    while (p) {
        const char *q = ag_skip_spaces(p + klen + 2u);
        if (*q == ':')
            return ag_skip_spaces(q + 1u);
        p = strstr(p + 1, pat);
    }
    return NULL;
}

static int ag_get_int(const char *obj, const char *key, int *out) {
    const char *p = ag_find_key(obj, key);
    char *end = NULL;
    long v;
    if (!p || !out)
        return 0;
    if (*p != '-' && (*p < '0' || *p > '9'))
        return 0;
    v = strtol(p, &end, 10);
    if (end == p)
        return 0;
    if (v < -1000000L || v > 1000000L)
        return 0;
    *out = (int)v;
    return 1;
}

static int ag_get_bool(const char *obj, const char *key, int *out) {
    const char *p = ag_find_key(obj, key);
    if (!p || !out)
        return 0;
    if (strncmp(p, "true", 4) == 0) {
        *out = 1;
        return 1;
    }
    if (strncmp(p, "false", 5) == 0) {
        *out = 0;
        return 1;
    }
    if (*p == '0' || *p == '1') {
        *out = (*p == '1') ? 1 : 0;
        return 1;
    }
    return 0;
}

static int ag_get_double(const char *obj, const char *key, double *out) {
    const char *p = ag_find_key(obj, key);
    char *end = NULL;
    double v;
    if (!p || !out)
        return 0;
    if (*p != '-' && *p != '+' && *p != '.' && (*p < '0' || *p > '9'))
        return 0;
    v = strtod(p, &end);
    if (end == p)
        return 0;
    if (!(v == v) || v > 1.0e30 || v < -1.0e30)
        return 0;
    *out = v;
    return 1;
}

static int ag_get_str(const char *obj, const char *key, char *out, size_t cap) {
    const char *p = ag_find_key(obj, key);
    size_t n = 0u;
    if (!p || !out || cap == 0u)
        return 0;
    if (*p != '"')
        return 0;
    p++;
    while (*p && *p != '"') {
        if (*p == '\\' && p[1])
            p++;
        if (n + 1u < cap)
            out[n++] = *p;
        p++;
    }
    if (*p != '"')
        return 0;
    out[n] = '\0';
    return 1;
}

/* Извлекает объект "key": {...} с балансировкой скобок (строки/escape
 * учитываются). Возвращает 1, если объект найден. */
static int ag_get_object(const char *json, const char *key, char *out, size_t cap) {
    const char *p = ag_find_key(json, key);
    const char *start;
    const char *q;
    int depth = 0;
    int in_str = 0;
    size_t n;
    if (!p || !out || cap == 0u || *p != '{')
        return 0;
    start = p;
    q = p;
    while (*q) {
        if (in_str) {
            if (*q == '\\' && q[1])
                q++;
            else if (*q == '"')
                in_str = 0;
        } else if (*q == '"') {
            in_str = 1;
        } else if (*q == '{') {
            depth++;
        } else if (*q == '}') {
            depth--;
            if (depth == 0) {
                q++;
                break;
            }
            if (depth < 0)
                return 0;
        }
        q++;
    }
    if (depth != 0)
        return 0;
    n = (size_t)(q - start);
    if (n + 1u > cap)
        return 0;
    memcpy(out, start, n);
    out[n] = '\0';
    return 1;
}

/* Проверка структурной целостности JSON-объекта (скобки/строки). */
static int ag_json_valid(const char *json, size_t len) {
    size_t i;
    int depth_brace = 0;
    int depth_bracket = 0;
    int in_str = 0;
    int started = 0;
    for (i = 0u; i < len; i++) {
        char c = json[i];
        if (in_str) {
            if (c == '\\') {
                if (i + 1u >= len)
                    return 0;
                i++;
            } else if (c == '"') {
                in_str = 0;
            } else if (c == '\n' || c == '\r') {
                /* строки без переводов (наш формат) */
            }
            continue;
        }
        if (c == '"') {
            in_str = 1;
        } else if (c == '{') {
            if (!started) {
                const char *p = json;
                while (p < json + i && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n'))
                    p++;
                if (p != json + i)
                    return 0;
                started = 1;
            }
            depth_brace++;
        } else if (c == '}') {
            depth_brace--;
            if (depth_brace < 0)
                return 0;
        } else if (c == '[') {
            depth_bracket++;
        } else if (c == ']') {
            depth_bracket--;
            if (depth_bracket < 0)
                return 0;
        }
    }
    if (in_str || depth_brace != 0 || depth_bracket != 0 || !started)
        return 0;
    return 1;
}

/* ------------------------------------------------------------ JSON build */

int app_graphics_build_json(const ui_gfx_settings *s, char *buf, size_t cap, size_t *out_len) {
    ui_gfx_settings c;
    size_t pos = 0u;
    if (!s || !buf || cap == 0u)
        return -1;
    c = *s;
    ui_gfx_clamp(&c);
    buf[0] = '\0';
#define AG_APP(x)                                                                                  \
    do {                                                                                           \
        if (ag_append(buf, cap, &pos, (x)) != 0)                                                   \
            return -1;                                                                             \
    } while (0)
    AG_APP("{\n");
    AG_APP("  \"$schema\": \"urn:fuckpv:schema:settings_graphics:v1\",\n");
    AG_APP("  \"format_version\": 1,\n");
    AG_APP("  \"preset\": \"");
    AG_APP(ui_gfx_preset_name(c.preset));
    AG_APP("\",\n");
    AG_APP("  \"base_preset\": \"");
    AG_APP(ui_gfx_preset_name(c.base_preset < 7u ? c.base_preset : 0u));
    AG_APP("\",\n");
    AG_APP("  \"settings\": {\n");
    if (ag_append_fmt(buf, cap, &pos, "    \"internal_scale_pct\": %d,\n",
                      (int)c.internal_scale_pct) != 0)
        return -1;
    AG_APP("    \"quality\": \"");
    AG_APP(ui_gfx_quality_name(c.quality));
    AG_APP("\",\n");
    if (ag_append_fmt_s(buf, cap, &pos, "    \"post_enabled\": %s,\n",
                        c.post_enabled ? "true" : "false") != 0)
        return -1;
    if (ag_append_fmt_s(buf, cap, &pos, "    \"post_optics\": %s,\n",
                        (c.post_passes & UI_GFX_POST_PASS_OPTICS) ? "true" : "false") != 0)
        return -1;
    if (ag_append_fmt_s(buf, cap, &pos, "    \"post_vtx\": %s,\n",
                        (c.post_passes & UI_GFX_POST_PASS_VTX) ? "true" : "false") != 0)
        return -1;
    if (ag_append_fmt_s(buf, cap, &pos, "    \"post_grade\": %s,\n",
                        (c.post_passes & UI_GFX_POST_PASS_GRADE) ? "true" : "false") != 0)
        return -1;
    if (ag_append_fmt_s(buf, cap, &pos, "    \"fx_agc\": %s,\n",
                        (c.post_effects & UI_GFX_POST_FX_AGC) ? "true" : "false") != 0)
        return -1;
    if (ag_append_fmt_s(buf, cap, &pos, "    \"fx_crt\": %s,\n",
                        (c.post_effects & UI_GFX_POST_FX_CRT) ? "true" : "false") != 0)
        return -1;
    if (ag_append_fmt_s(buf, cap, &pos, "    \"fx_vignette\": %s,\n",
                        (c.post_effects & UI_GFX_POST_FX_VIGNETTE) ? "true" : "false") != 0)
        return -1;
    if (ag_append_fmt_s(buf, cap, &pos, "    \"fx_dither\": %s,\n",
                        (c.post_effects & UI_GFX_POST_FX_DITHER) ? "true" : "false") != 0)
        return -1;
    if (ag_append_fmt_s(buf, cap, &pos, "    \"fx_saturation\": %s,\n",
                        (c.post_effects & UI_GFX_POST_FX_SATURATION) ? "true" : "false") != 0)
        return -1;
    if (ag_append_fmt_s(buf, cap, &pos, "    \"fx_ca\": %s,\n",
                        (c.post_effects & UI_GFX_POST_FX_CA) ? "true" : "false") != 0)
        return -1;
    AG_APP("    \"visibility_mode\": \"");
    AG_APP(ui_gfx_vis_mode_name(c.vis_mode));
    AG_APP("\",\n");
    if (ag_append_fmt_f(buf, cap, &pos, "    \"visibility_contrast_strength\": %.3f,\n",
                        (double)c.vis_contrast) != 0)
        return -1;
    if (ag_append_fmt_f(buf, cap, &pos, "    \"visibility_presharp_strength\": %.3f,\n",
                        (double)c.vis_presharp) != 0)
        return -1;
    if (ag_append_fmt_s(buf, cap, &pos, "    \"osd\": %s,\n", c.osd ? "true" : "false") != 0)
        return -1;
    if (ag_append_fmt_s(buf, cap, &pos, "    \"hud\": %s,\n", c.hud ? "true" : "false") != 0)
        return -1;
    AG_APP("    \"osd_mode\": \"");
    AG_APP(c.osd_readable ? "readable" : "realistic");
    AG_APP("\",\n");
    if (ag_append_fmt(buf, cap, &pos, "    \"hud_scale_pct\": %d,\n", (int)c.hud_scale_pct) != 0)
        return -1;
    if (ag_append_fmt(buf, cap, &pos, "    \"osd_alpha_pct\": %d,\n", (int)c.osd_alpha_pct) != 0)
        return -1;
    if (ag_append_fmt(buf, cap, &pos, "    \"camera_profile\": %d,\n", (int)c.camera_profile) != 0)
        return -1;
    {
        int rw = 1280, rh = 720;
        char res[32];
        (void)ui_gfx_resolution_get(c.resolution_idx, &rw, &rh);
        snprintf(res, sizeof(res), "%dx%d", rw, rh);
        AG_APP("    \"resolution\": \"");
        AG_APP(res);
        AG_APP("\",\n");
        if (ag_append_fmt(buf, cap, &pos, "    \"resolution_idx\": %d,\n", (int)c.resolution_idx) !=
            0)
            return -1;
    }
    AG_APP("    \"window_mode\": \"");
    AG_APP(ui_gfx_window_mode_name(c.window_mode));
    AG_APP("\",\n");
    if (ag_append_fmt_s(buf, cap, &pos, "    \"vsync\": %s\n", c.vsync ? "true" : "false") != 0)
        return -1;
    AG_APP("  }\n");
    AG_APP("}\n");
#undef AG_APP
    if (out_len)
        *out_len = pos;
    return 0;
}

/* ------------------------------------------------------------ JSON parse */

static void ag_apply_settings_fields(const char *obj, ui_gfx_settings *s) {
    int v = 0;
    double dv = 0.0;
    char str[64];
    if (ag_get_int(obj, "internal_scale_pct", &v)) {
        if (v < (int)UI_GFX_SCALE_MIN)
            v = (int)UI_GFX_SCALE_MIN;
        if (v > (int)UI_GFX_SCALE_MAX)
            v = (int)UI_GFX_SCALE_MAX;
        s->internal_scale_pct = (uint8_t)v;
    }
    if (ag_get_str(obj, "quality", str, sizeof(str))) {
        uint8_t q = 0u;
        if (ui_gfx_quality_parse(str, &q))
            s->quality = q;
    } else if (ag_get_int(obj, "quality", &v) && v >= 0 && v <= 2) {
        s->quality = (uint8_t)v;
    }
    if (ag_get_bool(obj, "post_enabled", &v))
        s->post_enabled = v ? 1u : 0u;
    if (ag_get_int(obj, "post_passes", &v))
        s->post_passes = (uint8_t)(v & (int)UI_GFX_POST_PASS_ALL);
    if (ag_get_int(obj, "post_effects", &v))
        s->post_effects = (uint8_t)(v & (int)UI_GFX_POST_FX_ALL);
    if (ag_get_bool(obj, "post_optics", &v)) {
        if (v)
            s->post_passes |= (uint8_t)UI_GFX_POST_PASS_OPTICS;
        else
            s->post_passes &= (uint8_t)(UI_GFX_POST_PASS_ALL & ~UI_GFX_POST_PASS_OPTICS);
    }
    if (ag_get_bool(obj, "post_vtx", &v)) {
        if (v)
            s->post_passes |= (uint8_t)UI_GFX_POST_PASS_VTX;
        else
            s->post_passes &= (uint8_t)(UI_GFX_POST_PASS_ALL & ~UI_GFX_POST_PASS_VTX);
    }
    if (ag_get_bool(obj, "post_grade", &v)) {
        if (v)
            s->post_passes |= (uint8_t)UI_GFX_POST_PASS_GRADE;
        else
            s->post_passes &= (uint8_t)(UI_GFX_POST_PASS_ALL & ~UI_GFX_POST_PASS_GRADE);
    }
    if (ag_get_bool(obj, "fx_agc", &v)) {
        if (v)
            s->post_effects |= (uint8_t)UI_GFX_POST_FX_AGC;
        else
            s->post_effects &= (uint8_t)(UI_GFX_POST_FX_ALL & ~UI_GFX_POST_FX_AGC);
    }
    if (ag_get_bool(obj, "fx_crt", &v)) {
        if (v)
            s->post_effects |= (uint8_t)UI_GFX_POST_FX_CRT;
        else
            s->post_effects &= (uint8_t)(UI_GFX_POST_FX_ALL & ~UI_GFX_POST_FX_CRT);
    }
    if (ag_get_bool(obj, "fx_vignette", &v)) {
        if (v)
            s->post_effects |= (uint8_t)UI_GFX_POST_FX_VIGNETTE;
        else
            s->post_effects &= (uint8_t)(UI_GFX_POST_FX_ALL & ~UI_GFX_POST_FX_VIGNETTE);
    }
    if (ag_get_bool(obj, "fx_dither", &v)) {
        if (v)
            s->post_effects |= (uint8_t)UI_GFX_POST_FX_DITHER;
        else
            s->post_effects &= (uint8_t)(UI_GFX_POST_FX_ALL & ~UI_GFX_POST_FX_DITHER);
    }
    if (ag_get_bool(obj, "fx_saturation", &v)) {
        if (v)
            s->post_effects |= (uint8_t)UI_GFX_POST_FX_SATURATION;
        else
            s->post_effects &= (uint8_t)(UI_GFX_POST_FX_ALL & ~UI_GFX_POST_FX_SATURATION);
    }
    if (ag_get_bool(obj, "fx_ca", &v)) {
        if (v)
            s->post_effects |= (uint8_t)UI_GFX_POST_FX_CA;
        else
            s->post_effects &= (uint8_t)(UI_GFX_POST_FX_ALL & ~UI_GFX_POST_FX_CA);
    }
    if (ag_get_str(obj, "visibility_mode", str, sizeof(str))) {
        uint8_t m = 0u;
        if (ui_gfx_vis_mode_parse(str, &m))
            s->vis_mode = m;
    }
    if (ag_get_double(obj, "visibility_contrast_strength", &dv))
        s->vis_contrast = (float)dv;
    if (ag_get_double(obj, "visibility_presharp_strength", &dv))
        s->vis_presharp = (float)dv;
    if (ag_get_bool(obj, "osd", &v))
        s->osd = v ? 1u : 0u;
    if (ag_get_bool(obj, "hud", &v))
        s->hud = v ? 1u : 0u;
    if (ag_get_str(obj, "osd_mode", str, sizeof(str))) {
        if (strcmp(str, "readable") == 0)
            s->osd_readable = 1u;
        else if (strcmp(str, "realistic") == 0)
            s->osd_readable = 0u;
    } else if (ag_get_bool(obj, "osd_readable", &v)) {
        s->osd_readable = v ? 1u : 0u;
    }
    if (ag_get_int(obj, "hud_scale_pct", &v))
        s->hud_scale_pct = (uint8_t)(v < 0 ? 0 : (v > 255 ? 255 : v));
    if (ag_get_int(obj, "osd_alpha_pct", &v))
        s->osd_alpha_pct = (uint8_t)(v < 0 ? 0 : (v > 255 ? 255 : v));
    if (ag_get_int(obj, "camera_profile", &v)) {
        if (v < 0)
            v = 0;
        if (v > 4)
            v = 4;
        s->camera_profile = (uint8_t)v;
    }
    if (ag_get_str(obj, "resolution", str, sizeof(str))) {
        const char *x = strchr(str, 'x');
        int rw = 0, rh = 0;
        uint8_t ridx = 0u;
        if (!x)
            x = strchr(str, 'X');
        if (x) {
            rw = atoi(str);
            rh = atoi(x + 1);
            if (ui_gfx_resolution_find(rw, rh, &ridx))
                s->resolution_idx = ridx;
        }
    } else if (ag_get_int(obj, "resolution_idx", &v)) {
        s->resolution_idx = (uint8_t)(v < 0 ? 0 : (v > 3 ? 3 : v));
    }
    if (ag_get_str(obj, "window_mode", str, sizeof(str))) {
        uint8_t wm = 0u;
        if (ui_gfx_window_mode_parse(str, &wm))
            s->window_mode = wm;
    } else if (ag_get_int(obj, "window_mode", &v)) {
        if (v >= 0 && v <= 2)
            s->window_mode = (uint8_t)v;
    }
    if (ag_get_bool(obj, "vsync", &v))
        s->vsync = v ? 1u : 0u;
}

int app_graphics_parse_json(const char *json, ui_gfx_settings *out, char *err, size_t cap) {
    ui_gfx_settings s;
    char settings_obj[4096];
    const char *fields = json;
    char str[64];
    uint8_t declared = 0u;
    uint8_t base = 0u;
    int v = 0;
    size_t len;
    if (!json || !out) {
        ag_err(err, cap, "invalid arguments");
        return -1;
    }
    len = strlen(json);
    if (len == 0u || len > 1024u * 1024u || !ag_json_valid(json, len)) {
        ag_err(err, cap, "malformed JSON");
        return -1;
    }
    if (ag_get_int(json, "format_version", &v)) {
        if (v != 1) {
            ag_err(err, cap, "unsupported format_version");
            return -1;
        }
    }
    if (ag_get_str(json, "preset", str, sizeof(str))) {
        if (!ui_gfx_preset_parse(str, &declared)) {
            ag_err(err, cap, "invalid preset");
            return -1;
        }
    } else {
        declared = 0u; /* отсутствует -> Performance */
    }
    ui_gfx_defaults(&s); /* независимые поля: 1280x720/window/vsync=1 */
    if (declared == UI_GFX_PRESET_CUSTOM) {
        base = 0u;
        if (ag_get_str(json, "base_preset", str, sizeof(str))) {
            uint8_t bp = 0u;
            if (ui_gfx_preset_parse(str, &bp) && bp < 7u)
                base = bp;
        }
        (void)ui_gfx_preset_values(base, &s);
        s.preset = UI_GFX_PRESET_CUSTOM;
        s.base_preset = base;
    } else {
        (void)ui_gfx_preset_values(declared, &s);
        s.preset = declared;
        s.base_preset = declared;
        if (ag_get_str(json, "base_preset", str, sizeof(str))) {
            uint8_t bp = 0u;
            if (ui_gfx_preset_parse(str, &bp) && bp < 7u)
                s.base_preset = bp;
        }
    }
    if (ag_get_object(json, "settings", settings_obj, sizeof(settings_obj)))
        fields = settings_obj;
    ag_apply_settings_fields(fields, &s);
    ui_gfx_clamp(&s);
    ui_gfx_normalize(&s);
    if (s.preset == UI_GFX_PRESET_CUSTOM && declared < 7u)
        s.base_preset = declared;
    *out = s;
    return 0;
}

/* ----------------------------------------------------------- file I/O */

static uint8_t *ag_read_file(const char *path, size_t *out_len) {
    FILE *f = fopen(path, "rb");
    long sz;
    uint8_t *buf;
    size_t rd;
    if (!f)
        return NULL;
    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        return NULL;
    }
    sz = ftell(f);
    if (sz < 0 || sz > 1024 * 1024 || fseek(f, 0, SEEK_SET) != 0) {
        fclose(f);
        return NULL;
    }
    buf = (uint8_t *)malloc((size_t)sz + 1u);
    if (!buf) {
        fclose(f);
        return NULL;
    }
    rd = fread(buf, 1u, (size_t)sz, f);
    fclose(f);
    if (rd != (size_t)sz) {
        free(buf);
        return NULL;
    }
    buf[rd] = 0u;
    if (out_len)
        *out_len = rd;
    return buf;
}

static int ag_write_atomic(const char *path, const char *data, size_t len) {
    char tmp[1200];
    FILE *f;
    size_t wr;
    if (!path || !data)
        return -1;
    if (snprintf(tmp, sizeof(tmp), "%s.tmp", path) >= (int)sizeof(tmp))
        return -1;
    f = fopen(tmp, "wb");
    if (!f)
        return -1;
    wr = fwrite(data, 1u, len, f);
    if (fclose(f) != 0 || wr != len) {
        remove(tmp);
        return -1;
    }
    remove(path);
    if (rename(tmp, path) != 0) {
        remove(tmp);
        return -1;
    }
    return 0;
}

int app_graphics_save_file(const ui_gfx_settings *s, const char *path, char *err, size_t cap) {
    char buf[8192];
    size_t len = 0u;
    if (!path || !path[0]) {
        ag_err(err, cap, "empty path");
        return -1;
    }
    if (app_graphics_build_json(s, buf, sizeof(buf), &len) != 0) {
        ag_err(err, cap, "serialization failed");
        return -1;
    }
    if (ag_write_atomic(path, buf, len) != 0) {
        ag_err(err, cap, "cannot write settings_graphics.json");
        return -1;
    }
    return 0;
}

/* ---------------------------------------------------------- миграция */

int app_graphics_parse_legacy(const char *ui_json, ui_gfx_settings *out) {
    ui_gfx_settings s;
    char gfx_obj[4096];
    const char *obj = NULL;
    int found = 0;
    int v = 0;
    char str[64];
    if (!ui_json || !out)
        return 0;
    if (strlen(ui_json) > 1024u * 1024u || !ag_json_valid(ui_json, strlen(ui_json)))
        return 0;
    ui_gfx_defaults(&s);
    if (ag_get_object(ui_json, "graphics", gfx_obj, sizeof(gfx_obj))) {
        obj = gfx_obj;
        found = 1;
        /* Legacy T-098: пост-контролы были дефолтными (все проходы/эффекты);
         * scanlines/CRT были UI-полями — переносим CRT-бит и quality HIGH. */
        s.post_enabled = 1u;
        s.post_passes = (uint8_t)UI_GFX_POST_PASS_ALL;
        s.post_effects = (uint8_t)UI_GFX_POST_FX_ALL;
        s.vis_mode = UI_GFX_VIS_OFF;
        ag_apply_settings_fields(obj, &s);
        if (ag_find_key(obj, "internal_scale_pct") == NULL) {
            uint8_t q = 1u;
            if (ag_get_str(obj, "quality", str, sizeof(str)) && ui_gfx_quality_parse(str, &q))
                s.internal_scale_pct = (uint8_t)ui_gfx_quality_scale_pct(q);
        }
        {
            int scan = 0, crt = 0;
            int have_scan = ag_get_bool(obj, "scanlines", &scan);
            int have_crt = ag_get_int(obj, "crt", &crt);
            if ((have_scan && scan) || (have_crt && crt > 0)) {
                s.post_effects |= (uint8_t)UI_GFX_POST_FX_CRT;
                s.quality = 2u;
            } else if (have_scan || have_crt) {
                s.post_effects &= (uint8_t)(UI_GFX_POST_FX_ALL & ~UI_GFX_POST_FX_CRT);
            }
        }
        /* ag_apply_settings_fields не трогает visibility-режим без поля —
         * уже выставлен OFF для сохранения старой картинки. */
    }
    /* Верхнеуровневые HUD/OSD-поля из settings_ui.json (ui_settings_export). */
    if (ag_get_int(ui_json, "hud_scale_pct", &v)) {
        s.hud_scale_pct = (uint8_t)(v < 0 ? 0 : (v > 255 ? 255 : v));
        found = 1;
    }
    if (ag_get_int(ui_json, "osd_alpha_pct", &v)) {
        s.osd_alpha_pct = (uint8_t)(v < 0 ? 0 : (v > 255 ? 255 : v));
        found = 1;
    }
    if (!found)
        return 0;
    s.base_preset = 0u;
    ui_gfx_clamp(&s);
    ui_gfx_normalize(&s);
    *out = s;
    return 1;
}

int app_graphics_load_file(ui_gfx_settings *out, const char *gfx_path, const char *ui_path,
                           int *migrated, int *first_run, char *warn, size_t cap) {
    uint8_t *data;
    size_t len = 0u;
    char err[160];
    if (migrated)
        *migrated = 0;
    if (first_run)
        *first_run = 0;
    if (warn && cap > 0u)
        warn[0] = '\0';
    if (!out) {
        ag_warn(warn, cap, "invalid arguments");
        return -1;
    }
    if (gfx_path && gfx_path[0]) {
        data = ag_read_file(gfx_path, &len);
        if (data) {
            int rc = app_graphics_parse_json((const char *)data, out, err, sizeof(err));
            free(data);
            if (rc == 0)
                return 1;
            ui_gfx_defaults(out);
            if (warn && cap > 0u)
                snprintf(warn, cap, "settings_graphics.json: %s; defaults in memory (file kept)",
                         err[0] ? err : "parse error");
            return -1;
        }
    }
    /* Файла нет: одноразовая миграция подходящих полей из settings_ui.json. */
    if (ui_path && ui_path[0]) {
        uint8_t *legacy = ag_read_file(ui_path, &len);
        if (legacy) {
            ui_gfx_settings mig;
            int ok = app_graphics_parse_legacy((const char *)legacy, &mig);
            free(legacy);
            if (ok) {
                *out = mig;
                if (gfx_path && gfx_path[0]) {
                    char serr[160];
                    if (app_graphics_save_file(&mig, gfx_path, serr, sizeof(serr)) == 0) {
                        if (migrated)
                            *migrated = 1;
                        return 1;
                    }
                    if (warn && cap > 0u)
                        snprintf(warn, cap, "migration from settings_ui.json not saved: %s", serr);
                    if (migrated)
                        *migrated = 1;
                    return 1;
                }
                if (migrated)
                    *migrated = 1;
                return 1;
            }
        }
    }
    ui_gfx_defaults(out);
    if (first_run)
        *first_run = 1;
    if (warn && cap > 0u)
        snprintf(warn, cap, "settings_graphics.json missing: Performance defaults in memory");
    return 0;
}

/* ----------------------------------------------------------- GPU detect */

static void ag_lower_copy(char *dst, size_t cap, const char *src) {
    size_t n = 0u;
    if (!dst || cap == 0u)
        return;
    if (src) {
        while (src[n] && n + 1u < cap) {
            char c = src[n];
            if (c >= 'A' && c <= 'Z')
                c = (char)(c - 'A' + 'a');
            dst[n] = c;
            n++;
        }
    }
    dst[n] = '\0';
}

static int ag_has(const char *hay, const char *needle) {
    return hay && needle && needle[0] && strstr(hay, needle) != NULL;
}

int app_graphics_detect_gpu_tier(const char *vendor, const char *renderer) {
    char buf[512];
    size_t n = 0u;
    ag_lower_copy(buf, sizeof(buf), vendor ? vendor : "");
    n = strlen(buf);
    if (n + 2u < sizeof(buf) && n > 0u)
        buf[n++] = ' ';
    ag_lower_copy(buf + n, sizeof(buf) - n, renderer ? renderer : "");
    if (ag_has(buf, "9600 gt") || ag_has(buf, "9600gt") ||
        (ag_has(buf, "geforce 9600") && ag_has(buf, "9600")))
        return UI_GPU_TIER_GT_9600;
    if (ag_has(buf, "llvmpipe") || ag_has(buf, "softpipe") || ag_has(buf, "swiftshader") ||
        ag_has(buf, "software rasterizer") || ag_has(buf, "geforce 8600") ||
        ag_has(buf, "8600 gt") || ag_has(buf, "geforce 9500") || ag_has(buf, "geforce 9400") ||
        ag_has(buf, "gt 610") || ag_has(buf, "gt 710") || ag_has(buf, "gt 210") ||
        ag_has(buf, "gt 220") || ag_has(buf, "gt 430") || ag_has(buf, "gt 520") ||
        ag_has(buf, "gt 630") || ag_has(buf, "hd graphics 4000") ||
        ag_has(buf, "hd graphics 3000") || ag_has(buf, "hd graphics 2500") ||
        ag_has(buf, "radeon hd 4") || ag_has(buf, "radeon hd 5") || ag_has(buf, "radeon hd 6"))
        return UI_GPU_TIER_WEAK;
    if (ag_has(buf, "rtx") || ag_has(buf, "gtx") || ag_has(buf, "rx 5") || ag_has(buf, "rx 6") ||
        ag_has(buf, "rx 7") || ag_has(buf, "rx 9") || ag_has(buf, "radeon rx") ||
        ag_has(buf, "arc a") || ag_has(buf, "iris") || ag_has(buf, "uhd") ||
        ag_has(buf, "apple m") || ag_has(buf, "vega"))
        return UI_GPU_TIER_MODERN;
    return UI_GPU_TIER_UNKNOWN;
}

const char *app_graphics_gpu_tier_name(int tier) {
    switch (tier) {
    case UI_GPU_TIER_GT_9600:
        return "geforce_9600_gt";
    case UI_GPU_TIER_WEAK:
        return "weak";
    case UI_GPU_TIER_MODERN:
        return "modern";
    default:
        return "unknown";
    }
}
