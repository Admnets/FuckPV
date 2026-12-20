/* app_hid_device.c — settings_hid.json: выбор HID-устройства / клавиатуры (T-101). */
#include "app_hid_device.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void copy_str(char *dst, size_t cap, const char *src) {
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

void app_hid_device_init(app_hid_device_state *st, const char *settings_ui_path, int disabled) {
    const char *sep = NULL;
    const char *p;
    size_t dir_len = 0u;
    if (!st)
        return;
    memset(st, 0, sizeof(*st));
    st->disabled = disabled ? 1 : 0;
    if (settings_ui_path) {
        for (p = settings_ui_path; *p; p++) {
            if (*p == '/' || *p == '\\')
                sep = p;
        }
        if (sep) {
            dir_len = (size_t)(sep - settings_ui_path) + 1u;
            if (dir_len >= sizeof(st->path))
                dir_len = sizeof(st->path) - 1u;
            memcpy(st->path, settings_ui_path, dir_len);
            st->path[dir_len] = '\0';
            copy_str(st->path + dir_len, sizeof(st->path) - dir_len, "settings_hid.json");
        }
    }
    if (st->path[0] == '\0')
        copy_str(st->path, sizeof(st->path), "settings_hid.json");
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
    if (sz < 0 || sz > 64 * 1024 || fseek(f, 0, SEEK_SET) != 0) {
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

static int json_get_string(const char *json, const char *key, char *out, size_t cap) {
    const char *p = json_value(json, key);
    size_t n = 0u;
    if (!p || !out || cap == 0u || *p != '"')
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
        if (n + 1u < cap)
            out[n++] = c;
    }
    out[n] = '\0';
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

int app_hid_device_load(app_hid_device_state *st) {
    uint8_t *buf;
    size_t len = 0u;
    char path[256];
    int v;
    if (!st || st->disabled || st->path[0] == '\0')
        return 0;
    buf = read_file(st->path, &len);
    if (!buf)
        return 0;
    path[0] = '\0';
    if (!json_get_string((const char *)buf, "device_path", path, sizeof(path))) {
        free(buf);
        return 0;
    }
    {
        int kb = 0;
        (void)json_get_bool((const char *)buf, "prefer_keyboard", &kb);
        if (kb) {
            st->prefer_keyboard = 1;
            st->selected_path[0] = '\0';
        } else {
            st->prefer_keyboard = 0;
            copy_str(st->selected_path, sizeof(st->selected_path), path);
        }
    }
    (void)v;
    free(buf);
    st->loaded = 1;
    return 1;
}

static int append_escaped(char *dst, size_t cap, size_t *pos, const char *src) {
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
        memcpy(dst + *pos, add, add_len);
        *pos += add_len;
    }
    dst[*pos] = '\0';
    return 0;
}

void app_hid_device_set(app_hid_device_state *st, const char *path, int prefer_keyboard) {
    if (!st)
        return;
    if (prefer_keyboard) {
        st->prefer_keyboard = 1;
        st->selected_path[0] = '\0';
        return;
    }
    st->prefer_keyboard = 0;
    copy_str(st->selected_path, sizeof(st->selected_path), path);
}

int app_hid_device_save(app_hid_device_state *st) {
    char buf[1024];
    size_t pos = 0u;
    int n;
    if (!st)
        return -1;
    if (st->disabled)
        return 0;
    if (st->path[0] == '\0')
        return -1;
    n = snprintf(buf, sizeof(buf), "{\n  \"format_version\": 1,\n  \"device_path\": \"");
    if (n < 0 || (size_t)n >= sizeof(buf))
        return -1;
    pos = (size_t)n;
    if (append_escaped(buf, sizeof(buf), &pos, st->prefer_keyboard ? "" : st->selected_path) != 0)
        return -1;
    n = snprintf(buf + pos, sizeof(buf) - pos, "\",\n  \"prefer_keyboard\": %s\n}\n",
                 st->prefer_keyboard ? "true" : "false");
    if (n < 0 || (size_t)n >= sizeof(buf) - pos)
        return -1;
    pos += (size_t)n;
    if (write_atomic(st->path, buf, pos) != 0)
        return -1;
    st->saves++;
    return 0;
}
