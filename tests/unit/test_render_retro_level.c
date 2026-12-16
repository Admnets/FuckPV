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
    printf("check: OK name='%s' gates=%u ckpts=%u triggers=%u content_hash=0x%016llx "
           "source_hash=0x%016llx meshes=%u textures=%u lightmaps=%u tris=%u verts=%u "
           "geom=%llu tex=%llu lm=%llu\n",
           info.name, info.gate_count, info.checkpoint_count, info.trigger_count,
           (unsigned long long)info.content_hash, (unsigned long long)info.source_hash,
           rr__level_mesh_count(lvl), rr__level_texture_count(lvl),
           rr__level_lightmap_count(lvl), info.tri_count, info.vertex_count,
           (unsigned long long)info.geometry_bytes,
           (unsigned long long)info.texture_bytes,
           (unsigned long long)info.lightmap_bytes);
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
    } else {
        printf("FAIL: asset load: %s\n", rr_last_error());
        fails++;
    }
    rr_level_free(lvl);
    free(b);
}

int main(int argc, char** argv) {
    if (argc == 3 && strcmp(argv[1], "--check") == 0) {
        return check_mode(argv[2]);
    }
    const char* asset_fixture = NULL;
    if (argc == 3 && argv[1][0] != '-') {
        asset_fixture = argv[2];
    } else if (argc != 2) {
        fprintf(stderr, "usage: %s <fixture.mtlvl> [<asset_level.mtlvl>] | "
                        "--check <file.mtlvl>\n", argv[0]);
        return 2;
    }
    size_t fsize = 0;
    uint8_t* fixture = slurp(argv[1], &fsize);
    if (!fixture) {
        fprintf(stderr, "cannot read fixture %s\n", argv[1]);
        return 2;
    }
    CHECK(fsize == 11128u, "fixture size == 11128");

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
        CHECK(info.flags == 0x7u, "flags == 0x7 (LE|NAVG|GRID)");
        CHECK(info.content_hash == 0xe5294f8db7436ff4ULL, "content_hash golden");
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
                CHECK(inf.content_hash == 0xe5294f8db7436ff4ULL, "hash after caller buffer freed");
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

    free(fixture);
    printf("checks=%d fails=%d\n", checks, fails);
    return fails == 0 ? 0 : 1;
}
