/* mtb_json.c — minimal JSON parser (DOM) and deterministic JSON writer. */
#include "mtbake.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const char* mtb_jtype_name(MtbJType t) {
    switch (t) {
        case MTB_J_NULL: return "null";
        case MTB_J_BOOL: return "bool";
        case MTB_J_NUM: return "number";
        case MTB_J_STR: return "string";
        case MTB_J_ARR: return "array";
        case MTB_J_OBJ: return "object";
        default: return "?";
    }
}

typedef struct Parser {
    const char* s;
    size_t len;
    size_t pos;
    int depth;
    MtbErr* err;
    int failed;
} Parser;

static void p_fail(Parser* p, const char* msg) {
    if (p->failed) return;
    p->failed = 1;
    mtb_err_set(p->err, 1, "MT-E-FORMAT", "settings JSON: %s at byte %llu",
                msg, (unsigned long long)p->pos);
}

static void skip_ws(Parser* p) {
    while (p->pos < p->len) {
        char c = p->s[p->pos];
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r') p->pos++;
        else break;
    }
}

static MtbJVal* jnew(MtbJType t) {
    MtbJVal* v = (MtbJVal*)calloc(1, sizeof(MtbJVal));
    if (v) v->type = t;
    return v;
}

static int hexval(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static int parse_hex4(Parser* p, unsigned* out) {
    if (p->pos + 4 > p->len) { p_fail(p, "truncated \\u escape"); return 0; }
    unsigned v = 0;
    for (int i = 0; i < 4; i++) {
        int h = hexval(p->s[p->pos + (size_t)i]);
        if (h < 0) { p_fail(p, "invalid \\u escape"); return 0; }
        v = (v << 4) | (unsigned)h;
    }
    p->pos += 4;
    *out = v;
    return 1;
}

static int utf8_append(char** buf, size_t* len, size_t* cap, unsigned cp) {
    char tmp[4];
    size_t n = 0;
    if (cp <= 0x7Fu) {
        tmp[n++] = (char)cp;
    } else if (cp <= 0x7FFu) {
        tmp[n++] = (char)(0xC0u | (cp >> 6));
        tmp[n++] = (char)(0x80u | (cp & 0x3Fu));
    } else if (cp <= 0xFFFFu) {
        tmp[n++] = (char)(0xE0u | (cp >> 12));
        tmp[n++] = (char)(0x80u | ((cp >> 6) & 0x3Fu));
        tmp[n++] = (char)(0x80u | (cp & 0x3Fu));
    } else {
        tmp[n++] = (char)(0xF0u | (cp >> 18));
        tmp[n++] = (char)(0x80u | ((cp >> 12) & 0x3Fu));
        tmp[n++] = (char)(0x80u | ((cp >> 6) & 0x3Fu));
        tmp[n++] = (char)(0x80u | (cp & 0x3Fu));
    }
    if (*len + n + 1 > *cap) {
        size_t nc = (*cap) ? *cap * 2 : 32;
        while (nc < *len + n + 1) nc *= 2;
        char* nb = (char*)realloc(*buf, nc);
        if (!nb) return 0;
        *buf = nb;
        *cap = nc;
    }
    memcpy(*buf + *len, tmp, n);
    *len += n;
    (*buf)[*len] = '\0';
    return 1;
}

static char* parse_string_raw(Parser* p) {
    if (p->pos >= p->len || p->s[p->pos] != '"') { p_fail(p, "expected string"); return NULL; }
    p->pos++;
    char* buf = NULL;
    size_t len = 0, cap = 0;
    if (!utf8_append(&buf, &len, &cap, 0)) { /* ensure initial buffer */
        return NULL;
    }
    len = 0;
    buf[0] = '\0';
    while (p->pos < p->len) {
        unsigned char c = (unsigned char)p->s[p->pos++];
        if (c == '"') return buf;
        if (c < 0x20u) { p_fail(p, "control character in string"); free(buf); return NULL; }
        if (c == '\\') {
            if (p->pos >= p->len) { p_fail(p, "truncated escape"); free(buf); return NULL; }
            char e = p->s[p->pos++];
            unsigned cp = 0;
            int direct = 1;
            switch (e) {
                case '"': cp = '"'; break;
                case '\\': cp = '\\'; break;
                case '/': cp = '/'; break;
                case 'b': cp = '\b'; break;
                case 'f': cp = '\f'; break;
                case 'n': cp = '\n'; break;
                case 'r': cp = '\r'; break;
                case 't': cp = '\t'; break;
                case 'u': {
                    if (!parse_hex4(p, &cp)) { free(buf); return NULL; }
                    if (cp >= 0xD800u && cp <= 0xDBFFu) {
                        if (p->pos + 2 <= p->len && p->s[p->pos] == '\\' && p->s[p->pos + 1] == 'u') {
                            p->pos += 2;
                            unsigned lo = 0;
                            if (!parse_hex4(p, &lo)) { free(buf); return NULL; }
                            if (lo >= 0xDC00u && lo <= 0xDFFFu) {
                                cp = 0x10000u + ((cp - 0xD800u) << 10) + (lo - 0xDC00u);
                            } else {
                                p_fail(p, "invalid surrogate pair");
                                free(buf);
                                return NULL;
                            }
                        } else {
                            p_fail(p, "lone high surrogate");
                            free(buf);
                            return NULL;
                        }
                    } else if (cp >= 0xDC00u && cp <= 0xDFFFu) {
                        p_fail(p, "lone low surrogate");
                        free(buf);
                        return NULL;
                    }
                    direct = 0;
                    break;
                }
                default:
                    p_fail(p, "invalid escape sequence");
                    free(buf);
                    return NULL;
            }
            if (direct) {
                if (!utf8_append(&buf, &len, &cap, cp)) { free(buf); return NULL; }
            } else {
                if (!utf8_append(&buf, &len, &cap, cp)) { free(buf); return NULL; }
            }
        } else {
            if (len + 2 > cap) {
                size_t nc = cap ? cap * 2 : 32;
                while (nc < len + 2) nc *= 2;
                char* nb = (char*)realloc(buf, nc);
                if (!nb) { p_fail(p, "out of memory"); free(buf); return NULL; }
                buf = nb;
                cap = nc;
            }
            buf[len++] = (char)c;
            buf[len] = '\0';
        }
    }
    p_fail(p, "unterminated string");
    free(buf);
    return NULL;
}

static int parse_number(Parser* p, double* out) {
    size_t start = p->pos;
    int neg = 0;
    if (p->pos < p->len && p->s[p->pos] == '-') { neg = 1; p->pos++; }
    if (p->pos >= p->len) { p_fail(p, "invalid number"); return 0; }
    if (p->s[p->pos] == '0') {
        p->pos++;
        if (p->pos < p->len && p->s[p->pos] >= '0' && p->s[p->pos] <= '9') {
            p_fail(p, "leading zero in number");
            return 0;
        }
    } else if (p->s[p->pos] >= '1' && p->s[p->pos] <= '9') {
        while (p->pos < p->len && p->s[p->pos] >= '0' && p->s[p->pos] <= '9') p->pos++;
    } else {
        p_fail(p, "invalid number");
        return 0;
    }
    double mant = 0.0;
    int ndig = 0;
    int exp10 = 0;
    size_t ip_end = p->pos;
    for (size_t i = start + (size_t)neg; i < ip_end; i++) {
        if (ndig < 18) {
            mant = mant * 10.0 + (double)(p->s[i] - '0');
            ndig++;
        } else {
            exp10++;
        }
    }
    if (p->pos < p->len && p->s[p->pos] == '.') {
        p->pos++;
        if (p->pos >= p->len || p->s[p->pos] < '0' || p->s[p->pos] > '9') {
            p_fail(p, "invalid fraction");
            return 0;
        }
        while (p->pos < p->len && p->s[p->pos] >= '0' && p->s[p->pos] <= '9') {
            if (ndig < 18) {
                mant = mant * 10.0 + (double)(p->s[p->pos] - '0');
                ndig++;
                exp10--;
            }
            p->pos++;
        }
    }
    if (p->pos < p->len && (p->s[p->pos] == 'e' || p->s[p->pos] == 'E')) {
        p->pos++;
        int eneg = 0;
        if (p->pos < p->len && (p->s[p->pos] == '+' || p->s[p->pos] == '-')) {
            eneg = (p->s[p->pos] == '-');
            p->pos++;
        }
        if (p->pos >= p->len || p->s[p->pos] < '0' || p->s[p->pos] > '9') {
            p_fail(p, "invalid exponent");
            return 0;
        }
        int ev = 0;
        while (p->pos < p->len && p->s[p->pos] >= '0' && p->s[p->pos] <= '9') {
            if (ev < 100000) ev = ev * 10 + (p->s[p->pos] - '0');
            p->pos++;
        }
        if (eneg) ev = -ev;
        exp10 += ev;
    }
    if (exp10 > 308) {
        p_fail(p, "number out of range");
        return 0;
    }
    double val = mant;
    if (exp10 > 0) {
        for (int i = 0; i < exp10; i++) val *= 10.0;
    } else if (exp10 < 0) {
        if (exp10 < -308) val = 0.0;
        else for (int i = 0; i < -exp10; i++) val /= 10.0;
    }
    if (neg) val = -val;
    if (!(val == val) || val > 1.0e308 || val < -1.0e308) {
        p_fail(p, "number is not finite");
        return 0;
    }
    *out = val;
    return 1;
}

static MtbJVal* parse_value(Parser* p);

static int array_push(MtbJVal* arr, MtbJVal* item) {
    if (arr->count == arr->cap) {
        size_t nc = arr->cap ? arr->cap * 2 : 8;
        MtbJVal* ni = (MtbJVal*)realloc(arr->items, nc * sizeof(MtbJVal));
        if (!ni) return 0;
        arr->items = ni;
        arr->cap = nc;
    }
    arr->items[arr->count++] = *item;
    return 1;
}

static int obj_push(MtbJVal* obj, char* key, MtbJVal* item) {
    if (obj->count == obj->cap) {
        size_t nc = obj->cap ? obj->cap * 2 : 8;
        char** nk = (char**)realloc(obj->keys, nc * sizeof(char*));
        if (!nk) return 0;
        obj->keys = nk;
        MtbJVal* nv = (MtbJVal*)realloc(obj->vals, nc * sizeof(MtbJVal));
        if (!nv) return 0;
        obj->vals = nv;
        obj->cap = nc;
    }
    obj->keys[obj->count] = key;
    obj->vals[obj->count] = *item;
    obj->count++;
    return 1;
}

static int match_lit(Parser* p, const char* lit) {
    size_t n = strlen(lit);
    if (p->pos + n > p->len) return 0;
    if (memcmp(p->s + p->pos, lit, n) != 0) return 0;
    p->pos += n;
    return 1;
}

static MtbJVal* parse_value(Parser* p) {
    if (p->failed) return NULL;
    if (p->depth > 32) { p_fail(p, "nesting too deep"); return NULL; }
    skip_ws(p);
    if (p->pos >= p->len) { p_fail(p, "unexpected end of input"); return NULL; }
    char c = p->s[p->pos];
    if (c == '{') {
        p->pos++;
        p->depth++;
        MtbJVal* obj = jnew(MTB_J_OBJ);
        if (!obj) { p_fail(p, "out of memory"); return NULL; }
        skip_ws(p);
        if (p->pos < p->len && p->s[p->pos] == '}') {
            p->pos++;
            p->depth--;
            return obj;
        }
        for (;;) {
            skip_ws(p);
            char* key = parse_string_raw(p);
            if (!key) { mtb_json_free(obj); return NULL; }
            skip_ws(p);
            if (p->pos >= p->len || p->s[p->pos] != ':') {
                p_fail(p, "expected ':'");
                free(key);
                mtb_json_free(obj);
                return NULL;
            }
            p->pos++;
            MtbJVal* val = parse_value(p);
            if (!val) { free(key); mtb_json_free(obj); return NULL; }
            if (!obj_push(obj, key, val)) {
                p_fail(p, "out of memory");
                free(key);
                mtb_json_free(val);
                mtb_json_free(obj);
                return NULL;
            }
            free(val);
            skip_ws(p);
            if (p->pos < p->len && p->s[p->pos] == ',') { p->pos++; continue; }
            if (p->pos < p->len && p->s[p->pos] == '}') { p->pos++; break; }
            p_fail(p, "expected ',' or '}'");
            mtb_json_free(obj);
            return NULL;
        }
        p->depth--;
        return obj;
    }
    if (c == '[') {
        p->pos++;
        p->depth++;
        MtbJVal* arr = jnew(MTB_J_ARR);
        if (!arr) { p_fail(p, "out of memory"); return NULL; }
        skip_ws(p);
        if (p->pos < p->len && p->s[p->pos] == ']') {
            p->pos++;
            p->depth--;
            return arr;
        }
        for (;;) {
            MtbJVal* val = parse_value(p);
            if (!val) { mtb_json_free(arr); return NULL; }
            if (!array_push(arr, val)) {
                p_fail(p, "out of memory");
                mtb_json_free(val);
                mtb_json_free(arr);
                return NULL;
            }
            free(val);
            skip_ws(p);
            if (p->pos < p->len && p->s[p->pos] == ',') { p->pos++; continue; }
            if (p->pos < p->len && p->s[p->pos] == ']') { p->pos++; break; }
            p_fail(p, "expected ',' or ']'");
            mtb_json_free(arr);
            return NULL;
        }
        p->depth--;
        return arr;
    }
    if (c == '"') {
        char* str = parse_string_raw(p);
        if (!str) return NULL;
        MtbJVal* v = jnew(MTB_J_STR);
        if (!v) { free(str); p_fail(p, "out of memory"); return NULL; }
        v->str = str;
        return v;
    }
    if (c == '-' || (c >= '0' && c <= '9')) {
        double num = 0.0;
        if (!parse_number(p, &num)) return NULL;
        MtbJVal* v = jnew(MTB_J_NUM);
        if (!v) { p_fail(p, "out of memory"); return NULL; }
        v->num = num;
        return v;
    }
    if (match_lit(p, "true")) {
        MtbJVal* v = jnew(MTB_J_BOOL);
        if (!v) { p_fail(p, "out of memory"); return NULL; }
        v->bval = 1;
        return v;
    }
    if (match_lit(p, "false")) {
        MtbJVal* v = jnew(MTB_J_BOOL);
        if (!v) { p_fail(p, "out of memory"); return NULL; }
        v->bval = 0;
        return v;
    }
    if (match_lit(p, "null")) {
        MtbJVal* v = jnew(MTB_J_NULL);
        if (!v) { p_fail(p, "out of memory"); return NULL; }
        return v;
    }
    p_fail(p, "unexpected character");
    return NULL;
}

MtbJVal* mtb_json_parse(const char* data, size_t len, MtbErr* err) {
    Parser p;
    p.s = data;
    p.len = len;
    p.pos = 0;
    p.depth = 0;
    p.err = err;
    p.failed = 0;
    MtbJVal* root = parse_value(&p);
    if (!root) return NULL;
    skip_ws(&p);
    if (p.pos != p.len) {
        p_fail(&p, "trailing data after JSON value");
        mtb_json_free(root);
        return NULL;
    }
    return root;
}

static void json_free_contents(MtbJVal* v) {
    if (!v) return;
    if (v->type == MTB_J_STR) {
        free(v->str);
        v->str = NULL;
    } else if (v->type == MTB_J_ARR) {
        for (size_t i = 0; i < v->count; i++) json_free_contents(&v->items[i]);
        free(v->items);
        v->items = NULL;
        v->count = 0;
        v->cap = 0;
    } else if (v->type == MTB_J_OBJ) {
        for (size_t i = 0; i < v->count; i++) {
            free(v->keys[i]);
            json_free_contents(&v->vals[i]);
        }
        free(v->keys);
        free(v->vals);
        v->keys = NULL;
        v->vals = NULL;
        v->count = 0;
        v->cap = 0;
    }
}

void mtb_json_free(MtbJVal* v) {
    if (!v) return;
    json_free_contents(v);
    free(v);
}

const MtbJVal* mtb_json_obj_get(const MtbJVal* obj, const char* key) {
    if (!obj || obj->type != MTB_J_OBJ) return NULL;
    for (size_t i = 0; i < obj->count; i++) {
        if (strcmp(obj->keys[i], key) == 0) return &obj->vals[i];
    }
    return NULL;
}

/* -------------------------------------------------------------- JSON writer */

void mtb_jb_init(MtbJbuf* b) {
    b->data = NULL;
    b->len = 0;
    b->cap = 0;
    b->oom = 0;
}

void mtb_jb_free(MtbJbuf* b) {
    free(b->data);
    b->data = NULL;
    b->len = 0;
    b->cap = 0;
    b->oom = 0;
}

static int jb_reserve(MtbJbuf* b, size_t extra) {
    if (b->oom) return 0;
    size_t need = b->len + extra + 1;
    if (need <= b->cap) return 1;
    size_t nc = b->cap ? b->cap * 2 : 128;
    while (nc < need) {
        if (nc > (size_t)1 << 30) { b->oom = 1; return 0; }
        nc *= 2;
    }
    char* nd = (char*)realloc(b->data, nc);
    if (!nd) { b->oom = 1; return 0; }
    b->data = nd;
    b->cap = nc;
    return 1;
}

int mtb_jb_putn(MtbJbuf* b, const char* s, size_t n) {
    if (!jb_reserve(b, n)) return 0;
    if (n) memcpy(b->data + b->len, s, n);
    b->len += n;
    b->data[b->len] = '\0';
    return 1;
}

int mtb_jb_puts(MtbJbuf* b, const char* s) {
    return mtb_jb_putn(b, s, strlen(s));
}

int mtb_jb_putc(MtbJbuf* b, char c) {
    return mtb_jb_putn(b, &c, 1);
}

int mtb_jb_put_u64(MtbJbuf* b, uint64_t v) {
    char buf[32];
    int n = 0;
    do {
        buf[n++] = (char)('0' + (int)(v % 10u));
        v /= 10u;
    } while (v && n < (int)sizeof(buf));
    char out[32];
    for (int i = 0; i < n; i++) out[i] = buf[n - 1 - i];
    return mtb_jb_putn(b, out, (size_t)n);
}

int mtb_jb_put_int(MtbJbuf* b, long long v) {
    if (v < 0) {
        if (!mtb_jb_putc(b, '-')) return 0;
        unsigned long long u = (unsigned long long)(-(v + 1)) + 1ULL;
        return mtb_jb_put_u64(b, (uint64_t)u);
    }
    return mtb_jb_put_u64(b, (uint64_t)v);
}

int mtb_jb_put_hash(MtbJbuf* b, uint64_t h) {
    static const char* hex = "0123456789abcdef";
    char buf[20];
    buf[0] = '"';
    buf[1] = '0';
    buf[2] = 'x';
    for (int i = 0; i < 16; i++) {
        buf[3 + i] = hex[(h >> (60 - 4 * i)) & 0xFu];
    }
    buf[19] = '"';
    return mtb_jb_putn(b, buf, 20);
}

int mtb_jb_put_str(MtbJbuf* b, const char* s) {
    if (!s) s = "";
    if (!mtb_jb_putc(b, '"')) return 0;
    for (const unsigned char* p = (const unsigned char*)s; *p; p++) {
        unsigned char c = *p;
        if (c == '"' || c == '\\') {
            if (!mtb_jb_putc(b, '\\') || !mtb_jb_putc(b, (char)c)) return 0;
        } else if (c == '\b') {
            if (!mtb_jb_puts(b, "\\b")) return 0;
        } else if (c == '\f') {
            if (!mtb_jb_puts(b, "\\f")) return 0;
        } else if (c == '\n') {
            if (!mtb_jb_puts(b, "\\n")) return 0;
        } else if (c == '\r') {
            if (!mtb_jb_puts(b, "\\r")) return 0;
        } else if (c == '\t') {
            if (!mtb_jb_puts(b, "\\t")) return 0;
        } else if (c < 0x20u) {
            static const char* hex = "0123456789abcdef";
            char esc[6] = { '\\', 'u', '0', '0', hex[(c >> 4) & 0xF], hex[c & 0xF] };
            if (!mtb_jb_putn(b, esc, 6)) return 0;
        } else {
            if (!mtb_jb_putc(b, (char)c)) return 0;
        }
    }
    return mtb_jb_putc(b, '"');
}

static void fmt_r6(char out[48], double v, int force_decimal) {
    if (!(v == v) || v > 1.0e300 || v < -1.0e300) {
        memcpy(out, "0.0", 4);
        return;
    }
    int neg = v < 0.0;
    double a = neg ? -v : v;
    if (a == 0.0) {
        memcpy(out, force_decimal ? "0.0" : "0", force_decimal ? 4 : 2);
        return;
    }
    int e = 0;
    double t = a;
    while (t >= 10.0) { t /= 10.0; e++; }
    while (t < 1.0) { t *= 10.0; e--; }
    int decimals = 5 - e;
    if (decimals < 0) decimals = 0;
    if (decimals > 9) decimals = 9;
    double scale = 1.0;
    for (int i = 0; i < decimals; i++) scale *= 10.0;
    double scaled = a * scale;
    unsigned long long rounded = (unsigned long long)(scaled + 0.5);
    unsigned long long div = 1;
    for (int i = 0; i < decimals; i++) div *= 10ULL;
    unsigned long long ipart = rounded / div;
    unsigned long long frac = rounded % div;
    char ibuf[32];
    int il = 0;
    do {
        ibuf[il++] = (char)('0' + (int)(ipart % 10ULL));
        ipart /= 10ULL;
    } while (ipart && il < (int)sizeof(ibuf));
    char digits[64];
    int pos = 0;
    if (neg) digits[pos++] = '-';
    for (int i = il - 1; i >= 0; i--) digits[pos++] = ibuf[i];
    if (decimals > 0 || force_decimal) {
        digits[pos++] = '.';
        if (decimals == 0) {
            digits[pos++] = '0';
        } else {
            char fbuf[16];
            for (int i = decimals - 1; i >= 0; i--) {
                fbuf[i] = (char)('0' + (int)(frac % 10ULL));
                frac /= 10ULL;
            }
            int last = decimals - 1;
            while (last > 0 && fbuf[last] == '0') last--;
            for (int i = 0; i <= last; i++) digits[pos++] = fbuf[i];
        }
    }
    digits[pos] = '\0';
    if (digits[0] == '-' && digits[1] == '0' && (digits[2] == '\0' ||
        (digits[2] == '.' && digits[3] == '0' && digits[4] == '\0'))) {
        memcpy(out, force_decimal ? "0.0" : "0", force_decimal ? 4 : 2);
        return;
    }
    size_t n = (size_t)pos;
    if (n >= 48) n = 47;
    memcpy(out, digits, n);
    out[n] = '\0';
}

int mtb_jb_put_float_r6(MtbJbuf* b, float v, int force_decimal) {
    double d = (double)v;
    if (!mtb_f32_finite(v)) d = 0.0;
    char buf[48];
    fmt_r6(buf, d, force_decimal);
    return mtb_jb_puts(b, buf);
}
