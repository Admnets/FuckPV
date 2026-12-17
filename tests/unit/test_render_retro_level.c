/* test_render_retro_level.c — CPU .mtlvl loader/validator tests (T-009 slice 1).
 *
 * Modes:
 *   test_render_retro_level <fixture.mtlvl>          — full unit test
 *   test_render_retro_level --check <file.mtlvl>     — load & print summary (used by mtool_mtlvl)
 */
#include "mt_api/render_retro.h"
#include "rr_hash.h"
#include "rr_level_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails = 0;
static int checks = 0;

#define CHECK(cond, msg)                                                        \
    do {                                                                        \
        checks++;                                                               \
        if (!(cond)) {                                                          \
            printf("FAIL: %s (%s:%d)\n", msg, __FILE__, __LINE__);              \
            fails++;                                                            \
        }                                                                       \
    } while (0)

static uint8_t* slurp(const char* path, size_t* out_len) {
    FILE* f = fopen(path, "rb");
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return NULL; }
    long sz = ftell(f);
    if (sz < 0) { fclose(f); return NULL; }
    if (fseek(f, 0, SEEK_SET) != 0) { fclose(f); return NULL; }
    size_t n = (size_t)sz;
    uint8_t* buf = (uint8_t*)malloc(n ? n : 1u);
    if (!buf) { fclose(f); return NULL; }
    size_t rd = fread(buf, 1u, n, f);
    fclose(f);
    if (rd != n) { free(buf); return NULL; }
    if (out_len) *out_len = n;
    return buf;
}

static void put_u32(uint8_t* p, size_t off, uint32_t v) {
    p[off + 0] = (uint8_t)(v & 0xFFu);
    p[off + 1] = (uint8_t)((v >> 8) & 0xFFu);
    p[off + 2] = (uint8_t)((v >> 16) & 0xFFu);
    p[off + 3] = (uint8_t)((v >> 24) & 0xFFu);
}

static void put_u64(uint8_t* p, size_t off, uint64_t v) {
    for (int i = 0; i < 8; i++) p[off + (size_t)i] = (uint8_t)((v >> (8 * i)) & 0xFFu);
}

static void put_f32(uint8_t* p, size_t off, float v) {
    uint32_t u;
    memcpy(&u, &v, sizeof(u));
    put_u32(p, off, u);
}

static uint32_t get_u32(const uint8_t* p, size_t off) {
    return (uint32_t)p[off] | ((uint32_t)p[off + 1] << 8) |
           ((uint32_t)p[off + 2] << 16) | ((uint32_t)p[off + 3] << 24);
}

static uint64_t get_u64(const uint8_t* p, size_t off) {
    uint64_t v = 0;
    for (int i = 0; i < 8; i++) v |= (uint64_t)p[off + (size_t)i] << (8 * i);
    return v;
}

static size_t data_start_of(const uint8_t* b) {
    uint32_t nsec = get_u32(b, 20);
    size_t table_end = 128u + 32u * (size_t)nsec;
    return (table_end + 15u) & ~(size_t)15u;
}

static void fix_all_hashes(uint8_t* b, size_t size) {
    size_t ds = data_start_of(b);
    uint64_t ch = rr__xxh64(b + ds, size - 8u - ds, 0u);
    put_u64(b, 32, ch);
    uint64_t hh = rr__xxh64(b, 120u, 0u);
    put_u64(b, 120, hh);
    uint64_t fh = rr__xxh64(b, size - 8u, 0u);
    put_u64(b, size - 8u, fh);
}

static void fix_trailer(uint8_t* b, size_t size) {
    uint64_t fh = rr__xxh64(b, size - 8u, 0u);
    put_u64(b, size - 8u, fh);
}

static int find_sec_table(const uint8_t* b, const char* tag, size_t* off, size_t* sz,
                          uint32_t* cnt) {
    uint32_t nsec = get_u32(b, 20);
    for (uint32_t i = 0; i < nsec; i++) {
        size_t e = 128u + 32u * (size_t)i;
        if (memcmp(b + e, tag, 4) == 0) {
            if (off) *off = (size_t)get_u64(b, e + 8);
            if (sz) *sz = (size_t)get_u64(b, e + 16);
            if (cnt) *cnt = get_u32(b, e + 24);
            return (int)i;
        }
    }
    return -1;
}

static void expect_status(const uint8_t* b, size_t n, rr_status want, const char* label) {
    rr_level_gpu* lvl = NULL;
    rr_status st = (rr_status)rr_level_load(b, n, &lvl);
    checks++;
    if (st != want) {
        printf("FAIL: %s: status=%d (%s) want=%d (%s) err='%s'\n", label,
               (int)st, rr_status_string(st), (int)want, rr_status_string(want),
               rr_last_error());
        fails++;
    }
    if (want == RR_OK) {
        if (!lvl) {
            printf("FAIL: %s: RR_OK but lvl==NULL (%s:%d)\n", label, __FILE__, __LINE__);
            fails++;
        }
    } else {
        if (lvl != NULL) {
            printf("FAIL: %s: error status but lvl!=NULL (%s:%d)\n", label, __FILE__, __LINE__);
            fails++;
            rr_level_free(lvl);
        }
        if (rr_last_error()[0] == '\0') {
            printf("FAIL: %s: empty rr_last_error on error (%s:%d)\n", label, __FILE__, __LINE__);
            fails++;
        }
    }
    rr_level_free(lvl);
}

static int check_mode(const char* path) {
    size_t n = 0;
    uint8_t* b = slurp(path, &n);
    if (!b) {
        fprintf(stderr, "check: cannot read %s\n", path);
        return 2;
    }
    rr_level_gpu* lvl = NULL;
    rr_status st = (rr_status)rr_level_load(b, n, &lvl);
    free(b);
    if (st != RR_OK) {
        fprintf(stderr, "check: FAIL %s (%s): %s\n", rr_status_string(st),
                rr_status_string(st), rr_last_error());
        return 1;
    }
    rr_level_info info;
    memset(&info, 0, sizeof(info));
    info.struct_size = (uint32_t)sizeof(info);
    st = (rr_status)rr_level_info_get(lvl, &info);
    if (st != RR_OK) {
        fprintf(stderr, "check: info_get failed: %s\n", rr_last_error());
        rr_level_free(lvl);
        return 1;
    }
    rr__mesh_view mv;
    rr__texture_view tv;
    rr__lightmap_view lv_view;
    if (rr__level_mesh_count(lvl) > 0u) {
        if (!rr__level_mesh_get(lvl, 0u, &mv)) {
            fprintf(stderr, "check: FAIL mesh view 0\n");
            rr_level_free(lvl);
            return 1;
        }
    }
    if (rr__level_texture_count(lvl) > 0u) {
        if (!rr__level_texture_get(lvl, 0u, &tv)) {
            fprintf(stderr, "check: FAIL texture view 0\n");
            rr_level_free(lvl);
            return 1;
        }
    }
    if (rr__level_lightmap_count(lvl) > 0u) {
        if (!rr__level_lightmap_get(lvl, 0u, &lv_view)) {
            fprintf(stderr, "check: FAIL lightmap view 0\n");
            rr_level_free(lvl);
            return 1;
        }
    }
    if (rr__level_geometry_is_bsp(lvl)) {
        rr__bsp_view bv;
        rr__leaf_view lfview;
        if (rr__level_bsp_count(lvl) > 0u && !rr__level_bsp_get(lvl, 0u, &bv)) {
            fprintf(stderr, "check: FAIL bsp view 0\n");
            rr_level_free(lvl);
            return 1;
        }
        if (rr__level_leaf_count(lvl) > 0u && !rr__level_leaf_get(lvl, 0u, &lfview)) {
            fprintf(stderr, "check: FAIL leaf view 0\n");
            rr_level_free(lvl);
            return 1;
        }
        if (rr__level_leaf_count(lvl) > 0u && rr__level_leaf_count(lvl) <= 4096u) {
            uint8_t pvs_bits[512];
            size_t need = ((size_t)rr__level_leaf_count(lvl) + 7u) / 8u;
            if (!rr__level_leaf_pvs_expand(lvl, 0u, pvs_bits, need)) {
                fprintf(stderr, "check: FAIL leaf pvs expand 0\n");
                rr_level_free(lvl);
                return 1;
            }
        }
    }
    printf("check: OK name='%s' gates=%u ckpts=%u triggers=%u content_hash=0x%016llx "
           "source_hash=0x%016llx meshes=%u textures=%u lightmaps=%u tris=%u verts=%u "
           "geom=%llu tex=%llu lm=%llu bsp=%u leaves=%u pvs_bytes=%llu\n",
           info.name, info.gate_count, info.checkpoint_count, info.trigger_count,
           (unsigned long long)info.content_hash, (unsigned long long)info.source_hash,
           rr__level_mesh_count(lvl), rr__level_texture_count(lvl),
           rr__level_lightmap_count(lvl), info.tri_count, info.vertex_count,
           (unsigned long long)info.geometry_bytes,
           (unsigned long long)info.texture_bytes,
           (unsigned long long)info.lightmap_bytes,
           rr__level_bsp_count(lvl), rr__level_leaf_count(lvl),
           (unsigned long long)rr__level_pvs_size(lvl));
    rr_level_free(lvl);
    return 0;
}

static void test_asset_level(const char* path) {
    size_t n = 0;
    uint8_t* b = slurp(path, &n);
    CHECK(b != NULL, "asset fixture readable");
    if (!b) return;
    rr_level_gpu* lvl = NULL;
    rr_status st = (rr_status)rr_level_load(b, n, &lvl);
    CHECK(st == RR_OK, "asset level load -> RR_OK");
    if (st == RR_OK && lvl) {
        rr_level_info info;
        memset(&info, 0, sizeof(info));
        info.struct_size = (uint32_t)sizeof(info);
        CHECK((rr_status)rr_level_info_get(lvl, &info) == RR_OK, "asset info_get OK");
        CHECK(info.tri_count > 0u, "asset tri_count > 0");
        CHECK(info.vertex_count > 0u, "asset vertex_count > 0");
        CHECK(info.geometry_bytes > 0u, "asset geometry_bytes > 0");
        CHECK(info.texture_bytes > 0u, "asset texture_bytes > 0");
        CHECK(info.lightmap_pages > 0u, "asset lightmap_pages > 0");
        CHECK(info.lightmap_bytes > 0u, "asset lightmap_bytes > 0");
        uint32_t mc = rr__level_mesh_count(lvl);
        uint32_t tc = rr__level_texture_count(lvl);
        uint32_t lc = rr__level_lightmap_count(lvl);
        CHECK(mc > 0u, "asset mesh_count > 0");
        CHECK(tc > 0u, "asset texture_count > 0");
        CHECK(lc > 0u, "asset lightmap_count > 0");
        CHECK((rr_status)rr_level_info_get(lvl, &info) == RR_OK, "asset info_get repeat OK");
        uint64_t sum_v = 0, sum_t = 0;
        for (uint32_t i = 0; i < mc; i++) {
            rr__mesh_view mv;
            CHECK(rr__level_mesh_get(lvl, i, &mv) == 1, "mesh view get");
            CHECK(mv.vertex_count > 0u && mv.index_count > 0u, "mesh view counts");
            CHECK((mv.index_count % 3u) == 0u, "mesh view index_count %3");
            CHECK(mv.vertices != NULL && mv.indices != NULL, "mesh view pointers");
            CHECK(mv.vertex_format <= 1u, "mesh view vertex_format");
            CHECK((mv.vertex_offset % 16ull) == 0ull && (mv.index_offset % 16ull) == 0ull,
                  "mesh view blocks 16-aligned");
            int idx_ok = 1;
            for (uint32_t k = 0; k < mv.index_count; k++) {
                if (rr__mesh_index_at(&mv, k) >= mv.vertex_count) idx_ok = 0;
            }
            CHECK(idx_ok, "mesh view indices in vertex range");
            sum_v += mv.vertex_count;
            sum_t += mv.index_count / 3u;
        }
        CHECK(sum_v == info.vertex_count, "mesh vertex sum == info.vertex_count");
        CHECK(sum_t == info.tri_count, "mesh tri sum == info.tri_count");
        {
            rr__mesh_view bad_mv;
            rr__texture_view bad_tv;
            rr__lightmap_view bad_lm;
            CHECK(rr__level_mesh_get(lvl, mc, &bad_mv) == 0, "mesh view out of range");
            CHECK(rr__level_texture_get(lvl, tc, &bad_tv) == 0, "texture view out of range");
            CHECK(rr__level_lightmap_get(lvl, lc, &bad_lm) == 0, "lightmap view out of range");
            CHECK(rr__level_mesh_get(NULL, 0u, &bad_mv) == 0, "mesh view NULL level");
            CHECK(rr__level_mesh_get(lvl, 0u, NULL) == 0, "mesh view NULL out");
        }
        for (uint32_t i = 0; i < tc; i++) {
            rr__texture_view tv;
            CHECK(rr__level_texture_get(lvl, i, &tv) == 1, "texture view get");
            CHECK(tv.data != NULL && tv.data_size > 0u, "texture view data");
            CHECK(tv.format <= 7u && tv.mip_count >= 1u, "texture view format/mips");
            CHECK((tv.data_offset % 16ull) == 0ull, "texture data 16-aligned");
        }
        for (uint32_t i = 0; i < lc; i++) {
            rr__lightmap_view lm;
            CHECK(rr__level_lightmap_get(lvl, i, &lm) == 1, "lightmap view get");
            CHECK(lm.data != NULL && lm.data_size > 0u, "lightmap view data");
            CHECK(lm.format <= 2u && (lm.width % 256u) == 0u && (lm.height % 256u) == 0u,
                  "lightmap view format/size");
            CHECK((lm.data_offset % 16ull) == 0ull, "lightmap data 16-aligned");
        }
        CHECK(rr__level_geometry_is_grid(lvl) == 1, "asset level grid geometry");
        CHECK(rr__level_grid_cell_count(lvl) == 144u, "asset grid has 144 cells");
        CHECK(rr__level_surf_count(lvl) == 7u, "asset surf count 7");
        CHECK(rr__level_prop_count(lvl) == 9u, "asset prop count 9");
        CHECK(rr__level_octr_count(lvl) == 5u, "asset recursive octr 5 nodes");
        {
            uint8_t gb[18];
            CHECK(rr__level_grid_vis_expand(lvl, 0u, gb, sizeof(gb)) == 1,
                  "asset grid vis expand 0");
            rr__octr_view ov;
            CHECK(rr__level_octr_get(lvl, 0u, &ov) == 1 && ov.depth == 0u,
                  "asset octr root view");
        }
    } else {
        printf("FAIL: asset load: %s\n", rr_last_error());
        fails++;
    }
    rr_level_free(lvl);
    free(b);
}

static void test_bsp_level(const char* path) {
    size_t n = 0;
    uint8_t* b = slurp(path, &n);
    CHECK(b != NULL, "bsp fixture readable");
    if (!b) return;
    rr_level_gpu* lvl = NULL;
    rr_status st = (rr_status)rr_level_load(b, n, &lvl);
    CHECK(st == RR_OK, "bsp level load -> RR_OK");
    if (st == RR_OK && lvl) {
        rr_level_info info;
        memset(&info, 0, sizeof(info));
        info.struct_size = (uint32_t)sizeof(info);
        CHECK((rr_status)rr_level_info_get(lvl, &info) == RR_OK, "bsp info_get OK");
        CHECK((info.flags & 1u) != 0u, "bsp flags LE set");
        CHECK((info.flags & 8u) != 0u, "bsp flags PVSD set");
        CHECK((info.flags & 4u) == 0u, "bsp flags GRID clear");
        CHECK((info.flags & 2u) != 0u, "bsp flags NAVG set");
        CHECK(rr__level_geometry_is_bsp(lvl) == 1, "bsp geometry detected");
        uint32_t bc = rr__level_bsp_count(lvl);
        uint32_t lc = rr__level_leaf_count(lvl);
        CHECK(bc > 0u && lc > 0u && lc <= 4096u, "bsp/leaf counts in range");
        CHECK(bc == 2u * lc - 1u, "bsp tree has 2*leaves-1 entries");
        CHECK(rr__level_pvs_size(lvl) > 0u, "pvs bytes > 0");
        uint32_t leaf_refs = 0;
        uint32_t internal = 0;
        for (uint32_t i = 0; i < bc; i++) {
            rr__bsp_view bv;
            CHECK(rr__level_bsp_get(lvl, i, &bv) == 1, "bsp view get");
            int plane_ok = 1;
            for (int k = 0; k < 4; k++) {
                if (!(bv.plane[k] == bv.plane[k]) ||
                    bv.plane[k] > 1e30f || bv.plane[k] < -1e30f) plane_ok = 0;
            }
            CHECK(plane_ok, "bsp plane finite");
            float nlen2 = bv.plane[0] * bv.plane[0] + bv.plane[1] * bv.plane[1] +
                          bv.plane[2] * bv.plane[2];
            CHECK(nlen2 >= 0.99f && nlen2 <= 1.01f, "bsp plane unit normal");
            CHECK(bv.reserved == 0u, "bsp reserved zero");
            CHECK(bv.front == -1 || (bv.front >= 0 && (uint32_t)bv.front < bc),
                  "bsp front ref in range");
            CHECK(bv.back == -1 || (bv.back >= 0 && (uint32_t)bv.back < bc),
                  "bsp back ref in range");
            CHECK(bv.front != (int32_t)i && bv.back != (int32_t)i,
                  "bsp node not self-referencing");
            if (bv.leaf_index != 0xFFFFFFFFu) {
                leaf_refs++;
                CHECK(bv.leaf_index < lc, "bsp leaf ref in range");
                CHECK(bv.front == -1 && bv.back == -1, "bsp leaf entry has no children");
            } else {
                internal++;
                CHECK(bv.front != -1 || bv.back != -1, "bsp internal node has a child");
            }
        }
        CHECK(leaf_refs == lc, "every leaf referenced once from BSPL");
        CHECK(internal == lc - 1u, "internal node count == leaves-1");
        size_t need = ((size_t)lc + 7u) / 8u;
        CHECK(need > 0u && need <= 512u, "bsp leaf bitset fits test buffer");
        uint8_t bits[512];
        uint32_t surf_total = 0;
        for (uint32_t i = 0; i < lc; i++) {
            rr__leaf_view lv;
            CHECK(rr__level_leaf_get(lvl, i, &lv) == 1, "leaf view get");
            CHECK((uint64_t)lv.first_surface + (uint64_t)lv.surface_count <=
                  (uint64_t)info.draw_calls_est, "leaf surface range in SURF");
            for (int ax = 0; ax < 3; ax++) {
                CHECK(lv.mins[ax] <= lv.maxs[ax], "leaf mins <= maxs");
            }
            CHECK((lv.flags & ~7u) == 0u, "leaf flags reserved bits zero");
            CHECK(lv.pvs_size > 0u && (lv.pvs_size % 2u) == 0u, "leaf pvs size valid");
            if (need <= sizeof(bits)) {
                memset(bits, 0, sizeof(bits));
                CHECK(rr__level_leaf_pvs_expand(lvl, i, bits, need) == 1,
                      "leaf pvs expand");
                CHECK((bits[i >> 3] & (uint8_t)(1u << (i & 7u))) != 0u,
                      "leaf sees itself in PVS");
            }
            surf_total += lv.surface_count;
        }
        CHECK(surf_total == info.draw_calls_est, "leaf surface ranges cover SURF");
        {
            rr__bsp_view bv;
            rr__leaf_view lv;
            uint8_t small[1];
            CHECK(rr__level_bsp_get(lvl, bc, &bv) == 0, "bsp view out of range");
            CHECK(rr__level_leaf_get(lvl, lc, &lv) == 0, "leaf view out of range");
            CHECK(rr__level_bsp_get(NULL, 0u, &bv) == 0, "bsp view NULL level");
            CHECK(rr__level_bsp_get(lvl, 0u, NULL) == 0, "bsp view NULL out");
            CHECK(rr__level_leaf_get(lvl, 0u, NULL) == 0, "leaf view NULL out");
            CHECK(rr__level_leaf_pvs_expand(lvl, lc, bits, sizeof(bits)) == 0,
                  "pvs expand leaf out of range");
            CHECK(rr__level_leaf_pvs_expand(lvl, 0u, small, sizeof(small)) == 0,
                  "pvs expand buffer too small");
            CHECK(rr__level_leaf_pvs_expand(lvl, 0u, NULL, need) == 0,
                  "pvs expand NULL out");
        }
    } else {
        printf("FAIL: bsp load: %s\n", rr_last_error());
        fails++;
    }
    rr_level_free(lvl);

    if (get_u64(b, 24) == (uint64_t)n && n >= 136u) {
        uint8_t* m = (uint8_t*)malloc(n);
        CHECK(m != NULL, "alloc bsp mutation buffer");
        if (m) {
            size_t boff = 0, bsz = 0, loff = 0, lsz = 0, poff = 0, psz = 0;
            uint32_t bcnt = 0, lcnt = 0, pcnt = 0;
            int bi = find_sec_table(b, "BSPL", &boff, &bsz, &bcnt);
            int li = find_sec_table(b, "LEAF", &loff, &lsz, &lcnt);
            int pi = find_sec_table(b, "PVSD", &poff, &psz, &pcnt);
            CHECK(bi >= 0 && li >= 0 && pi >= 0, "bsp file has BSPL/LEAF/PVSD");
            if (bi >= 0 && li >= 0 && pi >= 0 && bcnt > 0 && lcnt > 0) {
#define BRESET() memcpy(m, b, n)
                BRESET();
                put_u32(m, 16u, get_u32(m, 16u) & ~8u);
                fix_all_hashes(m, n);
                expect_status(m, n, RR_ERR_FORMAT, "bsp flags PVSD bit mismatch");

                BRESET();
                put_u32(m, boff + 16u, 0x7FFFFFFFu);
                fix_all_hashes(m, n);
                expect_status(m, n, RR_ERR_FORMAT, "bsp front ref out of range");

                BRESET();
                put_u32(m, boff + 20u, 0x7FFFFFFFu);
                fix_all_hashes(m, n);
                expect_status(m, n, RR_ERR_FORMAT, "bsp back ref out of range");

                BRESET();
                put_u32(m, boff + 28u, 1u);
                fix_all_hashes(m, n);
                expect_status(m, n, RR_ERR_FORMAT, "bsp reserved nonzero");

                BRESET();
                put_u32(m, boff + 0u, 0u);
                put_u32(m, boff + 4u, 0u);
                put_u32(m, boff + 8u, 0u);
                fix_all_hashes(m, n);
                expect_status(m, n, RR_ERR_FORMAT, "bsp zero plane normal");

                /* find a leaf entry and break its leaf_index */
                int leaf_entry_found = 0;
                for (uint32_t k = 0; k < bcnt; k++) {
                    if (get_u32(b, boff + 32u * (size_t)k + 24u) != 0xFFFFFFFFu) {
                        BRESET();
                        put_u32(m, boff + 32u * (size_t)k + 24u, 9999u);
                        fix_all_hashes(m, n);
                        expect_status(m, n, RR_ERR_FORMAT, "bsp leaf index out of range");
                        leaf_entry_found = 1;
                        break;
                    }
                }
                CHECK(leaf_entry_found, "bsp has a leaf entry");

                BRESET();
                put_u32(m, loff + 8u, 0x7F7FFFFFu);
                fix_all_hashes(m, n);
                expect_status(m, n, RR_ERR_FORMAT, "leaf mins > maxs");

                BRESET();
                put_u32(m, loff + 44u, 8u);
                fix_all_hashes(m, n);
                expect_status(m, n, RR_ERR_FORMAT, "leaf flags reserved bits");

                uint32_t pvs_off0 = get_u32(b, loff + 32u);
                uint32_t pvs_sz0 = get_u32(b, loff + 36u);
                CHECK(pvs_sz0 >= 2u && pvs_off0 + pvs_sz0 <= psz,
                      "leaf0 pvs range inside PVSD");

                BRESET();
                put_u32(m, poff + pvs_off0, 0u);
                fix_all_hashes(m, n);
                expect_status(m, n, RR_ERR_FORMAT, "pvs RLE run_len 0");

                BRESET();
                {
                    uint8_t run0 = b[poff + pvs_off0];
                    put_u32(m, poff + pvs_off0, 0u);
                    m[poff + pvs_off0] = (uint8_t)(run0 == 1u ? 2u : 1u);
                }
                fix_all_hashes(m, n);
                expect_status(m, n, RR_ERR_FORMAT, "pvs RLE sum mismatch");

                BRESET();
                put_u32(m, loff + 32u, (uint32_t)psz + 2u);
                fix_all_hashes(m, n);
                expect_status(m, n, RR_ERR_FORMAT, "leaf pvs range outside PVSD");

                BRESET();
                expect_status(m, n - 1u, RR_ERR_FORMAT, "bsp truncated buffer");
#undef BRESET
            }
            free(m);
        }
    }
    free(b);
}

int main(int argc, char** argv) {
    if (argc == 3 && strcmp(argv[1], "--check") == 0) {
        return check_mode(argv[2]);
    }
    const char* fixture_path = NULL;
    const char* asset_fixture = NULL;
    const char* bsp_fixture = NULL;
    int pos_count = 0;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--bsp") == 0) {
            if (i + 1 >= argc) {
                fprintf(stderr, "usage: %s <fixture.mtlvl> [<asset_level.mtlvl>] "
                                "[--bsp <bsp_level.mtlvl>] | --check <file.mtlvl>\n",
                        argv[0]);
                return 2;
            }
            bsp_fixture = argv[++i];
        } else if (argv[i][0] == '-') {
            fprintf(stderr, "usage: %s <fixture.mtlvl> [<asset_level.mtlvl>] "
                            "[--bsp <bsp_level.mtlvl>] | --check <file.mtlvl>\n",
                    argv[0]);
            return 2;
        } else if (pos_count == 0) {
            fixture_path = argv[i];
            pos_count++;
        } else if (pos_count == 1) {
            asset_fixture = argv[i];
            pos_count++;
        } else {
            fprintf(stderr, "usage: %s <fixture.mtlvl> [<asset_level.mtlvl>] "
                            "[--bsp <bsp_level.mtlvl>] | --check <file.mtlvl>\n",
                    argv[0]);
            return 2;
        }
    }
    if (!fixture_path) {
        fprintf(stderr, "usage: %s <fixture.mtlvl> [<asset_level.mtlvl>] "
                        "[--bsp <bsp_level.mtlvl>] | --check <file.mtlvl>\n",
                argv[0]);
        return 2;
    }
    size_t fsize = 0;
    uint8_t* fixture = slurp(fixture_path, &fsize);
    if (!fixture) {
        fprintf(stderr, "cannot read fixture %s\n", fixture_path);
        return 2;
    }
    CHECK(fsize == 15816u, "fixture size == 15816");

    /* ---- valid load + info + golden hashes -------------------------------- */
    rr_level_gpu* lvl = NULL;
    rr_status st = (rr_status)rr_level_load(fixture, fsize, &lvl);
    CHECK(st == RR_OK, "rr_level_load fixture -> RR_OK");
    CHECK(lvl != NULL, "lvl handle non-NULL");
    if (lvl) {
        rr_level_info info;
        memset(&info, 0, sizeof(info));
        info.struct_size = (uint32_t)sizeof(info);
        st = (rr_status)rr_level_info_get(lvl, &info);
        CHECK(st == RR_OK, "rr_level_info_get -> RR_OK");
        CHECK(info.struct_size == (uint32_t)sizeof(rr_level_info), "info.struct_size echoed");
        CHECK(info.format_version == 1u, "format_version == 1");
        CHECK(info.build_tool_version == 0x00010000u, "build_tool_version == 1.0");
        CHECK(info.flags == 0xFu, "flags == 0xF (LE|NAVG|GRID|PVSD)");
        CHECK(info.content_hash == 0x7a2a3b5f73850db7ULL, "content_hash golden");
        CHECK(info.source_hash == 0xe60c85054bfe1557ULL, "source_hash golden");
        CHECK(strcmp(info.name, "Ridge Loop") == 0, "info.name == Ridge Loop");
        CHECK(info.gate_count == 6u, "gate_count == 6");
        CHECK(info.checkpoint_count == 6u, "checkpoint_count == 6");
        CHECK(info.trigger_count == 10u, "trigger_count == 10");
        CHECK(info.tri_count == 0u, "tri_count == 0 (no MESD assets in slice 1)");
        CHECK(info.vertex_count == 0u, "vertex_count == 0");
        CHECK(info.draw_calls_est == 7u, "draw_calls_est == SURF.count (7)");
        CHECK(info.lightmap_pages == 0u, "lightmap_pages == 0");
        CHECK(info.texture_bytes == 0u && info.geometry_bytes == 0u &&
              info.lightmap_bytes == 0u, "blob byte counts == 0");
        CHECK(info.bounds_min[0] == -140.0f && info.bounds_min[1] == -2.0f &&
              info.bounds_min[2] == -140.0f, "bounds_min");
        CHECK(info.bounds_max[0] == 140.0f && info.bounds_max[1] == 80.0f &&
              info.bounds_max[2] == 140.0f, "bounds_max");
        CHECK(rr__level_mesh_count(lvl) == 16u, "fixture has 16 MESI entries");
        CHECK(rr__level_texture_count(lvl) == 0u, "fixture has no TEXI textures");
        CHECK(rr__level_lightmap_count(lvl) == 0u, "fixture has no LMPI lightmaps");
        {
            rr__mesh_view mv;
            rr__texture_view tv;
            rr__lightmap_view lm;
            CHECK(rr__level_mesh_get(lvl, 0u, &mv) == 1, "fixture mesh view get");
            CHECK(mv.vertex_count == 0u && mv.index_count == 0u, "fixture mesh has zero geometry");
            CHECK(mv.vertices == NULL && mv.indices == NULL,
                  "fixture has no MESD vertex/index pointers");
            CHECK(rr__level_mesh_get(lvl, 16u, &mv) == 0, "fixture mesh view out of range");
            CHECK(rr__level_texture_get(lvl, 0u, &tv) == 0, "empty texture view rejected");
            CHECK(rr__level_lightmap_get(lvl, 0u, &lm) == 0, "empty lightmap view rejected");
        }

        /* GRID + grid PVS + SURF + PROP + recursive OCTR views (T-030) */
        {
            CHECK(rr__level_geometry_is_grid(lvl) == 1, "geometry detected as grid");
            CHECK(rr__level_geometry_is_bsp(lvl) == 0, "grid fixture is not bsp");
            rr__grid_view gv;
            CHECK(rr__level_grid_get(lvl, &gv) == 1, "grid view get");
            CHECK(gv.origin_x == -140.0f && gv.origin_z == -140.0f, "grid origin -140");
            CHECK(gv.dim_x == 12u && gv.dim_z == 12u && gv.cell_count == 144u,
                  "grid 12x12 = 144 cells");
            CHECK(gv.cell_size_m == 24.0f && gv.reserved == 0ull, "grid cell size/reserved");
            CHECK(rr__level_grid_cell_count(lvl) == 144u, "grid cell count view");
            CHECK(rr__level_grid_get(NULL, &gv) == 0, "grid view NULL level");
            CHECK(rr__level_grid_get(lvl, NULL) == 0, "grid view NULL out");

            uint32_t surf_n = rr__level_surf_count(lvl);
            CHECK(surf_n == 7u, "surf count == 7");
            for (uint32_t i = 0; i < surf_n; i++) {
                rr__surf_view sv;
                CHECK(rr__level_surf_get(lvl, i, &sv) == 1, "surf view get");
                CHECK(sv.surface_id == i, "surf surface_id equals index");
                CHECK(sv.mesh_id < 16u, "surf mesh_id in range");
                CHECK(sv.material_id < 8u, "surf material_id in range");
            }
            {
                rr__surf_view sv;
                CHECK(rr__level_surf_get(lvl, surf_n, &sv) == 0, "surf view out of range");
                CHECK(rr__level_surf_get(lvl, 0u, NULL) == 0, "surf view NULL out");
            }

            uint32_t need = (144u + 7u) / 8u;
            CHECK(need == 18u, "grid bitset needs 18 bytes");
            uint8_t gbits[144][18];
            uint32_t cursor = 0u;
            int any_partial = 0;
            int any_hidden = 0;
            for (uint32_t i = 0; i < 144u; i++) {
                rr__grid_cell_view cv;
                CHECK(rr__level_grid_cell_get(lvl, i, &cv) == 1, "grid cell view get");
                CHECK(cv.cx == (int16_t)(i % 12u) && cv.cz == (int16_t)(i / 12u),
                      "grid cell cx/cz row-major");
                CHECK(cv.first_surf == cursor, "grid surface ranges contiguous");
                CHECK((uint64_t)cv.first_surf + cv.surf_count <= surf_n,
                      "grid surface range in SURF");
                cursor += cv.surf_count;
                if (cv.vis_offset != 0u) any_partial = 1;
                memset(gbits[i], 0, need);
                CHECK(rr__level_grid_vis_expand(lvl, i, gbits[i], need) == 1,
                      "grid vis expand");
                CHECK((gbits[i][i >> 3] & (uint8_t)(1u << (i & 7u))) != 0u,
                      "grid cell sees itself");
                for (uint32_t j = 0; j < 144u; j++) {
                    if ((gbits[i][j >> 3] & (uint8_t)(1u << (j & 7u))) == 0u) any_hidden = 1;
                }
            }
            CHECK(cursor == surf_n, "grid cell ranges cover all SURF");
            CHECK(any_partial, "fixture grid has at least one PVS cell");
            CHECK(any_hidden, "grid PVS hides at least one cell pair");
            int sym_ok = 1;
            for (uint32_t i = 0; i < 144u && sym_ok; i++) {
                for (uint32_t j = i + 1u; j < 144u; j++) {
                    int bi = (gbits[i][j >> 3] >> (j & 7u)) & 1;
                    int bj = (gbits[j][i >> 3] >> (i & 7u)) & 1;
                    if (bi != bj) { sym_ok = 0; break; }
                }
            }
            CHECK(sym_ok, "grid PVS visibility symmetric");
            {
                rr__grid_cell_view cv;
                uint8_t one[1];
                CHECK(rr__level_grid_cell_get(lvl, 144u, &cv) == 0,
                      "grid cell view out of range");
                CHECK(rr__level_grid_cell_get(lvl, 0u, NULL) == 0,
                      "grid cell view NULL out");
                CHECK(rr__level_grid_vis_expand(lvl, 144u, gbits[0], need) == 0,
                      "grid vis expand out of range");
                CHECK(rr__level_grid_vis_expand(lvl, 0u, one, 1u) == 0,
                      "grid vis expand buffer too small");
                CHECK(rr__level_grid_vis_expand(lvl, 0u, NULL, need) == 0,
                      "grid vis expand NULL out");
            }

            uint32_t prop_n = rr__level_prop_count(lvl);
            CHECK(prop_n == 9u, "prop count == 9");
            uint32_t seen_prop[16];
            memset(seen_prop, 0, sizeof(seen_prop));
            for (uint32_t i = 0; i < prop_n; i++) {
                rr__prop_view pv;
                CHECK(rr__level_prop_get(lvl, i, &pv) == 1, "prop view get");
                CHECK(pv.prop_id < 9u && seen_prop[pv.prop_id] == 0u,
                      "prop_id unique in 0..8");
                if (pv.prop_id < 9u) seen_prop[pv.prop_id] = 1u;
                CHECK(pv.material_id < 8u, "prop material_id in range");
            }
            {
                rr__prop_view pv;
                CHECK(rr__level_prop_get(lvl, prop_n, &pv) == 0, "prop view out of range");
                CHECK(rr__level_prop_get(lvl, 0u, NULL) == 0, "prop view NULL out");
            }
            for (int k = 0; k < 9; k++) CHECK(seen_prop[k] == 1u, "prop id covered once");

            uint32_t oc = rr__level_octr_count(lvl);
            CHECK(oc == 5u, "recursive OCTR node count == 5");
            rr__octr_view rootv;
            CHECK(rr__level_octr_get(lvl, 0u, &rootv) == 1, "octr root get");
            CHECK(rootv.depth == 0u, "octr root depth 0");
            CHECK(rootv.center[0] == 0.0f && rootv.center[1] == 39.0f &&
                  rootv.center[2] == 0.0f, "octr root center from bounds");
            CHECK(rootv.half_extent == 140.0f, "octr root half extent 140");
            CHECK(rootv.child_mask == 0x33u, "octr root mask bits 0,1,4,5");
            CHECK(rootv.first_prop == 0u && rootv.prop_count == 0u,
                  "octr internal node has no direct props");
            uint32_t kids[8];
            int nk = rr__level_octr_children(lvl, 0u, kids, 8u);
            CHECK(nk == 4, "octr root has 4 children");
            if (nk == 4) {
                CHECK(kids[0] == 1u && kids[1] == 2u && kids[2] == 3u && kids[3] == 4u,
                      "octr children are contiguous BFS indices");
            }
            {
                rr__octr_view ov;
                uint32_t smallk[1];
                CHECK(rr__level_octr_get(lvl, oc, &ov) == 0, "octr view out of range");
                CHECK(rr__level_octr_get(lvl, 0u, NULL) == 0, "octr view NULL out");
                CHECK(rr__level_octr_children(lvl, oc, kids, 8u) == -1,
                      "octr children out of range");
                CHECK(rr__level_octr_children(lvl, 0u, smallk, 1u) == -1,
                      "octr children buffer too small");
                CHECK(rr__level_octr_children(lvl, 0u, NULL, 8u) == -1,
                      "octr children NULL out");
            }
            uint32_t leaf_props = 0u;
            uint32_t next_uncovered = 0u;
            for (uint32_t i = 1u; i < oc; i++) {
                rr__octr_view ov;
                CHECK(rr__level_octr_get(lvl, i, &ov) == 1, "octr node get");
                CHECK(ov.depth == 1u, "octr child depth 1");
                CHECK(ov.child_mask == 0u, "octr child is leaf");
                CHECK(ov.prop_count > 0u && ov.prop_count <= 8u, "octr leaf <= 8 props");
                CHECK(ov.first_prop == next_uncovered, "octr leaf ranges contiguous");
                next_uncovered += ov.prop_count;
                leaf_props += ov.prop_count;
                for (uint32_t k = 0; k < ov.prop_count; k++) {
                    rr__prop_view pv;
                    CHECK(rr__level_prop_get(lvl, ov.first_prop + k, &pv) == 1,
                          "octr leaf prop get");
                    for (int ax = 0; ax < 3; ax++) {
                        CHECK(pv.position[ax] >= ov.center[ax] - ov.half_extent - 1e-3f &&
                              pv.position[ax] <= ov.center[ax] + ov.half_extent + 1e-3f,
                              "octr leaf prop inside leaf cube");
                    }
                }
            }
            CHECK(leaf_props == prop_n && next_uncovered == prop_n,
                  "octr leaves cover all PROP once");
        }

        /* deterministic repeated info_get */
        rr_level_info info2;
        memset(&info2, 0, sizeof(info2));
        info2.struct_size = (uint32_t)sizeof(info2);
        CHECK((rr_status)rr_level_info_get(lvl, &info2) == RR_OK, "second info_get OK");
        CHECK(memcmp(&info, &info2, sizeof(info)) == 0, "info_get deterministic");

        /* wrong struct_size / NULL */
        rr_level_info bad;
        memset(&bad, 0, sizeof(bad));
        bad.struct_size = 4u;
        CHECK((rr_status)rr_level_info_get(lvl, &bad) == RR_ERR_INVALID, "info_get bad struct_size");
        CHECK((rr_status)rr_level_info_get(NULL, &info) == RR_ERR_INVALID, "info_get NULL lvl");

        /* CPU probes: raycast + sphere overlap on col_ground (sorted index 3) */
        {
            rr_ray_hit hit;
            memset(&hit, 0, sizeof(hit));
            float o[3] = { 0.0f, 5.0f, 0.0f };
            float d[3] = { 0.0f, -1.0f, 0.0f };
            memset(&hit, 0, sizeof(hit));
            hit.struct_size = (uint32_t)sizeof(hit);
            st = (rr_status)rr_level_raycast(lvl, o, d, 100.0f, &hit);
            CHECK(st == RR_OK, "raycast hits ground");
            CHECK(hit.collider_id == 3u, "raycast collider_id == 3 (col_ground)");
            CHECK(hit.surface == 3u, "raycast surface == dirt (3)");
            CHECK(hit.t > 4.99f && hit.t < 5.01f, "raycast t ~ 5.0");
            CHECK(hit.point[1] > -0.01f && hit.point[1] < 0.01f, "raycast point.y ~ 0");
            float miss_o[3] = { 0.0f, 5.0f, 0.0f };
            float miss_d[3] = { 0.0f, 1.0f, 0.0f };
            CHECK((rr_status)rr_level_raycast(lvl, miss_o, miss_d, 10.0f, &hit) == RR_ERR_INVALID,
                  "raycast miss -> RR_ERR_INVALID");
            CHECK((rr_status)rr_level_raycast(NULL, o, d, 10.0f, &hit) == RR_ERR_INVALID,
                  "raycast NULL lvl -> invalid");
            uint32_t cid = 0xDEADBEEFu;
            float c[3] = { 0.0f, 0.05f, 0.0f };
            CHECK((rr_status)rr_level_overlap_sphere(lvl, c, 0.1f, &cid) == RR_OK,
                  "overlap_sphere hits ground");
            CHECK(cid == 3u, "overlap_sphere collider_id == 3");
            float c2[3] = { 0.0f, 50.0f, 0.0f };
            CHECK((rr_status)rr_level_overlap_sphere(lvl, c2, 0.1f, &cid) == RR_ERR_INVALID,
                  "overlap_sphere miss -> RR_ERR_INVALID");
        }

        /* ---- T-058: exact raycast for box / convex / trimesh + edges ------- */
        {
            rr_ray_hit h;
            float o2[3], d2[3];

            /* box (exact OBB) hit with normal + nearest-hit ordering:
             * col_container_00 = sorted index 0, metal(1), top y = 2.6 */
            o2[0] = -46.0f; o2[1] = 10.0f; o2[2] = 79.6743f;
            d2[0] = 0.0f; d2[1] = -1.0f; d2[2] = 0.0f;
            memset(&h, 0, sizeof(h));
            h.struct_size = (uint32_t)sizeof(h);
            st = (rr_status)rr_level_raycast(lvl, o2, d2, 100.0f, &h);
            CHECK(st == RR_OK, "T-058 box hit OK");
            CHECK(h.collider_id == 0u, "T-058 box nearest id == 0 (container, not ground)");
            CHECK(h.surface == 1u, "T-058 box surface == metal (1)");
            CHECK(h.t > 7.39f && h.t < 7.41f, "T-058 box t ~ 7.4 (top y=2.6)");
            CHECK(h.point[1] > 2.59f && h.point[1] < 2.61f, "T-058 box hit point y ~ 2.6");
            CHECK(h.normal[1] > 0.99f, "T-058 box normal up");

            /* box miss in empty air */
            o2[0] = -46.0f; o2[1] = 10.0f; o2[2] = 79.6743f;
            d2[0] = 1.0f; d2[1] = 0.0f; d2[2] = 0.0f;
            CHECK((rr_status)rr_level_raycast(lvl, o2, d2, 0.5f, &h) == RR_ERR_INVALID,
                  "T-058 box miss -> INVALID");

            /* box origin inside -> t == 0 */
            o2[0] = -46.0f; o2[1] = 1.3f; o2[2] = 79.6743f;
            d2[0] = 0.0f; d2[1] = 1.0f; d2[2] = 0.0f;
            memset(&h, 0, sizeof(h));
            st = (rr_status)rr_level_raycast(lvl, o2, d2, 100.0f, &h);
            CHECK(st == RR_OK && h.t == 0.0f && h.collider_id == 0u,
                  "T-058 box origin inside -> t=0, id 0");

            /* convex (col_ramp = index 4, wood(2)): exact half-space test.
             * Reference (local half-spaces, world ray (50.5589,5,-42.424) down):
             *   t = 3.61538, hit=(50.5589,1.38462,-42.424), normal=(-0.41906,0.90796,0). */
            o2[0] = 50.5589f; o2[1] = 5.0f; o2[2] = -42.424f;
            d2[0] = 0.0f; d2[1] = -1.0f; d2[2] = 0.0f;
            memset(&h, 0, sizeof(h));
            st = (rr_status)rr_level_raycast(lvl, o2, d2, 100.0f, &h);
            CHECK(st == RR_OK, "T-058 convex hit OK");
            CHECK(h.collider_id == 4u, "T-058 convex hit collider_id == 4 (col_ramp)");
            CHECK(h.surface == 2u, "T-058 convex surface == wood (2)");
            CHECK(h.t > 3.605f && h.t < 3.625f, "T-058 convex t ~ 3.6154");
            CHECK(h.point[0] > 50.53f && h.point[0] < 50.59f, "T-058 convex point.x ~ 50.5589");
            CHECK(h.point[1] > 1.37f && h.point[1] < 1.40f, "T-058 convex point.y ~ 1.3846");
            CHECK(h.point[2] > -42.45f && h.point[2] < -42.39f, "T-058 convex point.z ~ -42.424");
            CHECK(h.normal[0] > -0.43f && h.normal[0] < -0.41f, "T-058 convex normal.x ~ -0.419");
            CHECK(h.normal[1] > 0.89f && h.normal[1] < 0.92f, "T-058 convex normal.y ~ 0.908");
            CHECK(h.normal[2] > -0.02f && h.normal[2] < 0.02f, "T-058 convex normal.z ~ 0");
            CHECK(h.t < 4.99f, "T-058 convex nearer than ground (ordering)");

            /* convex miss: horizontal ray above the ramp */
            o2[0] = 50.5589f; o2[1] = 5.0f; o2[2] = -42.424f;
            d2[0] = 0.0f; d2[1] = 0.0f; d2[2] = 1.0f;
            CHECK((rr_status)rr_level_raycast(lvl, o2, d2, 0.5f, &h) == RR_ERR_INVALID,
                  "T-058 convex miss -> INVALID");

            /* convex origin inside -> t == 0, id 4 */
            o2[0] = 50.5589f; o2[1] = 1.0f; o2[2] = -42.424f;
            d2[0] = 0.0f; d2[1] = 1.0f; d2[2] = 0.0f;
            memset(&h, 0, sizeof(h));
            st = (rr_status)rr_level_raycast(lvl, o2, d2, 100.0f, &h);
            CHECK(st == RR_OK && h.t == 0.0f && h.collider_id == 4u,
                  "T-058 convex origin inside -> t=0, id 4");

            /* max_t boundary on ground (top y=0, ray from y=5 down) */
            o2[0] = 0.0f; o2[1] = 5.0f; o2[2] = 0.0f;
            d2[0] = 0.0f; d2[1] = -1.0f; d2[2] = 0.0f;
            CHECK((rr_status)rr_level_raycast(lvl, o2, d2, 4.9f, &h) == RR_ERR_INVALID,
                  "T-058 max_t below hit -> miss");
            CHECK((rr_status)rr_level_raycast(lvl, o2, d2, 5.0f, &h) == RR_OK,
                  "T-058 max_t == hit -> OK");
            CHECK((rr_status)rr_level_raycast(lvl, o2, d2, 0.0f, &h) == RR_ERR_INVALID,
                  "T-058 max_t == 0 -> miss");

            /* invalid args: zero dir, negative max_t, NaN/Inf */
            d2[0] = 0.0f; d2[1] = 0.0f; d2[2] = 0.0f;
            CHECK((rr_status)rr_level_raycast(lvl, o2, d2, 10.0f, &h) == RR_ERR_INVALID,
                  "T-058 zero dir -> INVALID");
            d2[1] = -1.0f;
            CHECK((rr_status)rr_level_raycast(lvl, o2, d2, -1.0f, &h) == RR_ERR_INVALID,
                  "T-058 negative max_t -> INVALID");
            {
                uint32_t nan_bits = 0x7FC00000u;
                uint32_t inf_bits = 0x7F800000u;
                float nan_v, inf_v;
                memcpy(&nan_v, &nan_bits, sizeof(nan_v));
                memcpy(&inf_v, &inf_bits, sizeof(inf_v));
                float ob[3] = { 0.0f, 5.0f, 0.0f };
                float db[3] = { 0.0f, -1.0f, 0.0f };
                float onan[3] = { 0.0f, nan_v, 0.0f };
                float dnan[3] = { nan_v, -1.0f, 0.0f };
                float dinf[3] = { inf_v, -1.0f, 0.0f };
                CHECK((rr_status)rr_level_raycast(lvl, onan, db, 10.0f, &h) == RR_ERR_INVALID,
                      "T-058 NaN origin -> INVALID");
                CHECK((rr_status)rr_level_raycast(lvl, ob, dnan, 10.0f, &h) == RR_ERR_INVALID,
                      "T-058 NaN dir -> INVALID");
                CHECK((rr_status)rr_level_raycast(lvl, ob, dinf, 10.0f, &h) == RR_ERR_INVALID,
                      "T-058 Inf dir -> INVALID");
                CHECK((rr_status)rr_level_raycast(lvl, ob, db, nan_v, &h) == RR_ERR_INVALID,
                      "T-058 NaN max_t -> INVALID");
            }

            /* trimesh: .mtlvl v1 COLL has no mesh/triangle linkage (canon gap),
             * so the raycast uses the collider half_extents OBB as the
             * conservative estimate. The fixture trimesh (col_rock_arch, index 5)
             * has zero half_extents; patch it to a 2 m box and exercise the path. */
            {
                size_t coff = 0, csz = 0;
                uint32_t ccnt = 0;
                CHECK(find_sec_table(fixture, "COLL", &coff, &csz, &ccnt) >= 0,
                      "T-058 fixture has COLL");
                int tri_idx = -1;
                for (uint32_t ci = 0; ci < ccnt; ci++) {
                    if (fixture[coff + 64u * (size_t)ci + 4u] == 2u) {
                        tri_idx = (int)ci;
                        break;
                    }
                }
                CHECK(tri_idx == 5, "T-058 trimesh index 5 (col_rock_arch)");
                uint8_t* tb = (uint8_t*)malloc(fsize);
                CHECK(tb != NULL, "T-058 alloc trimesh buffer");
                if (tb && tri_idx >= 0) {
                    memcpy(tb, fixture, fsize);
                    size_t hb = coff + 64u * (size_t)tri_idx;
                    put_f32(tb, hb + 36u, 2.0f);
                    put_f32(tb, hb + 40u, 2.0f);
                    put_f32(tb, hb + 44u, 2.0f);
                    fix_all_hashes(tb, fsize);
                    rr_level_gpu* tl = NULL;
                    CHECK((rr_status)rr_level_load(tb, fsize, &tl) == RR_OK,
                          "T-058 trimesh synthetic load OK");
                    if (tl) {
                        rr_ray_hit th;
                        float to[3] = { 2.5826f, 5.0f, 73.9549f };
                        float td[3] = { 0.0f, -1.0f, 0.0f };
                        memset(&th, 0, sizeof(th));
                        th.struct_size = (uint32_t)sizeof(th);
                        CHECK((rr_status)rr_level_raycast(tl, to, td, 100.0f, &th) == RR_OK,
                              "T-058 trimesh hit OK");
                        CHECK(th.collider_id == 5u, "T-058 trimesh id 5");
                        CHECK(th.surface == 3u, "T-058 trimesh surface dirt (3)");
                        CHECK(th.t > 2.99f && th.t < 3.01f, "T-058 trimesh t ~ 3.0");
                        CHECK(th.point[1] > 1.99f && th.point[1] < 2.01f,
                              "T-058 trimesh point y ~ 2.0");
                        CHECK(th.normal[1] > 0.99f, "T-058 trimesh normal up");
                        CHECK(th.t < 4.99f, "T-058 trimesh nearer than ground (ordering)");
                        float mo[3] = { 12.5826f, 5.0f, 73.9549f };
                        rr_status tst = (rr_status)rr_level_raycast(tl, mo, td, 1.0f, &th);
                        CHECK(tst == RR_ERR_INVALID, "T-058 trimesh miss -> INVALID");
                        rr_level_free(tl);
                    }
                    free(tb);
                }
            }

            /* convex exact path with a round tail: the sloped plane written as
             * f32 (same as the fixture) plus exact axis planes lets the tail
             * parser stop at V=8,P=6 and run the exact half-space test. */
            {
                size_t coff = 0, csz = 0;
                uint32_t ccnt = 0;
                CHECK(find_sec_table(fixture, "COLL", &coff, &csz, &ccnt) >= 0,
                      "T-058 fixture COLL for round tail");
                uint64_t hdr_bytes = 64ull * (uint64_t)ccnt;
                uint64_t tail_off = (uint64_t)coff + hdr_bytes;
                uint8_t* rb = (uint8_t*)malloc(fsize);
                CHECK(rb != NULL, "T-058 alloc round-tail buffer");
                if (rb) {
                    memcpy(rb, fixture, fsize);
                    /* V=8 verts (96 B) at tail_off; P=6 planes after it. Use
                     * f32-rounded unit normals for the 5 axis planes plus the
                     * ramp's sloped plane (already an f32 unit normal), so the
                     * tail parser reaches V=8,P=6 and the hull is exact: the ray
                     * hits the sloped plane at y=1.3846 (t=3.6154, same as the
                     * fixture's exact convex result). */
                    uint64_t plane_off = tail_off + 12ull * 8ull;
                    static const float planes[6][4] = {
                        { -1.0f, 0.0f, 0.0f, -4.0f },
                        { 0.0f, -1.0f, 0.0f, 0.0f },
                        { 0.0f, 0.0f, 1.0f, -3.0f },
                        { 0.0f, 0.9079593845004515f, -0.41905817746174684f, -1.2571745323852406f },
                        { 0.0f, 1.0f, 0.0f, -2.4f },
                        { 1.0f, 0.0f, 0.0f, -4.0f }
                    };
                    for (int j = 0; j < 6; j++) {
                        for (int k = 0; k < 4; k++) {
                            put_f32(rb, (size_t)(plane_off + 16ull * (uint64_t)j +
                                                 4ull * (uint64_t)k), planes[j][k]);
                        }
                    }
                    fix_all_hashes(rb, fsize);
                    rr_level_gpu* rl = NULL;
                    CHECK((rr_status)rr_level_load(rb, fsize, &rl) == RR_OK,
                          "T-058 round-tail convex load OK");
                    if (rl) {
                        rr_ray_hit rh;
                        float ro[3] = { 50.5589f, 5.0f, -42.424f };
                        float rd[3] = { 0.0f, -1.0f, 0.0f };
                        memset(&rh, 0, sizeof(rh));
                        rh.struct_size = (uint32_t)sizeof(rh);
                        CHECK((rr_status)rr_level_raycast(rl, ro, rd, 100.0f, &rh) == RR_OK,
                              "T-058 round-tail convex hit OK");
                        CHECK(rh.collider_id == 4u, "T-058 round-tail convex id 4");
                        CHECK(rh.t > 3.605f && rh.t < 3.625f,
                              "T-058 round-tail convex t ~ 3.6154 (sloped plane)");
                        CHECK(rh.point[1] > 1.37f && rh.point[1] < 1.40f,
                              "T-058 round-tail convex hit y ~ 1.3846");
                        CHECK(rh.normal[1] > 0.89f && rh.normal[1] < 0.92f,
                              "T-058 round-tail convex normal.a ~ 0.908");
                        rr_level_free(rl);
                    }
                    free(rb);
                }
            }
        }

        /* GL upload/level_id stubs */
        CHECK((rr_status)rr_upload_level(lvl) == RR_ERR_GL, "rr_upload_level stub -> RR_ERR_GL");
        CHECK(rr_level_id() == 0u, "rr_level_id == 0 without upload");
        rr_level_unload();
    }
    rr_level_free(lvl);

    /* loader copies input: free/overwrite caller buffer, level still usable */
    {
        uint8_t* copy = (uint8_t*)malloc(fsize);
        CHECK(copy != NULL, "alloc copy");
        if (copy) {
            memcpy(copy, fixture, fsize);
            rr_level_gpu* lv2 = NULL;
            CHECK((rr_status)rr_level_load(copy, fsize, &lv2) == RR_OK, "load from copy OK");
            memset(copy, 0xAA, fsize);
            free(copy);
            if (lv2) {
                rr_level_info inf;
                memset(&inf, 0, sizeof(inf));
                inf.struct_size = (uint32_t)sizeof(inf);
                CHECK((rr_status)rr_level_info_get(lv2, &inf) == RR_OK, "info after caller buffer freed");
                CHECK(inf.content_hash == 0x7a2a3b5f73850db7ULL, "hash after caller buffer freed");
                rr_level_free(lv2);
            }
        }
    }

    /* repeated load deterministic */
    {
        rr_level_gpu* l1 = NULL;
        rr_level_gpu* l2 = NULL;
        CHECK((rr_status)rr_level_load(fixture, fsize, &l1) == RR_OK, "repeat load 1");
        CHECK((rr_status)rr_level_load(fixture, fsize, &l2) == RR_OK, "repeat load 2");
        if (l1 && l2) {
            rr_level_info i1, i2;
            memset(&i1, 0, sizeof(i1)); memset(&i2, 0, sizeof(i2));
            i1.struct_size = (uint32_t)sizeof(i1); i2.struct_size = (uint32_t)sizeof(i2);
            CHECK((rr_status)rr_level_info_get(l1, &i1) == RR_OK && (rr_status)rr_level_info_get(l2, &i2) == RR_OK,
                  "repeat info_get");
            CHECK(memcmp(&i1, &i2, sizeof(i1)) == 0, "repeat info identical");
        }
        rr_level_free(l1);
        rr_level_free(l2);
    }

    /* argument validation */
    {
        rr_level_gpu* out = (rr_level_gpu*)0x1;
        CHECK((rr_status)rr_level_load(NULL, fsize, &out) == RR_ERR_INVALID, "load NULL buf -> invalid");
        CHECK(out == NULL, "load NULL buf clears *out");
        CHECK((rr_status)rr_level_load(fixture, fsize, NULL) == RR_ERR_INVALID, "load NULL out -> invalid");
        CHECK((rr_status)rr_level_load(fixture, 0, &out) == RR_ERR_FORMAT, "load size 0 -> format");
        CHECK((rr_status)rr_level_load(fixture, 100, &out) == RR_ERR_FORMAT, "load size 100 -> format");
        rr_level_free(NULL); /* must not crash */
    }

    /* ---- corruptions ------------------------------------------------------ */
    if (fsize >= 136u) {
        uint8_t* b = (uint8_t*)malloc(fsize);
        CHECK(b != NULL, "alloc corruption buffer");
        if (b) {
#define RESET() memcpy(b, fixture, fsize)
#define EXPECT(want, label) expect_status(b, fsize, want, label)

            RESET(); b[0] ^= 0xFFu;
            EXPECT(RR_ERR_FORMAT, "bad magic");

            RESET(); put_u32(b, 8, 2u);
            EXPECT(RR_ERR_FORMAT, "bad version 2");

            RESET(); put_u32(b, 12, 64u);
            EXPECT(RR_ERR_FORMAT, "bad header_size");

            RESET(); put_u64(b, 24, (uint64_t)fsize + 1u);
            EXPECT(RR_ERR_FORMAT, "file_size header mismatch");

            RESET(); put_u32(b, 16, 0x6u);
            EXPECT(RR_ERR_FORMAT, "flags without LE bit");

            RESET(); put_u32(b, 16, 0x17u);
            EXPECT(RR_ERR_FORMAT, "flags reserved bits");

            RESET(); put_u32(b, 20, 0u);
            EXPECT(RR_ERR_FORMAT, "section_count 0");

            RESET(); put_u32(b, 20, 33u);
            EXPECT(RR_ERR_FORMAT, "section_count 33");

            RESET(); b[48] ^= 0x01u; /* build_tool_version */
            EXPECT(RR_ERR_FORMAT, "header_hash mismatch");

            RESET(); b[104] ^= 0x01u; /* uuid byte */
            EXPECT(RR_ERR_FORMAT, "header_hash mismatch on uuid");

            RESET(); put_u32(b, 128u + 28u, 161u); /* INFO elem_size */
            expect_status(b, fsize, RR_ERR_FORMAT, "table elem_size mismatch");
            CHECK(strstr(rr_last_error(), "section") != NULL,
                  "table error message mentions section");

            RESET(); put_u32(b, 128u + 8u, get_u32(b, 128u + 8u) + 1u); /* INFO offset */
            EXPECT(RR_ERR_FORMAT, "section offset misaligned");

            RESET(); put_u64(b, 128u + 16u, 0xFFFFFFFFFFFFFFFFull); /* INFO size */
            EXPECT(RR_ERR_FORMAT, "section offset+size overflow");

            RESET(); put_u64(b, 128u + 16u, 0u); /* INFO size 0 -> semantic */
            fix_trailer(b, fsize);
            EXPECT(RR_ERR_FORMAT, "INFO truncated (size 0)");

            /* truncated buffer passed to loader */
            expect_status(b, fsize - 1u, RR_ERR_FORMAT, "truncated buffer (size-1)");

            RESET(); b[900] ^= 0x01u; /* payload byte inside STRT */
            EXPECT(RR_ERR_FORMAT, "payload corrupt -> file_hash mismatch");
            CHECK(strstr(rr_last_error(), "file_hash") != NULL,
                  "payload corrupt error mentions file_hash");

            RESET(); b[900] ^= 0x01u;
            fix_trailer(b, fsize);
            expect_status(b, fsize, RR_ERR_FORMAT, "payload corrupt + fixed trailer -> content_hash");
            CHECK(strstr(rr_last_error(), "content_hash") != NULL,
                  "content_hash mismatch error mentions content_hash");

            /* semantic error with all three hashes valid: bad gate.checkpoint_index */
            RESET();
            {
                size_t goff = 0, gsz = 0;
                uint32_t gcnt = 0;
                int gi = find_sec_table(b, "GATE", &goff, &gsz, &gcnt);
                CHECK(gi >= 0 && gcnt > 0, "fixture has GATE section");
                if (gi >= 0 && gcnt > 0) {
                    put_u32(b, goff + 68u, 999u); /* gate 0 checkpoint_index */
                    fix_all_hashes(b, fsize);
                    expect_status(b, fsize, RR_ERR_FORMAT,
                                  "semantic error (gate checkpoint_index) with valid hashes");
                    CHECK(strstr(rr_last_error(), "GATE") != NULL ||
                          strstr(rr_last_error(), "checkpoint") != NULL,
                          "semantic error message mentions GATE/checkpoint");
                }
            }

            /* semantic error: bad MATL mat_class with valid hashes */
            RESET();
            {
                size_t moff = 0, msz = 0;
                uint32_t mcnt = 0;
                int mi = find_sec_table(b, "MATL", &moff, &msz, &mcnt);
                CHECK(mi >= 0 && mcnt > 0, "fixture has MATL section");
                if (mi >= 0 && mcnt > 0) {
                    put_u32(b, moff + 4u, 9u);
                    fix_all_hashes(b, fsize);
                    expect_status(b, fsize, RR_ERR_FORMAT, "semantic error MATL mat_class");
                }
            }

            /* T-030 semantic errors: GRID/PVSD/OCTR/recursive tree + MESI LOD links */
            RESET();
            {
                size_t goff = 0, gsz = 0, poff = 0, psz = 0;
                size_t ooff = 0, osz = 0, mesioff = 0, mesisz = 0;
                size_t surfo = 0, surfs = 0;
                uint32_t gcnt = 0, pcnt = 0, ocnt = 0, mcnt = 0, scnt = 0;
                int gi = find_sec_table(b, "GRID", &goff, &gsz, &gcnt);
                int pi = find_sec_table(b, "PVSD", &poff, &psz, &pcnt);
                int oi = find_sec_table(b, "OCTR", &ooff, &osz, &ocnt);
                int mi = find_sec_table(b, "MESI", &mesioff, &mesisz, &mcnt);
                int si = find_sec_table(b, "SURF", &surfo, &surfs, &scnt);
                CHECK(gi >= 0 && pi >= 0 && oi >= 0 && mi >= 0 && si >= 0,
                      "fixture has GRID/PVSD/OCTR/MESI/SURF");
                if (gi >= 0 && pi >= 0 && oi >= 0 && mi >= 0 && si >= 0 &&
                    gcnt > 0 && ocnt > 0 && mcnt > 0) {
                    uint32_t nz1 = 0, nz2 = 0, vis_cell = 0;
                    int have_nz1 = 0, have_nz2 = 0, have_vis = 0;
                    for (uint32_t i = 0; i < gcnt; i++) {
                        size_t cb = goff + 32u + 16u * i;
                        uint32_t sc = get_u32(b, cb + 8);
                        uint32_t voff = get_u32(b, cb + 12);
                        if (sc > 0u) {
                            if (!have_nz1) { nz1 = i; have_nz1 = 1; }
                            else if (!have_nz2) { nz2 = i; have_nz2 = 1; }
                        }
                        if (voff != 0u && !have_vis) { vis_cell = i; have_vis = 1; }
                    }
                    CHECK(have_nz1 && have_nz2 && have_vis,
                          "grid fixture has range and PVS cells");
                    if (have_nz1 && have_nz2 && have_vis) {
                        size_t c1 = goff + 32u + 16u * nz1;
                        size_t c2 = goff + 32u + 16u * nz2;
                        size_t cv = goff + 32u + 16u * vis_cell;
                        uint32_t voff = get_u32(b, cv + 12);

                        RESET(); put_u32(b, 16u, get_u32(b, 16u) & ~8u);
                        fix_all_hashes(b, fsize);
                        expect_status(b, fsize, RR_ERR_FORMAT, "grid flags PVSD mismatch");

                        RESET(); put_u32(b, goff + 16u, 0u);
                        fix_all_hashes(b, fsize);
                        expect_status(b, fsize, RR_ERR_FORMAT, "grid cell_size zero");

                        RESET(); put_u64(b, goff + 24u, 1ull);
                        fix_all_hashes(b, fsize);
                        expect_status(b, fsize, RR_ERR_FORMAT, "grid reserved nonzero");

                        RESET(); put_u32(b, c1 + 4u, scnt);
                        fix_all_hashes(b, fsize);
                        expect_status(b, fsize, RR_ERR_FORMAT, "grid surf range outside SURF");

                        RESET(); put_u32(b, c2 + 4u, get_u32(b, c1 + 4u));
                        fix_all_hashes(b, fsize);
                        expect_status(b, fsize, RR_ERR_FORMAT, "grid surf ranges overlap");

                        RESET(); put_u32(b, c1 + 8u, 0u);
                        fix_all_hashes(b, fsize);
                        expect_status(b, fsize, RR_ERR_FORMAT, "grid surf partial coverage");

                        RESET();
                        b[goff + 32u] = 99u;
                        fix_all_hashes(b, fsize);
                        expect_status(b, fsize, RR_ERR_FORMAT, "grid cell cx out of range");

                        RESET(); put_u32(b, cv + 12u, (uint32_t)psz + 2u);
                        fix_all_hashes(b, fsize);
                        expect_status(b, fsize, RR_ERR_FORMAT, "grid vis_offset outside PVSD");

                        RESET(); put_u32(b, cv + 12u, (uint32_t)psz - 1u);
                        fix_all_hashes(b, fsize);
                        expect_status(b, fsize, RR_ERR_FORMAT, "grid PVS RLE truncated");

                        RESET();
                        if ((size_t)voff < psz) b[poff + voff] = 0u;
                        fix_all_hashes(b, fsize);
                        expect_status(b, fsize, RR_ERR_FORMAT, "grid PVS RLE run_len 0");

                        RESET();
                        if ((size_t)voff < psz) b[poff + voff] = 0xFFu;
                        fix_all_hashes(b, fsize);
                        expect_status(b, fsize, RR_ERR_FORMAT, "grid PVS RLE sum mismatch");

                        /* vis_offset == 0 means sees all: accepted and expands all-ones */
                        RESET(); put_u32(b, cv + 12u, 0u);
                        fix_all_hashes(b, fsize);
                        {
                            rr_level_gpu* lv0 = NULL;
                            CHECK((rr_status)rr_level_load(b, fsize, &lv0) == RR_OK,
                                  "grid vis_offset=0 accepted (sees all)");
                            if (lv0) {
                                uint8_t bits[18];
                                CHECK(rr__level_grid_vis_expand(lv0, vis_cell, bits,
                                                               sizeof(bits)) == 1,
                                      "grid vis_offset=0 expands");
                                int all_ones = 1;
                                for (int k = 0; k < 18; k++) {
                                    if (bits[k] != 0xFFu) all_ones = 0;
                                }
                                CHECK(all_ones, "grid vis_offset=0 expands to all cells");
                                rr_level_free(lv0);
                            }
                        }
                    }

                    /* OCTR corruptions */
                    RESET(); b[ooff + 23u] = 1u;
                    fix_all_hashes(b, fsize);
                    expect_status(b, fsize, RR_ERR_FORMAT, "octr root depth nonzero");

                    RESET(); b[ooff + 23u] = 8u;
                    fix_all_hashes(b, fsize);
                    expect_status(b, fsize, RR_ERR_FORMAT, "octr depth >= 8");

                    RESET(); put_u32(b, ooff + 12u, 0u);
                    fix_all_hashes(b, fsize);
                    expect_status(b, fsize, RR_ERR_FORMAT, "octr root half_extent zero");

                    RESET(); put_u32(b, ooff + 24u + 16u, 9u);
                    fix_all_hashes(b, fsize);
                    expect_status(b, fsize, RR_ERR_FORMAT, "octr prop range outside PROP");

                    RESET(); b[ooff + 22u] = 0xFFu;
                    fix_all_hashes(b, fsize);
                    expect_status(b, fsize, RR_ERR_FORMAT, "octr child_mask outside section");

                    RESET(); b[ooff + 22u] = 0x32u;
                    fix_all_hashes(b, fsize);
                    expect_status(b, fsize, RR_ERR_FORMAT, "octr disconnected/trailing node");

                    RESET(); b[ooff + 24u + 23u] = 2u;
                    fix_all_hashes(b, fsize);
                    expect_status(b, fsize, RR_ERR_FORMAT, "octr child depth mismatch");

                    RESET(); put_u32(b, ooff + 24u + 0u, 0u);
                    fix_all_hashes(b, fsize);
                    expect_status(b, fsize, RR_ERR_FORMAT, "octr child center mismatch");

                    RESET(); put_u32(b, ooff + 24u + 12u, 0x3F800000u);
                    fix_all_hashes(b, fsize);
                    expect_status(b, fsize, RR_ERR_FORMAT, "octr child half mismatch");

                    /* MESI LOD chain corruptions */
                    RESET();
                    int lod_mesh = -1;
                    for (uint32_t m = 0; m < mcnt; m++) {
                        if (get_u32(b, mesioff + 64u * m + 56u) != 0xFFFFFFFFu) {
                            lod_mesh = (int)m;
                            break;
                        }
                    }
                    CHECK(lod_mesh >= 0, "fixture MESI has a lod_next link");
                    if (lod_mesh >= 0) {
                        uint32_t mn = get_u32(b, mesioff + 64u * (size_t)lod_mesh + 56u);
                        RESET();
                        put_u32(b, mesioff + 64u * (size_t)lod_mesh + 56u,
                                (uint32_t)lod_mesh);
                        fix_all_hashes(b, fsize);
                        expect_status(b, fsize, RR_ERR_FORMAT, "mesi lod_next self");

                        RESET();
                        put_u32(b, mesioff + 64u * (size_t)lod_mesh + 56u, 999u);
                        fix_all_hashes(b, fsize);
                        expect_status(b, fsize, RR_ERR_FORMAT, "mesi lod_next out of range");

                        RESET();
                        put_u32(b, mesioff + 64u * (size_t)lod_mesh + 60u, 0xBF800000u);
                        fix_all_hashes(b, fsize);
                        expect_status(b, fsize, RR_ERR_FORMAT, "mesi lod_distance negative");

                        RESET();
                        if (mn < mcnt) {
                            put_u32(b, mesioff + 64u * (size_t)mn + 56u,
                                    (uint32_t)lod_mesh);
                            fix_all_hashes(b, fsize);
                            expect_status(b, fsize, RR_ERR_FORMAT, "mesi lod_next cycle");
                        }
                    }
                }
            }

            /* unknown tag is ignored (forward compatibility): rename AUDI -> ZZZZ */
            RESET();
            {
                size_t aoff = 0, asz = 0;
                uint32_t acnt = 0;
                int ai = find_sec_table(b, "AUDI", &aoff, &asz, &acnt);
                CHECK(ai >= 0, "fixture has AUDI section");
                if (ai >= 0) {
                    size_t e = 128u + 32u * (size_t)ai;
                    memcpy(b + e, "ZZZZ", 4);
                    fix_trailer(b, fsize);
                    expect_status(b, fsize, RR_OK, "unknown section tag ignored");
                }
            }
#undef RESET
#undef EXPECT
            free(b);
        }
    }

    /* ---- GL stub / status surface smoke ----------------------------------- */
    {
        CHECK(rr_status_string(RR_OK) != NULL, "rr_status_string(OK)");
        CHECK(rr_status_string(RR_ERR_FORMAT) != NULL, "rr_status_string(FORMAT)");
        CHECK(rr_status_string(RR_ERR_BUDGET) != NULL, "rr_status_string(BUDGET)");
        CHECK(rr_status_string((rr_status)99) != NULL, "rr_status_string(unknown)");
        rr_config cfg;
        memset(&cfg, 0, sizeof(cfg));
        cfg.struct_size = (uint32_t)sizeof(cfg);
        CHECK((rr_status)rr_init(&cfg) == RR_ERR_GL, "rr_init stub -> RR_ERR_GL");
        CHECK((rr_status)rr_init(NULL) == RR_ERR_INVALID, "rr_init NULL -> invalid");
        rr_frame_desc fd;
        memset(&fd, 0, sizeof(fd));
        fd.struct_size = (uint32_t)sizeof(fd);
        CHECK((rr_status)rr_render_frame(&fd) == RR_ERR_GL, "rr_render_frame stub -> RR_ERR_GL");
        rr_stats stats;
        memset(&stats, 0, sizeof(stats));
        stats.struct_size = (uint32_t)sizeof(stats);
        rr_get_stats(&stats);
        CHECK(stats.struct_size == (uint32_t)sizeof(stats) && stats.draw_calls == 0u,
              "rr_get_stats zeroes struct");
        CHECK((rr_status)rr_osd_set_font(fixture, 10) == RR_ERR_INVALID, "rr_osd_set_font wrong len");
        rr_shutdown();
        rr_reset_stats();
        rr_set_stats_enabled(0);
    }

    if (asset_fixture) test_asset_level(asset_fixture);
    if (bsp_fixture) test_bsp_level(bsp_fixture);

    free(fixture);
    printf("checks=%d fails=%d\n", checks, fails);
    return fails == 0 ? 0 : 1;
}
