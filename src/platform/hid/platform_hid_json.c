/* platform_hid_json.c — JSON-профиль HID (format_version 1) и валидация (T-073).
 *
 * Минимальный рекурсивный JSON-парсер без внешних библиотек и без аллокаций.
 * Используется только вне тика (hid_profile_from_json/hid_set_profile).
 */
#include "platform_hid_internal.h"

#include <stdio.h>
#include <string.h>

typedef struct {
    const char *s;
    size_t len;
    size_t pos;
    char *err;
    size_t err_cap;
    int failed;
} hid_jp;

static void hid_jp_fail(hid_jp *j, const char *msg) {
    if (!j->failed) {
        j->failed = 1;
        if (j->err && j->err_cap > 0) {
            snprintf(j->err, j->err_cap, "json error at %lu: %s", (unsigned long)j->pos, msg);
        }
    }
}

static void hid_jp_ws(hid_jp *j) {
    while (j->pos < j->len) {
        char c = j->s[j->pos];
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
            j->pos++;
        } else {
            break;
        }
    }
}

static int hid_jp_peek(hid_jp *j, char *out) {
    hid_jp_ws(j);
    if (j->pos >= j->len) {
        hid_jp_fail(j, "unexpected end of input");
        return -1;
    }
    *out = j->s[j->pos];
    return 0;
}

static int hid_jp_expect(hid_jp *j, char c) {
    char got;
    if (hid_jp_peek(j, &got) != 0) {
        return -1;
    }
    if (got != c) {
        hid_jp_fail(j, "unexpected character");
        return -1;
    }
    j->pos++;
    return 0;
}

static int hid_jp_hex4(hid_jp *j, uint32_t *out) {
    uint32_t v = 0;
    int i;
    if (j->pos + 4 > j->len) {
        hid_jp_fail(j, "bad \\u escape");
        return -1;
    }
    for (i = 0; i < 4; i++) {
        char c = j->s[j->pos++];
        uint32_t d;
        if (c >= '0' && c <= '9') {
            d = (uint32_t)(c - '0');
        } else if (c >= 'a' && c <= 'f') {
            d = (uint32_t)(c - 'a' + 10);
        } else if (c >= 'A' && c <= 'F') {
            d = (uint32_t)(c - 'A' + 10);
        } else {
            hid_jp_fail(j, "bad \\u escape");
            return -1;
        }
        v = (v << 4) | d;
    }
    *out = v;
    return 0;
}

static int hid_jp_put(char *out, size_t cap, size_t *n, char c) {
    if (out) {
        if (*n + 1u >= cap) {
            return -1;
        }
        out[*n] = c;
    }
    (*n)++;
    return 0;
}

static int hid_jp_put_utf8(char *out, size_t cap, size_t *n, uint32_t cp) {
    if (cp <= 0x7Fu) {
        return hid_jp_put(out, cap, n, (char)cp);
    }
    if (cp <= 0x7FFu) {
        if (hid_jp_put(out, cap, n, (char)(0xC0u | (cp >> 6))) != 0) {
            return -1;
        }
        return hid_jp_put(out, cap, n, (char)(0x80u | (cp & 0x3Fu)));
    }
    if (cp <= 0xFFFFu) {
        if (hid_jp_put(out, cap, n, (char)(0xE0u | (cp >> 12))) != 0) {
            return -1;
        }
        if (hid_jp_put(out, cap, n, (char)(0x80u | ((cp >> 6) & 0x3Fu))) != 0) {
            return -1;
        }
        return hid_jp_put(out, cap, n, (char)(0x80u | (cp & 0x3Fu)));
    }
    return -1;
}

static int hid_jp_string(hid_jp *j, char *out, size_t cap) {
    size_t n = 0;
    if (hid_jp_expect(j, '"') != 0) {
        return -1;
    }
    while (j->pos < j->len) {
        unsigned char c = (unsigned char)j->s[j->pos++];
        if (c == '"') {
            if (out) {
                if (n >= cap) {
                    hid_jp_fail(j, "string too long");
                    return -1;
                }
                out[n] = '\0';
            }
            return 0;
        }
        if (c < 0x20u) {
            hid_jp_fail(j, "control character in string");
            return -1;
        }
        if (c == '\\') {
            char e;
            if (j->pos >= j->len) {
                hid_jp_fail(j, "unterminated escape");
                return -1;
            }
            e = j->s[j->pos++];
            switch (e) {
            case '"':
            case '\\':
            case '/':
                if (hid_jp_put(out, cap, &n, e) != 0) {
                    hid_jp_fail(j, "string too long");
                    return -1;
                }
                break;
            case 'b':
                if (hid_jp_put(out, cap, &n, '\b') != 0) {
                    hid_jp_fail(j, "string too long");
                    return -1;
                }
                break;
            case 'f':
                if (hid_jp_put(out, cap, &n, '\f') != 0) {
                    hid_jp_fail(j, "string too long");
                    return -1;
                }
                break;
            case 'n':
                if (hid_jp_put(out, cap, &n, '\n') != 0) {
                    hid_jp_fail(j, "string too long");
                    return -1;
                }
                break;
            case 'r':
                if (hid_jp_put(out, cap, &n, '\r') != 0) {
                    hid_jp_fail(j, "string too long");
                    return -1;
                }
                break;
            case 't':
                if (hid_jp_put(out, cap, &n, '\t') != 0) {
                    hid_jp_fail(j, "string too long");
                    return -1;
                }
                break;
            case 'u': {
                uint32_t cp = 0;
                if (hid_jp_hex4(j, &cp) != 0) {
                    return -1;
                }
                if (cp >= 0xD800u && cp <= 0xDBFFu) {
                    if (j->pos + 2 <= j->len && j->s[j->pos] == '\\' && j->s[j->pos + 1] == 'u') {
                        uint32_t lo = 0;
                        j->pos += 2;
                        if (hid_jp_hex4(j, &lo) != 0) {
                            return -1;
                        }
                        if (lo >= 0xDC00u && lo <= 0xDFFFu) {
                            cp = 0x10000u + ((cp - 0xD800u) << 10) + (lo - 0xDC00u);
                        } else {
                            cp = 0xFFFDu;
                        }
                    } else {
                        cp = 0xFFFDu;
                    }
                } else if (cp >= 0xDC00u && cp <= 0xDFFFu) {
                    cp = 0xFFFDu;
                }
                if (hid_jp_put_utf8(out, cap, &n, cp) != 0) {
                    hid_jp_fail(j, "string too long");
                    return -1;
                }
                break;
            }
            default:
                hid_jp_fail(j, "bad escape");
                return -1;
            }
            continue;
        }
        if (hid_jp_put(out, cap, &n, (char)c) != 0) {
            hid_jp_fail(j, "string too long");
            return -1;
        }
    }
    hid_jp_fail(j, "unterminated string");
    return -1;
}

static int hid_jp_number(hid_jp *j, float *out_f, int *out_is_int, int64_t *out_i) {
    int neg = 0;
    int has_frac = 0;
    int has_exp = 0;
    uint64_t ip = 0;
    float val;
    int digits = 0;

    hid_jp_ws(j);
    if (j->pos < j->len && j->s[j->pos] == '-') {
        neg = 1;
        j->pos++;
    }
    while (j->pos < j->len && j->s[j->pos] >= '0' && j->s[j->pos] <= '9') {
        uint64_t d = (uint64_t)(j->s[j->pos] - '0');
        if (ip > 100000000000000ULL) {
            hid_jp_fail(j, "number too large");
            return -1;
        }
        ip = ip * 10u + d;
        j->pos++;
        digits++;
    }
    if (digits == 0) {
        hid_jp_fail(j, "bad number");
        return -1;
    }
    val = (float)ip;
    if (j->pos < j->len && j->s[j->pos] == '.') {
        float scale = 0.1f;
        has_frac = 1;
        j->pos++;
        if (j->pos >= j->len || j->s[j->pos] < '0' || j->s[j->pos] > '9') {
            hid_jp_fail(j, "bad fraction");
            return -1;
        }
        while (j->pos < j->len && j->s[j->pos] >= '0' && j->s[j->pos] <= '9') {
            val += (float)(j->s[j->pos] - '0') * scale;
            scale *= 0.1f;
            j->pos++;
        }
    }
    if (j->pos < j->len && (j->s[j->pos] == 'e' || j->s[j->pos] == 'E')) {
        int eneg = 0;
        int e = 0;
        has_exp = 1;
        j->pos++;
        if (j->pos < j->len && (j->s[j->pos] == '+' || j->s[j->pos] == '-')) {
            eneg = (j->s[j->pos] == '-');
            j->pos++;
        }
        if (j->pos >= j->len || j->s[j->pos] < '0' || j->s[j->pos] > '9') {
            hid_jp_fail(j, "bad exponent");
            return -1;
        }
        while (j->pos < j->len && j->s[j->pos] >= '0' && j->s[j->pos] <= '9') {
            if (e < 1000) {
                e = e * 10 + (j->s[j->pos] - '0');
            }
            j->pos++;
        }
        while (e-- > 0) {
            if (eneg) {
                val /= 10.0f;
            } else {
                val *= 10.0f;
            }
        }
    }
    if (neg) {
        val = -val;
    }
    if (out_f) {
        *out_f = val;
    }
    if (out_i) {
        if (has_frac || has_exp) {
            *out_i = neg ? -(int64_t)ip : (int64_t)ip;
        } else if (ip > (uint64_t)0x7FFFFFFFFFFFFFFFULL && !(neg && ip == 0x8000000000000000ULL)) {
            hid_jp_fail(j, "integer overflow");
            return -1;
        } else if (neg) {
            *out_i = (ip == 0x8000000000000000ULL) ? INT64_MIN : -(int64_t)ip;
        } else {
            *out_i = (int64_t)ip;
        }
    }
    if (out_is_int) {
        *out_is_int = (!has_frac && !has_exp);
    }
    return 0;
}

static int hid_jp_skip_value(hid_jp *j, int depth);

static int hid_jp_bool(hid_jp *j, int *out) {
    if (j->pos + 4 <= j->len && memcmp(j->s + j->pos, "true", 4) == 0) {
        j->pos += 4;
        *out = 1;
        return 0;
    }
    if (j->pos + 5 <= j->len && memcmp(j->s + j->pos, "false", 5) == 0) {
        j->pos += 5;
        *out = 0;
        return 0;
    }
    hid_jp_fail(j, "expected bool");
    return -1;
}

static int hid_jp_skip_value(hid_jp *j, int depth) {
    char c;
    if (depth > 32) {
        hid_jp_fail(j, "nesting too deep");
        return -1;
    }
    if (hid_jp_peek(j, &c) != 0) {
        return -1;
    }
    if (c == '"') {
        return hid_jp_string(j, NULL, 0);
    }
    if (c == '{') {
        j->pos++;
        if (hid_jp_peek(j, &c) != 0) {
            return -1;
        }
        if (c == '}') {
            j->pos++;
            return 0;
        }
        for (;;) {
            if (hid_jp_string(j, NULL, 0) != 0) {
                return -1;
            }
            if (hid_jp_expect(j, ':') != 0) {
                return -1;
            }
            if (hid_jp_skip_value(j, depth + 1) != 0) {
                return -1;
            }
            if (hid_jp_peek(j, &c) != 0) {
                return -1;
            }
            if (c == ',') {
                j->pos++;
                continue;
            }
            if (c == '}') {
                j->pos++;
                return 0;
            }
            hid_jp_fail(j, "expected , or }");
            return -1;
        }
    }
    if (c == '[') {
        j->pos++;
        if (hid_jp_peek(j, &c) != 0) {
            return -1;
        }
        if (c == ']') {
            j->pos++;
            return 0;
        }
        for (;;) {
            if (hid_jp_skip_value(j, depth + 1) != 0) {
                return -1;
            }
            if (hid_jp_peek(j, &c) != 0) {
                return -1;
            }
            if (c == ',') {
                j->pos++;
                continue;
            }
            if (c == ']') {
                j->pos++;
                return 0;
            }
            hid_jp_fail(j, "expected , or ]");
            return -1;
        }
    }
    if (c == 't' || c == 'f') {
        int b;
        return hid_jp_bool(j, &b);
    }
    if (c == 'n') {
        if (j->pos + 4 <= j->len && memcmp(j->s + j->pos, "null", 4) == 0) {
            j->pos += 4;
            return 0;
        }
        hid_jp_fail(j, "bad literal");
        return -1;
    }
    return hid_jp_number(j, NULL, NULL, NULL);
}

static int hid_jp_get_int(hid_jp *j, int64_t *out) {
    int is_int = 0;
    int64_t iv = 0;
    hid_jp_ws(j);
    if (hid_jp_number(j, NULL, &is_int, &iv) != 0) {
        return -1;
    }
    if (!is_int) {
        hid_jp_fail(j, "expected integer");
        return -1;
    }
    *out = iv;
    return 0;
}

static int hid_jp_get_float(hid_jp *j, float *out) {
    return hid_jp_number(j, out, NULL, NULL);
}

static int hid_jp_get_bool(hid_jp *j, int *out) {
    char c;
    if (hid_jp_peek(j, &c) != 0) {
        return -1;
    }
    if (c == '0' || c == '1') {
        int64_t iv = 0;
        if (hid_jp_get_int(j, &iv) != 0 || (iv != 0 && iv != 1)) {
            hid_jp_fail(j, "expected bool");
            return -1;
        }
        *out = (int)iv;
        return 0;
    }
    if (hid_jp_bool(j, out) != 0) {
        return -1;
    }
    return 0;
}

int hid__validate_profile(const hid_profile *p) {
    int i;
    if (!p) {
        return -1;
    }
    if (p->channel_count < 1u || p->channel_count > HID_MAX_CHANNELS) {
        return -1;
    }
    if (p->switch_count > HID_MAX_SWITCHES) {
        return -1;
    }
    if (p->backend < HID_BACKEND_AUTO || p->backend > HID_BACKEND_REPLAY) {
        return -1;
    }
    if (p->poll_hz != 0u && (p->poll_hz < 125u || p->poll_hz > 1000u)) {
        return -1;
    }
    if (p->layout.axis_count > HID_MAX_AXES || p->layout.button_count > 32u) {
        return -1;
    }
    for (i = 0; i < (int)p->layout.axis_count; i++) {
        const hid_axis_field *a = &p->layout.axis[i];
        if (a->bit_size < 1u || a->bit_size > 32u) {
            return -1;
        }
        if (a->logical_max <= a->logical_min) {
            return -1;
        }
        if (a->flags & (uint8_t)~(HID_AXIS_FLAG_SIGNED | HID_AXIS_FLAG_RELATIVE)) {
            return -1;
        }
    }
    for (i = 0; i < (int)HID_MAX_CHANNELS; i++) {
        float d = p->deadband[i];
        float e = p->expo[i];
        float r = p->rate[i];
        float t = p->trim[i];
        float mn = p->min[i];
        float mx = p->max[i];
        float c = p->center[i];
        uint8_t sa = p->src_axis[i];
        if (!(d >= 0.0f && d <= 0.5f)) {
            return -1;
        }
        if (!(e >= 0.0f && e <= 1.0f)) {
            return -1;
        }
        if (r != 0.0f && !(r >= 0.1f && r <= 2.0f)) {
            return -1;
        }
        if (!(t >= -0.5f && t <= 0.5f)) {
            return -1;
        }
        if (p->invert[i] > 1u) {
            return -1;
        }
        if (sa != 0xFFu && sa >= HID_MAX_AXES) {
            return -1;
        }
        if (!(mn >= -1.0f && mn <= 1.0f) || !(mx >= -1.0f && mx <= 1.0f)) {
            return -1;
        }
        if (!(c >= -1.0f && c <= 1.0f)) {
            return -1;
        }
        if (!(mn == 0.0f && mx == 0.0f) && !(mn < mx)) {
            return -1;
        }
    }
    for (i = 0; i < (int)p->switch_count; i++) {
        const hid_switch_cfg *s = &p->switches[i];
        if (s->source > 1u) {
            return -1;
        }
        if (s->source == 0u) {
            if (s->index >= HID_MAX_AXES) {
                return -1;
            }
        } else if (s->index >= 32u) {
            return -1;
        }
        if (s->positions != 2u && s->positions != 3u) {
            return -1;
        }
        if (s->aux_channel != 0xFFu && s->aux_channel > 11u) {
            return -1;
        }
        if (s->threshold_milli[0] < -1000 || s->threshold_milli[0] > 1000 ||
            s->threshold_milli[1] < -1000 || s->threshold_milli[1] > 1000) {
            return -1;
        }
    }
    return 0;
}

static int hid_jp_parse_layout(hid_jp *j, hid_report_layout *layout) {
    char key[64];
    char c;
    memset(layout, 0, sizeof(*layout));
    layout->button_offset = 0xFF;
    if (hid_jp_expect(j, '{') != 0) {
        return -1;
    }
    if (hid_jp_peek(j, &c) != 0) {
        return -1;
    }
    if (c == '}') {
        j->pos++;
        return 0;
    }
    for (;;) {
        if (hid_jp_string(j, key, sizeof(key)) != 0) {
            return -1;
        }
        if (hid_jp_expect(j, ':') != 0) {
            return -1;
        }
        if (strcmp(key, "button_offset") == 0) {
            int64_t iv;
            if (hid_jp_get_int(j, &iv) != 0 || iv < 0 || iv > 255) {
                hid_jp_fail(j, "button_offset out of range");
                return -1;
            }
            layout->button_offset = (uint8_t)iv;
        } else if (strcmp(key, "button_count") == 0) {
            int64_t iv;
            if (hid_jp_get_int(j, &iv) != 0 || iv < 0 || iv > 32) {
                hid_jp_fail(j, "button_count out of range");
                return -1;
            }
            layout->button_count = (uint8_t)iv;
        } else if (strcmp(key, "axes") == 0) {
            char ac;
            if (hid_jp_expect(j, '[') != 0) {
                return -1;
            }
            if (hid_jp_peek(j, &ac) != 0) {
                return -1;
            }
            if (ac == ']') {
                j->pos++;
            } else {
                for (;;) {
                    hid_axis_field a;
                    char kk[64];
                    char cc;
                    memset(&a, 0, sizeof(a));
                    if (hid_jp_expect(j, '{') != 0) {
                        return -1;
                    }
                    if (hid_jp_peek(j, &cc) != 0) {
                        return -1;
                    }
                    if (cc != '}') {
                        for (;;) {
                            if (hid_jp_string(j, kk, sizeof(kk)) != 0) {
                                return -1;
                            }
                            if (hid_jp_expect(j, ':') != 0) {
                                return -1;
                            }
                            if (strcmp(kk, "usage") == 0) {
                                int64_t iv;
                                if (hid_jp_get_int(j, &iv) != 0 || iv < 0 || iv > 65535) {
                                    hid_jp_fail(j, "usage out of range");
                                    return -1;
                                }
                                a.usage = (uint16_t)iv;
                            } else if (strcmp(kk, "bit_offset") == 0) {
                                int64_t iv;
                                if (hid_jp_get_int(j, &iv) != 0 || iv < 0 || iv > 65535) {
                                    hid_jp_fail(j, "bit_offset out of range");
                                    return -1;
                                }
                                a.bit_offset = (uint16_t)iv;
                            } else if (strcmp(kk, "bit_size") == 0) {
                                int64_t iv;
                                if (hid_jp_get_int(j, &iv) != 0 || iv < 1 || iv > 32) {
                                    hid_jp_fail(j, "bit_size out of range");
                                    return -1;
                                }
                                a.bit_size = (uint8_t)iv;
                            } else if (strcmp(kk, "flags") == 0) {
                                int64_t iv;
                                if (hid_jp_get_int(j, &iv) != 0 || iv < 0 || iv > 3) {
                                    hid_jp_fail(j, "axis flags out of range");
                                    return -1;
                                }
                                a.flags = (uint8_t)iv;
                            } else if (strcmp(kk, "logical_min") == 0) {
                                int64_t iv;
                                if (hid_jp_get_int(j, &iv) != 0 || iv < INT32_MIN ||
                                    iv > INT32_MAX) {
                                    hid_jp_fail(j, "logical_min out of range");
                                    return -1;
                                }
                                a.logical_min = (int32_t)iv;
                            } else if (strcmp(kk, "logical_max") == 0) {
                                int64_t iv;
                                if (hid_jp_get_int(j, &iv) != 0 || iv < INT32_MIN ||
                                    iv > INT32_MAX) {
                                    hid_jp_fail(j, "logical_max out of range");
                                    return -1;
                                }
                                a.logical_max = (int32_t)iv;
                            } else if (hid_jp_skip_value(j, 0) != 0) {
                                return -1;
                            }
                            if (hid_jp_peek(j, &cc) != 0) {
                                return -1;
                            }
                            if (cc == ',') {
                                j->pos++;
                                continue;
                            }
                            if (cc == '}') {
                                j->pos++;
                                break;
                            }
                            hid_jp_fail(j, "expected , or }");
                            return -1;
                        }
                    } else {
                        j->pos++;
                    }
                    if (layout->axis_count >= HID_MAX_AXES) {
                        hid_jp_fail(j, "too many axes");
                        return -1;
                    }
                    if (a.bit_size == 0u || a.logical_max <= a.logical_min) {
                        hid_jp_fail(j, "invalid axis field");
                        return -1;
                    }
                    layout->axis[layout->axis_count++] = a;
                    if (hid_jp_peek(j, &ac) != 0) {
                        return -1;
                    }
                    if (ac == ',') {
                        j->pos++;
                        continue;
                    }
                    if (ac == ']') {
                        j->pos++;
                        break;
                    }
                    hid_jp_fail(j, "expected , or ]");
                    return -1;
                }
            }
        } else if (hid_jp_skip_value(j, 0) != 0) {
            return -1;
        }
        if (hid_jp_peek(j, &c) != 0) {
            return -1;
        }
        if (c == ',') {
            j->pos++;
            continue;
        }
        if (c == '}') {
            j->pos++;
            return 0;
        }
        hid_jp_fail(j, "expected , or }");
        return -1;
    }
}

static int hid_jp_parse_switch(hid_jp *j, hid_switch_cfg *s) {
    char key[64];
    char c;
    char name[16];
    int source = 0, index = 0, positions = 2, aux = -1, flags = 0;
    int32_t th[2] = {0, 0};
    int have_source = 0, have_index = 0, have_pos = 0, have_aux = 0;
    int n_th = 0;

    memset(s, 0, sizeof(*s));
    memset(name, 0, sizeof(name));
    if (hid_jp_expect(j, '{') != 0) {
        return -1;
    }
    if (hid_jp_peek(j, &c) != 0) {
        return -1;
    }
    if (c != '}') {
        for (;;) {
            if (hid_jp_string(j, key, sizeof(key)) != 0) {
                return -1;
            }
            if (hid_jp_expect(j, ':') != 0) {
                return -1;
            }
            if (strcmp(key, "name") == 0) {
                if (hid_jp_string(j, name, sizeof(name)) != 0) {
                    return -1;
                }
            } else if (strcmp(key, "source") == 0) {
                char sc;
                if (hid_jp_peek(j, &sc) != 0) {
                    return -1;
                }
                if (sc == '"') {
                    char sv[16];
                    if (hid_jp_string(j, sv, sizeof(sv)) != 0) {
                        return -1;
                    }
                    if (strcmp(sv, "axis") == 0) {
                        source = 0;
                    } else if (strcmp(sv, "button") == 0) {
                        source = 1;
                    } else {
                        hid_jp_fail(j, "bad switch source");
                        return -1;
                    }
                } else {
                    int64_t iv;
                    if (hid_jp_get_int(j, &iv) != 0 || (iv != 0 && iv != 1)) {
                        hid_jp_fail(j, "bad switch source");
                        return -1;
                    }
                    source = (int)iv;
                }
                have_source = 1;
            } else if (strcmp(key, "index") == 0) {
                int64_t iv;
                if (hid_jp_get_int(j, &iv) != 0) {
                    return -1;
                }
                index = (int)iv;
                have_index = 1;
            } else if (strcmp(key, "positions") == 0) {
                int64_t iv;
                if (hid_jp_get_int(j, &iv) != 0) {
                    return -1;
                }
                positions = (int)iv;
                have_pos = 1;
            } else if (strcmp(key, "aux_channel") == 0) {
                int64_t iv;
                if (hid_jp_get_int(j, &iv) != 0) {
                    return -1;
                }
                aux = (int)iv;
                have_aux = 1;
            } else if (strcmp(key, "flags") == 0) {
                int64_t iv;
                if (hid_jp_get_int(j, &iv) != 0 || iv < 0 || iv > 255) {
                    hid_jp_fail(j, "switch flags out of range");
                    return -1;
                }
                flags = (int)iv;
            } else if (strcmp(key, "threshold_milli") == 0) {
                char ac;
                if (hid_jp_expect(j, '[') != 0) {
                    return -1;
                }
                if (hid_jp_peek(j, &ac) != 0) {
                    return -1;
                }
                if (ac == ']') {
                    hid_jp_fail(j, "empty threshold_milli");
                    return -1;
                }
                for (;;) {
                    int64_t iv;
                    if (hid_jp_get_int(j, &iv) != 0 || iv < -1000 || iv > 1000) {
                        hid_jp_fail(j, "threshold_milli out of range");
                        return -1;
                    }
                    if (n_th < 2) {
                        th[n_th] = (int32_t)iv;
                    }
                    n_th++;
                    if (hid_jp_peek(j, &ac) != 0) {
                        return -1;
                    }
                    if (ac == ',') {
                        j->pos++;
                        continue;
                    }
                    if (ac == ']') {
                        j->pos++;
                        break;
                    }
                    hid_jp_fail(j, "expected , or ]");
                    return -1;
                }
            } else if (hid_jp_skip_value(j, 0) != 0) {
                return -1;
            }
            if (hid_jp_peek(j, &c) != 0) {
                return -1;
            }
            if (c == ',') {
                j->pos++;
                continue;
            }
            if (c == '}') {
                break;
            }
            hid_jp_fail(j, "expected , or }");
            return -1;
        }
    }
    j->pos++;
    (void)have_source;
    (void)have_aux;
    if (!have_pos) {
        positions = 2;
    }
    if (!have_index) {
        hid_jp_fail(j, "switch index missing");
        return -1;
    }
    if (positions != 2 && positions != 3) {
        hid_jp_fail(j, "switch positions must be 2 or 3");
        return -1;
    }
    if (source == 0) {
        if (index < 0 || index >= (int)HID_MAX_AXES) {
            hid_jp_fail(j, "switch axis index out of range");
            return -1;
        }
    } else {
        if (index < 0 || index >= 32) {
            hid_jp_fail(j, "switch button index out of range");
            return -1;
        }
    }
    if (aux < -1 || aux > 11) {
        hid_jp_fail(j, "switch aux_channel out of range");
        return -1;
    }
    if (n_th > 2) {
        hid_jp_fail(j, "too many thresholds");
        return -1;
    }
    s->source = (uint8_t)source;
    s->index = (uint8_t)index;
    s->positions = (uint8_t)positions;
    s->aux_channel = (uint8_t)(aux < 0 ? 0xFF : aux);
    s->threshold_milli[0] = (int16_t)th[0];
    s->threshold_milli[1] = (int16_t)th[1];
    s->flags = (uint8_t)flags;
    s->_pad = 0;
    memcpy(s->name, name, sizeof(s->name));
    return 0;
}

static int hid_jp_parse_channel(hid_jp *j, hid_profile *p, int arr_index, int32_t *raw_min,
                                int32_t *raw_max, int32_t *raw_center, uint8_t *seen_min,
                                uint8_t *seen_max, uint8_t *seen_center) {
    char key[64];
    char c;
    int ch = -1;
    int have_ch = 0;
    int have_src = 0;
    int src = 0;
    int have_invert = 0, invert = 0;
    float deadband = 0.0f, expo = 0.0f, rate = 1.0f, trim = 0.0f;
    int have_dead = 0, have_expo = 0, have_rate = 0, have_trim = 0;
    int smin = 0, smax = 0, scenter = 0;
    int32_t rmin = 0, rmax = 0, rcenter = 0;

    if (hid_jp_expect(j, '{') != 0) {
        return -1;
    }
    if (hid_jp_peek(j, &c) != 0) {
        return -1;
    }
    if (c != '}') {
        for (;;) {
            if (hid_jp_string(j, key, sizeof(key)) != 0) {
                return -1;
            }
            if (hid_jp_expect(j, ':') != 0) {
                return -1;
            }
            if (strcmp(key, "channel") == 0) {
                int64_t iv;
                if (hid_jp_get_int(j, &iv) != 0 || iv < 0 || iv >= (int64_t)HID_MAX_CHANNELS) {
                    hid_jp_fail(j, "channel out of range");
                    return -1;
                }
                ch = (int)iv;
                have_ch = 1;
            } else if (strcmp(key, "role") == 0) {
                char tmp[32];
                if (hid_jp_string(j, tmp, sizeof(tmp)) != 0) {
                    return -1;
                }
            } else if (strcmp(key, "src_axis") == 0) {
                int64_t iv;
                if (hid_jp_get_int(j, &iv) != 0 || iv < -1 || iv >= (int64_t)HID_MAX_AXES) {
                    hid_jp_fail(j, "src_axis out of range");
                    return -1;
                }
                src = (int)iv;
                have_src = 1;
            } else if (strcmp(key, "min") == 0) {
                int64_t iv;
                if (hid_jp_get_int(j, &iv) != 0 || iv < INT32_MIN || iv > INT32_MAX) {
                    hid_jp_fail(j, "min out of range");
                    return -1;
                }
                rmin = (int32_t)iv;
                smin = 1;
            } else if (strcmp(key, "max") == 0) {
                int64_t iv;
                if (hid_jp_get_int(j, &iv) != 0 || iv < INT32_MIN || iv > INT32_MAX) {
                    hid_jp_fail(j, "max out of range");
                    return -1;
                }
                rmax = (int32_t)iv;
                smax = 1;
            } else if (strcmp(key, "center") == 0) {
                int64_t iv;
                if (hid_jp_get_int(j, &iv) != 0 || iv < INT32_MIN || iv > INT32_MAX) {
                    hid_jp_fail(j, "center out of range");
                    return -1;
                }
                rcenter = (int32_t)iv;
                scenter = 1;
            } else if (strcmp(key, "invert") == 0) {
                int b;
                if (hid_jp_get_bool(j, &b) != 0) {
                    return -1;
                }
                invert = b;
                have_invert = 1;
            } else if (strcmp(key, "deadband") == 0) {
                if (hid_jp_get_float(j, &deadband) != 0) {
                    return -1;
                }
                have_dead = 1;
            } else if (strcmp(key, "expo") == 0) {
                if (hid_jp_get_float(j, &expo) != 0) {
                    return -1;
                }
                have_expo = 1;
            } else if (strcmp(key, "rate") == 0) {
                if (hid_jp_get_float(j, &rate) != 0) {
                    return -1;
                }
                have_rate = 1;
            } else if (strcmp(key, "trim") == 0) {
                if (hid_jp_get_float(j, &trim) != 0) {
                    return -1;
                }
                have_trim = 1;
            } else if (hid_jp_skip_value(j, 0) != 0) {
                return -1;
            }
            if (hid_jp_peek(j, &c) != 0) {
                return -1;
            }
            if (c == ',') {
                j->pos++;
                continue;
            }
            if (c == '}') {
                break;
            }
            hid_jp_fail(j, "expected , or }");
            return -1;
        }
    }
    j->pos++;
    if (!have_ch) {
        ch = arr_index;
    }
    if (ch < 0 || ch >= (int)HID_MAX_CHANNELS) {
        hid_jp_fail(j, "channel out of range");
        return -1;
    }
    if (have_src) {
        p->src_axis[ch] = (uint8_t)(src < 0 ? 0xFF : src);
    }
    if (have_invert) {
        p->invert[ch] = (uint8_t)(invert ? 1 : 0);
    }
    if (have_dead) {
        if (!(deadband >= 0.0f && deadband <= 0.5f)) {
            hid_jp_fail(j, "deadband out of range");
            return -1;
        }
        p->deadband[ch] = deadband;
    }
    if (have_expo) {
        if (!(expo >= 0.0f && expo <= 1.0f)) {
            hid_jp_fail(j, "expo out of range");
            return -1;
        }
        p->expo[ch] = expo;
    }
    if (have_rate) {
        if (rate != 0.0f && !(rate >= 0.1f && rate <= 2.0f)) {
            hid_jp_fail(j, "rate out of range");
            return -1;
        }
        p->rate[ch] = rate;
    }
    if (have_trim) {
        if (!(trim >= -0.5f && trim <= 0.5f)) {
            hid_jp_fail(j, "trim out of range");
            return -1;
        }
        p->trim[ch] = trim;
    }
    if (smin) {
        raw_min[ch] = rmin;
        seen_min[ch] = 1;
    }
    if (smax) {
        raw_max[ch] = rmax;
        seen_max[ch] = 1;
    }
    if (scenter) {
        raw_center[ch] = rcenter;
        seen_center[ch] = 1;
    }
    return 0;
}

static int hid_jp_parse_profile(hid_jp *j, hid_profile *p) {
    char key[64];
    char c;
    int32_t raw_min[HID_MAX_CHANNELS];
    int32_t raw_max[HID_MAX_CHANNELS];
    int32_t raw_center[HID_MAX_CHANNELS];
    uint8_t seen_min[HID_MAX_CHANNELS];
    uint8_t seen_max[HID_MAX_CHANNELS];
    uint8_t seen_center[HID_MAX_CHANNELS];
    int switches_declared = -1;
    int switches_parsed = 0;
    int n;
    int i;

    memset(raw_min, 0, sizeof(raw_min));
    memset(raw_max, 0, sizeof(raw_max));
    memset(raw_center, 0, sizeof(raw_center));
    memset(seen_min, 0, sizeof(seen_min));
    memset(seen_max, 0, sizeof(seen_max));
    memset(seen_center, 0, sizeof(seen_center));

    if (hid_jp_expect(j, '{') != 0) {
        return -1;
    }
    if (hid_jp_peek(j, &c) != 0) {
        return -1;
    }
    if (c == '}') {
        j->pos++;
        return 0;
    }
    for (;;) {
        if (hid_jp_string(j, key, sizeof(key)) != 0) {
            return -1;
        }
        if (hid_jp_expect(j, ':') != 0) {
            return -1;
        }
        if (strcmp(key, "name") == 0) {
            if (hid_jp_string(j, p->name, sizeof(p->name)) != 0) {
                return -1;
            }
        } else if (strcmp(key, "backend") == 0) {
            char bv[32];
            if (hid_jp_string(j, bv, sizeof(bv)) != 0) {
                return -1;
            }
            if (strcmp(bv, "auto") == 0) {
                p->backend = HID_BACKEND_AUTO;
            } else if (strcmp(bv, "hidapi") == 0) {
                p->backend = HID_BACKEND_HIDAPI;
            } else if (strcmp(bv, "sdl_joystick") == 0 || strcmp(bv, "joystick") == 0 ||
                       strcmp(bv, "sdl") == 0) {
                p->backend = HID_BACKEND_SDL_JOYSTICK;
            } else if (strcmp(bv, "webhid") == 0) {
                p->backend = HID_BACKEND_WEBHID;
            } else if (strcmp(bv, "gamepad") == 0) {
                p->backend = HID_BACKEND_GAMEPAD;
            } else if (strcmp(bv, "keyboard") == 0) {
                p->backend = HID_BACKEND_KEYBOARD;
            } else if (strcmp(bv, "replay") == 0) {
                p->backend = HID_BACKEND_REPLAY;
            } else {
                hid_jp_fail(j, "unknown backend");
                return -1;
            }
        } else if (strcmp(key, "match") == 0) {
            if (hid_jp_expect(j, '{') != 0) {
                return -1;
            }
            if (hid_jp_peek(j, &c) != 0) {
                return -1;
            }
            if (c != '}') {
                for (;;) {
                    char mk[64];
                    int64_t iv;
                    if (hid_jp_string(j, mk, sizeof(mk)) != 0) {
                        return -1;
                    }
                    if (hid_jp_expect(j, ':') != 0) {
                        return -1;
                    }
                    if (strcmp(mk, "vendor_id") == 0) {
                        if (hid_jp_get_int(j, &iv) != 0 || iv < 0 || iv > 65535) {
                            hid_jp_fail(j, "vendor_id out of range");
                            return -1;
                        }
                        p->vendor_id = (uint16_t)iv;
                    } else if (strcmp(mk, "product_id") == 0) {
                        if (hid_jp_get_int(j, &iv) != 0 || iv < 0 || iv > 65535) {
                            hid_jp_fail(j, "product_id out of range");
                            return -1;
                        }
                        p->product_id = (uint16_t)iv;
                    } else if (strcmp(mk, "usage_page") == 0) {
                        if (hid_jp_get_int(j, &iv) != 0 || iv < 0 || iv > 65535) {
                            hid_jp_fail(j, "usage_page out of range");
                            return -1;
                        }
                        p->usage_page = (uint16_t)iv;
                    } else if (strcmp(mk, "usage") == 0) {
                        if (hid_jp_get_int(j, &iv) != 0 || iv < 0 || iv > 65535) {
                            hid_jp_fail(j, "usage out of range");
                            return -1;
                        }
                        p->usage = (uint16_t)iv;
                    } else if (strcmp(mk, "report_id") == 0) {
                        if (hid_jp_get_int(j, &iv) != 0 || iv < 0 || iv > 255) {
                            hid_jp_fail(j, "report_id out of range");
                            return -1;
                        }
                        p->report_id = (uint32_t)iv;
                    } else if (strcmp(mk, "report_size") == 0) {
                        if (hid_jp_get_int(j, &iv) != 0 || iv < 0 || iv > 255) {
                            hid_jp_fail(j, "report_size out of range");
                            return -1;
                        }
                        p->report_size = (uint8_t)iv;
                    } else if (hid_jp_skip_value(j, 0) != 0) {
                        return -1;
                    }
                    if (hid_jp_peek(j, &c) != 0) {
                        return -1;
                    }
                    if (c == ',') {
                        j->pos++;
                        continue;
                    }
                    if (c == '}') {
                        break;
                    }
                    hid_jp_fail(j, "expected , or }");
                    return -1;
                }
            }
            j->pos++;
        } else if (strcmp(key, "report") == 0) {
            if (hid_jp_expect(j, '{') != 0) {
                return -1;
            }
            if (hid_jp_peek(j, &c) != 0) {
                return -1;
            }
            if (c != '}') {
                for (;;) {
                    char rk[64];
                    if (hid_jp_string(j, rk, sizeof(rk)) != 0) {
                        return -1;
                    }
                    if (hid_jp_expect(j, ':') != 0) {
                        return -1;
                    }
                    if (strcmp(rk, "report_id") == 0) {
                        int64_t iv;
                        if (hid_jp_get_int(j, &iv) != 0 || iv < 0 || iv > 255) {
                            hid_jp_fail(j, "report_id out of range");
                            return -1;
                        }
                        p->report_id = (uint32_t)iv;
                    } else if (strcmp(rk, "report_size") == 0) {
                        int64_t iv;
                        if (hid_jp_get_int(j, &iv) != 0 || iv < 0 || iv > 255) {
                            hid_jp_fail(j, "report_size out of range");
                            return -1;
                        }
                        p->report_size = (uint8_t)iv;
                    } else if (strcmp(rk, "layout_override") == 0) {
                        if (hid_jp_parse_layout(j, &p->layout) != 0) {
                            return -1;
                        }
                    } else if (strcmp(rk, "prefer_descriptor") == 0) {
                        int b;
                        if (hid_jp_get_bool(j, &b) != 0) {
                            return -1;
                        }
                    } else if (hid_jp_skip_value(j, 0) != 0) {
                        return -1;
                    }
                    if (hid_jp_peek(j, &c) != 0) {
                        return -1;
                    }
                    if (c == ',') {
                        j->pos++;
                        continue;
                    }
                    if (c == '}') {
                        break;
                    }
                    hid_jp_fail(j, "expected , or }");
                    return -1;
                }
            }
            j->pos++;
        } else if (strcmp(key, "poll_hz") == 0) {
            int64_t iv;
            if (hid_jp_get_int(j, &iv) != 0 || iv < 0 || iv > 1000 || (iv != 0 && iv < 125)) {
                hid_jp_fail(j, "poll_hz out of range");
                return -1;
            }
            p->poll_hz = (uint16_t)iv;
        } else if (strcmp(key, "channel_map") == 0) {
            char mv[16];
            if (hid_jp_string(j, mv, sizeof(mv)) != 0) {
                return -1;
            }
            if (strcmp(mv, "AETR") == 0) {
                p->channel_map = HID_CHMAP_AETR;
            } else if (strcmp(mv, "TAER") == 0) {
                p->channel_map = HID_CHMAP_TAER;
            } else {
                hid_jp_fail(j, "unknown channel_map");
                return -1;
            }
        } else if (strcmp(key, "channel_count") == 0) {
            int64_t iv;
            if (hid_jp_get_int(j, &iv) != 0 || iv < 1 || iv > (int64_t)HID_MAX_CHANNELS) {
                hid_jp_fail(j, "channel_count out of range");
                return -1;
            }
            p->channel_count = (uint8_t)iv;
        } else if (strcmp(key, "switch_count") == 0) {
            int64_t iv;
            if (hid_jp_get_int(j, &iv) != 0 || iv < 0 || iv > (int64_t)HID_MAX_SWITCHES) {
                hid_jp_fail(j, "switch_count out of range");
                return -1;
            }
            switches_declared = (int)iv;
            p->switch_count = (uint8_t)iv;
        } else if (strcmp(key, "failsafe_timeout_ms") == 0) {
            int64_t iv;
            if (hid_jp_get_int(j, &iv) != 0 || iv < 0 || iv > 65535) {
                hid_jp_fail(j, "failsafe_timeout_ms out of range");
                return -1;
            }
            p->failsafe_timeout_ms = (uint16_t)iv;
        } else if (strcmp(key, "failsafe_hold_aux") == 0) {
            int b;
            if (hid_jp_get_bool(j, &b) != 0) {
                return -1;
            }
            p->failsafe_hold_aux = (uint8_t)(b ? 1 : 0);
        } else if (strcmp(key, "failsafe_throttle") == 0) {
            int64_t iv;
            if (hid_jp_get_int(j, &iv) != 0 || (iv != 0 && iv != 1)) {
                hid_jp_fail(j, "failsafe_throttle out of range");
                return -1;
            }
            p->failsafe_throttle = (uint8_t)iv;
        } else if (strcmp(key, "flags") == 0) {
            int64_t iv;
            if (hid_jp_get_int(j, &iv) != 0 || iv < 0 || iv > 0xFFFF) {
                hid_jp_fail(j, "flags out of range");
                return -1;
            }
            p->flags = (uint32_t)iv;
        } else if (strcmp(key, "channels") == 0) {
            if (hid_jp_expect(j, '[') != 0) {
                return -1;
            }
            if (hid_jp_peek(j, &c) != 0) {
                return -1;
            }
            if (c == ']') {
                j->pos++;
            } else {
                n = 0;
                for (;;) {
                    if (hid_jp_parse_channel(j, p, n, raw_min, raw_max, raw_center, seen_min,
                                             seen_max, seen_center) != 0) {
                        return -1;
                    }
                    n++;
                    if (hid_jp_peek(j, &c) != 0) {
                        return -1;
                    }
                    if (c == ',') {
                        j->pos++;
                        continue;
                    }
                    if (c == ']') {
                        j->pos++;
                        break;
                    }
                    hid_jp_fail(j, "expected , or ]");
                    return -1;
                }
            }
        } else if (strcmp(key, "switches") == 0) {
            if (hid_jp_expect(j, '[') != 0) {
                return -1;
            }
            if (hid_jp_peek(j, &c) != 0) {
                return -1;
            }
            if (c == ']') {
                j->pos++;
            } else {
                for (;;) {
                    if (switches_parsed >= (int)HID_MAX_SWITCHES) {
                        hid_jp_fail(j, "too many switches");
                        return -1;
                    }
                    if (hid_jp_parse_switch(j, &p->switches[switches_parsed]) != 0) {
                        return -1;
                    }
                    switches_parsed++;
                    if (hid_jp_peek(j, &c) != 0) {
                        return -1;
                    }
                    if (c == ',') {
                        j->pos++;
                        continue;
                    }
                    if (c == ']') {
                        j->pos++;
                        break;
                    }
                    hid_jp_fail(j, "expected , or ]");
                    return -1;
                }
            }
        } else if (hid_jp_skip_value(j, 0) != 0) {
            return -1;
        }
        if (hid_jp_peek(j, &c) != 0) {
            return -1;
        }
        if (c == ',') {
            j->pos++;
            continue;
        }
        if (c == '}') {
            break;
        }
        hid_jp_fail(j, "expected , or }");
        return -1;
    }
    j->pos++;

    if (switches_declared >= 0 && switches_declared != switches_parsed) {
        hid_jp_fail(j, "switch_count does not match switches array");
        return -1;
    }
    if (switches_declared < 0) {
        p->switch_count = (uint8_t)switches_parsed;
    }
    if (p->layout.axis_count > 0) {
        p->layout.report_id = (uint8_t)(p->report_id <= 255u ? p->report_id : 0u);
    }

    for (i = 0; i < (int)HID_MAX_CHANNELS; i++) {
        int axis = p->src_axis[i];
        int32_t lmin = HID_INTERNAL_DEFAULT_LMIN;
        int32_t lmax = HID_INTERNAL_DEFAULT_LMAX;
        float span;
        if (!seen_min[i] && !seen_max[i] && !seen_center[i]) {
            continue;
        }
        if (axis != 0xFF && axis < (int)p->layout.axis_count && axis < (int)HID_MAX_AXES) {
            lmin = p->layout.axis[axis].logical_min;
            lmax = p->layout.axis[axis].logical_max;
        }
        if (lmax <= lmin) {
            hid_jp_fail(j, "invalid logical range for channel");
            return -1;
        }
        span = (float)((int64_t)lmax - (int64_t)lmin);
        if (seen_min[i]) {
            float x;
            if (raw_min[i] < lmin || raw_min[i] > lmax) {
                hid_jp_fail(j, "min raw out of logical range");
                return -1;
            }
            x = ((float)((int64_t)raw_min[i] - (int64_t)lmin) / span) * 2.0f - 1.0f;
            if (x < -1.0f) {
                x = -1.0f;
            }
            if (x > 1.0f) {
                x = 1.0f;
            }
            p->min[i] = x;
        }
        if (seen_max[i]) {
            float x;
            if (raw_max[i] < lmin || raw_max[i] > lmax) {
                hid_jp_fail(j, "max raw out of logical range");
                return -1;
            }
            x = ((float)((int64_t)raw_max[i] - (int64_t)lmin) / span) * 2.0f - 1.0f;
            if (x < -1.0f) {
                x = -1.0f;
            }
            if (x > 1.0f) {
                x = 1.0f;
            }
            p->max[i] = x;
        }
        if (seen_center[i]) {
            float x;
            if (raw_center[i] < lmin || raw_center[i] > lmax) {
                hid_jp_fail(j, "center raw out of logical range");
                return -1;
            }
            x = ((float)((int64_t)raw_center[i] - (int64_t)lmin) / span) * 2.0f - 1.0f;
            if (x < -1.0f) {
                x = -1.0f;
            }
            if (x > 1.0f) {
                x = 1.0f;
            }
            p->center[i] = x;
        }
    }
    if (hid__validate_profile(p) != 0) {
        hid_jp_fail(j, "profile validation failed");
        return -1;
    }
    return 0;
}

int hid_profile_from_json(const char *json, size_t len, hid_profile *out, char *err,
                          size_t err_cap) {
    hid_jp j;
    char key[64];
    char c;
    int have_format = 0;
    int have_profile = 0;
    int rc = 0;

    if (err && err_cap > 0) {
        err[0] = '\0';
    }
    if (!json || !out) {
        if (err && err_cap > 0) {
            snprintf(err, err_cap, "json error: null argument");
        }
        return -(int)MT_ERR_INVALID;
    }
    hid__default_profile(out);
    j.s = json;
    j.len = len;
    j.pos = 0;
    j.err = err;
    j.err_cap = err_cap;
    j.failed = 0;

    if (hid_jp_expect(&j, '{') != 0) {
        return -(int)MT_ERR_CONFIG;
    }
    if (hid_jp_peek(&j, &c) != 0) {
        return -(int)MT_ERR_CONFIG;
    }
    if (c != '}') {
        for (;;) {
            if (hid_jp_string(&j, key, sizeof(key)) != 0) {
                rc = -1;
                break;
            }
            if (hid_jp_expect(&j, ':') != 0) {
                rc = -1;
                break;
            }
            if (strcmp(key, "format_version") == 0) {
                int64_t iv;
                if (hid_jp_get_int(&j, &iv) != 0) {
                    rc = -1;
                    break;
                }
                if (iv != 1) {
                    hid_jp_fail(&j, "unsupported format_version");
                    rc = -1;
                    break;
                }
                have_format = 1;
            } else if (strcmp(key, "profile") == 0) {
                if (hid_jp_parse_profile(&j, out) != 0) {
                    rc = -1;
                    break;
                }
                have_profile = 1;
            } else if (strcmp(key, "$schema") == 0) {
                if (hid_jp_string(&j, NULL, 0) != 0) {
                    rc = -1;
                    break;
                }
            } else if (hid_jp_skip_value(&j, 0) != 0) {
                rc = -1;
                break;
            }
            if (hid_jp_peek(&j, &c) != 0) {
                rc = -1;
                break;
            }
            if (c == ',') {
                j.pos++;
                continue;
            }
            if (c == '}') {
                break;
            }
            hid_jp_fail(&j, "expected , or }");
            rc = -1;
            break;
        }
    }
    if (rc == 0) {
        j.pos++;
        hid_jp_ws(&j);
        if (j.pos != j.len) {
            hid_jp_fail(&j, "trailing characters");
            rc = -1;
        }
        if (!have_format) {
            hid_jp_fail(&j, "format_version missing");
            rc = -1;
        }
        if (!have_profile) {
            hid_jp_fail(&j, "profile object missing");
            rc = -1;
        }
    }
    if (rc != 0 || j.failed) {
        return -(int)MT_ERR_CONFIG;
    }
    return 0;
}
