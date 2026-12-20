/* app_settings.c — JSON настроек UI и профиля HID (T-076). */
#include "app_settings.h"

#include "mt_api/platform_hid.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void set_err(char *err, size_t cap, const char *msg) {
    if (!err || cap == 0u)
        return;
    snprintf(err, cap, "%s", msg ? msg : "");
}

static uint8_t *read_file(const char *path, size_t *out_len) {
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
    buf[sz] = 0u;
    if (out_len)
        *out_len = (size_t)sz;
    return buf;
}

static int write_atomic(const char *path, const char *data, size_t len) {
    char tmp[1100];
    FILE *f;
    if (!path || strlen(path) + 5u >= sizeof(tmp))
        return -1;
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    f = fopen(tmp, "wb");
    if (!f)
        return -1;
    if (fwrite(data, 1u, len, f) != len) {
        fclose(f);
        remove(tmp);
        return -1;
    }
    if (fclose(f) != 0) {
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

/* ------------------------------------------------------------- JSON helpers */

static const char *json_value(const char *json, const char *key) {
    char pat[96];
    const char *p;
    if (!json || !key || snprintf(pat, sizeof(pat), "\"%s\"", key) >= (int)sizeof(pat))
        return NULL;
    p = strstr(json, pat);
    if (!p)
        return NULL;
    p += strlen(pat);
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')
        p++;
    if (*p != ':')
        return NULL;
    p++;
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')
        p++;
    return p;
}

static int json_get_int(const char *json, const char *key, int *out) {
    const char *p = json_value(json, key);
    char *end = NULL;
    long v;
    if (!p || !out)
        return 0;
    v = strtol(p, &end, 10);
    if (end == p)
        return 0;
    *out = (int)v;
    return 1;
}

static int json_get_u32_hex_or_dec(const char *json, const char *key, uint32_t *out) {
    const char *p = json_value(json, key);
    char *end = NULL;
    unsigned long v;
    if (!p || !out)
        return 0;
    if (p[0] == '"')
        p++;
    v = strtoul(p, &end, 0);
    if (end == p)
        return 0;
    *out = (uint32_t)v;
    return 1;
}

static int json_get_lang(const char *json, uint8_t *out) {
    const char *p = json_value(json, "lang");
    if (!p || !out || *p != '"')
        return 0;
    p++;
    if (strncmp(p, "en", 2) == 0) {
        *out = (uint8_t)UI_LANG_EN;
        return 1;
    }
    if (strncmp(p, "ru", 2) == 0) {
        *out = (uint8_t)UI_LANG_RU;
        return 1;
    }
    return 0;
}

static int json_get_str(const char *json, const char *key, char *out, size_t cap) {
    const char *p = json_value(json, key);
    size_t n = 0u;
    if (!p || !out || cap == 0u || *p != '"')
        return 0;
    p++;
    while (p[n] && p[n] != '"' && p[n] != '\\' && n + 1u < cap) {
        out[n] = p[n];
        n++;
    }
    out[n] = '\0';
    return (p[n] == '"') ? 1 : 0;
}

static int json_get_resolution(const char *json, uint8_t *out) {
    char s[24];
    if (out && json_get_str(json, "resolution", s, sizeof(s))) {
        const char *x = strchr(s, 'x');
        if (!x)
            x = strchr(s, 'X');
        if (x && x != s && x[1] != '\0' && ui_gfx_resolution_find(atoi(s), atoi(x + 1), out))
            return 1;
    }
    return 0;
}

/* ------------------------------------------------------ calibration JSON */

static float clampf_local(float v, float lo, float hi);

typedef struct {
    const char *name;
    int ch;
} app_cal_axis_name;

static const app_cal_axis_name g_app_cal_axes[4] = {
    {"roll", 0}, {"pitch", 1}, {"yaw", 3}, {"throttle", 2}};

static int json_get_double(const char *json, const char *key, double *out) {
    const char *p = json_value(json, key);
    char *end = NULL;
    double v;
    if (!p || !out)
        return 0;
    if (strncmp(p, "true", 4) == 0 || strncmp(p, "false", 5) == 0)
        return 0;
    v = strtod(p, &end);
    if (end == p)
        return 0;
    if (!(v == v) || v > 1e9 || v < -1e9)
        return 0;
    *out = v;
    return 1;
}

static int json_get_bool(const char *json, const char *key, int *out) {
    const char *p = json_value(json, key);
    char *end = NULL;
    long v;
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
    v = strtol(p, &end, 10);
    if (end == p)
        return 0;
    *out = (v != 0) ? 1 : 0;
    return 1;
}

static int json_get_object(const char *json, const char *key, char *out, size_t cap) {
    char pat[96];
    const char *p;
    const char *start;
    int depth = 0;
    int instr = 0;
    int esc = 0;
    size_t n;
    if (!json || !key || !out || cap < 2u)
        return 0;
    if (snprintf(pat, sizeof(pat), "\"%s\"", key) >= (int)sizeof(pat))
        return 0;
    p = strstr(json, pat);
    if (!p)
        return 0;
    p += strlen(pat);
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')
        p++;
    if (*p != ':')
        return 0;
    p++;
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')
        p++;
    if (*p != '{')
        return 0;
    start = p;
    for (; *p; p++) {
        if (instr) {
            if (esc)
                esc = 0;
            else if (*p == '\\')
                esc = 1;
            else if (*p == '"')
                instr = 0;
            continue;
        }
        if (*p == '"') {
            instr = 1;
        } else if (*p == '{') {
            depth++;
        } else if (*p == '}') {
            depth--;
            if (depth == 0) {
                p++;
                break;
            }
        }
    }
    if (depth != 0)
        return 0;
    n = (size_t)(p - start);
    if (n + 1u > cap)
        return 0;
    memcpy(out, start, n);
    out[n] = '\0';
    return 1;
}

static float clamp_unit_f(float v) {
    if (!(v == v))
        return 0.0f;
    if (v < -1.0f)
        return -1.0f;
    if (v > 1.0f)
        return 1.0f;
    return v;
}

static int calibration_build_json(const hid_profile *p, char *buf, size_t cap, size_t *out_len) {
    size_t pos = 0u;
    int i;
#define CAL_APPEND(...)                                                                            \
    do {                                                                                           \
        int _n = snprintf(buf + pos, cap - pos, __VA_ARGS__);                                      \
        if (_n < 0 || (size_t)_n >= cap - pos)                                                     \
            return -1;                                                                             \
        pos += (size_t)_n;                                                                         \
    } while (0)
    if (!p || !buf || cap == 0u)
        return -1;
    CAL_APPEND("{\n  \"$schema\": \"urn:fuckpv:schema:settings_calibration:v1\",\n");
    CAL_APPEND("  \"format_version\": 1,\n  \"axes\": {\n");
    for (i = 0; i < 4; i++) {
        int ch = g_app_cal_axes[i].ch;
        CAL_APPEND(
            "    \"%s\": {\"src_axis\": %d, \"invert\": %s, \"min\": %.6f, \"center\": %.6f, "
            "\"max\": %.6f, \"deadzone\": %.6f, \"trim\": %.6f}%s\n",
            g_app_cal_axes[i].name, (int)p->src_axis[ch], p->invert[ch] ? "true" : "false",
            (double)clamp_unit_f(p->min[ch]), (double)clamp_unit_f(p->center[ch]),
            (double)clamp_unit_f(p->max[ch]), (double)clampf_local(p->deadband[ch], 0.0f, 0.5f),
            (double)clampf_local(p->trim[ch], -0.5f, 0.5f), (i < 3) ? "," : "");
    }
    CAL_APPEND("  }\n}\n");
#undef CAL_APPEND
    if (out_len)
        *out_len = pos;
    return 0;
}

static int calibration_apply_json(const char *json, hid_profile *p, int *legacy, char *err,
                                  size_t cap) {
    char axes[4096];
    char obj[1024];
    hid_profile tmp;
    uint8_t used_mask = 0u;
    int fv;
    int i;
    if (!json || !p)
        return -1;
    tmp = *p;
    if (json_get_int(json, "format_version", &fv)) {
        if (fv != 1) {
            set_err(err, cap, "calibration: unsupported format_version");
            return -1;
        }
    } else if (legacy) {
        *legacy = 1;
    }
    if (!json_get_object(json, "axes", axes, sizeof(axes))) {
        set_err(err, cap, "calibration: missing axes object");
        return -1;
    }
    for (i = 0; i < 4; i++) {
        int ch = g_app_cal_axes[i].ch;
        int src = -1;
        int inv = 0;
        double dmin = 0.0, dcenter = 0.0, dmax = 0.0, ddz = 0.0, dtr = 0.0;
        if (!json_get_object(axes, g_app_cal_axes[i].name, obj, sizeof(obj))) {
            set_err(err, cap, "calibration: missing axis");
            return -1;
        }
        if (!json_get_int(obj, "src_axis", &src) || src < 0 || src >= (int)HID_MAX_AXES) {
            set_err(err, cap, "calibration: invalid src_axis");
            return -1;
        }
        if (!json_get_bool(obj, "invert", &inv)) {
            set_err(err, cap, "calibration: invalid invert");
            return -1;
        }
        if (!json_get_double(obj, "min", &dmin) || !json_get_double(obj, "center", &dcenter) ||
            !json_get_double(obj, "max", &dmax) || !json_get_double(obj, "deadzone", &ddz) ||
            !json_get_double(obj, "trim", &dtr)) {
            set_err(err, cap, "calibration: invalid numeric field");
            return -1;
        }
        if (ddz < 0.0 || ddz > 0.5 || dtr < -0.5 || dtr > 0.5) {
            set_err(err, cap, "calibration: deadzone/trim out of range");
            return -1;
        }
        if (used_mask & (uint8_t)(1u << src)) {
            set_err(err, cap, "calibration: duplicate src_axis");
            return -1;
        }
        used_mask |= (uint8_t)(1u << src);
        if (dmin < -1.0 || dmax > 1.0 || dcenter < -1.0 || dcenter > 1.0) {
            set_err(err, cap, "calibration: min/max/center out of range");
            return -1;
        }
        if (!(dmin == 0.0 && dmax == 0.0 && dcenter == 0.0)) {
            if (!(dmin < dmax)) {
                set_err(err, cap, "calibration: min >= max");
                return -1;
            }
            if (dcenter < dmin - 1e-6 || dcenter > dmax + 1e-6) {
                set_err(err, cap, "calibration: center outside min/max");
                return -1;
            }
        }
        tmp.src_axis[ch] = (uint8_t)src;
        tmp.invert[ch] = inv ? 1u : 0u;
        if (dmin == 0.0 && dmax == 0.0 && dcenter == 0.0) {
            tmp.min[ch] = 0.0f;
            tmp.max[ch] = 0.0f;
            tmp.center[ch] = 0.0f;
        } else {
            tmp.min[ch] = (float)dmin;
            tmp.max[ch] = (float)dmax;
            tmp.center[ch] = (float)dcenter;
        }
        tmp.deadband[ch] = (float)ddz;
        tmp.trim[ch] = (float)dtr;
    }
    *p = tmp;
    return 0;
}

static int sibling_calibration_path(const char *path, const char *file, char *out, size_t cap) {
    const char *s1 = strrchr(path, '/');
    const char *s2 = strrchr(path, '\\');
    const char *sep = (s1 && (!s2 || s1 > s2)) ? s1 : s2;
    size_t n;
    if (!path || !file || !out || cap == 0u)
        return 0;
    if (!sep) {
        return snprintf(out, cap, "%s", file) < (int)cap;
    }
    n = (size_t)(sep - path) + 1u;
    if (n + strlen(file) + 1u > cap)
        return 0;
    memcpy(out, path, n);
    memcpy(out + n, file, strlen(file) + 1u);
    return 1;
}

int app_settings_load_calibration(app_settings_state *ss, char *err, size_t cap) {
    uint8_t *buf;
    size_t len = 0u;
    const hid_profile *cur;
    hid_profile prof;
    int legacy = 0;
    if (!ss || ss->disabled || !ss->calibration_path[0])
        return 0;
    cur = hid_get_profile();
    if (!cur) {
        set_err(err, cap, "calibration: no active HID profile");
        return -1;
    }
    prof = *cur;
    buf = read_file(ss->calibration_path, &len);
    if (buf) {
        int rc = calibration_apply_json((const char *)buf, &prof, &legacy, err, cap);
        free(buf);
        if (rc != 0)
            return -1;
        if (hid_set_profile(&prof) != 0) {
            set_err(err, cap, "calibration: hid_set_profile failed");
            return -1;
        }
        ss->calibration_loaded = 1;
        ss->calibration_migrated = legacy;
        return 1;
    }
    {
        char legacy_path[1100];
        if (sibling_calibration_path(ss->calibration_path, APP_LEGACY_CALIBRATION_FILE, legacy_path,
                                     sizeof(legacy_path))) {
            buf = read_file(legacy_path, &len);
            if (buf) {
                char json[4096];
                size_t jlen = 0u;
                int rc = calibration_apply_json((const char *)buf, &prof, &legacy, err, cap);
                free(buf);
                if (rc != 0)
                    return -1;
                if (calibration_build_json(&prof, json, sizeof(json), &jlen) != 0 ||
                    write_atomic(ss->calibration_path, json, jlen) != 0) {
                    set_err(err, cap, "calibration: legacy migration write failed");
                    return -1;
                }
                if (hid_set_profile(&prof) != 0) {
                    set_err(err, cap, "calibration: hid_set_profile failed");
                    return -1;
                }
                ss->calibration_loaded = 1;
                ss->calibration_migrated = 1;
                return 1;
            }
        }
    }
    return 0;
}

int app_settings_save_calibration(app_settings_state *ss, char *err, size_t cap) {
    const hid_profile *p;
    char *buf;
    size_t len = 0u;
    if (!ss)
        return -1;
    if (ss->disabled)
        return 0;
    if (!ss->calibration_path[0]) {
        set_err(err, cap, "calibration: empty path");
        return -1;
    }
    p = hid_get_profile();
    if (!p) {
        set_err(err, cap, "calibration: no active HID profile");
        return -1;
    }
    buf = (char *)malloc(8192u);
    if (!buf) {
        set_err(err, cap, "calibration: out of memory");
        return -1;
    }
    if (calibration_build_json(p, buf, 8192u, &len) != 0) {
        free(buf);
        set_err(err, cap, "calibration: JSON too large");
        return -1;
    }
    if (write_atomic(ss->calibration_path, buf, len) != 0) {
        free(buf);
        set_err(err, cap, "calibration: cannot write file");
        return -1;
    }
    free(buf);
    ss->calibration_saves++;
    return 0;
}

void app_settings_init(app_settings_state *ss, const char *path, const char *hid_out,
                       int disabled) {
    if (!ss)
        return;
    memset(ss, 0, sizeof(*ss));
    (void)ui_settings_defaults(&ss->s);
    ui_gfx_defaults(&ss->gfx);
    ui_vtx_defaults(&ss->vtx);
    ss->internal_scale_pct = 0u;
    if (path)
        snprintf(ss->path, sizeof(ss->path), "%s", path);
    if (hid_out)
        snprintf(ss->hid_out, sizeof(ss->hid_out), "%s", hid_out);
    snprintf(ss->calibration_path, sizeof(ss->calibration_path), "%s",
             APP_DEFAULT_CALIBRATION_FILE);
    ss->disabled = disabled ? 1 : 0;
    ss->source = ss->disabled ? 2 : 0;
}

void app_settings_set_calibration_path(app_settings_state *ss, const char *path) {
    if (!ss || !path || !path[0])
        return;
    snprintf(ss->calibration_path, sizeof(ss->calibration_path), "%s", path);
}

int app_settings_load(app_settings_state *ss, ui_ctx *ui, ui_state *st, char *err, size_t cap) {
    uint8_t *buf;
    size_t len = 0u;
    ui_settings s;
    ui_gfx_settings g;
    ui_vtx_settings vx;
    char mode_s[24];
    int v;
    if (!ss || !ui || !st || !ss->path[0])
        return 0;
    if (ss->disabled)
        return 0;
    buf = read_file(ss->path, &len);
    if (!buf)
        return 0;
    (void)ui_settings_defaults(&s);
    ui_gfx_defaults(&g);
    ui_vtx_defaults(&vx);
    if (json_get_int((const char *)buf, "units", &v) && (v == 0 || v == 1))
        s.units = (uint8_t)v;
    if (json_get_int((const char *)buf, "hud_scale_pct", &v))
        s.hud_scale_pct = (uint8_t)v;
    if (json_get_int((const char *)buf, "osd_alpha_pct", &v))
        s.osd_alpha_pct = (uint8_t)v;
    if (json_get_int((const char *)buf, "show_hints", &v))
        s.show_hints = (uint8_t)(v ? 1 : 0);
    if (json_get_int((const char *)buf, "show_fps", &v))
        s.show_fps = (uint8_t)(v ? 1 : 0);
    if (json_get_int((const char *)buf, "invert_stick_y", &v))
        s.invert_stick_y = (uint8_t)(v ? 1 : 0);
    if (json_get_int((const char *)buf, "deadzone_permille", &v) && v >= 0 && v <= 255)
        s.deadzone_permille = (uint8_t)v;
    if (json_get_int((const char *)buf, "repeat_delay_ms", &v))
        s.repeat_delay_ms = (uint16_t)v;
    if (json_get_int((const char *)buf, "repeat_rate_ms", &v))
        s.repeat_rate_ms = (uint16_t)v;
    if (json_get_u32_hex_or_dec((const char *)buf, "flags", &s.flags) == 0)
        s.flags = 0u;
    if (json_get_int((const char *)buf, "stick_mode", &v) && v >= 0 && v <= 3)
        s.stick_mode = (uint8_t)v;
    if (json_get_int((const char *)buf, "show_stick_indicators", &v))
        s.show_stick_indicators = (uint8_t)(v ? 1 : 0);
    (void)json_get_lang((const char *)buf, &s.lang);
    /* T-098: расширенные графические/оконные/OSD/HUD/VTX поля (additive). */
    if (json_get_resolution((const char *)buf, &g.resolution_idx) == 0 &&
        json_get_int((const char *)buf, "resolution_idx", &v) && v >= 0 && v <= 3)
        g.resolution_idx = (uint8_t)v;
    if (json_get_str((const char *)buf, "window_mode", mode_s, sizeof(mode_s))) {
        (void)ui_gfx_window_mode_parse(mode_s, &g.window_mode);
    } else if (json_get_int((const char *)buf, "window_mode", &v) && v >= 0 && v <= 2) {
        g.window_mode = (uint8_t)v;
    }
    if (json_get_str((const char *)buf, "quality", mode_s, sizeof(mode_s))) {
        (void)ui_gfx_quality_parse(mode_s, &g.quality);
    } else if (json_get_int((const char *)buf, "quality", &v) && v >= 0 && v <= 2) {
        g.quality = (uint8_t)v;
    }
    if (json_get_int((const char *)buf, "vsync", &v))
        g.vsync = (uint8_t)(v ? 1 : 0);
    if (json_get_int((const char *)buf, "hud", &v))
        g.hud = (uint8_t)(v ? 1 : 0);
    if (json_get_int((const char *)buf, "osd", &v))
        g.osd = (uint8_t)(v ? 1 : 0);
    if (json_get_str((const char *)buf, "osd_mode", mode_s, sizeof(mode_s)))
        g.osd_readable = (strcmp(mode_s, "realistic") == 0) ? 0u : 1u;
    else if (json_get_int((const char *)buf, "osd_readable", &v))
        g.osd_readable = (uint8_t)(v ? 1 : 0);
    if (json_get_int((const char *)buf, "scanlines", &v))
        g.scanlines = (uint8_t)(v ? 1 : 0);
    if (json_get_int((const char *)buf, "crt", &v) && v >= 0 && v <= 2)
        g.crt = (uint8_t)v;
    if (json_get_int((const char *)buf, "camera_profile", &v) && v >= 0 && v <= 4)
        g.camera_profile = (uint8_t)v;
    if (json_get_int((const char *)buf, "internal_scale_pct", &v) && v >= 25 && v <= 200)
        ss->internal_scale_pct = (uint8_t)v;
    else
        ss->internal_scale_pct = 0u;
    if (json_get_int((const char *)buf, "vtx_power_override", &v))
        vx.vtx_power_override = (uint8_t)(v ? 1 : 0);
    if (json_get_int((const char *)buf, "vtx_power_dbm", &v) && v >= 20 && v <= 40)
        vx.vtx_power_dbm = (uint8_t)v;
    if (vx.vtx_power_override != 1u)
        vx.vtx_power_override = 0u;
    free(buf);
    (void)ui_settings_clamp(&s);
    if (ui_settings_apply(ui, st, &s) != UI_OK) {
        set_err(err, cap, "settings: ui_settings_apply failed");
        return -1;
    }
    ui_gfx_set(ui, &g);
    ui_vtx_set(ui, &vx);
    ss->s = s;
    ss->gfx = g;
    ss->vtx = vx;
    ss->loaded = 1;
    ss->source = 1;
    return 1;
}

int app_settings_save(app_settings_state *ss, ui_state *st, char *err, size_t cap) {
    char core[2048];
    char buf[4096];
    char res[24];
    size_t len = 0u;
    size_t cut;
    int rw = 1280, rh = 720;
    int scale;
    int n;
    ui_result r;
    if (!ss)
        return -1;
    if (ss->disabled)
        return 0;
    if (!ss->path[0]) {
        set_err(err, cap, "settings: empty path");
        return -1;
    }
    r = ui_settings_export(&ss->s, core, sizeof(core), &len);
    if (r != UI_OK) {
        set_err(err, cap, "settings: ui_settings_export failed");
        return -1;
    }
    cut = len;
    while (cut > 0u && (core[cut - 1u] == '\n' || core[cut - 1u] == '\r' || core[cut - 1u] == ' ' ||
                        core[cut - 1u] == '\t'))
        cut--;
    if (cut > 0u && core[cut - 1u] == '}')
        cut--;
    while (cut > 0u && (core[cut - 1u] == '\n' || core[cut - 1u] == '\r' || core[cut - 1u] == ' ' ||
                        core[cut - 1u] == '\t'))
        cut--;
    (void)ui_gfx_resolution_get(ss->gfx.resolution_idx, &rw, &rh);
    snprintf(res, sizeof(res), "%dx%d", rw, rh);
    scale = ss->internal_scale_pct ? (int)ss->internal_scale_pct
                                   : ui_gfx_quality_scale_pct(ss->gfx.quality);
    if (scale < 25 || scale > 200)
        scale = ui_gfx_quality_scale_pct(ss->gfx.quality);
    n = snprintf(buf, sizeof(buf),
                 "%.*s,\n"
                 "  \"graphics\": {\n"
                 "    \"resolution\": \"%s\",\n"
                 "    \"resolution_idx\": %u,\n"
                 "    \"window_mode\": \"%s\",\n"
                 "    \"quality\": \"%s\",\n"
                 "    \"internal_scale_pct\": %d,\n"
                 "    \"vsync\": %u,\n"
                 "    \"hud\": %u,\n"
                 "    \"osd\": %u,\n"
                 "    \"osd_mode\": \"%s\",\n"
                 "    \"scanlines\": %u,\n"
                 "    \"crt\": %u,\n"
                 "    \"camera_profile\": %u\n"
                 "  },\n"
                 "  \"drone\": {\n"
                 "    \"vtx_power_dbm\": %u,\n"
                 "    \"vtx_power_override\": %u\n"
                 "  }\n"
                 "}\n",
                 (int)cut, core, res, (unsigned)(ss->gfx.resolution_idx % UI_GFX_RES_COUNT),
                 ui_gfx_window_mode_name(ss->gfx.window_mode), ui_gfx_quality_name(ss->gfx.quality),
                 scale, (unsigned)(ss->gfx.vsync ? 1u : 0u), (unsigned)(ss->gfx.hud ? 1u : 0u),
                 (unsigned)(ss->gfx.osd ? 1u : 0u), ss->gfx.osd_readable ? "readable" : "realistic",
                 (unsigned)(ss->gfx.scanlines ? 1u : 0u),
                 (unsigned)(ss->gfx.crt > 2u ? 2u : ss->gfx.crt),
                 (unsigned)(ss->gfx.camera_profile % 5u),
                 (unsigned)(ss->vtx.vtx_power_override ? ss->vtx.vtx_power_dbm : 27u),
                 (unsigned)(ss->vtx.vtx_power_override ? 1u : 0u));
    if (n < 0 || (size_t)n >= sizeof(buf)) {
        set_err(err, cap, "settings: JSON too large");
        return -1;
    }
    if (write_atomic(ss->path, buf, (size_t)n) != 0) {
        set_err(err, cap, "settings: cannot write file");
        return -1;
    }
    ss->saves++;
    if (st) {
        st->dirty = 0u;
        st->flags &= ~UI_STATE_FLAG_DIRTY;
    }
    return 0;
}

static uint8_t cycle_scale(uint8_t cur, int dir) {
    static const uint8_t vals[3] = {75u, 100u, 125u};
    int i = 0;
    if (cur >= 113u)
        i = 2;
    else if (cur >= 88u)
        i = 1;
    i += dir;
    if (i < 0)
        i = 2;
    if (i > 2)
        i = 0;
    return vals[i];
}

static int clamp_int(int v, int lo, int hi) {
    if (v < lo)
        return lo;
    if (v > hi)
        return hi;
    return v;
}

int app_settings_on_event(app_settings_state *ss, const ui_event *ev) {
    ui_settings *s;
    if (!ss || !ev)
        return 0;
    s = &ss->s;
    if (ev->type == UI_EVT_LANG_CHANGED) {
        if ((int)ev->a < (int)UI_LANG_COUNT && s->lang != (uint8_t)ev->a) {
            s->lang = (uint8_t)ev->a;
            return 1;
        }
        return 0;
    }
    if (ev->type == UI_EVT_STICK_MODE_CHANGED) {
        if (ev->a <= 3u && s->stick_mode != (uint8_t)ev->a) {
            s->stick_mode = (uint8_t)ev->a;
            return 1;
        }
        return 0;
    }
    if (ev->type == UI_EVT_STICK_INDICATORS_CHANGED) {
        uint8_t v = ev->a ? 1u : 0u;
        if (s->show_stick_indicators != v) {
            s->show_stick_indicators = v;
            return 1;
        }
        return 0;
    }
    if (ev->type != UI_EVT_VALUE_CHANGED)
        return 0;
    if (ev->a == 0x1505u) {
        (void)ui_settings_defaults(s);
        ui_gfx_defaults(&ss->gfx);
        ui_vtx_defaults(&ss->vtx);
        ss->internal_scale_pct = 0u;
        return 1;
    }
    if ((ev->a & 0xF000u) != 0x1000u)
        return 0;
    {
        uint32_t tab = (ev->a >> 8) & 0xFu;
        uint32_t row = ev->a & 0xFFu;
        int dir = (int)(int32_t)ev->b;
        if (tab == 0u) {
            switch (row) {
            case 1u:
                s->units = (uint8_t)(s->units ? 0u : 1u);
                goto changed;
            case 2u:
                s->hud_scale_pct = cycle_scale(s->hud_scale_pct, dir);
                goto changed;
            case 3u:
                s->osd_alpha_pct = (uint8_t)clamp_int((int)s->osd_alpha_pct + dir * 5, 0, 100);
                goto changed;
            case 4u:
                s->show_hints = (uint8_t)(s->show_hints ? 0u : 1u);
                goto changed;
            case 5u:
                s->show_fps = (uint8_t)(s->show_fps ? 0u : 1u);
                goto changed;
            default:
                break;
            }
        } else if (tab == 2u) {
            switch (row) {
            case 17u:
                s->repeat_delay_ms = (uint16_t)((int)s->repeat_delay_ms + dir * 25);
                goto changed;
            case 18u:
                s->repeat_rate_ms = (uint16_t)((int)s->repeat_rate_ms + dir * 10);
                goto changed;
            default:
                break;
            }
        } else if (tab == 4u) {
            switch (row) {
            case 5u:
                s->osd_alpha_pct = (uint8_t)clamp_int((int)s->osd_alpha_pct + dir * 5, 0, 100);
                goto changed;
            default:
                break;
            }
        }
    }
    return 0;
changed:
    (void)ui_settings_clamp(s);
    return 1;
}

/* ---------------------------------------------------------- HID profile JSON */

static float clampf_local(float v, float lo, float hi) {
    if (v < lo)
        return lo;
    if (v > hi)
        return hi;
    return v;
}

static int norm_to_raw(float v, int32_t lmin, int32_t lmax) {
    float t = (clampf_local(v, -1.0f, 1.0f) + 1.0f) * 0.5f;
    double x = (double)lmin + (double)t * (double)(lmax - lmin);
    if (x < (double)lmin)
        x = (double)lmin;
    if (x > (double)lmax)
        x = (double)lmax;
    return (int)(x + (x >= 0.0 ? 0.5 : -0.5));
}

int app_settings_save_hid_profile(app_settings_state *ss, char *err, size_t cap) {
    const hid_profile *p;
    char *buf;
    size_t capn = 16384u;
    size_t pos = 0u;
    int i;
    int written;
    if (!ss)
        return -1;
    if (ss->disabled)
        return 0;
    if (!ss->hid_out[0]) {
        set_err(err, cap, "hid profile: empty path");
        return -1;
    }
    p = hid_get_profile();
    if (!p) {
        set_err(err, cap, "hid profile: no active profile");
        return -1;
    }
    buf = (char *)malloc(capn);
    if (!buf) {
        set_err(err, cap, "hid profile: out of memory");
        return -1;
    }
#define PROF_APPEND(...)                                                                           \
    do {                                                                                           \
        int _n = snprintf(buf + pos, capn - pos, __VA_ARGS__);                                     \
        if (_n < 0 || (size_t)_n >= capn - pos) {                                                  \
            free(buf);                                                                             \
            set_err(err, cap, "hid profile: JSON too large");                                      \
            return -1;                                                                             \
        }                                                                                          \
        pos += (size_t)_n;                                                                         \
    } while (0)
    PROF_APPEND("{\n  \"$schema\": \"urn:fuckpv:schema:input_profile:v1\",\n");
    PROF_APPEND("  \"format_version\": 1,\n  \"profile\": {\n");
    PROF_APPEND("    \"name\": \"%s\",\n", p->name[0] ? p->name : "app-profile");
    PROF_APPEND("    \"backend\": \"auto\",\n");
    PROF_APPEND("    \"match\": {\"vendor_id\": %u, \"product_id\": %u, \"usage_page\": %u, "
                "\"usage\": %u, \"report_id\": %u, \"report_size\": %u},\n",
                (unsigned)p->vendor_id, (unsigned)p->product_id, (unsigned)p->usage_page,
                (unsigned)p->usage, (unsigned)p->report_id, (unsigned)p->report_size);
    PROF_APPEND("    \"report\": {\n      \"report_id\": %u,\n      \"report_size\": %u,\n"
                "      \"prefer_descriptor\": true",
                (unsigned)p->report_id, (unsigned)p->report_size);
    if (p->layout.axis_count > 0u) {
        PROF_APPEND(",\n      \"layout_override\": {\n        \"button_offset\": %u,\n"
                    "        \"button_count\": %u,\n        \"axes\": [\n",
                    (unsigned)p->layout.button_offset, (unsigned)p->layout.button_count);
        for (i = 0; i < (int)p->layout.axis_count; i++) {
            const hid_axis_field *a = &p->layout.axis[i];
            PROF_APPEND("          {\"usage\": %u, \"bit_offset\": %u, \"bit_size\": %u, "
                        "\"logical_min\": %d, \"logical_max\": %d, \"flags\": %u}%s\n",
                        (unsigned)a->usage, (unsigned)a->bit_offset, (unsigned)a->bit_size,
                        (int)a->logical_min, (int)a->logical_max, (unsigned)a->flags,
                        (i + 1 < (int)p->layout.axis_count) ? "," : "");
        }
        PROF_APPEND("        ]\n      }\n");
    } else {
        PROF_APPEND("\n");
    }
    PROF_APPEND("    },\n");
    PROF_APPEND("    \"poll_hz\": %u,\n", (unsigned)(p->poll_hz ? p->poll_hz : 1000u));
    PROF_APPEND("    \"channel_map\": \"AETR\",\n");
    PROF_APPEND("    \"channel_count\": %u,\n",
                (unsigned)(p->channel_count ? p->channel_count : 1u));
    PROF_APPEND("    \"switch_count\": %u,\n", (unsigned)p->switch_count);
    PROF_APPEND("    \"failsafe_timeout_ms\": %u,\n",
                (unsigned)(p->failsafe_timeout_ms ? p->failsafe_timeout_ms : 50u));
    PROF_APPEND("    \"failsafe_hold_aux\": %s,\n", p->failsafe_hold_aux ? "true" : "false");
    PROF_APPEND("    \"failsafe_throttle\": %u,\n", (unsigned)(p->failsafe_throttle ? 1u : 0u));
    PROF_APPEND("    \"channels\": [\n");
    written = 0;
    for (i = 0; i < (int)p->channel_count && i < (int)HID_MAX_CHANNELS; i++) {
        int src = p->src_axis[i];
        int32_t lmin = 0;
        int32_t lmax = 2047;
        int raw_min, raw_center, raw_max;
        const char *role = (i == 0)   ? "roll"
                           : (i == 1) ? "pitch"
                           : (i == 2) ? "throttle"
                           : (i == 3) ? "yaw"
                                      : "aux";
        if (src == 0xFF)
            continue;
        if (src >= 0 && src < (int)p->layout.axis_count) {
            lmin = p->layout.axis[src].logical_min;
            lmax = p->layout.axis[src].logical_max;
        }
        if (lmax <= lmin) {
            lmin = 0;
            lmax = 2047;
        }
        /* T-099: uncalibrated channel (min/max == 0) must export the full logical
         * range so the JSON round-trips through hid__validate_profile. */
        if (p->min[i] == 0.0f && p->max[i] == 0.0f) {
            raw_min = lmin;
            raw_max = lmax;
            raw_center = norm_to_raw(0.0f, lmin, lmax);
        } else {
            raw_min = norm_to_raw(p->min[i], lmin, lmax);
            raw_center = norm_to_raw(p->center[i], lmin, lmax);
            raw_max = norm_to_raw(p->max[i], lmin, lmax);
        }
        PROF_APPEND("%s      {\"channel\": %d, \"role\": \"%s\", \"src_axis\": %d, "
                    "\"min\": %d, \"center\": %d, \"max\": %d, \"invert\": %s, "
                    "\"deadband\": %.4f, \"expo\": %.4f, \"rate\": %.4f, \"trim\": %.4f}",
                    written ? ",\n" : "", i, role, (src == 0xFF) ? -1 : src, raw_min, raw_center,
                    raw_max, p->invert[i] ? "true" : "false",
                    (double)clampf_local(p->deadband[i], 0.0f, 0.5f),
                    (double)clampf_local(p->expo[i], 0.0f, 1.0f),
                    (double)(p->rate[i] > 0.0f ? clampf_local(p->rate[i], 0.1f, 2.0f) : 1.0f),
                    (double)clampf_local(p->trim[i], -0.5f, 0.5f));
        written++;
    }
    PROF_APPEND("\n    ],\n    \"switches\": [\n");
    written = 0;
    for (i = 0; i < (int)p->switch_count && i < (int)HID_MAX_SWITCHES; i++) {
        const hid_switch_cfg *sw = &p->switches[i];
        PROF_APPEND(
            "%s      {\"name\": \"%s\", \"source\": \"%s\", \"index\": %u, "
            "\"positions\": %u, \"threshold_milli\": [%d, %d], \"aux_channel\": %d, "
            "\"flags\": %u}",
            written ? ",\n" : "", sw->name[0] ? sw->name : "sw",
            sw->source == 1u ? "button" : "axis", (unsigned)sw->index, (unsigned)sw->positions,
            (int)sw->threshold_milli[0], (int)sw->threshold_milli[1],
            (int)(sw->aux_channel == 0xFFu ? -1 : (int)sw->aux_channel), (unsigned)sw->flags);
        written++;
    }
    PROF_APPEND("\n    ]\n  }\n}\n");
#undef PROF_APPEND
    if (write_atomic(ss->hid_out, buf, pos) != 0) {
        free(buf);
        set_err(err, cap, "hid profile: cannot write file");
        return -1;
    }
    free(buf);
    ss->hid_saves++;
    return 0;
}
