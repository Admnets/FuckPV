/* ui_hash.c — streaming xxHash64 (v0.8.2) for canonical UI hashes. */
#include "ui_internal.h"
#include <string.h>

#define UI_XP1 11400714785074694791ULL
#define UI_XP2 14029467366897019727ULL
#define UI_XP3 1609587929392839161ULL
#define UI_XP4 9650029242287828579ULL
#define UI_XP5 2870177450012600261ULL

static uint64_t ui_rotl64(uint64_t x, int r) {
    return (x << r) | (x >> (64 - r));
}

static uint64_t ui_rd64(const uint8_t *p) {
    uint64_t v;
    memcpy(&v, p, 8u);
    return v;
}

static uint32_t ui_rd32(const uint8_t *p) {
    uint32_t v;
    memcpy(&v, p, 4u);
    return v;
}

static uint64_t ui_round(uint64_t acc, uint64_t input) {
    acc += input * UI_XP2;
    acc = ui_rotl64(acc, 31);
    acc *= UI_XP1;
    return acc;
}

static uint64_t ui_merge_round(uint64_t acc, uint64_t val) {
    val = ui_round(0u, val);
    acc ^= val;
    acc = acc * UI_XP1 + UI_XP4;
    return acc;
}

void ui_xxh_init(ui_xxh_state *s, uint64_t seed) {
    s->seed = seed;
    s->v1 = seed + UI_XP1 + UI_XP2;
    s->v2 = seed + UI_XP2;
    s->v3 = seed;
    s->v4 = seed - UI_XP1;
    s->total_len = 0u;
    s->memsize = 0u;
}

void ui_xxh_update(ui_xxh_state *s, const void *data, size_t len) {
    const uint8_t *p = (const uint8_t *)data;
    const uint8_t *end = p + len;
    if (!data || len == 0u)
        return;
    s->total_len += (uint64_t)len;
    if (s->memsize + len < 32u) {
        memcpy(s->mem + s->memsize, p, len);
        s->memsize += (uint32_t)len;
        return;
    }
    if (s->memsize > 0u) {
        size_t fill = 32u - s->memsize;
        memcpy(s->mem + s->memsize, p, fill);
        s->v1 = ui_round(s->v1, ui_rd64(s->mem + 0u));
        s->v2 = ui_round(s->v2, ui_rd64(s->mem + 8u));
        s->v3 = ui_round(s->v3, ui_rd64(s->mem + 16u));
        s->v4 = ui_round(s->v4, ui_rd64(s->mem + 24u));
        p += fill;
        s->memsize = 0u;
    }
    while (p + 32u <= end) {
        s->v1 = ui_round(s->v1, ui_rd64(p + 0u));
        s->v2 = ui_round(s->v2, ui_rd64(p + 8u));
        s->v3 = ui_round(s->v3, ui_rd64(p + 16u));
        s->v4 = ui_round(s->v4, ui_rd64(p + 24u));
        p += 32u;
    }
    if (p < end) {
        s->memsize = (uint32_t)(size_t)(end - p);
        memcpy(s->mem, p, s->memsize);
    }
}

uint64_t ui_xxh_digest(ui_xxh_state *s) {
    uint64_t h;
    const uint8_t *p = s->mem;
    const uint8_t *end = s->mem + s->memsize;
    if (s->total_len >= 32u) {
        h = ui_rotl64(s->v1, 1) + ui_rotl64(s->v2, 7) + ui_rotl64(s->v3, 12) + ui_rotl64(s->v4, 18);
        h = ui_merge_round(h, s->v1);
        h = ui_merge_round(h, s->v2);
        h = ui_merge_round(h, s->v3);
        h = ui_merge_round(h, s->v4);
    } else {
        h = s->seed + UI_XP5;
    }
    h += s->total_len;
    while (p + 8u <= end) {
        uint64_t k = ui_round(0u, ui_rd64(p));
        h ^= k;
        h = ui_rotl64(h, 27) * UI_XP1 + UI_XP4;
        p += 8u;
    }
    if (p + 4u <= end) {
        h ^= (uint64_t)ui_rd32(p) * UI_XP1;
        h = ui_rotl64(h, 23) * UI_XP2 + UI_XP3;
        p += 4u;
    }
    while (p < end) {
        h ^= (uint64_t)(*p) * UI_XP5;
        h = ui_rotl64(h, 11) * UI_XP1;
        p++;
    }
    h ^= h >> 33;
    h *= UI_XP2;
    h ^= h >> 29;
    h *= UI_XP3;
    h ^= h >> 32;
    return h;
}

void ui_hash_u32(ui_xxh_state *s, uint32_t v) {
    uint8_t b[4];
    b[0] = (uint8_t)(v & 0xffu);
    b[1] = (uint8_t)((v >> 8) & 0xffu);
    b[2] = (uint8_t)((v >> 16) & 0xffu);
    b[3] = (uint8_t)((v >> 24) & 0xffu);
    ui_xxh_update(s, b, 4u);
}

void ui_hash_u64(ui_xxh_state *s, uint64_t v) {
    uint8_t b[8];
    int i;
    for (i = 0; i < 8; i++)
        b[i] = (uint8_t)((v >> (i * 8)) & 0xffu);
    ui_xxh_update(s, b, 8u);
}

void ui_hash_f32(ui_xxh_state *s, float v) {
    uint32_t u;
    memcpy(&u, &v, 4u);
    ui_hash_u32(s, u);
}
