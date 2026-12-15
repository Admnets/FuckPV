/* rr_level_internal.h — private structures for the CPU .mtlvl loader (not public API). */
#ifndef RR_LEVEL_INTERNAL_H
#define RR_LEVEL_INTERNAL_H

#include "mt_api/render_retro.h"
#include "rr_internal.h"
#include "rr_hash.h"

#include <stddef.h>
#include <stdint.h>

typedef struct {
    char tag[4];
    uint32_t index;
    uint64_t offset;
    uint64_t size;
    uint32_t count;
    uint32_t elem_size;
} rr_sec;

struct rr_level_gpu {
    uint8_t* image;
    size_t size;
    uint32_t nsec;
    rr_sec secs[32];
    uint64_t data_start;
    rr_level_info info;
    uint64_t total_prims;
};

const rr_sec* rr__find_section(const rr_level_gpu* lv, const char* tag);
rr_status rr__level_parse_validate(const uint8_t* buf, size_t size, rr_level_gpu* lv);
int rr__sem_validate(const uint8_t* buf, rr_level_gpu* lv);

#endif /* RR_LEVEL_INTERNAL_H */
