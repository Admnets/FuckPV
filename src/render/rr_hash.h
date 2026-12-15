/* rr_hash.h — private deterministic helpers for src/render (not public API). */
#ifndef RR_HASH_H
#define RR_HASH_H

#include <stddef.h>
#include <stdint.h>

uint64_t rr__xxh64(const void* data, size_t len, uint64_t seed);
uint32_t rr__rd_u32(const uint8_t* p);
uint64_t rr__rd_u64(const uint8_t* p);
float    rr__rd_f32(const uint8_t* p);
int      rr__f32_finite_bits(uint32_t u);
int      rr__str_valid(const uint8_t* base, size_t size, uint32_t off);

#endif /* RR_HASH_H */
