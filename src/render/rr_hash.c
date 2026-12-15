/* rr_hash.c — private xxHash64 + little-endian readers for the CPU .mtlvl loader.
 * Deterministic: integer arithmetic only, explicit LE reads, no libm/time/rand.
 */
#include "rr_hash.h"

#define RR_P1 11400714785074694791ULL
#define RR_P2 14029467366897019727ULL
#define RR_P3 1609587929392839161ULL
#define RR_P4 9650029242287828579ULL
#define RR_P5 2870177450012600261ULL

static uint64_t rr_rotl64(uint64_t x, int r) {
    return (x << r) | (x >> (64 - r));
}

static uint64_t rr_rd64le(const uint8_t* p) {
    uint64_t v = 0;
    for (int i = 0; i < 8; i++) v |= (uint64_t)p[i] << (8 * i);
    return v;
}

static uint32_t rr_rd32le(const uint8_t* p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

uint64_t rr__xxh64(const void* data, size_t n, uint64_t seed) {
    const uint8_t* p = (const uint8_t*)data;
    const uint8_t* end = p + n;
    uint64_t h;
    if (n >= 32) {
        uint64_t v1 = seed + RR_P1 + RR_P2;
        uint64_t v2 = seed + RR_P2;
        uint64_t v3 = seed;
        uint64_t v4 = seed - RR_P1;
        do {
            v1 = rr_rotl64(v1 + rr_rd64le(p) * RR_P2, 31) * RR_P1; p += 8;
            v2 = rr_rotl64(v2 + rr_rd64le(p) * RR_P2, 31) * RR_P1; p += 8;
            v3 = rr_rotl64(v3 + rr_rd64le(p) * RR_P2, 31) * RR_P1; p += 8;
            v4 = rr_rotl64(v4 + rr_rd64le(p) * RR_P2, 31) * RR_P1; p += 8;
        } while (p <= end - 32);
        h = rr_rotl64(v1, 1) + rr_rotl64(v2, 7) + rr_rotl64(v3, 12) + rr_rotl64(v4, 18);
        {
            const uint64_t vs[4] = { v1, v2, v3, v4 };
            for (int i = 0; i < 4; i++) {
                uint64_t k = vs[i] * RR_P2;
                k = rr_rotl64(k, 31) * RR_P1;
                h ^= k;
                h = h * RR_P1 + RR_P4;
            }
        }
    } else {
        h = seed + RR_P5;
    }
    h += (uint64_t)n;
    while (p <= end - 8) {
        uint64_t k = rr_rd64le(p) * RR_P2;
        k = rr_rotl64(k, 31) * RR_P1;
        h ^= k;
        h = rr_rotl64(h, 27) * RR_P1 + RR_P4;
        p += 8;
    }
    if (p <= end - 4) {
        h ^= (uint64_t)rr_rd32le(p) * RR_P1;
        h = rr_rotl64(h, 23) * RR_P2 + RR_P3;
        p += 4;
    }
    while (p < end) {
        h ^= (uint64_t)(*p) * RR_P5;
        h = rr_rotl64(h, 11) * RR_P1;
        p++;
    }
    h ^= h >> 33;
    h *= RR_P2;
    h ^= h >> 29;
    h *= RR_P3;
    h ^= h >> 32;
    return h;
}

uint32_t rr__rd_u32(const uint8_t* p) {
    return rr_rd32le(p);
}

uint64_t rr__rd_u64(const uint8_t* p) {
    return rr_rd64le(p);
}

float rr__rd_f32(const uint8_t* p) {
    uint32_t u = rr_rd32le(p);
    float f;
    /* memcpy avoids strict-aliasing/alignment UB; size is fixed 4. */
    unsigned char raw[4];
    raw[0] = (unsigned char)(u & 0xFFu);
    raw[1] = (unsigned char)((u >> 8) & 0xFFu);
    raw[2] = (unsigned char)((u >> 16) & 0xFFu);
    raw[3] = (unsigned char)((u >> 24) & 0xFFu);
    for (int i = 0; i < 4; i++) ((unsigned char*)&f)[i] = raw[i];
    return f;
}

int rr__f32_finite_bits(uint32_t u) {
    return (u & 0x7F800000u) != 0x7F800000u;
}

int rr__str_valid(const uint8_t* base, size_t size, uint32_t off) {
    if (!base || off < 4u || (size_t)off >= size) return 0;
    for (size_t i = (size_t)off; i < size; i++) {
        if (base[i] == 0) return 1;
    }
    return 0;
}
