/* app_settings.c — JSON настроек UI, профиля HID и settings_graphics.json (T-114). */
#include "app_settings.h"

#include "app_graphics.h"
#include "fc_rc_parity.h"
#include "mt_api/platform_hid.h"
#include "platform_hid_internal.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void set_err(char *err, size_t cap, const char *msg) {
    if (!err || cap == 0u)
        return;
    snprintf(err, cap, "%s", msg ? msg : "");
}

static void copy_bounded(char *dst, size_t cap, const char *src) {
    size_t n;
    if (!dst || cap == 0u)
        return;
    if (!src) {
        dst[0] = '\0';
        return;
    }
    n = strlen(src);
    if (n >= cap)
        n = cap - 1u;
    memcpy(dst, src, n);
    dst[n] = '\0';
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

/* ---------------------------------------------------- JSON scanning/escape */

static const char *js_skip_ws(const char *p) {
    while (p && *p && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n'))
        p++;
    return p;
}

static const char *js_skip_string(const char *p) {
    if (!p || *p != '"')
        return NULL;
    p++;
    while (*p) {
        if (*p == '\\') {
            p++;
            if (*p)
                p++;
        } else if (*p == '"') {
            return p + 1;
        } else {
            p++;
        }
    }
    return NULL;
}

static const char *js_skip_value(const char *p) {
    p = js_skip_ws(p);
    if (!p || !*p)
        return NULL;
    if (*p == '"')
        return js_skip_string(p);
    if (*p == '{' || *p == '[') {
        int depth = 0;
        while (*p) {
            if (*p == '"') {
                p = js_skip_string(p);
                if (!p)
                    return NULL;
                continue;
            }
            if (*p == '{' || *p == '[')
                depth++;
            else if (*p == '}' || *p == ']') {
                depth--;
                if (depth == 0)
                    return p + 1;
            }
            p++;
        }
        return NULL;
    }
    while (*p && *p != ',' && *p != '}' && *p != ']' && *p != ' ' && *p != '\t' && *p != '\r' &&
           *p != '\n')
        p++;
    return p;
}

static int js_parse_string(const char **pp, char *out, size_t cap) {
    const char *p;
    size_t n = 0u;
    if (!pp || !(p = *pp) || *p != '"')
        return 0;
    p++;
    while (*p && *p != '"') {
        char c = *p++;
        if (c == '\\' && *p) {
            char e = *p++;
            switch (e) {
            case '\\':
                c = '\\';
                break;
            case '"':
                c = '"';
                break;
            case '/':
                c = '/';
                break;
            case 'n':
                c = '\n';
                break;
            case 'r':
                c = '\r';
                break;
            case 't':
                c = '\t';
                break;
            case 'b':
                c = '\b';
                break;
            case 'f':
                c = '\f';
                break;
            default:
                c = e;
                break;
            }
        }
        if (out && cap > 0u && n + 1u < cap)
            out[n++] = c;
    }
    if (*p != '"')
        return 0;
    if (out && cap > 0u)
        out[n] = '\0';
    *pp = p + 1;
    return 1;
}

static int js_find_member(const char *obj, const char *key, const char **val_start,
                          const char **val_end) {
    const char *p = js_skip_ws(obj);
    char kbuf[APP_CAL_KEY_MAX];
    if (!p || *p != '{' || !key)
        return 0;
    p++;
    for (;;) {
        p = js_skip_ws(p);
        if (!p || *p == '\0' || *p == '}')
            return 0;
        if (*p != '"')
            return 0;
        if (!js_parse_string(&p, kbuf, sizeof(kbuf)))
            return 0;
        p = js_skip_ws(p);
        if (!p || *p != ':')
            return 0;
        p++;
        p = js_skip_ws(p);
        {
            const char *end = js_skip_value(p);
            if (!end)
                return 0;
            if (strcmp(kbuf, key) == 0) {
                if (val_start)
                    *val_start = p;
                if (val_end)
                    *val_end = end;
                return 1;
            }
            p = js_skip_ws(end);
        }
        if (!p)
            return 0;
        if (*p == ',') {
            p++;
            continue;
        }
        return 0;
    }
}

static int js_append_escaped(char *buf, size_t cap, size_t *pos, const char *src) {
    const unsigned char *p = (const unsigned char *)(src ? src : "");
    static const char hex[] = "0123456789abcdef";
    while (*p) {
        unsigned char c = *p++;
        char tmp[8];
        const char *add = NULL;
        size_t add_len = 0u;
        if (c == '\\') {
            add = "\\\\";
            add_len = 2u;
        } else if (c == '"') {
            add = "\\\"";
            add_len = 2u;
        } else if (c == '\n') {
            add = "\\n";
            add_len = 2u;
        } else if (c == '\r') {
            add = "\\r";
            add_len = 2u;
        } else if (c == '\t') {
            add = "\\t";
            add_len = 2u;
        } else if (c < 0x20u) {
            tmp[0] = '\\';
            tmp[1] = 'u';
            tmp[2] = '0';
            tmp[3] = '0';
            tmp[4] = hex[(c >> 4) & 0xFu];
            tmp[5] = hex[c & 0xFu];
            tmp[6] = '\0';
            add = tmp;
            add_len = 6u;
        } else {
            tmp[0] = (char)c;
            tmp[1] = '\0';
            add = tmp;
            add_len = 1u;
        }
        if (*pos + add_len >= cap)
            return -1;
        memcpy(buf + *pos, add, add_len);
        *pos += add_len;
    }
    buf[*pos] = '\0';
    return 0;
}

static int cal_appendf(char *buf, size_t cap, size_t *pos, const char *fmt, ...) {
    va_list ap;
    int n;
    if (!buf || *pos >= cap)
        return -1;
    va_start(ap, fmt);
    n = vsnprintf(buf + *pos, cap - *pos, fmt, ap);
    va_end(ap);
    if (n < 0 || (size_t)n >= cap - *pos)
        return -1;
    *pos += (size_t)n;
    return 0;
}

static int cal_append_str(char *buf, size_t cap, size_t *pos, const char *s) {
    return js_append_escaped(buf, cap, pos, s);
}

/* ---------------------------------------------------------- v2 JSON build */

#define APP_CAL_MAX_DEVICES 32
#define APP_CAL_ENTRY_CAP 2048

typedef struct {
    char key[APP_CAL_KEY_MAX];
    char entry[APP_CAL_ENTRY_CAP];
} cal_entry_raw;

static int cal_axes_to_json(const hid_profile *p, char *buf, size_t cap, size_t *pos,
                            const char *indent) {
    int i;
    if (cal_appendf(buf, cap, pos, "%s\"axes\": {\n", indent) != 0)
        return -1;
    for (i = 0; i < 4; i++) {
        int ch = g_app_cal_axes[i].ch;
        if (cal_appendf(buf, cap, pos,
                        "%s  \"%s\": {\"src_axis\": %d, \"invert\": %s, \"min\": %.6f, "
                        "\"center\": %.6f, \"max\": %.6f, \"deadzone\": %.6f, \"trim\": %.6f}%s\n",
                        indent, g_app_cal_axes[i].name, (int)p->src_axis[ch],
                        p->invert[ch] ? "true" : "false", (double)clamp_unit_f(p->min[ch]),
                        (double)clamp_unit_f(p->center[ch]), (double)clamp_unit_f(p->max[ch]),
                        (double)clampf_local(p->deadband[ch], 0.0f, 0.5f),
                        (double)clampf_local(p->trim[ch], -0.5f, 0.5f), (i < 3) ? "," : "") != 0)
            return -1;
    }
    if (cal_appendf(buf, cap, pos, "%s}\n", indent) != 0)
        return -1;
    return 0;
}

static int cal_entry_build(const hid_profile *p, const hid_device_key_info *ki, const char *label,
                           char *buf, size_t cap, size_t *out_len) {
    size_t pos = 0u;
    if (!p || !ki || !buf || cap == 0u)
        return -1;
    if (cal_appendf(buf, cap, &pos, "    {\n      \"kind\": \"%s\",\n      \"shared\": %s,\n",
                    hid__device_key_kind_name(ki->kind), ki->shared ? "true" : "false") != 0)
        return -1;
    if (cal_appendf(buf, cap, &pos, "      \"label\": \"") != 0 ||
        cal_append_str(buf, cap, &pos, label ? label : "") != 0 ||
        cal_appendf(buf, cap, &pos, "\",\n      \"serial\": \"") != 0 ||
        cal_append_str(buf, cap, &pos, ki->serial) != 0 ||
        cal_appendf(buf, cap, &pos, "\",\n") != 0)
        return -1;
    if (cal_appendf(buf, cap, &pos,
                    "      \"vendor_id\": %u,\n      \"product_id\": %u,\n"
                    "      \"usage_page\": %u,\n      \"usage\": %u,\n"
                    "      \"descriptor_hash\": \"0x%016llx\",\n      \"path\": \"",
                    (unsigned)ki->vendor_id, (unsigned)ki->product_id, (unsigned)ki->usage_page,
                    (unsigned)ki->usage, (unsigned long long)ki->descriptor_hash) != 0)
        return -1;
    if (cal_append_str(buf, cap, &pos, ki->path) != 0 || cal_appendf(buf, cap, &pos, "\",\n") != 0)
        return -1;
    if (cal_axes_to_json(p, buf, cap, &pos, "      ") != 0)
        return -1;
    if (cal_appendf(buf, cap, &pos, "    }") != 0)
        return -1;
    if (out_len)
        *out_len = pos;
    return 0;
}

static int cal_build_file_v2(const hid_profile *p, const hid_device_key_info *ki, const char *label,
                             const cal_entry_raw *others, int other_count, char *buf, size_t cap,
                             size_t *out_len) {
    size_t pos = 0u;
    int i;
    if (cal_appendf(buf, cap, &pos,
                    "{\n  \"$schema\": \"urn:fuckpv:schema:settings_calibration:v2\",\n"
                    "  \"format_version\": 2,\n  \"devices\": {\n") != 0)
        return -1;
    for (i = 0; i < other_count; i++) {
        if (cal_appendf(buf, cap, &pos, "    \"") != 0 ||
            cal_append_str(buf, cap, &pos, others[i].key) != 0 ||
            cal_appendf(buf, cap, &pos, "\": %s,\n", others[i].entry) != 0)
            return -1;
    }
    if (cal_appendf(buf, cap, &pos, "    \"") != 0 ||
        cal_append_str(buf, cap, &pos, ki->key) != 0 || cal_appendf(buf, cap, &pos, "\": ") != 0)
        return -1;
    {
        size_t elen = 0u;
        if (cal_entry_build(p, ki, label, buf + pos, cap - pos, &elen) != 0)
            return -1;
        pos += elen;
    }
    if (cal_appendf(buf, cap, &pos, "\n  }\n}\n") != 0)
        return -1;
    if (out_len)
        *out_len = pos;
    return 0;
}

static int cal_find_device_entry(const char *json, const char *key, char *out, size_t cap) {
    const char *ds = NULL;
    const char *de = NULL;
    const char *p;
    if (!js_find_member(json, "devices", &ds, &de)) {
        return -1;
    }
    p = js_skip_ws(ds);
    if (!p || *p != '{')
        return -1;
    p++;
    for (;;) {
        char kbuf[APP_CAL_KEY_MAX];
        const char *vs;
        const char *ve;
        size_t n;
        p = js_skip_ws(p);
        if (!p || *p == '\0')
            return -1;
        if (*p == '}')
            return 0;
        if (*p != '"')
            return -1;
        if (!js_parse_string(&p, kbuf, sizeof(kbuf)))
            return -1;
        p = js_skip_ws(p);
        if (!p || *p != ':')
            return -1;
        p++;
        vs = js_skip_ws(p);
        ve = js_skip_value(vs);
        if (!ve)
            return -1;
        if (strcmp(kbuf, key) == 0) {
            p = js_skip_ws(vs);
            if (!p || *p != '{')
                return -1;
            n = (size_t)(ve - vs);
            if (n + 1u > cap)
                return -1;
            memcpy(out, vs, n);
            out[n] = '\0';
            return 1;
        }
        p = js_skip_ws(ve);
        if (!p)
            return -1;
        if (*p == ',') {
            p++;
            continue;
        }
        if (*p == '}')
            return 0;
        return -1;
    }
}

static int cal_collect_other_entries(const char *json, const char *skip_key, cal_entry_raw *others,
                                     int max, int *count) {
    const char *ds = NULL;
    const char *de = NULL;
    const char *p;
    int fv = 0;
    *count = 0;
    if (!json || !json_get_int(json, "format_version", &fv) || fv != 2)
        return 0; /* v1/legacy: других устройств нет */
    if (!js_find_member(json, "devices", &ds, &de))
        return 0;
    p = js_skip_ws(ds);
    if (!p || *p != '{')
        return -1;
    p++;
    for (;;) {
        char kbuf[APP_CAL_KEY_MAX];
        const char *vs;
        const char *ve;
        size_t n;
        p = js_skip_ws(p);
        if (!p || *p == '\0')
            return -1;
        if (*p == '}')
            return 0;
        if (*p != '"')
            return -1;
        if (!js_parse_string(&p, kbuf, sizeof(kbuf)))
            return -1;
        p = js_skip_ws(p);
        if (!p || *p != ':')
            return -1;
        p++;
        vs = js_skip_ws(p);
        ve = js_skip_value(vs);
        if (!ve)
            return -1;
        if (strcmp(kbuf, skip_key) != 0) {
            if (*count >= max)
                return -1;
            p = js_skip_ws(vs);
            if (!p || *p != '{')
                return -1;
            n = (size_t)(ve - vs);
            if (n + 1u > sizeof(others[*count].entry))
                return -1;
            snprintf(others[*count].key, sizeof(others[*count].key), "%s", kbuf);
            memcpy(others[*count].entry, vs, n);
            others[*count].entry[n] = '\0';
            (*count)++;
        }
        p = js_skip_ws(ve);
        if (!p)
            return -1;
        if (*p == ',') {
            p++;
            continue;
        }
        if (*p == '}')
            return 0;
        return -1;
    }
}

/* ---------------------------------------------------------- v2 JSON parse */

static int cal_apply_axes(const char *json, hid_profile *p, char *err, size_t cap) {
    char axes[4096];
    char obj[1024];
    hid_profile tmp;
    uint8_t used_mask = 0u;
    int i;
    if (!json || !p)
        return -1;
    tmp = *p;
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

static int cal_finite_f(float v) {
    return (v == v) && v > -1e6f && v < 1e6f;
}

int app_settings_calibration_profile_complete(const hid_profile *p) {
    int i;
    static const int chs[4] = {0, 1, 3, 2};
    if (!p)
        return 0;
    for (i = 0; i < 4; i++) {
        int ch = chs[i];
        float mn = p->min[ch];
        float mx = p->max[ch];
        float ce = p->center[ch];
        if (p->src_axis[ch] == 0xFFu || p->src_axis[ch] >= HID_MAX_AXES)
            return 0;
        if (!cal_finite_f(mn) || !cal_finite_f(mx) || !cal_finite_f(ce))
            return 0;
        if (!(mn < mx))
            return 0;
        if ((mx - mn) < 0.05f)
            return 0;
        if (ce < mn - 1e-4f || ce > mx + 1e-4f)
            return 0;
        if (!cal_finite_f(p->deadband[ch]) || !cal_finite_f(p->trim[ch]))
            return 0;
        if (p->deadband[ch] < 0.0f || p->deadband[ch] > 0.5f)
            return 0;
        if (p->trim[ch] < -0.5f || p->trim[ch] > 0.5f)
            return 0;
    }
    return 1;
}

int app_settings_calibration_center_nonzero(const hid_profile *p) {
    static const int chs[3] = {0, 1, 3}; /* roll, pitch, yaw */
    int i;
    if (!p)
        return 0;
    for (i = 0; i < 3; i++) {
        int ch = chs[i];
        float tr = clampf_local(p->trim[ch], -0.5f, 0.5f);
        int dev = (int)(tr * 500.0f + (tr >= 0.0f ? 0.5f : -0.5f));
        int us = 1500 + dev;
        if (us < 1000)
            us = 1000;
        if (us > 2000)
            us = 2000;
        if (fc_parity_center_nonzero((uint16_t)us))
            return 1;
        if (p->min[ch] < p->max[ch]) {
            float mid = (p->min[ch] + p->max[ch]) * 0.5f;
            float d = (p->center[ch] - mid) * 500.0f;
            int ddev = (int)(d + (d >= 0.0f ? 0.5f : -0.5f));
            int cus = 1500 + ddev;
            if (cus < 1000)
                cus = 1000;
            if (cus > 2000)
                cus = 2000;
            if (fc_parity_center_nonzero((uint16_t)cus))
                return 1;
        }
    }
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

static void cal_resolve_key(hid_device_key_info *ki) {
    if (hid__device_key_active(ki) != 0) {
        (void)hid__device_test_key(ki);
    }
}

static void cal_store_key(app_settings_state *ss, const hid_device_key_info *ki);

void app_settings_calibration_update_key(app_settings_state *ss) {
    hid_device_key_info ki;
    if (!ss)
        return;
    cal_resolve_key(&ki);
    cal_store_key(ss, &ki);
}

static void cal_store_key(app_settings_state *ss, const hid_device_key_info *ki) {
    copy_bounded(ss->calibration_key, sizeof(ss->calibration_key), ki->key);
    copy_bounded(ss->calibration_kind, sizeof(ss->calibration_kind),
                 hid__device_key_kind_name(ki->kind));
    ss->calibration_shared = ki->shared ? 1 : 0;
    ss->calibration_key_valid = 1;
    if (ki->kind == (uint8_t)HID_DEVICE_KEY_TEST) {
        copy_bounded(ss->calibration_device, sizeof(ss->calibration_device), "Test/synthetic");
    } else if (ki->serial[0] != '\0') {
        copy_bounded(ss->calibration_device, sizeof(ss->calibration_device), ki->serial);
    } else if (ki->path[0] != '\0') {
        copy_bounded(ss->calibration_device, sizeof(ss->calibration_device), ki->path);
    } else {
        copy_bounded(ss->calibration_device, sizeof(ss->calibration_device), ki->key);
    }
}

static int cal_write_v2_single(app_settings_state *ss, const hid_profile *prof,
                               const hid_device_key_info *ki, const char *label, char *err,
                               size_t cap) {
    char *out = (char *)malloc(65536u);
    size_t olen = 0u;
    if (!out) {
        set_err(err, cap, "calibration: out of memory");
        return -1;
    }
    if (cal_build_file_v2(prof, ki, label, NULL, 0, out, 65536u, &olen) != 0 ||
        write_atomic(ss->calibration_path, out, olen) != 0) {
        free(out);
        set_err(err, cap, "calibration: legacy migration write failed");
        return -1;
    }
    free(out);
    return 0;
}

int app_settings_load_calibration(app_settings_state *ss, char *err, size_t cap) {
    uint8_t *buf = NULL;
    size_t len = 0u;
    const hid_profile *cur;
    hid_profile prof;
    hid_device_key_info ki;
    int migrated = 0;
    int found = 0;
    char entry[APP_CAL_ENTRY_CAP];
    if (!ss || ss->disabled || !ss->calibration_path[0])
        return 0;
    cur = hid_get_profile();
    if (!cur) {
        set_err(err, cap, "calibration: no active HID profile");
        return -1;
    }
    if (!ss->cal_base_valid) {
        ss->cal_base_profile = *cur;
        ss->cal_base_valid = 1;
    }
    cal_resolve_key(&ki);
    cal_store_key(ss, &ki);
    ss->calibration_loaded = 0;
    ss->calibration_migrated = 0;
    ss->calibration_found = 0;
    ss->calibration_complete = 0;
    prof = ss->cal_base_profile;
    buf = read_file(ss->calibration_path, &len);
    if (!buf) {
        char legacy_path[1100];
        if (sibling_calibration_path(ss->calibration_path, APP_LEGACY_CALIBRATION_FILE, legacy_path,
                                     sizeof(legacy_path))) {
            buf = read_file(legacy_path, &len);
            if (buf)
                migrated = 2; /* старое имя файла */
        }
    }
    if (!buf) {
        ss->calibration_loaded = 0;
        ss->calibration_migrated = 0;
        ss->calibration_found = 0;
        ss->calibration_complete = app_settings_calibration_profile_complete(&prof);
        if (memcmp(cur, &prof, sizeof(prof)) != 0)
            (void)hid_set_profile(&prof);
        return 0;
    }
    {
        int fv = 0;
        int have_fv = json_get_int((const char *)buf, "format_version", &fv);
        int rc;
        if (!have_fv || fv == 1) {
            rc = cal_apply_axes((const char *)buf, &prof, err, cap);
            if (rc != 0) {
                free(buf);
                return -1;
            }
            found = 1;
            migrated = 1; /* v1 одиночная калибровка -> v2 по ключу устройства */
        } else if (fv == 2) {
            int fr = cal_find_device_entry((const char *)buf, ki.key, entry, sizeof(entry));
            if (fr < 0) {
                free(buf);
                set_err(err, cap, "calibration: invalid devices object");
                return -1;
            }
            if (fr == 1) {
                rc = cal_apply_axes(entry, &prof, err, cap);
                if (rc != 0) {
                    free(buf);
                    return -1;
                }
                found = 1;
            }
        } else {
            free(buf);
            set_err(err, cap, "calibration: unsupported format_version");
            return -1;
        }
    }
    free(buf);
    if (found && migrated != 0) {
        if (cal_write_v2_single(ss, &prof, &ki, ss->calibration_device, err, cap) != 0)
            return -1;
    }
    if (hid_set_profile(&prof) != 0) {
        set_err(err, cap, "calibration: hid_set_profile failed");
        return -1;
    }
    ss->calibration_loaded = found ? 1 : 0;
    ss->calibration_migrated = migrated != 0 ? 1 : 0;
    ss->calibration_found = found;
    ss->calibration_complete = app_settings_calibration_profile_complete(&prof);
    return found ? 1 : 0;
}

int app_settings_save_calibration(app_settings_state *ss, char *err, size_t cap) {
    const hid_profile *p;
    hid_device_key_info ki;
    hid_device_info di;
    cal_entry_raw *others;
    int other_count = 0;
    char *buf;
    size_t len = 0u;
    const char *label = "";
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
    cal_resolve_key(&ki);
    cal_store_key(ss, &ki);
    if (hid__device_active_info(&di) && di.product[0] != '\0')
        label = di.product;
    else
        label = ss->calibration_device;
    others = (cal_entry_raw *)malloc((size_t)APP_CAL_MAX_DEVICES * sizeof(cal_entry_raw));
    if (!others) {
        set_err(err, cap, "calibration: out of memory");
        return -1;
    }
    {
        uint8_t *old = read_file(ss->calibration_path, &len);
        if (old) {
            int rc = cal_collect_other_entries((const char *)old, ki.key, others,
                                               APP_CAL_MAX_DEVICES, &other_count);
            free(old);
            if (rc < 0) {
                free(others);
                set_err(err, cap, "calibration: cannot parse existing devices");
                return -1;
            }
        }
    }
    buf = (char *)malloc(65536u);
    if (!buf) {
        free(others);
        set_err(err, cap, "calibration: out of memory");
        return -1;
    }
    if (cal_build_file_v2(p, &ki, label, others, other_count, buf, 65536u, &len) != 0) {
        free(others);
        free(buf);
        set_err(err, cap, "calibration: JSON too large");
        return -1;
    }
    free(others);
    if (write_atomic(ss->calibration_path, buf, len) != 0) {
        free(buf);
        set_err(err, cap, "calibration: cannot write file");
        return -1;
    }
    free(buf);
    ss->calibration_loaded = 1;
    ss->calibration_migrated = 0;
    ss->calibration_found = 1;
    ss->calibration_complete = app_settings_calibration_profile_complete(p);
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
    ss->a11y_flicker_reduce = 1u;
    ss->a11y_flashes = 1u;
    if (path)
        snprintf(ss->path, sizeof(ss->path), "%s", path);
    if (hid_out)
        snprintf(ss->hid_out, sizeof(ss->hid_out), "%s", hid_out);
    snprintf(ss->calibration_path, sizeof(ss->calibration_path), "%s",
             APP_DEFAULT_CALIBRATION_FILE);
    if (!sibling_calibration_path(ss->path, APP_GRAPHICS_FILE, ss->graphics_path,
                                  sizeof(ss->graphics_path)))
        snprintf(ss->graphics_path, sizeof(ss->graphics_path), "%s", APP_GRAPHICS_FILE);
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
    int v;
    int any = 0;
    int migrated = 0;
    int first_run = 0;
    char gwarn[256];
    if (!ss || !ui || !st)
        return 0;
    if (ss->disabled) {
        ui_gfx_defaults(&ss->gfx);
        ui_gfx_set(ui, &ss->gfx);
        ui_a11y_set(ui, 1u, 1u);
        ss->graphics_loaded = 0;
        ss->graphics_migrated = 0;
        ss->graphics_corrupt = 0;
        ss->graphics_first_run = 1;
        ss->graphics_warn[0] = '\0';
        return 0;
    }
    (void)ui_settings_defaults(&s);
    ui_vtx_defaults(&vx);
    ss->a11y_flicker_reduce = 1u;
    ss->a11y_flashes = 1u;
    buf = ss->path[0] ? read_file(ss->path, &len) : NULL;
    if (buf) {
        if (json_get_int((const char *)buf, "units", &v) && (v == 0 || v == 1))
            s.units = (uint8_t)v;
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
        if (json_get_int((const char *)buf, "a11y_flicker_reduce", &v))
            ss->a11y_flicker_reduce = (uint8_t)(v ? 1 : 0);
        if (json_get_int((const char *)buf, "a11y_flashes", &v))
            ss->a11y_flashes = (uint8_t)(v ? 1 : 0);
        (void)json_get_lang((const char *)buf, &s.lang);
        /* T-098: мощность VTX остаётся в settings_ui.json (объект "drone"). */
        if (json_get_int((const char *)buf, "vtx_power_override", &v))
            vx.vtx_power_override = (uint8_t)(v ? 1 : 0);
        if (json_get_int((const char *)buf, "vtx_power_dbm", &v) && v >= 20 && v <= 40)
            vx.vtx_power_dbm = (uint8_t)v;
        if (vx.vtx_power_override != 1u)
            vx.vtx_power_override = 0u;
        free(buf);
        any = 1;
    }
    /* T-114: graphics live in the separate versioned settings_graphics.json
     * (sibling of settings_ui.json); legacy fields migrate once. */
    {
        int rc = app_graphics_load_file(&g, ss->graphics_path, ss->path, &migrated, &first_run,
                                        gwarn, sizeof(gwarn));
        ss->graphics_migrated = migrated;
        ss->graphics_first_run = first_run;
        snprintf(ss->graphics_warn, sizeof(ss->graphics_warn), "%s", gwarn);
        if (rc == 1) {
            ss->graphics_loaded = 1;
            ss->graphics_corrupt = 0;
            any = 1;
        } else if (rc < 0) {
            ss->graphics_loaded = 0;
            ss->graphics_corrupt = 1;
        } else {
            ss->graphics_loaded = 0;
            ss->graphics_corrupt = 0;
        }
    }
    /* Публичные ui_settings.hud_scale_pct/osd_alpha_pct остаются зеркалом
     * графических настроек для ui_state.osd_alpha, но в settings_ui.json не
     * пишутся (T-114). */
    s.hud_scale_pct = g.hud_scale_pct;
    s.osd_alpha_pct = g.osd_alpha_pct;
    (void)ui_settings_clamp(&s);
    if (ui_settings_apply(ui, st, &s) != UI_OK) {
        set_err(err, cap, "settings: ui_settings_apply failed");
        return -1;
    }
    ui_gfx_set(ui, &g);
    ui_a11y_set(ui, ss->a11y_flicker_reduce, ss->a11y_flashes);
    ui_vtx_set(ui, &vx);
    ss->s = s;
    ss->gfx = g;
    ss->vtx = vx;
    if (any) {
        ss->loaded = 1;
        ss->source = 1;
        return 1;
    }
    ss->loaded = 0;
    ss->source = 0;
    return 0;
}

static int line_has_key(const char *line, size_t len, const char *key) {
    char pat[64];
    size_t klen;
    if (!line || !key)
        return 0;
    klen = strlen(key);
    if (klen + 3u > sizeof(pat))
        return 0;
    snprintf(pat, sizeof(pat), "\"%s\"", key);
    klen += 2u;
    if (len < klen)
        return 0;
    {
        size_t i;
        for (i = 0u; i + klen <= len; i++) {
            if (memcmp(line + i, pat, klen) == 0)
                return 1;
        }
    }
    return 0;
}

int app_settings_save(app_settings_state *ss, ui_state *st, char *err, size_t cap) {
    char core[2048];
    char filtered[2048];
    char buf[4096];
    size_t len = 0u;
    size_t cut;
    size_t fpos = 0u;
    size_t i;
    size_t line_start = 0u;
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
    /* T-114: графические/OSD/HUD-поля (hud_scale_pct, osd_alpha_pct) в
     * settings_ui.json больше не пишутся — единственный источник
     * settings_graphics.json. Удаляем эти строки из экспорта ui_settings. */
    filtered[0] = '\0';
    for (i = 0u; i <= len; i++) {
        if (i == len || core[i] == '\n') {
            size_t ll = i - line_start;
            if (ll > 0u && !line_has_key(core + line_start, ll, "hud_scale_pct") &&
                !line_has_key(core + line_start, ll, "osd_alpha_pct")) {
                memcpy(filtered + fpos, core + line_start, ll);
                fpos += ll;
                if (i < len)
                    filtered[fpos++] = '\n';
            }
            line_start = i + 1u;
        }
    }
    filtered[fpos] = '\0';
    len = fpos;
    cut = len;
    while (cut > 0u && (filtered[cut - 1u] == '\n' || filtered[cut - 1u] == '\r' ||
                        filtered[cut - 1u] == ' ' || filtered[cut - 1u] == '\t'))
        cut--;
    if (cut > 0u && filtered[cut - 1u] == '}')
        cut--;
    while (cut > 0u && (filtered[cut - 1u] == '\n' || filtered[cut - 1u] == '\r' ||
                        filtered[cut - 1u] == ' ' || filtered[cut - 1u] == '\t'))
        cut--;
    n = snprintf(buf, sizeof(buf),
                 "%.*s,\n"
                 "  \"a11y_flicker_reduce\": %u,\n"
                 "  \"a11y_flashes\": %u,\n"
                 "  \"drone\": {\n"
                 "    \"vtx_power_dbm\": %u,\n"
                 "    \"vtx_power_override\": %u\n"
                 "  }\n"
                 "}\n",
                 (int)cut, filtered, (unsigned)(ss->a11y_flicker_reduce ? 1u : 0u),
                 (unsigned)(ss->a11y_flashes ? 1u : 0u),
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
    if (ss->graphics_path[0]) {
        char gerr[160];
        if (app_graphics_save_file(&ss->gfx, ss->graphics_path, gerr, sizeof(gerr)) != 0) {
            set_err(err, cap, gerr);
            return -1;
        }
        ss->graphics_saves++;
    }
    if (st) {
        st->dirty = 0u;
        st->flags &= ~UI_STATE_FLAG_DIRTY;
    }
    return 0;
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
        ss->a11y_flicker_reduce = 1u;
        ss->a11y_flashes = 1u;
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
                s->show_hints = (uint8_t)(s->show_hints ? 0u : 1u);
                goto changed;
            case 3u:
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
            case 0u:
                ss->a11y_flicker_reduce = (uint8_t)(ss->a11y_flicker_reduce ? 0u : 1u);
                goto changed;
            case 1u:
                ss->a11y_flashes = (uint8_t)(ss->a11y_flashes ? 0u : 1u);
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
