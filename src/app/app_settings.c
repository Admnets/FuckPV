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

void app_settings_init(app_settings_state *ss, const char *path, const char *hid_out,
                       int disabled) {
    if (!ss)
        return;
    memset(ss, 0, sizeof(*ss));
    (void)ui_settings_defaults(&ss->s);
    if (path)
        snprintf(ss->path, sizeof(ss->path), "%s", path);
    if (hid_out)
        snprintf(ss->hid_out, sizeof(ss->hid_out), "%s", hid_out);
    ss->disabled = disabled ? 1 : 0;
    ss->source = ss->disabled ? 2 : 0;
}

int app_settings_load(app_settings_state *ss, ui_ctx *ui, ui_state *st, char *err, size_t cap) {
    uint8_t *buf;
    size_t len = 0u;
    ui_settings s;
    int v;
    if (!ss || !ui || !st || !ss->path[0])
        return 0;
    if (ss->disabled)
        return 0;
    buf = read_file(ss->path, &len);
    if (!buf)
        return 0;
    (void)ui_settings_defaults(&s);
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
    free(buf);
    (void)ui_settings_clamp(&s);
    if (ui_settings_apply(ui, st, &s) != UI_OK) {
        set_err(err, cap, "settings: ui_settings_apply failed");
        return -1;
    }
    ss->s = s;
    ss->loaded = 1;
    ss->source = 1;
    return 1;
}

int app_settings_save(app_settings_state *ss, ui_state *st, char *err, size_t cap) {
    char buf[2048];
    size_t len = 0u;
    ui_result r;
    if (!ss)
        return -1;
    if (ss->disabled)
        return 0;
    if (!ss->path[0]) {
        set_err(err, cap, "settings: empty path");
        return -1;
    }
    r = ui_settings_export(&ss->s, buf, sizeof(buf), &len);
    if (r != UI_OK) {
        set_err(err, cap, "settings: ui_settings_export failed");
        return -1;
    }
    if (write_atomic(ss->path, buf, len) != 0) {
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
            case 4u:
                s->deadzone_permille = (uint8_t)((int)s->deadzone_permille + dir * 5);
                goto changed;
            case 6u:
                s->repeat_delay_ms = (uint16_t)((int)s->repeat_delay_ms + dir * 25);
                goto changed;
            case 7u:
                s->repeat_rate_ms = (uint16_t)((int)s->repeat_rate_ms + dir * 10);
                goto changed;
            case 8u:
                s->invert_stick_y = (uint8_t)(s->invert_stick_y ? 0u : 1u);
                goto changed;
            default:
                break;
            }
        } else if (tab == 4u) {
            switch (row) {
            case 4u:
                s->hud_scale_pct = cycle_scale(s->hud_scale_pct, dir);
                goto changed;
            case 7u:
                s->show_hints = (uint8_t)(s->show_hints ? 0u : 1u);
                goto changed;
            case 8u:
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
        PROF_APPEND("%s      {\"channel\": %d, \"role\": \"%s\", \"src_axis\": %d, "
                    "\"min\": %d, \"center\": %d, \"max\": %d, \"invert\": %s, "
                    "\"deadband\": %.4f, \"expo\": %.4f, \"rate\": %.4f, \"trim\": %.4f}",
                    written ? ",\n" : "", i, role, (src == 0xFF) ? -1 : src,
                    norm_to_raw(p->min[i], lmin, lmax), norm_to_raw(p->center[i], lmin, lmax),
                    norm_to_raw(p->max[i], lmin, lmax), p->invert[i] ? "true" : "false",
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
