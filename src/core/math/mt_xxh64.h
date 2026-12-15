/* mt_xxh64.h — xxHash64 и CRC-32C (Castagnoli) для канонического хеширования. */
#ifndef MT_XXH64_H
#define MT_XXH64_H

#include <stdint.h>
#include <stddef.h>

uint64_t mt_xxh64(const void* data, size_t len, uint64_t seed);
uint32_t mt_crc32c(const void* data, size_t len);

void mt_put_u32le(uint8_t* p, uint32_t v);
void mt_put_u64le(uint8_t* p, uint64_t v);
uint32_t mt_get_u32le(const uint8_t* p);
uint64_t mt_get_u64le(const uint8_t* p);
void mt_put_f32le(uint8_t* p, float v);
float mt_get_f32le(const uint8_t* p);

#endif
