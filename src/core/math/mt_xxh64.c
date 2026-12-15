/* mt_xxh64.c — xxHash64 (спецификация v0.8.2), CRC-32C, LE-хелперы. */
#include "mt_xxh64.h"
#include <string.h>

#define P1 11400714785074694791ULL
#define P2 14029467366897019727ULL
#define P3 1609587929392839161ULL
#define P4 9650029242287828579ULL
#define P5 2870177450012600261ULL

static uint64_t rotl64(uint64_t x, int r) { return (x << r) | (x >> (64 - r)); }
static uint64_t rd64(const uint8_t* p) { uint64_t v; memcpy(&v, p, 8); return v; }
static uint32_t rd32(const uint8_t* p) { uint32_t v; memcpy(&v, p, 4); return v; }

uint64_t mt_xxh64(const void* data, size_t n, uint64_t seed) {
    const uint8_t* p = (const uint8_t*)data;
    const uint8_t* end = p + n;
    uint64_t h;
    if (n >= 32) {
        uint64_t v1 = seed + P1 + P2, v2 = seed + P2, v3 = seed, v4 = seed - P1;
        do {
            v1 = rotl64(v1 + rd64(p) * P2, 31) * P1; p += 8;
            v2 = rotl64(v2 + rd64(p) * P2, 31) * P1; p += 8;
            v3 = rotl64(v3 + rd64(p) * P2, 31) * P1; p += 8;
            v4 = rotl64(v4 + rd64(p) * P2, 31) * P1; p += 8;
        } while (p <= end - 32);
        h = rotl64(v1, 1) + rotl64(v2, 7) + rotl64(v3, 12) + rotl64(v4, 18);
        uint64_t vs[4] = { v1, v2, v3, v4 };
        for (int i = 0; i < 4; i++) {
            uint64_t k = vs[i] * P2;
            k = rotl64(k, 31) * P1;
            h ^= k;
            h = h * P1 + P4;
        }
    } else {
        h = seed + P5;
    }
    h += (uint64_t)n;
    while (p <= end - 8) {
        uint64_t k = rd64(p) * P2;
        k = rotl64(k, 31) * P1;
        h ^= k;
        h = rotl64(h, 27) * P1 + P4;
        p += 8;
    }
    if (p <= end - 4) {
        h ^= (uint64_t)rd32(p) * P1;
        h = rotl64(h, 23) * P2 + P3;
        p += 4;
    }
    while (p < end) {
        h ^= (uint64_t)(*p) * P5;
        h = rotl64(h, 11) * P1;
        p++;
    }
    h ^= h >> 33;
    h *= P2;
    h ^= h >> 29;
    h *= P3;
    h ^= h >> 32;
    return h;
}

uint32_t mt_crc32c(const void* data, size_t len) {
    const uint8_t* p = (const uint8_t*)data;
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; i++) {
        crc ^= p[i];
        for (int b = 0; b < 8; b++) {
            uint32_t m = (uint32_t)(-(int32_t)(crc & 1u));
            crc = (crc >> 1) ^ (0x82F63B78u & m);
        }
    }
    return crc ^ 0xFFFFFFFFu;
}

void mt_put_u32le(uint8_t* p, uint32_t v) {
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
    p[2] = (uint8_t)((v >> 16) & 0xFFu);
    p[3] = (uint8_t)((v >> 24) & 0xFFu);
}
void mt_put_u64le(uint8_t* p, uint64_t v) {
    for (int i = 0; i < 8; i++) p[i] = (uint8_t)((v >> (8 * i)) & 0xFFu);
}
uint32_t mt_get_u32le(const uint8_t* p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
uint64_t mt_get_u64le(const uint8_t* p) {
    uint64_t v = 0;
    for (int i = 0; i < 8; i++) v |= (uint64_t)p[i] << (8 * i);
    return v;
}
void mt_put_f32le(uint8_t* p, float v) {
    uint32_t u;
    memcpy(&u, &v, 4);
    mt_put_u32le(p, u);
}
float mt_get_f32le(const uint8_t* p) {
    uint32_t u = mt_get_u32le(p);
    float v;
    memcpy(&v, &u, 4);
    return v;
}
