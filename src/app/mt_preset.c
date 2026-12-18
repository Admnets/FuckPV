/* mt_preset.c — детерминированный загрузчик JSON-пресетов дрона в cp_desc.
 * Строгий минималистичный JSON-парсер (DOM на malloc, приложение не горячий путь):
 * объекты, массивы, числа (float/int), строки с escape/UTF-16 surrogate парами,
 * true/false/null, пробелы. Неизвестные/отсутствующие поля — ошибка с позицией.
 */
#include "mt_preset.h"

#include <float.h>
#include <limits.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define J_MAX_DEPTH 32u
#define J_MAX_NODES 200000u
#define J_MAX_MEMBERS 256u
#define J_MAX_STR 16384u
#define J_MAX_NUM_TOKEN 63u

typedef enum { J_NULL, J_BOOL, J_NUM, J_STR, J_ARR, J_OBJ } jtype;

typedef struct jval jval;

typedef struct {
    char* key;
    size_t key_len;
    size_t offset;
    jval* val;
} jmember;

struct jval {
    jtype type;
    size_t offset;
    union {
        int b;
        struct {
            const char* tok;
            size_t len;
            float f;
            int is_int;
        } num;
        struct {
            char* p;
            size_t len;
        } str;
        struct {
            jval** items;
            size_t count;
        } arr;
        struct {
            jmember* members;
            size_t count;
        } obj;
    } u;
};

static void jval_free(jval* v) {
    if (!v) return;
    if (v->type == J_STR) {
        free(v->u.str.p);
    } else if (v->type == J_ARR) {
        for (size_t i = 0; i < v->u.arr.count; i++) jval_free(v->u.arr.items[i]);
        free(v->u.arr.items);
    } else if (v->type == J_OBJ) {
        for (size_t i = 0; i < v->u.obj.count; i++) {
            free(v->u.obj.members[i].key);
            jval_free(v->u.obj.members[i].val);
        }
        free(v->u.obj.members);
    }
    free(v);
}

typedef struct {
    const char* s;
    size_t len;
    size_t pos;
    char* err;
    size_t err_cap;
    int failed;
    size_t nodes;
} jparse;

static int jp_digit(char c) { return c >= '0' && c <= '9'; }

static int jp_hexval(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static void jp_fail(jparse* p, size_t off, const char* msg) {
    if (p->failed) return;
    p->failed = 1;
    if (!p->err || p->err_cap == 0u) return;
    size_t line = 1u, col = 1u;
    size_t lim = off <= p->len ? off : p->len;
    for (size_t i = 0; i < lim; i++) {
        if (p->s[i] == '\n') {
            line++;
            col = 1u;
        } else {
            col++;
        }
    }
    snprintf(p->err, p->err_cap, "%s at offset %zu (line %zu, col %zu)", msg, off, line, col);
}

static void jp_ws(jparse* p) {
    while (p->pos < p->len) {
        char c = p->s[p->pos];
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
            p->pos++;
        } else {
            break;
        }
    }
}

static jval* jnew(jparse* p, jtype t, size_t off) {
    if (p->nodes >= J_MAX_NODES) {
        jp_fail(p, off, "JSON too complex (node limit)");
        return NULL;
    }
    jval* v = (jval*)calloc(1u, sizeof(*v));
    if (!v) {
        jp_fail(p, off, "out of memory");
        return NULL;
    }
    p->nodes++;
    v->type = t;
    v->offset = off;
    return v;
}

static int jp_hex4(jparse* p, uint32_t* out) {
    if (p->pos + 4u > p->len) {
        jp_fail(p, p->pos, "truncated \\u escape");
        return 0;
    }
    uint32_t v = 0u;
    for (int i = 0; i < 4; i++) {
        int h = jp_hexval(p->s[p->pos + (size_t)i]);
        if (h < 0) {
            jp_fail(p, p->pos + (size_t)i, "invalid \\u escape");
            return 0;
        }
        v = (v << 4) | (uint32_t)h;
    }
    p->pos += 4u;
    *out = v;
    return 1;
}

static char* jp_string(jparse* p, size_t* out_len) {
    if (p->pos >= p->len || p->s[p->pos] != '"') {
        jp_fail(p, p->pos, "expected string");
        return NULL;
    }
    size_t start = p->pos;
    p->pos++;
    size_t cap = 64u;
    char* buf = (char*)malloc(cap);
    if (!buf) {
        jp_fail(p, start, "out of memory");
        return NULL;
    }
    size_t n = 0u;
    for (;;) {
        if (p->pos >= p->len) {
            free(buf);
            jp_fail(p, p->pos, "unterminated string");
            return NULL;
        }
        unsigned char c = (unsigned char)p->s[p->pos++];
        if (c == '"') break;
        if (c < 0x20u) {
            free(buf);
            jp_fail(p, p->pos - 1u, "control character in string");
            return NULL;
        }
        unsigned char tmp[4];
        size_t tn = 0u;
        if (c == '\\') {
            if (p->pos >= p->len) {
                free(buf);
                jp_fail(p, p->pos, "unterminated escape");
                return NULL;
            }
            char e = p->s[p->pos++];
            if (e == '"' || e == '\\' || e == '/') {
                tmp[0] = (unsigned char)e;
                tn = 1u;
            } else if (e == 'b') {
                tmp[0] = '\b';
                tn = 1u;
            } else if (e == 'f') {
                tmp[0] = '\f';
                tn = 1u;
            } else if (e == 'n') {
                tmp[0] = '\n';
                tn = 1u;
            } else if (e == 'r') {
                tmp[0] = '\r';
                tn = 1u;
            } else if (e == 't') {
                tmp[0] = '\t';
                tn = 1u;
            } else if (e == 'u') {
                uint32_t cp = 0u;
                if (!jp_hex4(p, &cp)) {
                    free(buf);
                    return NULL;
                }
                if (cp >= 0xD800u && cp <= 0xDBFFu) {
                    if (p->pos + 2u > p->len || p->s[p->pos] != '\\' ||
                        p->s[p->pos + 1u] != 'u') {
                        free(buf);
                        jp_fail(p, p->pos, "unpaired high surrogate");
                        return NULL;
                    }
                    p->pos += 2u;
                    uint32_t lo = 0u;
                    if (!jp_hex4(p, &lo)) {
                        free(buf);
                        return NULL;
                    }
                    if (lo < 0xDC00u || lo > 0xDFFFu) {
                        free(buf);
                        jp_fail(p, p->pos, "invalid low surrogate");
                        return NULL;
                    }
                    cp = 0x10000u + ((cp - 0xD800u) << 10) + (lo - 0xDC00u);
                } else if (cp >= 0xDC00u && cp <= 0xDFFFu) {
                    free(buf);
                    jp_fail(p, p->pos, "unpaired low surrogate");
                    return NULL;
                }
                if (cp < 0x80u) {
                    tmp[0] = (unsigned char)cp;
                    tn = 1u;
                } else if (cp < 0x800u) {
                    tmp[0] = (unsigned char)(0xC0u | (cp >> 6));
                    tmp[1] = (unsigned char)(0x80u | (cp & 0x3Fu));
                    tn = 2u;
                } else if (cp < 0x10000u) {
                    tmp[0] = (unsigned char)(0xE0u | (cp >> 12));
                    tmp[1] = (unsigned char)(0x80u | ((cp >> 6) & 0x3Fu));
                    tmp[2] = (unsigned char)(0x80u | (cp & 0x3Fu));
                    tn = 3u;
                } else {
                    tmp[0] = (unsigned char)(0xF0u | (cp >> 18));
                    tmp[1] = (unsigned char)(0x80u | ((cp >> 12) & 0x3Fu));
                    tmp[2] = (unsigned char)(0x80u | ((cp >> 6) & 0x3Fu));
                    tmp[3] = (unsigned char)(0x80u | (cp & 0x3Fu));
                    tn = 4u;
                }
            } else {
                free(buf);
                jp_fail(p, p->pos - 1u, "invalid escape sequence");
                return NULL;
            }
        } else {
            tmp[0] = c;
            tn = 1u;
        }
        if (n + tn > J_MAX_STR) {
            free(buf);
            jp_fail(p, start, "string too long");
            return NULL;
        }
        if (n + tn + 1u > cap) {
            size_t ncap = cap;
            while (n + tn + 1u > ncap) ncap *= 2u;
            char* nb = (char*)realloc(buf, ncap);
            if (!nb) {
                free(buf);
                jp_fail(p, start, "out of memory");
                return NULL;
            }
            buf = nb;
            cap = ncap;
        }
        memcpy(buf + n, tmp, tn);
        n += tn;
    }
    buf[n] = '\0';
    if (out_len) *out_len = n;
    return buf;
}

static jval* jp_value(jparse* p, unsigned depth);

static jval* jp_number(jparse* p) {
    size_t start = p->pos;
    size_t i = p->pos;
    if (i < p->len && p->s[i] == '-') i++;
    if (i >= p->len) {
        jp_fail(p, i, "invalid number");
        return NULL;
    }
    if (p->s[i] == '0') {
        i++;
        if (i < p->len && jp_digit(p->s[i])) {
            jp_fail(p, i, "leading zero in number");
            return NULL;
        }
    } else if (p->s[i] >= '1' && p->s[i] <= '9') {
        while (i < p->len && jp_digit(p->s[i])) i++;
    } else {
        jp_fail(p, i, "invalid number");
        return NULL;
    }
    int is_int = 1;
    if (i < p->len && p->s[i] == '.') {
        is_int = 0;
        i++;
        if (i >= p->len || !jp_digit(p->s[i])) {
            jp_fail(p, i, "invalid fraction in number");
            return NULL;
        }
        while (i < p->len && jp_digit(p->s[i])) i++;
    }
    if (i < p->len && (p->s[i] == 'e' || p->s[i] == 'E')) {
        is_int = 0;
        i++;
        if (i < p->len && (p->s[i] == '+' || p->s[i] == '-')) i++;
        if (i >= p->len || !jp_digit(p->s[i])) {
            jp_fail(p, i, "invalid exponent in number");
            return NULL;
        }
        while (i < p->len && jp_digit(p->s[i])) i++;
    }
    size_t n = i - start;
    if (n > J_MAX_NUM_TOKEN) {
        jp_fail(p, start, "number token too long");
        return NULL;
    }
    char tmp[J_MAX_NUM_TOKEN + 1u];
    memcpy(tmp, p->s + start, n);
    tmp[n] = '\0';
    char* end = NULL;
    float f = strtof(tmp, &end);
    if (!end || (size_t)(end - tmp) != n) {
        jp_fail(p, start, "invalid number");
        return NULL;
    }
    if (!(f == f) || f > FLT_MAX || f < -FLT_MAX) {
        jp_fail(p, start, "number out of float range");
        return NULL;
    }
    jval* v = jnew(p, J_NUM, start);
    if (!v) return NULL;
    v->u.num.tok = p->s + start;
    v->u.num.len = n;
    v->u.num.f = f;
    v->u.num.is_int = is_int;
    p->pos = i;
    return v;
}

static jval* jp_array(jparse* p, unsigned depth) {
    size_t start = p->pos;
    jval* v = jnew(p, J_ARR, start);
    if (!v) return NULL;
    p->pos++;
    jp_ws(p);
    if (p->pos < p->len && p->s[p->pos] == ']') {
        p->pos++;
        return v;
    }
    size_t cap = 0u;
    for (;;) {
        jval* item = jp_value(p, depth + 1u);
        if (!item) {
            jval_free(v);
            return NULL;
        }
        if (v->u.arr.count >= J_MAX_MEMBERS) {
            jp_fail(p, start, "array too long");
            jval_free(item);
            jval_free(v);
            return NULL;
        }
        if (v->u.arr.count == cap) {
            size_t ncap = cap ? cap * 2u : 8u;
            if (ncap > J_MAX_MEMBERS) ncap = J_MAX_MEMBERS;
            jval** ni = (jval**)realloc(v->u.arr.items, ncap * sizeof(*ni));
            if (!ni) {
                jp_fail(p, start, "out of memory");
                jval_free(item);
                jval_free(v);
                return NULL;
            }
            v->u.arr.items = ni;
            cap = ncap;
        }
        v->u.arr.items[v->u.arr.count++] = item;
        jp_ws(p);
        if (p->pos < p->len && p->s[p->pos] == ',') {
            p->pos++;
            continue;
        }
        if (p->pos < p->len && p->s[p->pos] == ']') {
            p->pos++;
            return v;
        }
        jp_fail(p, p->pos, "expected ',' or ']'");
        jval_free(v);
        return NULL;
    }
}

static jval* jp_object(jparse* p, unsigned depth) {
    size_t start = p->pos;
    jval* v = jnew(p, J_OBJ, start);
    if (!v) return NULL;
    p->pos++;
    jp_ws(p);
    if (p->pos < p->len && p->s[p->pos] == '}') {
        p->pos++;
        return v;
    }
    size_t cap = 0u;
    for (;;) {
        jp_ws(p);
        if (p->pos >= p->len || p->s[p->pos] != '"') {
            jp_fail(p, p->pos, "expected object key string");
            jval_free(v);
            return NULL;
        }
        size_t koff = p->pos;
        size_t klen = 0u;
        char* key = jp_string(p, &klen);
        if (!key) {
            jval_free(v);
            return NULL;
        }
        for (size_t i = 0; i < v->u.obj.count; i++) {
            if (v->u.obj.members[i].key_len == klen &&
                memcmp(v->u.obj.members[i].key, key, klen) == 0) {
                jp_fail(p, koff, "duplicate object key");
                free(key);
                jval_free(v);
                return NULL;
            }
        }
        jp_ws(p);
        if (p->pos >= p->len || p->s[p->pos] != ':') {
            jp_fail(p, p->pos, "expected ':' after object key");
            free(key);
            jval_free(v);
            return NULL;
        }
        p->pos++;
        jval* val = jp_value(p, depth + 1u);
        if (!val) {
            free(key);
            jval_free(v);
            return NULL;
        }
        if (v->u.obj.count >= J_MAX_MEMBERS) {
            jp_fail(p, koff, "too many object members");
            free(key);
            jval_free(val);
            jval_free(v);
            return NULL;
        }
        if (v->u.obj.count == cap) {
            size_t ncap = cap ? cap * 2u : 8u;
            if (ncap > J_MAX_MEMBERS) ncap = J_MAX_MEMBERS;
            jmember* nm = (jmember*)realloc(v->u.obj.members, ncap * sizeof(*nm));
            if (!nm) {
                jp_fail(p, koff, "out of memory");
                free(key);
                jval_free(val);
                jval_free(v);
                return NULL;
            }
            v->u.obj.members = nm;
            cap = ncap;
        }
        jmember* mm = &v->u.obj.members[v->u.obj.count++];
        mm->key = key;
        mm->key_len = klen;
        mm->offset = koff;
        mm->val = val;
        jp_ws(p);
        if (p->pos < p->len && p->s[p->pos] == ',') {
            p->pos++;
            continue;
        }
        if (p->pos < p->len && p->s[p->pos] == '}') {
            p->pos++;
            return v;
        }
        jp_fail(p, p->pos, "expected ',' or '}'");
        jval_free(v);
        return NULL;
    }
}

static jval* jp_value(jparse* p, unsigned depth) {
    if (depth > J_MAX_DEPTH) {
        jp_fail(p, p->pos, "nesting too deep");
        return NULL;
    }
    jp_ws(p);
    if (p->pos >= p->len) {
        jp_fail(p, p->pos, "unexpected end of input");
        return NULL;
    }
    char c = p->s[p->pos];
    if (c == '{') return jp_object(p, depth);
    if (c == '[') return jp_array(p, depth);
    if (c == '"') {
        size_t start = p->pos;
        size_t slen = 0u;
        char* s = jp_string(p, &slen);
        if (!s) return NULL;
        jval* v = jnew(p, J_STR, start);
        if (!v) {
            free(s);
            return NULL;
        }
        v->u.str.p = s;
        v->u.str.len = slen;
        return v;
    }
    if (c == '-' || jp_digit(c)) return jp_number(p);
    if (c == 't' && p->pos + 4u <= p->len && memcmp(p->s + p->pos, "true", 4u) == 0) {
        jval* v = jnew(p, J_BOOL, p->pos);
        if (!v) return NULL;
        v->u.b = 1;
        p->pos += 4u;
        return v;
    }
    if (c == 'f' && p->pos + 5u <= p->len && memcmp(p->s + p->pos, "false", 5u) == 0) {
        jval* v = jnew(p, J_BOOL, p->pos);
        if (!v) return NULL;
        v->u.b = 0;
        p->pos += 5u;
        return v;
    }
    if (c == 'n' && p->pos + 4u <= p->len && memcmp(p->s + p->pos, "null", 4u) == 0) {
        jval* v = jnew(p, J_NULL, p->pos);
        if (!v) return NULL;
        p->pos += 4u;
        return v;
    }
    jp_fail(p, p->pos, "unexpected character");
    return NULL;
}

static jval* jp_parse(const char* s, size_t len, char* err, size_t err_cap, jparse* p) {
    memset(p, 0, sizeof(*p));
    p->s = s;
    p->len = len;
    p->err = err;
    p->err_cap = err_cap;
    if (err && err_cap) err[0] = '\0';
    jval* root = jp_value(p, 0u);
    if (!root) return NULL;
    jp_ws(p);
    if (p->pos != p->len) {
        jp_fail(p, p->pos, "trailing characters after JSON value");
        jval_free(root);
        return NULL;
    }
    return root;
}

/* ------------------------------------------------------------------ */
/* 2. Маппинг JSON DOM -> cp_desc                                      */
/* ------------------------------------------------------------------ */

typedef struct {
    const char* src;
    size_t len;
    char* err;
    size_t err_cap;
    int failed;
} mctx;

static void m_fail_at(mctx* m, size_t off, const char* msg) {
    if (m->failed) return;
    m->failed = 1;
    if (!m->err || m->err_cap == 0u) return;
    if (!msg) msg = "invalid preset";
    size_t line = 1u, col = 1u;
    size_t lim = off <= m->len ? off : m->len;
    for (size_t i = 0; i < lim; i++) {
        if (m->src[i] == '\n') {
            line++;
            col = 1u;
        } else {
            col++;
        }
    }
    snprintf(m->err, m->err_cap, "%s at offset %zu (line %zu, col %zu)", msg, off, line, col);
}

static void m_failf(mctx* m, const jval* v, const char* fmt, ...) {
    if (m->failed) return;
    char buf[200];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    m_fail_at(m, v ? v->offset : 0u, buf);
}

static int str_eq(const char* p, size_t len, const char* lit) {
    size_t n = strlen(lit);
    return len == n && memcmp(p, lit, n) == 0;
}

static int parse_i64(const char* t, size_t n, long long* out) {
    if (n == 0u || n > 19u) return 0;
    size_t i = 0u;
    int neg = 0;
    if (t[0] == '-') {
        neg = 1;
        i = 1u;
        if (n == 1u) return 0;
    }
    unsigned long long acc = 0u;
    for (; i < n; i++) {
        if (t[i] < '0' || t[i] > '9') return 0;
        unsigned d = (unsigned)(t[i] - '0');
        if (acc > (0x7fffffffffffffffULL - d) / 10u) return 0;
        acc = acc * 10u + d;
    }
    *out = neg ? -(long long)acc : (long long)acc;
    return 1;
}

static const jval* obj_get(const jval* o, const char* key) {
    size_t klen = strlen(key);
    for (size_t i = 0; i < o->u.obj.count; i++) {
        if (o->u.obj.members[i].key_len == klen &&
            memcmp(o->u.obj.members[i].key, key, klen) == 0) {
            return o->u.obj.members[i].val;
        }
    }
    return NULL;
}

static const jval* req_mem(mctx* m, const jval* o, const char* key) {
    const jval* v = obj_get(o, key);
    if (!v) m_failf(m, o, "missing required field '%s'", key);
    return v;
}

static int get_f32(mctx* m, const jval* o, const char* key, int required, float* out) {
    const jval* v = required ? req_mem(m, o, key) : obj_get(o, key);
    if (!v) return required ? 0 : 1;
    if (v->type != J_NUM) {
        m_failf(m, v, "field '%s' must be a number", key);
        return 0;
    }
    *out = v->u.num.f;
    return 1;
}

static int get_i64(mctx* m, const jval* o, const char* key, int required,
                   long long lo, long long hi, long long* out) {
    const jval* v = required ? req_mem(m, o, key) : obj_get(o, key);
    if (!v) return required ? 0 : 1;
    if (v->type != J_NUM || !v->u.num.is_int) {
        m_failf(m, v, "field '%s' must be an integer", key);
        return 0;
    }
    long long iv = 0;
    if (!parse_i64(v->u.num.tok, v->u.num.len, &iv)) {
        m_failf(m, v, "field '%s' integer out of range", key);
        return 0;
    }
    if (iv < lo || iv > hi) {
        m_failf(m, v, "field '%s' out of range [%lld, %lld]", key, lo, hi);
        return 0;
    }
    *out = iv;
    return 1;
}

static int get_flag01(mctx* m, const jval* o, const char* key, int required, uint8_t* out) {
    const jval* v = required ? req_mem(m, o, key) : obj_get(o, key);
    if (!v) return required ? 0 : 1;
    if (v->type == J_BOOL) {
        *out = v->u.b ? 1u : 0u;
        return 1;
    }
    if (v->type == J_NUM && v->u.num.is_int) {
        long long iv = 0;
        if (parse_i64(v->u.num.tok, v->u.num.len, &iv) && (iv == 0 || iv == 1)) {
            *out = (uint8_t)iv;
            return 1;
        }
    }
    m_failf(m, v, "field '%s' must be 0, 1 or boolean", key);
    return 0;
}

static int get_str(mctx* m, const jval* o, const char* key, int required,
                   const char** out, size_t* out_len) {
    const jval* v = required ? req_mem(m, o, key) : obj_get(o, key);
    if (!v) return required ? 0 : 1;
    if (v->type != J_STR) {
        m_failf(m, v, "field '%s' must be a string", key);
        return 0;
    }
    if (out) *out = v->u.str.p;
    if (out_len) *out_len = v->u.str.len;
    return 1;
}

static int get_obj(mctx* m, const jval* o, const char* key, int required,
                   const jval** out) {
    const jval* v = required ? req_mem(m, o, key) : obj_get(o, key);
    if (!v) return required ? 0 : 1;
    if (v->type != J_OBJ) {
        m_failf(m, v, "field '%s' must be an object", key);
        return 0;
    }
    *out = v;
    return 1;
}

static int get_f32_vec(mctx* m, const jval* o, const char* key, int required,
                       float* out, size_t n) {
    const jval* v = required ? req_mem(m, o, key) : obj_get(o, key);
    if (!v) return required ? 0 : 1;
    if (v->type != J_ARR || v->u.arr.count != n) {
        m_failf(m, v, "field '%s' must be an array of %zu numbers", key, n);
        return 0;
    }
    for (size_t i = 0; i < n; i++) {
        const jval* e = v->u.arr.items[i];
        if (!e || e->type != J_NUM) {
            m_failf(m, e ? e : v, "field '%s[%zu]' must be a number", key, i);
            return 0;
        }
        out[i] = e->u.num.f;
    }
    return 1;
}

static int get_f32_mat4x3(mctx* m, const jval* o, const char* key, float out[4][3]) {
    const jval* v = req_mem(m, o, key);
    if (!v) return 0;
    if (v->type != J_ARR || v->u.arr.count != 4u) {
        m_failf(m, v, "field '%s' must be an array of 4 arrays of 3 numbers", key);
        return 0;
    }
    for (size_t i = 0; i < 4u; i++) {
        const jval* row = v->u.arr.items[i];
        if (!row || row->type != J_ARR || row->u.arr.count != 3u) {
            m_failf(m, row ? row : v,
                    "field '%s[%zu]' must be an array of 3 numbers", key, i);
            return 0;
        }
        for (size_t k = 0; k < 3u; k++) {
            const jval* e = row->u.arr.items[k];
            if (!e || e->type != J_NUM) {
                m_failf(m, e ? e : row, "field '%s[%zu][%zu]' must be a number",
                        key, i, k);
                return 0;
            }
            out[i][k] = e->u.num.f;
        }
    }
    return 1;
}

/* Невырожденность spin_dir для quad X (ADR-024): 4 значения ±1, диагональные
 * пары совпадают (FR==RL, FL==RR) и противоположны (FR==-FL). Канон
 * {+1,+1,-1,-1} даёт линейно независимые строки roll/pitch/yaw микшера. */
static int validate_spin_dir(mctx* m, const jval* o, const float s[4]) {
    for (int i = 0; i < 4; i++) {
        if (!(s[i] == 1.0f || s[i] == -1.0f)) {
            m_failf(m, o, "field 'spin_dir[%d]' must be +1 or -1", i);
            return 0;
        }
    }
    if (!(s[0] == s[1] && s[2] == s[3] && s[0] == -s[2])) {
        m_failf(m, o,
                "field 'spin_dir' is degenerate: diagonal pairs must match and be opposite "
                "(canon quad X {+1,+1,-1,-1}, ADR-024)");
        return 0;
    }
    return 1;
}

static int get_u64_opt(mctx* m, const jval* o, const char* key, uint64_t* out) {
    const jval* v = obj_get(o, key);
    if (!v) return 1;
    if (v->type != J_NUM || !v->u.num.is_int) {
        m_failf(m, v, "field '%s' must be a non-negative integer", key);
        return 0;
    }
    const char* t = v->u.num.tok;
    size_t n = v->u.num.len;
    if (n == 0u || t[0] == '-') {
        m_failf(m, v, "field '%s' must be a non-negative integer", key);
        return 0;
    }
    uint64_t acc = 0u;
    for (size_t i = 0; i < n; i++) {
        if (t[i] < '0' || t[i] > '9') {
            m_failf(m, v, "field '%s' must be a non-negative integer", key);
            return 0;
        }
        unsigned d = (unsigned)(t[i] - '0');
        if (acc > (UINT64_MAX - d) / 10u) {
            m_failf(m, v, "field '%s' integer out of range", key);
            return 0;
        }
        acc = acc * 10u + d;
    }
    *out = acc;
    return 1;
}

static int check_known_keys(mctx* m, const jval* o, const char* const* keys,
                            size_t nkeys) {
    if (m->failed) return 0;
    for (size_t i = 0; i < o->u.obj.count; i++) {
        const jmember* mm = &o->u.obj.members[i];
        int ok = 0;
        for (size_t k = 0; k < nkeys; k++) {
            if (str_eq(mm->key, mm->key_len, keys[k])) {
                ok = 1;
                break;
            }
        }
        if (!ok) {
            m_failf(m, mm->val, "unknown field '%s'", mm->key);
            return 0;
        }
    }
    return 1;
}

/* --- T-082: опциональный объект "video_link" (VTX/антенны) ---------------- */

static const char* const VIDEO_LINK_KEYS[] = {
    "freq_mhz", "tx_power_dbm", "tx_gain_dbi", "rx_gain_dbi", "cable_loss_db",
    "rx_noise_figure_db", "rx_bandwidth_mhz", "snr_usable_db", "pol_loss_linear_db",
    "multipath_gain", "range_scale", "fresnel_samples"
};

static int get_vl_f32(mctx* m, const jval* o, const char* key, float lo, float hi,
                      float* out) {
    float v = 0.0f;
    if (!get_f32(m, o, key, 1, &v)) return 0;
    if (!(v >= lo && v <= hi)) {
        m_failf(m, o, "field '%s' out of range [%g, %g]", key, (double)lo, (double)hi);
        return 0;
    }
    *out = v;
    return 1;
}

static int map_video_link_obj(mctx* m, const jval* o, mt_preset_video_link* out) {
    memset(out, 0, sizeof(*out));
    if (!o || o->type != J_OBJ) {
        m_failf(m, o, "field 'video_link' must be an object");
        return 0;
    }
    long long iv = 0;
    if (!get_vl_f32(m, o, "freq_mhz", 5000.0f, 6000.0f, &out->freq_mhz)) return 0;
    if (!get_vl_f32(m, o, "tx_power_dbm", -10.0f, 40.0f, &out->tx_power_dbm)) return 0;
    if (!get_vl_f32(m, o, "tx_gain_dbi", 0.0f, 12.0f, &out->tx_gain_dbi)) return 0;
    if (!get_vl_f32(m, o, "rx_gain_dbi", 0.0f, 12.0f, &out->rx_gain_dbi)) return 0;
    if (!get_vl_f32(m, o, "cable_loss_db", 0.0f, 10.0f, &out->cable_loss_db)) return 0;
    if (!get_vl_f32(m, o, "rx_noise_figure_db", 0.0f, 15.0f, &out->rx_noise_figure_db))
        return 0;
    if (!get_vl_f32(m, o, "rx_bandwidth_mhz", 1.0f, 40.0f, &out->rx_bandwidth_mhz))
        return 0;
    if (!get_vl_f32(m, o, "snr_usable_db", 0.0f, 30.0f, &out->snr_usable_db)) return 0;
    if (!get_vl_f32(m, o, "pol_loss_linear_db", 0.0f, 12.0f, &out->pol_loss_linear_db))
        return 0;
    if (!get_vl_f32(m, o, "multipath_gain", 0.0f, 1.0f, &out->multipath_gain)) return 0;
    if (!get_vl_f32(m, o, "range_scale", 0.05f, 2.0f, &out->range_scale)) return 0;
    if (!get_i64(m, o, "fresnel_samples", 1, 0, 4, &iv)) return 0;
    out->fresnel_samples = (int)iv;
    return check_known_keys(m, o, VIDEO_LINK_KEYS,
                            sizeof(VIDEO_LINK_KEYS) / sizeof(VIDEO_LINK_KEYS[0]));
}

static const char* const BATTERY_KEYS[] = {
    "chemistry", "chemistry_id", "cells_series", "cells_parallel", "flags",
    "cap_ah_cell", "ocv_v", "r0_ohm", "r1_ohm", "c1_f", "r2_ohm", "c2_f",
    "r_harness_ohm", "peukert_p", "c_rate_max", "c_rate_burst", "v_cutoff_cell",
    "v_min_cell", "mass_kg", "cp_j_per_kgk", "r_th_cell_k_per_w", "temp_init_c",
    "temp_max_c", "deg_cycles", "deg_rate", "ocv_hyst_v", "temp_coeff_r",
    "e_act_r_j_per_mol"
};

static int map_battery(mctx* m, const jval* o, pt_battery_desc* b) {
    memset(b, 0, sizeof(*b));
    long long iv = 0;
    if (!get_i64(m, o, "chemistry_id", 1, 0, 2, &iv)) return 0;
    b->chemistry = (uint8_t)iv;
    const char* cs = NULL;
    size_t cs_len = 0;
    if (!get_str(m, o, "chemistry", 0, &cs, &cs_len)) return 0;
    if (cs) {
        long long want = -1;
        if (str_eq(cs, cs_len, "lipo")) want = 0;
        else if (str_eq(cs, cs_len, "lihv")) want = 1;
        else if (str_eq(cs, cs_len, "liion")) want = 2;
        if (want < 0) {
            m_failf(m, o, "field 'chemistry' must be lipo, lihv or liion");
            return 0;
        }
        if (want != iv) {
            m_failf(m, o, "field 'chemistry' does not match 'chemistry_id'");
            return 0;
        }
    }
    if (!get_i64(m, o, "cells_series", 1, 1, PT_MAX_CELLS_SERIES, &iv)) return 0;
    b->cells_series = (uint8_t)iv;
    if (!get_i64(m, o, "cells_parallel", 1, 1, PT_MAX_CELLS_PARALLEL, &iv)) return 0;
    b->cells_parallel = (uint8_t)iv;
    if (!get_i64(m, o, "flags", 1, 0, 65535, &iv)) return 0;
    b->flags = (uint16_t)iv;
    if (!get_f32(m, o, "cap_ah_cell", 1, &b->cap_ah_cell)) return 0;
    if (!get_f32_vec(m, o, "ocv_v", 1, b->ocv_v, PT_OCV_POINTS)) return 0;
    if (!get_f32(m, o, "r0_ohm", 1, &b->r0_ohm)) return 0;
    if (!get_f32(m, o, "r1_ohm", 1, &b->r1_ohm)) return 0;
    if (!get_f32(m, o, "c1_f", 1, &b->c1_f)) return 0;
    if (!get_f32(m, o, "r2_ohm", 1, &b->r2_ohm)) return 0;
    if (!get_f32(m, o, "c2_f", 1, &b->c2_f)) return 0;
    if (!get_f32(m, o, "r_harness_ohm", 1, &b->r_harness_ohm)) return 0;
    if (!get_f32(m, o, "peukert_p", 1, &b->peukert_p)) return 0;
    if (!get_f32(m, o, "c_rate_max", 1, &b->c_rate_max)) return 0;
    if (!get_f32(m, o, "c_rate_burst", 1, &b->c_rate_burst)) return 0;
    if (!get_f32(m, o, "v_cutoff_cell", 1, &b->v_cutoff_cell)) return 0;
    if (!get_f32(m, o, "v_min_cell", 1, &b->v_min_cell)) return 0;
    if (!get_f32(m, o, "mass_kg", 1, &b->mass_kg)) return 0;
    if (!get_f32(m, o, "cp_j_per_kgk", 1, &b->cp_j_per_kgk)) return 0;
    if (!get_f32(m, o, "r_th_cell_k_per_w", 1, &b->r_th_cell_k_per_w)) return 0;
    if (!get_f32(m, o, "temp_init_c", 1, &b->temp_init_c)) return 0;
    if (!get_f32(m, o, "temp_max_c", 1, &b->temp_max_c)) return 0;
    if (!get_f32(m, o, "deg_cycles", 1, &b->deg_cycles)) return 0;
    if (!get_f32(m, o, "deg_rate", 1, &b->deg_rate)) return 0;
    if (!get_f32(m, o, "ocv_hyst_v", 1, &b->ocv_hyst_v)) return 0;
    if (!get_f32(m, o, "temp_coeff_r", 1, &b->temp_coeff_r)) return 0;
    if (!get_f32(m, o, "e_act_r_j_per_mol", 1, &b->e_act_r_j_per_mol)) return 0;
    return check_known_keys(m, o, BATTERY_KEYS, sizeof(BATTERY_KEYS) / sizeof(BATTERY_KEYS[0]));
}

static const char* const BODY_KEYS[] = {
    "arm_len_m", "motor_order", "arm_pos_m", "thrust_axis", "spin_dir", "dry_mass_kg",
    "battery_mass_kg", "inertia_kgm2", "inertia_source", "inertia_offdiag",
    "aero_cp_from_cg_m", "drag_area_m2", "k_wash", "k_interference", "propwash_gain",
    "vrs_gain", "ground_effect_enable", "ground_effect_max", "ground_h_min_frac",
    "gravity_m_s2", "rho_kg_m3", "ground_y_m", "max_speed_m_s", "max_rate_rad_s",
    "body_radius_m", "body_half_len_m", "prop_radius_m", "prop_hit_radius_m",
    "collision_mask", "crash_energy_j", "prop_crash_energy_j", "crash_time_s",
    "contact_slop_m", "contact_baumgarte", "contact_iterations", "auto_respawn"
};

static int map_body(mctx* m, const jval* o, cb_desc* b) {
    memset(b, 0, sizeof(*b));
    float arm_len = 0.0f;
    if (!get_f32(m, o, "arm_len_m", 1, &arm_len)) return 0;
    if (!(arm_len > 0.0f)) {
        m_failf(m, o, "field 'arm_len_m' must be > 0");
        return 0;
    }
    const char* mo = NULL;
    size_t mo_len = 0;
    if (!get_str(m, o, "motor_order", 1, &mo, &mo_len)) return 0;
    if (!str_eq(mo, mo_len, "FR,RL,FL,RR")) {
        m_failf(m, o, "field 'motor_order' must be \"FR,RL,FL,RR\"");
        return 0;
    }
    if (!get_f32_mat4x3(m, o, "arm_pos_m", b->arm_pos_m)) return 0;
    if (!get_f32_vec(m, o, "thrust_axis", 1, b->thrust_axis, 3u)) return 0;
    if (!get_f32_vec(m, o, "spin_dir", 1, b->spin_dir, 4u)) return 0;
    if (!validate_spin_dir(m, o, b->spin_dir)) return 0;
    if (!get_f32(m, o, "dry_mass_kg", 1, &b->dry_mass_kg)) return 0;
    if (!get_f32(m, o, "battery_mass_kg", 1, &b->battery_mass_kg)) return 0;
    if (!get_f32_vec(m, o, "inertia_kgm2", 1, b->inertia_kgm2, 3u)) return 0;
    const char* meta = NULL;
    if (!get_str(m, o, "inertia_source", 0, &meta, NULL)) return 0;
    if (!get_f32_vec(m, o, "inertia_offdiag", 1, b->inertia_offdiag, 3u)) return 0;
    float cp[3];
    if (!get_f32_vec(m, o, "aero_cp_from_cg_m", 1, cp, 3u)) return 0;
    b->aero_cp_from_cg_m.x = cp[0];
    b->aero_cp_from_cg_m.y = cp[1];
    b->aero_cp_from_cg_m.z = cp[2];
    if (!get_f32_vec(m, o, "drag_area_m2", 1, b->drag_area_m2, 3u)) return 0;
    if (!get_f32(m, o, "k_wash", 1, &b->k_wash)) return 0;
    if (!get_f32(m, o, "k_interference", 1, &b->k_interference)) return 0;
    if (!get_f32(m, o, "propwash_gain", 1, &b->propwash_gain)) return 0;
    if (!get_f32(m, o, "vrs_gain", 1, &b->vrs_gain)) return 0;
    uint8_t ge_en = 1u;
    if (!get_flag01(m, o, "ground_effect_enable", 0, &ge_en)) return 0;
    if (!get_f32(m, o, "ground_effect_max", 1, &b->ground_effect_max)) return 0;
    if (ge_en == 0u) b->ground_effect_max = 1.0f;
    if (!get_f32(m, o, "ground_h_min_frac", 1, &b->ground_h_min_frac)) return 0;
    if (!get_f32(m, o, "gravity_m_s2", 1, &b->gravity_m_s2)) return 0;
    if (!get_f32(m, o, "rho_kg_m3", 1, &b->rho_kg_m3)) return 0;
    if (!get_f32(m, o, "ground_y_m", 1, &b->ground_y_m)) return 0;
    if (!get_f32(m, o, "max_speed_m_s", 1, &b->max_speed_m_s)) return 0;
    if (!get_f32(m, o, "max_rate_rad_s", 1, &b->max_rate_rad_s)) return 0;
    if (!get_f32(m, o, "body_radius_m", 1, &b->body_radius_m)) return 0;
    if (!get_f32(m, o, "body_half_len_m", 1, &b->body_half_len_m)) return 0;
    if (!get_f32(m, o, "prop_radius_m", 1, &b->prop_radius_m)) return 0;
    if (!get_f32(m, o, "prop_hit_radius_m", 1, &b->prop_hit_radius_m)) return 0;
    long long iv = 0;
    if (!get_i64(m, o, "collision_mask", 1, 0, (long long)UINT32_MAX, &iv)) return 0;
    b->collision_mask = (uint32_t)iv;
    if (!get_f32(m, o, "crash_energy_j", 1, &b->crash_energy_j)) return 0;
    if (!get_f32(m, o, "prop_crash_energy_j", 1, &b->prop_crash_energy_j)) return 0;
    if (!get_f32(m, o, "crash_time_s", 1, &b->crash_time_s)) return 0;
    if (!get_f32(m, o, "contact_slop_m", 1, &b->contact_slop_m)) return 0;
    if (!get_f32(m, o, "contact_baumgarte", 1, &b->contact_baumgarte)) return 0;
    if (!get_i64(m, o, "contact_iterations", 1, 0, 255, &iv)) return 0;
    b->contact_iterations = (uint8_t)iv;
    if (!get_flag01(m, o, "auto_respawn", 1, &b->auto_respawn)) return 0;
    return check_known_keys(m, o, BODY_KEYS, sizeof(BODY_KEYS) / sizeof(BODY_KEYS[0]));
}

static const char* const MOTOR_KEYS[] = {
    "kv", "kt", "pole_pairs", "r_phase_ohm", "l_phase_h", "rotor_inertia_kgm2",
    "viscous_nm_s", "friction_nm", "cogging_nm", "k_hyst_w_per_hz",
    "k_eddy_w_per_hz2", "k_arm", "c_winding_j_k", "c_bell_j_k",
    "r_winding_bell_k_w", "r_bell_amb_k_w", "r_bell_amb_static_k_w",
    "temp_max_c", "temp_init_c", "magnet_derate_per_k", "copper_alpha_per_k"
};

static int map_motor_obj(mctx* m, const jval* o, pt_motor_desc* d) {
    memset(d, 0, sizeof(*d));
    long long iv = 0;
    if (!get_f32(m, o, "kv", 1, &d->kv)) return 0;
    if (!get_f32(m, o, "kt", 1, &d->kt)) return 0;
    if (!get_i64(m, o, "pole_pairs", 1, 1, 14, &iv)) return 0;
    d->pole_pairs = (uint8_t)iv;
    if (!get_f32(m, o, "r_phase_ohm", 1, &d->r_phase_ohm)) return 0;
    if (!get_f32(m, o, "l_phase_h", 1, &d->l_phase_h)) return 0;
    if (!get_f32(m, o, "rotor_inertia_kgm2", 1, &d->rotor_inertia_kgm2)) return 0;
    if (!get_f32(m, o, "viscous_nm_s", 1, &d->viscous_nm_s)) return 0;
    if (!get_f32(m, o, "friction_nm", 1, &d->friction_nm)) return 0;
    if (!get_f32(m, o, "cogging_nm", 1, &d->cogging_nm)) return 0;
    if (!get_f32(m, o, "k_hyst_w_per_hz", 1, &d->k_hyst_w_per_hz)) return 0;
    if (!get_f32(m, o, "k_eddy_w_per_hz2", 1, &d->k_eddy_w_per_hz2)) return 0;
    if (!get_f32(m, o, "k_arm", 1, &d->k_arm)) return 0;
    if (!get_f32(m, o, "c_winding_j_k", 1, &d->c_winding_j_k)) return 0;
    if (!get_f32(m, o, "c_bell_j_k", 1, &d->c_bell_j_k)) return 0;
    if (!get_f32(m, o, "r_winding_bell_k_w", 1, &d->r_winding_bell_k_w)) return 0;
    if (!get_f32(m, o, "r_bell_amb_k_w", 1, &d->r_bell_amb_k_w)) return 0;
    if (!get_f32(m, o, "r_bell_amb_static_k_w", 1, &d->r_bell_amb_static_k_w)) return 0;
    if (!get_f32(m, o, "temp_max_c", 1, &d->temp_max_c)) return 0;
    if (!get_f32(m, o, "temp_init_c", 1, &d->temp_init_c)) return 0;
    if (!get_f32(m, o, "magnet_derate_per_k", 1, &d->magnet_derate_per_k)) return 0;
    if (!get_f32(m, o, "copper_alpha_per_k", 1, &d->copper_alpha_per_k)) return 0;
    return check_known_keys(m, o, MOTOR_KEYS, sizeof(MOTOR_KEYS) / sizeof(MOTOR_KEYS[0]));
}

static const char* const ESC_KEYS[] = {
    "pwm_khz", "timing", "demag", "direction", "dither", "brake_on_stop",
    "bidirectional_telemetry", "edt_enable", "edt_div", "startup_duty_min",
    "startup_duty_max", "startup_ramp_s", "rpm_power_slope", "brake_strength",
    "temp_prot_c", "dshot_timeout_ms", "arm_time_ms", "idle_duty", "rds_on_ohm",
    "sw_loss_w_per_khz_a", "max_erpm", "thermal_c_j_per_k", "thermal_r_k_per_w",
    "thermal_r_static_k_per_w", "temp_init_c", "v_brownout_v"
};

static int map_esc_obj(mctx* m, const jval* o, pt_esc_desc* d) {
    memset(d, 0, sizeof(*d));
    long long iv = 0;
    if (!get_i64(m, o, "pwm_khz", 1, 0, 255, &iv)) return 0;
    if (iv != 24 && iv != 48 && iv != 96) {
        m_failf(m, o, "field 'pwm_khz' must be 24, 48 or 96");
        return 0;
    }
    d->pwm_khz = (uint8_t)iv;
    if (!get_i64(m, o, "timing", 1, 0, PT_TIMING_COUNT - 1, &iv)) return 0;
    d->timing = (uint8_t)iv;
    if (!get_i64(m, o, "demag", 1, 0, 2, &iv)) return 0;
    d->demag = (uint8_t)iv;
    if (!get_i64(m, o, "direction", 1, 0, 3, &iv)) return 0;
    d->direction = (uint8_t)iv;
    if (!get_flag01(m, o, "dither", 1, &d->dither)) return 0;
    if (!get_flag01(m, o, "brake_on_stop", 1, &d->brake_on_stop)) return 0;
    if (!get_flag01(m, o, "bidirectional_telemetry", 1, &d->bidirectional_telemetry))
        return 0;
    if (!get_flag01(m, o, "edt_enable", 1, &d->edt_enable)) return 0;
    if (!get_i64(m, o, "edt_div", 1, 1, 255, &iv)) return 0;
    d->edt_div = (uint8_t)iv;
    if (!get_f32(m, o, "startup_duty_min", 1, &d->startup_duty_min)) return 0;
    if (!get_f32(m, o, "startup_duty_max", 1, &d->startup_duty_max)) return 0;
    if (!get_f32(m, o, "startup_ramp_s", 1, &d->startup_ramp_s)) return 0;
    if (!get_f32(m, o, "rpm_power_slope", 1, &d->rpm_power_slope)) return 0;
    if (!get_f32(m, o, "brake_strength", 1, &d->brake_strength)) return 0;
    if (!get_f32(m, o, "temp_prot_c", 1, &d->temp_prot_c)) return 0;
    if (!get_f32(m, o, "dshot_timeout_ms", 1, &d->dshot_timeout_ms)) return 0;
    if (!get_f32(m, o, "arm_time_ms", 1, &d->arm_time_ms)) return 0;
    if (!get_f32(m, o, "idle_duty", 1, &d->idle_duty)) return 0;
    if (!get_f32(m, o, "rds_on_ohm", 1, &d->rds_on_ohm)) return 0;
    if (!get_f32(m, o, "sw_loss_w_per_khz_a", 1, &d->sw_loss_w_per_khz_a)) return 0;
    if (!get_f32(m, o, "max_erpm", 1, &d->max_erpm)) return 0;
    if (!get_f32(m, o, "thermal_c_j_per_k", 1, &d->thermal_c_j_per_k)) return 0;
    if (!get_f32(m, o, "thermal_r_k_per_w", 1, &d->thermal_r_k_per_w)) return 0;
    if (!get_f32(m, o, "thermal_r_static_k_per_w", 1, &d->thermal_r_static_k_per_w))
        return 0;
    if (!get_f32(m, o, "temp_init_c", 1, &d->temp_init_c)) return 0;
    if (!get_f32(m, o, "v_brownout_v", 1, &d->v_brownout_v)) return 0;
    return check_known_keys(m, o, ESC_KEYS, sizeof(ESC_KEYS) / sizeof(ESC_KEYS[0]));
}

static const char* const PROP_KEYS[] = {
    "diameter_m", "pitch_m", "blades", "mass_kg", "inertia_kgm2",
    "gyro_inertia_kgm2", "ct", "cp", "ct_reverse_scale", "cp_reverse_scale",
    "j_min", "j_max", "k_inplane", "k_incidence", "c_h"
};

static int map_prop_obj(mctx* m, const jval* o, pt_prop_desc* d) {
    memset(d, 0, sizeof(*d));
    long long iv = 0;
    if (!get_f32(m, o, "diameter_m", 1, &d->diameter_m)) return 0;
    if (!get_f32(m, o, "pitch_m", 1, &d->pitch_m)) return 0;
    if (!get_i64(m, o, "blades", 1, 2, 7, &iv)) return 0;
    d->blades = (uint8_t)iv;
    if (!get_f32(m, o, "mass_kg", 1, &d->mass_kg)) return 0;
    if (!get_f32(m, o, "inertia_kgm2", 1, &d->inertia_kgm2)) return 0;
    if (!get_f32(m, o, "gyro_inertia_kgm2", 1, &d->gyro_inertia_kgm2)) return 0;
    if (!get_f32_vec(m, o, "ct", 1, d->ct, PT_PROP_POLY_TERMS)) return 0;
    if (!get_f32_vec(m, o, "cp", 1, d->cp, PT_PROP_POLY_TERMS)) return 0;
    if (!get_f32(m, o, "ct_reverse_scale", 1, &d->ct_reverse_scale)) return 0;
    if (!get_f32(m, o, "cp_reverse_scale", 1, &d->cp_reverse_scale)) return 0;
    if (!get_f32(m, o, "j_min", 1, &d->j_min)) return 0;
    if (!get_f32(m, o, "j_max", 1, &d->j_max)) return 0;
    if (!get_f32(m, o, "k_inplane", 1, &d->k_inplane)) return 0;
    if (!get_f32(m, o, "k_incidence", 1, &d->k_incidence)) return 0;
    if (!get_f32(m, o, "c_h", 1, &d->c_h)) return 0;
    return check_known_keys(m, o, PROP_KEYS, sizeof(PROP_KEYS) / sizeof(PROP_KEYS[0]));
}

static int map_motors(mctx* m, const jval* v, pt_desc* d) {
    if (v->type == J_OBJ) {
        pt_motor_desc tmp;
        if (!map_motor_obj(m, v, &tmp)) return 0;
        for (uint32_t i = 0; i < PT_MAX_MOTORS; i++) d->motor[i] = tmp;
        return 1;
    }
    if (v->type == J_ARR) {
        if (v->u.arr.count != PT_MAX_MOTORS) {
            m_failf(m, v, "field 'motor' must be an object or an array of 4");
            return 0;
        }
        for (uint32_t i = 0; i < PT_MAX_MOTORS; i++) {
            const jval* e = v->u.arr.items[i];
            if (!e || e->type != J_OBJ) {
                m_failf(m, e ? e : v, "field 'motor[%u]' must be an object", i);
                return 0;
            }
            if (!map_motor_obj(m, e, &d->motor[i])) return 0;
        }
        return 1;
    }
    m_failf(m, v, "field 'motor' must be an object or an array of 4");
    return 0;
}

static int map_escs(mctx* m, const jval* v, pt_desc* d) {
    if (v->type == J_OBJ) {
        pt_esc_desc tmp;
        if (!map_esc_obj(m, v, &tmp)) return 0;
        for (uint32_t i = 0; i < PT_MAX_MOTORS; i++) d->esc[i] = tmp;
        return 1;
    }
    if (v->type == J_ARR) {
        if (v->u.arr.count != PT_MAX_MOTORS) {
            m_failf(m, v, "field 'esc' must be an object or an array of 4");
            return 0;
        }
        for (uint32_t i = 0; i < PT_MAX_MOTORS; i++) {
            const jval* e = v->u.arr.items[i];
            if (!e || e->type != J_OBJ) {
                m_failf(m, e ? e : v, "field 'esc[%u]' must be an object", i);
                return 0;
            }
            if (!map_esc_obj(m, e, &d->esc[i])) return 0;
        }
        return 1;
    }
    m_failf(m, v, "field 'esc' must be an object or an array of 4");
    return 0;
}

static int map_props(mctx* m, const jval* v, pt_desc* d) {
    if (v->type == J_OBJ) {
        pt_prop_desc tmp;
        if (!map_prop_obj(m, v, &tmp)) return 0;
        for (uint32_t i = 0; i < PT_MAX_MOTORS; i++) d->prop[i] = tmp;
        return 1;
    }
    if (v->type == J_ARR) {
        if (v->u.arr.count != PT_MAX_MOTORS) {
            m_failf(m, v, "field 'prop' must be an object or an array of 4");
            return 0;
        }
        for (uint32_t i = 0; i < PT_MAX_MOTORS; i++) {
            const jval* e = v->u.arr.items[i];
            if (!e || e->type != J_OBJ) {
                m_failf(m, e ? e : v, "field 'prop[%u]' must be an object", i);
                return 0;
            }
            if (!map_prop_obj(m, e, &d->prop[i])) return 0;
        }
        return 1;
    }
    m_failf(m, v, "field 'prop' must be an object or an array of 4");
    return 0;
}

static const char* const POWERTRAIN_KEYS[] = {
    "format_version", "motor_count", "profile", "flags", "battery", "motor", "esc",
    "prop", "spin_dir", "arm_pos_m", "ambient_c", "air_rho_kg_m3", "idle_current_a",
    "dt_override_s"
};

static int map_powertrain(mctx* m, const jval* o, pt_desc* d) {
    memset(d, 0, sizeof(*d));
    long long iv = 0;
    if (!get_i64(m, o, "format_version", 1, INT_MIN, INT_MAX, &iv)) return 0;
    if (iv != (long long)PT_API_VERSION) {
        m_failf(m, o, "field 'format_version' must be %u (PT_API_VERSION)",
                (unsigned)PT_API_VERSION);
        return 0;
    }
    d->format_version = (uint32_t)iv;
    if (!get_i64(m, o, "motor_count", 1, 1, (long long)PT_MAX_MOTORS, &iv)) return 0;
    if (iv != (long long)PT_MAX_MOTORS) {
        m_failf(m, o, "field 'motor_count' must be 4 for a drone preset");
        return 0;
    }
    d->motor_count = (uint8_t)iv;
    if (!get_i64(m, o, "profile", 1, 0, 1, &iv)) return 0;
    d->profile = (uint8_t)iv;
    if (!get_i64(m, o, "flags", 1, 0, 65535, &iv)) return 0;
    d->flags = (uint16_t)iv;

    const jval* bv = NULL;
    if (!get_obj(m, o, "battery", 1, &bv)) return 0;
    if (!map_battery(m, bv, &d->battery)) return 0;

    const jval* v = req_mem(m, o, "motor");
    if (!v) return 0;
    if (!map_motors(m, v, d)) return 0;
    v = req_mem(m, o, "esc");
    if (!v) return 0;
    if (!map_escs(m, v, d)) return 0;
    v = req_mem(m, o, "prop");
    if (!v) return 0;
    if (!map_props(m, v, d)) return 0;

    if (!get_f32_vec(m, o, "spin_dir", 1, d->spin_dir, PT_MAX_MOTORS)) return 0;
    if (!validate_spin_dir(m, o, d->spin_dir)) return 0;
    if (!get_f32_mat4x3(m, o, "arm_pos_m", d->arm_pos_m)) return 0;
    if (!get_f32(m, o, "ambient_c", 1, &d->ambient_c)) return 0;
    if (!get_f32(m, o, "air_rho_kg_m3", 1, &d->air_rho_kg_m3)) return 0;
    if (!get_f32(m, o, "idle_current_a", 1, &d->idle_current_a)) return 0;
    if (!get_f32(m, o, "dt_override_s", 1, &d->dt_override_s)) return 0;
    return check_known_keys(m, o, POWERTRAIN_KEYS,
                            sizeof(POWERTRAIN_KEYS) / sizeof(POWERTRAIN_KEYS[0]));
}

static const char* const ROOT_KEYS[] = {
    "$schema", "format_version", "kind", "name", "class", "notes", "master_seed",
    "body", "powertrain", "video_link"
};

static mt_status map_root(mctx* m, const jval* root, cp_desc* out) {
    if (!root || root->type != J_OBJ) {
        m_failf(m, root, "preset root must be a JSON object");
        return MT_ERR_INVALID;
    }
    long long iv = 0;
    if (!get_i64(m, root, "format_version", 1, INT_MIN, INT_MAX, &iv)) return MT_ERR_INVALID;
    if (iv != 2) {
        m_failf(m, root, "root 'format_version' must be 2");
        return MT_ERR_INVALID;
    }
    const char* kind = NULL;
    size_t kind_len = 0;
    if (!get_str(m, root, "kind", 1, &kind, &kind_len)) return MT_ERR_INVALID;
    if (!str_eq(kind, kind_len, "pt_drone")) {
        m_failf(m, root, "root 'kind' must be \"pt_drone\"");
        return MT_ERR_INVALID;
    }
    const char* name = NULL;
    size_t name_len = 0;
    if (!get_str(m, root, "name", 1, &name, &name_len)) return MT_ERR_INVALID;
    if (name_len == 0u) {
        m_failf(m, root, "root 'name' must be non-empty");
        return MT_ERR_INVALID;
    }
    if (!get_str(m, root, "$schema", 0, NULL, NULL)) return MT_ERR_INVALID;
    if (!get_str(m, root, "class", 0, NULL, NULL)) return MT_ERR_INVALID;
    if (!get_str(m, root, "notes", 0, NULL, NULL)) return MT_ERR_INVALID;
    uint64_t seed = 1u;
    if (!get_u64_opt(m, root, "master_seed", &seed)) return MT_ERR_INVALID;
    const jval* body = NULL;
    if (!get_obj(m, root, "body", 1, &body)) return MT_ERR_INVALID;
    const jval* pt = NULL;
    if (!get_obj(m, root, "powertrain", 1, &pt)) return MT_ERR_INVALID;
    const jval* vl = obj_get(root, "video_link");
    if (vl) {
        mt_preset_video_link tmp;
        if (!map_video_link_obj(m, vl, &tmp)) return MT_ERR_INVALID;
    }
    if (!check_known_keys(m, root, ROOT_KEYS, sizeof(ROOT_KEYS) / sizeof(ROOT_KEYS[0])))
        return MT_ERR_INVALID;

    memset(out, 0, sizeof(*out));
    out->struct_size = (uint32_t)sizeof(*out);
    out->abi_version = CP_API_VERSION;
    out->master_seed = seed;
    if (!map_body(m, body, &out->body)) return MT_ERR_INVALID;
    if (!map_powertrain(m, pt, &out->powertrain)) return MT_ERR_INVALID;
    if (m->failed) return MT_ERR_INVALID;
    if (cp_validate(out, m->err, m->err_cap) != MT_OK) {
        memset(out, 0, sizeof(*out));
        return MT_ERR_CONFIG;
    }
    return MT_OK;
}

static void set_err0(char* err, size_t cap, const char* msg) {
    if (err && cap) snprintf(err, cap, "%s", msg);
}

/* ------------------------------------------------------------------ */
/* 3. Публичный API                                                     */
/* ------------------------------------------------------------------ */

mt_status mt_preset_load_text(const char* json, size_t len, cp_desc* out,
                              char* err, size_t err_cap) {
    if (err && err_cap) err[0] = '\0';
    if (!out) {
        set_err0(err, err_cap, "out cp_desc is NULL");
        return MT_ERR_INVALID;
    }
    memset(out, 0, sizeof(*out));
    if (!json) {
        set_err0(err, err_cap, "json input is NULL");
        return MT_ERR_INVALID;
    }
    if (len == 0u) {
        set_err0(err, err_cap, "empty JSON input");
        return MT_ERR_INVALID;
    }
    jparse p;
    jval* root = jp_parse(json, len, err, err_cap, &p);
    if (!root) return MT_ERR_INVALID;
    mctx m;
    memset(&m, 0, sizeof(m));
    m.src = json;
    m.len = len;
    m.err = err;
    m.err_cap = err_cap;
    mt_status st = map_root(&m, root, out);
    jval_free(root);
    return st;
}

mt_status mt_preset_load_file(const char* path, cp_desc* out,
                              char* err, size_t err_cap) {
    if (err && err_cap) err[0] = '\0';
    if (out) memset(out, 0, sizeof(*out));
    if (!path || path[0] == '\0') {
        set_err0(err, err_cap, "preset path is NULL or empty");
        return MT_ERR_INVALID;
    }
    FILE* f = fopen(path, "rb");
    if (!f) {
        if (err && err_cap) snprintf(err, err_cap, "cannot open preset file '%s'", path);
        return MT_ERR_INVALID;
    }
    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        set_err0(err, err_cap, "cannot seek preset file");
        return MT_ERR_INVALID;
    }
    long sz = ftell(f);
    if (sz < 0) {
        fclose(f);
        set_err0(err, err_cap, "cannot determine preset file size");
        return MT_ERR_INVALID;
    }
    if ((unsigned long)sz > (unsigned long)MT_PRESET_MAX_FILE_BYTES) {
        fclose(f);
        set_err0(err, err_cap, "preset file too large");
        return MT_ERR_INVALID;
    }
    if (fseek(f, 0, SEEK_SET) != 0) {
        fclose(f);
        set_err0(err, err_cap, "cannot rewind preset file");
        return MT_ERR_INVALID;
    }
    size_t n = (size_t)sz;
    char* buf = (char*)malloc(n + 1u);
    if (!buf) {
        fclose(f);
        set_err0(err, err_cap, "out of memory");
        return MT_ERR_NOMEM;
    }
    size_t rd = (n > 0u) ? fread(buf, 1u, n, f) : 0u;
    fclose(f);
    if (rd != n) {
        free(buf);
        set_err0(err, err_cap, "short read of preset file");
        return MT_ERR_INVALID;
    }
    buf[n] = '\0';
    mt_status st = mt_preset_load_text(buf, n, out, err, err_cap);
    free(buf);
    return st;
}

void mt_preset_video_link_default(mt_preset_video_link* out) {
    if (!out) return;
    memset(out, 0, sizeof(*out));
    out->freq_mhz = 5800.0f;
    out->tx_power_dbm = 27.0f;
    out->tx_gain_dbi = 2.0f;
    out->rx_gain_dbi = 2.0f;
    out->cable_loss_db = 0.5f;
    out->rx_noise_figure_db = 4.0f;
    out->rx_bandwidth_mhz = 8.0f;
    out->snr_usable_db = 6.0f;
    out->pol_loss_linear_db = 3.0f;
    out->multipath_gain = 0.35f;
    out->range_scale = 0.35f;
    out->fresnel_samples = 4;
}

mt_status mt_preset_load_video_link_text(const char* json, size_t len,
                                         mt_preset_video_link* out,
                                         char* err, size_t err_cap) {
    if (err && err_cap) err[0] = '\0';
    if (!out) {
        set_err0(err, err_cap, "out video_link is NULL");
        return MT_ERR_INVALID;
    }
    mt_preset_video_link_default(out);
    if (!json) {
        set_err0(err, err_cap, "json input is NULL");
        return MT_ERR_INVALID;
    }
    if (len == 0u) {
        set_err0(err, err_cap, "empty JSON input");
        return MT_ERR_INVALID;
    }
    jparse p;
    jval* root = jp_parse(json, len, err, err_cap, &p);
    if (!root) return MT_ERR_INVALID;
    if (root->type != J_OBJ) {
        set_err0(err, err_cap, "preset root must be a JSON object");
        jval_free(root);
        return MT_ERR_INVALID;
    }
    mctx m;
    memset(&m, 0, sizeof(m));
    m.src = json;
    m.len = len;
    m.err = err;
    m.err_cap = err_cap;
    const jval* vl = obj_get(root, "video_link");
    if (vl) {
        mt_preset_video_link tmp;
        if (map_video_link_obj(&m, vl, &tmp)) {
            *out = tmp;
            jval_free(root);
            return MT_OK;
        }
        jval_free(root);
        return MT_ERR_INVALID;
    }
    jval_free(root);
    return MT_OK;
}

mt_status mt_preset_load_video_link_file(const char* path, mt_preset_video_link* out,
                                         char* err, size_t err_cap) {
    if (err && err_cap) err[0] = '\0';
    if (!out) {
        set_err0(err, err_cap, "out video_link is NULL");
        return MT_ERR_INVALID;
    }
    if (!path || path[0] == '\0') {
        set_err0(err, err_cap, "preset path is NULL or empty");
        return MT_ERR_INVALID;
    }
    FILE* f = fopen(path, "rb");
    if (!f) {
        if (err && err_cap) snprintf(err, err_cap, "cannot open preset file '%s'", path);
        return MT_ERR_INVALID;
    }
    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        set_err0(err, err_cap, "cannot seek preset file");
        return MT_ERR_INVALID;
    }
    long sz = ftell(f);
    if (sz < 0) {
        fclose(f);
        set_err0(err, err_cap, "cannot determine preset file size");
        return MT_ERR_INVALID;
    }
    if ((unsigned long)sz > (unsigned long)MT_PRESET_MAX_FILE_BYTES) {
        fclose(f);
        set_err0(err, err_cap, "preset file too large");
        return MT_ERR_INVALID;
    }
    if (fseek(f, 0, SEEK_SET) != 0) {
        fclose(f);
        set_err0(err, err_cap, "cannot rewind preset file");
        return MT_ERR_INVALID;
    }
    size_t n = (size_t)sz;
    char* buf = (char*)malloc(n + 1u);
    if (!buf) {
        fclose(f);
        set_err0(err, err_cap, "out of memory");
        return MT_ERR_NOMEM;
    }
    size_t rd = (n > 0u) ? fread(buf, 1u, n, f) : 0u;
    fclose(f);
    if (rd != n) {
        free(buf);
        set_err0(err, err_cap, "short read of preset file");
        return MT_ERR_INVALID;
    }
    buf[n] = '\0';
    mt_status st = mt_preset_load_video_link_text(buf, n, out, err, err_cap);
    free(buf);
    return st;
}
