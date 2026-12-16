/* rr_level_validate.c — .mtlvl header/table/hash validation + budgets.
 *
 * Validation order follows research/05_graphics_levels/binary_format_mtlvl.md §5:
 *   1. size/magic/version/header_size/file_size
 *   2. header_hash
 *   3. section_count + table bounds
 *   4. per-section offset/alignment/overlap/elem_size rules
 *   5. file_hash (trailer)
 *   6. content_hash
 *   7. semantics (rr_level_sections.c)
 *   8. budgets (RR_ERR_BUDGET)
 */
#include "rr_level_internal.h"

#include <string.h>

#define RR_ALIGN16(x) (((x) + 15u) & ~(uint64_t)15u)
#define RR_MAX_SECTIONS 32u
#define RR_BUDGET_TRIS 400000u
#define RR_BUDGET_LIGHTMAPS 16u
#define RR_BUDGET_MESHES 4096u
#define RR_BUDGET_TEXTURES 2048u
#define RR_BUDGET_GEOMETRY_BYTES (24ull * 1024ull * 1024ull)
#define RR_BUDGET_TEXTURE_BYTES (64ull * 1024ull * 1024ull)

static const uint8_t RR_MAGIC8[8] = { 0x4Du, 0x54u, 0x4Cu, 0x56u, 0x4Cu, 0u, 0u, 0u };
static const char* const RR_KNOWN_TAGS[24] = {
    "INFO", "STRT", "MATL", "MESI", "MESD", "TEXI", "TEXD", "LMPI",
    "LMPD", "SURF", "BSPL", "LEAF", "PVSD", "GRID", "PROP", "OCTR",
    "GATE", "CKPT", "SPWN", "TRIG", "COLL", "CBVH", "AUDI", "NAVG"
};

const rr_sec* rr__find_section(const rr_level_gpu* lv, const char* tag) {
    for (uint32_t i = 0; i < lv->nsec; i++) {
        if (memcmp(lv->secs[i].tag, tag, 4) == 0) return &lv->secs[i];
    }
    return NULL;
}

static int is_known_tag(const char tag[4]) {
    for (int i = 0; i < 24; i++) {
        if (memcmp(tag, RR_KNOWN_TAGS[i], 4) == 0) return 1;
    }
    return 0;
}

static rr_status fail_format(const char* msg) {
    rr__set_error("%s", msg);
    return RR_ERR_FORMAT;
}

rr_status rr__level_parse_validate(const uint8_t* buf, size_t size, rr_level_gpu* lv) {
    if (!buf || !lv) {
        rr__set_error("rr_level_load: NULL buffer/handle");
        return RR_ERR_INVALID;
    }
    memset(lv, 0, sizeof(*lv));
    lv->size = size;

    /* 1. cheap header checks */
    if (size < 136u) {
        rr__set_error("file too small: %llu < 136", (unsigned long long)size);
        return RR_ERR_FORMAT;
    }
    if (memcmp(buf, RR_MAGIC8, 8) != 0) {
        return fail_format("bad magic (expected 'MTLVL\\0\\0\\0')");
    }
    uint32_t version = rr__rd_u32(buf + 8);
    if (version != RR_LEVEL_VERSION) {
        rr__set_error("unsupported version %u (expected %u)", version, (unsigned)RR_LEVEL_VERSION);
        return RR_ERR_FORMAT;
    }
    uint32_t header_size = rr__rd_u32(buf + 12);
    if (header_size != 128u) {
        rr__set_error("bad header_size %u (expected 128)", header_size);
        return RR_ERR_FORMAT;
    }
    uint32_t flags = rr__rd_u32(buf + 16);
    if ((flags & 1u) == 0u) {
        return fail_format("header flags: little-endian bit 0 is not set");
    }
    if ((flags & ~0xFu) != 0u) {
        return fail_format("header flags: reserved bits 4..31 are non-zero");
    }
    uint32_t nsec = rr__rd_u32(buf + 20);
    if (nsec < 1u || nsec > RR_MAX_SECTIONS) {
        rr__set_error("bad section_count %u (expected 1..32)", nsec);
        return RR_ERR_FORMAT;
    }
    uint64_t file_size = rr__rd_u64(buf + 24);
    if (file_size != (uint64_t)size) {
        rr__set_error("file_size mismatch: header=%llu passed=%llu",
                      (unsigned long long)file_size, (unsigned long long)size);
        return RR_ERR_FORMAT;
    }
    uint32_t table_off = rr__rd_u32(buf + 100);
    if (table_off != 128u) {
        rr__set_error("section_table_offset %u != 128", table_off);
        return RR_ERR_FORMAT;
    }

    /* 2. header_hash over [0,120) */
    uint64_t hh_stored = rr__rd_u64(buf + 120);
    uint64_t hh_calc = rr__xxh64(buf, 120u, 0u);
    if (hh_stored != hh_calc) {
        rr__set_error("header_hash mismatch (stored=0x%016llx calc=0x%016llx)",
                      (unsigned long long)hh_stored, (unsigned long long)hh_calc);
        return RR_ERR_FORMAT;
    }

    /* 3. section table fits inside [128, size-8] */
    uint64_t limit = (uint64_t)size - 8u;
    uint64_t table_end = 128ull + 32ull * (uint64_t)nsec;
    if (table_end > limit) {
        rr__set_error("section table out of bounds (end=%llu limit=%llu)",
                      (unsigned long long)table_end, (unsigned long long)limit);
        return RR_ERR_FORMAT;
    }
    uint64_t data_start = RR_ALIGN16(table_end);
    if (data_start > limit) {
        rr__set_error("data_start %llu beyond file limit %llu",
                      (unsigned long long)data_start, (unsigned long long)limit);
        return RR_ERR_FORMAT;
    }
    lv->data_start = data_start;
    lv->nsec = nsec;

    /* 4. section table entries */
    uint64_t prev_end = data_start;
    for (uint32_t i = 0; i < nsec; i++) {
        const uint8_t* p = buf + 128u + 32u * (size_t)i;
        rr_sec s;
        memcpy(s.tag, p, 4);
        for (int k = 0; k < 4; k++) {
            unsigned char c = (unsigned char)s.tag[k];
            if (c < 0x21u || c > 0x7Eu) {
                rr__set_error("section %u: invalid tag byte 0x%02x", i, (unsigned)c);
                return RR_ERR_FORMAT;
            }
        }
        s.index = rr__rd_u32(p + 4);
        s.offset = rr__rd_u64(p + 8);
        s.size = rr__rd_u64(p + 16);
        s.count = rr__rd_u32(p + 24);
        s.elem_size = rr__rd_u32(p + 28);

        if ((s.offset % 16ull) != 0ull) {
            rr__set_error("section %u (%.4s): offset %llu is not 16-aligned", i, s.tag,
                          (unsigned long long)s.offset);
            return RR_ERR_FORMAT;
        }
        if (s.offset < data_start) {
            rr__set_error("section %u (%.4s): offset %llu < data_start %llu", i, s.tag,
                          (unsigned long long)s.offset, (unsigned long long)data_start);
            return RR_ERR_FORMAT;
        }
        if (s.offset > limit || s.size > limit - s.offset) {
            rr__set_error("section %u (%.4s): data [%llu,+%llu) outside file (limit %llu)",
                          i, s.tag, (unsigned long long)s.offset,
                          (unsigned long long)s.size, (unsigned long long)limit);
            return RR_ERR_FORMAT;
        }
        if (i > 0u && s.offset < prev_end) {
            rr__set_error("section %u (%.4s): offset %llu overlaps previous end %llu", i,
                          s.tag, (unsigned long long)s.offset, (unsigned long long)prev_end);
            return RR_ERR_FORMAT;
        }
        if (s.elem_size != 0u) {
            uint64_t expected;
            if (s.count != 0u && (uint64_t)s.elem_size > UINT64_MAX / (uint64_t)s.count) {
                rr__set_error("section %u (%.4s): count*elem_size overflow", i, s.tag);
                return RR_ERR_FORMAT;
            }
            expected = (uint64_t)s.count * (uint64_t)s.elem_size;
            if (s.size != expected) {
                rr__set_error("section %u (%.4s): size %llu != count*elem_size %llu",
                              i, s.tag, (unsigned long long)s.size,
                              (unsigned long long)expected);
                return RR_ERR_FORMAT;
            }
        }
        if (is_known_tag(s.tag)) {
            if (s.index != 0u) {
                rr__set_error("section %u (%.4s): known section must have index 0 (got %u)",
                              i, s.tag, s.index);
                return RR_ERR_FORMAT;
            }
            for (uint32_t k = 0; k < i; k++) {
                if (memcmp(lv->secs[k].tag, s.tag, 4) == 0) {
                    rr__set_error("section %u (%.4s): duplicate known section", i, s.tag);
                    return RR_ERR_FORMAT;
                }
            }
        }
        for (uint32_t k = 0; k < i; k++) {
            if (memcmp(lv->secs[k].tag, s.tag, 4) == 0 && lv->secs[k].index == s.index) {
                rr__set_error("section %u (%.4s): duplicate tag+index", i, s.tag);
                return RR_ERR_FORMAT;
            }
        }
        lv->secs[i] = s;
        prev_end = s.offset + s.size;
    }

    /* 5. file_hash trailer over [0, size-8) */
    uint64_t fh_stored = rr__rd_u64(buf + (size_t)(size - 8u));
    uint64_t fh_calc = rr__xxh64(buf, size - 8u, 0u);
    if (fh_stored != fh_calc) {
        rr__set_error("file_hash mismatch (stored=0x%016llx calc=0x%016llx)",
                      (unsigned long long)fh_stored, (unsigned long long)fh_calc);
        return RR_ERR_FORMAT;
    }

    /* 6. content_hash over [data_start, size-8) */
    uint64_t ch_stored = rr__rd_u64(buf + 32);
    uint64_t ch_calc = rr__xxh64(buf + (size_t)data_start,
                                 (size_t)(limit - data_start), 0u);
    if (ch_stored != ch_calc) {
        rr__set_error("content_hash mismatch (stored=0x%016llx calc=0x%016llx)",
                      (unsigned long long)ch_stored, (unsigned long long)ch_calc);
        return RR_ERR_FORMAT;
    }

    /* 7. semantic validation */
    if (!rr__sem_validate(buf, lv)) {
        return RR_ERR_FORMAT;
    }

    /* 8. hard budgets */
    uint32_t tri_count = rr__rd_u32(buf + 96);
    if (tri_count > RR_BUDGET_TRIS) {
        rr__set_error("budget exceeded: tri_count %u > %u", tri_count, (unsigned)RR_BUDGET_TRIS);
        return RR_ERR_BUDGET;
    }
    uint32_t lm_count = rr__rd_u32(buf + 84);
    if (lm_count > RR_BUDGET_LIGHTMAPS) {
        rr__set_error("budget exceeded: lightmap_count %u > %u", lm_count,
                      (unsigned)RR_BUDGET_LIGHTMAPS);
        return RR_ERR_BUDGET;
    }
    uint32_t mesh_count = rr__rd_u32(buf + 88);
    if (mesh_count > RR_BUDGET_MESHES) {
        rr__set_error("budget exceeded: mesh_count %u > %u", mesh_count,
                      (unsigned)RR_BUDGET_MESHES);
        return RR_ERR_BUDGET;
    }
    uint32_t tex_count = rr__rd_u32(buf + 92);
    if (tex_count > RR_BUDGET_TEXTURES) {
        rr__set_error("budget exceeded: texture_count %u > %u", tex_count,
                      (unsigned)RR_BUDGET_TEXTURES);
        return RR_ERR_BUDGET;
    }
    const rr_sec* mesd_sec = rr__find_section(lv, "MESD");
    if (mesd_sec && mesd_sec->size > RR_BUDGET_GEOMETRY_BYTES) {
        rr__set_error("budget exceeded: geometry bytes %llu > %llu",
                      (unsigned long long)mesd_sec->size,
                      (unsigned long long)RR_BUDGET_GEOMETRY_BYTES);
        return RR_ERR_BUDGET;
    }
    const rr_sec* texd_sec = rr__find_section(lv, "TEXD");
    if (texd_sec && texd_sec->size > RR_BUDGET_TEXTURE_BYTES) {
        rr__set_error("budget exceeded: texture bytes %llu > %llu",
                      (unsigned long long)texd_sec->size,
                      (unsigned long long)RR_BUDGET_TEXTURE_BYTES);
        return RR_ERR_BUDGET;
    }
    return RR_OK;
}
