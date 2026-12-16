/* rr_level_sections.c — semantic validation of .mtlvl sections (binary_format_mtlvl.md §5.7).
 * All reads are explicit LE; no math.h (finite check is bit-based), no allocations.
 */
#include "rr_level_internal.h"

#include <string.h>

static int fail_sec(const rr_level_gpu* lv, const rr_sec* s, const char* msg) {
    uint32_t idx = (uint32_t)(s - lv->secs);
    rr__set_error("section %u (%.4s) @%llu: %s", idx, s->tag,
                  (unsigned long long)s->offset, msg);
    return 0;
}

static int fail_el(const rr_level_gpu* lv, const rr_sec* s, uint32_t elem, const char* msg) {
    uint32_t idx = (uint32_t)(s - lv->secs);
    rr__set_error("section %u (%.4s) @%llu element %u: %s", idx, s->tag,
                  (unsigned long long)s->offset, elem, msg);
    return 0;
}

static int f_finite(const uint8_t* buf, uint64_t off) {
    return rr__f32_finite_bits(rr__rd_u32(buf + (size_t)off));
}

static int finite_vec(const uint8_t* buf, uint64_t off, unsigned n) {
    for (unsigned i = 0; i < n; i++) {
        if (!f_finite(buf, off + 4ull * (uint64_t)i)) return 0;
    }
    return 1;
}

static uint32_t rd_u16(const uint8_t* p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8);
}

static float f_absf(float x) {
    return x < 0.0f ? -x : x;
}

static int f_near(float a, float b, float tol) {
    return f_absf(a - b) <= tol;
}

static uint32_t popcount8(uint32_t m) {
    uint32_t c = 0u;
    while (m != 0u) {
        c += m & 1u;
        m >>= 1;
    }
    return c;
}

static int check_fixed(const rr_level_gpu* lv, const rr_sec* s, uint32_t elem) {
    if (!s) return 1;
    if (s->count == 0u && s->size == 0u) return 1;
    if (s->elem_size != elem) return fail_sec(lv, s, "unexpected elem_size");
    return 1;
}

static int check_variable(const rr_level_gpu* lv, const rr_sec* s) {
    if (!s) return 1;
    if (s->elem_size != 0u) return fail_sec(lv, s, "expected variable section (elem_size=0)");
    return 1;
}

static uint64_t tex_mip_sum(uint32_t w, uint32_t h, uint32_t mips, uint32_t fmt) {
    uint64_t total = 0;
    uint64_t block = 0, bpp = 0;
    if (fmt == 2u || fmt == 4u) block = 8u;
    else if (fmt == 3u || fmt == 5u || fmt == 6u) block = 16u;
    else if (fmt == 0u) bpp = 4u;
    else if (fmt == 1u) bpp = 2u;
    else if (fmt == 7u) bpp = 1u;
    for (uint32_t m = 0; m < mips; m++) {
        uint32_t ww = (m >= 31u) ? 1u : (w >> m);
        uint32_t hh = (m >= 31u) ? 1u : (h >> m);
        if (ww == 0u) ww = 1u;
        if (hh == 0u) hh = 1u;
        uint64_t add;
        if (block > 0u) {
            uint64_t bw = (uint64_t)(ww / 4u);
            uint64_t bh = (uint64_t)(hh / 4u);
            if (bw == 0u) bw = 1u;
            if (bh == 0u) bh = 1u;
            add = bw * bh * block;
        } else {
            add = (uint64_t)ww * (uint64_t)hh * bpp;
        }
        if (total > UINT64_MAX - add) return UINT64_MAX;
        total += add;
    }
    return total;
}

int rr__sem_validate(const uint8_t* buf, rr_level_gpu* lv) {
    const rr_sec* info = rr__find_section(lv, "INFO");
    const rr_sec* strt = rr__find_section(lv, "STRT");
    const rr_sec* matl = rr__find_section(lv, "MATL");
    const rr_sec* mesi = rr__find_section(lv, "MESI");
    const rr_sec* mesd = rr__find_section(lv, "MESD");
    const rr_sec* texi = rr__find_section(lv, "TEXI");
    const rr_sec* texd = rr__find_section(lv, "TEXD");
    const rr_sec* lmpi = rr__find_section(lv, "LMPI");
    const rr_sec* lmpd = rr__find_section(lv, "LMPD");
    const rr_sec* surf = rr__find_section(lv, "SURF");
    const rr_sec* bspl = rr__find_section(lv, "BSPL");
    const rr_sec* leaf = rr__find_section(lv, "LEAF");
    const rr_sec* pvsd = rr__find_section(lv, "PVSD");
    const rr_sec* grid = rr__find_section(lv, "GRID");
    const rr_sec* prop = rr__find_section(lv, "PROP");
    const rr_sec* octr = rr__find_section(lv, "OCTR");
    const rr_sec* gate = rr__find_section(lv, "GATE");
    const rr_sec* ckpt = rr__find_section(lv, "CKPT");
    const rr_sec* spwn = rr__find_section(lv, "SPWN");
    const rr_sec* trig = rr__find_section(lv, "TRIG");
    const rr_sec* coll = rr__find_section(lv, "COLL");
    const rr_sec* cbvh = rr__find_section(lv, "CBVH");
    const rr_sec* audi = rr__find_section(lv, "AUDI");
    const rr_sec* navg = rr__find_section(lv, "NAVG");

    uint32_t flags = rr__rd_u32(buf + 16);
    uint32_t mat_count = matl ? matl->count : 0u;
    uint32_t mesh_count = mesi ? mesi->count : 0u;
    uint32_t tex_count = texi ? texi->count : 0u;
    uint32_t lm_count = lmpi ? lmpi->count : 0u;
    uint32_t surf_count = surf ? surf->count : 0u;
    uint32_t leaf_count = leaf ? leaf->count : 0u;
    uint32_t bspl_count = bspl ? bspl->count : 0u;
    uint32_t prop_count = prop ? prop->count : 0u;
    uint32_t gate_count = gate ? gate->count : 0u;
    uint32_t ckpt_count = ckpt ? ckpt->count : 0u;
    uint32_t spwn_count = spwn ? spwn->count : 0u;
    uint32_t trig_count = trig ? trig->count : 0u;
    uint32_t coll_count = coll ? coll->count : 0u;
    uint64_t mesd_size = mesd ? mesd->size : 0ull;
    uint64_t texd_size = texd ? texd->size : 0ull;
    uint64_t lmpd_size = lmpd ? lmpd->size : 0ull;
    uint64_t pvsd_size = pvsd ? pvsd->size : 0ull;
    uint32_t grid_cell_count = 0u;

    /* header floats */
    if (!finite_vec(buf, 56, 6)) {
        rr__set_error("header: bounds contain non-finite values");
        return 0;
    }
    for (int ax = 0; ax < 3; ax++) {
        float mn = rr__rd_f32(buf + 56 + 4 * ax);
        float mx = rr__rd_f32(buf + 68 + 4 * ax);
        if (mn > mx) {
            rr__set_error("header: bounds_min[%d] > bounds_max[%d]", ax, ax);
            return 0;
        }
    }
    /* flags consistency with section presence */
    if (((flags >> 1) & 1u) != (navg ? 1u : 0u)) {
        rr__set_error("header flags bit1 (NAVG) does not match section table");
        return 0;
    }
    if (((flags >> 2) & 1u) != (grid ? 1u : 0u)) {
        rr__set_error("header flags bit2 (GRID) does not match section table");
        return 0;
    }
    if (((flags >> 3) & 1u) != (pvsd ? 1u : 0u)) {
        rr__set_error("header flags bit3 (PVSD) does not match section table");
        return 0;
    }

    /* header counts vs sections */
    if (rr__rd_u32(buf + 84) != lm_count) {
        rr__set_error("header lightmap_count %u != LMPI.count %u", rr__rd_u32(buf + 84), lm_count);
        return 0;
    }
    if (rr__rd_u32(buf + 88) != mesh_count) {
        rr__set_error("header mesh_count %u != MESI.count %u", rr__rd_u32(buf + 88), mesh_count);
        return 0;
    }
    if (rr__rd_u32(buf + 92) != tex_count) {
        rr__set_error("header texture_count %u != TEXI.count %u", rr__rd_u32(buf + 92), tex_count);
        return 0;
    }

    /* INFO + STRT */
    if (!info) {
        rr__set_error("missing required INFO section");
        return 0;
    }
    if (info->count != 1u || info->elem_size != 160u || info->size != 160u) {
        return fail_sec(lv, info, "INFO must be count=1, elem_size=160, size=160");
    }
    if (!strt) {
        rr__set_error("missing required STRT section");
        return 0;
    }
    if (!check_variable(lv, strt)) return 0;
    if (strt->size < 4u || (strt->size % 4ull) != 0ull) {
        return fail_sec(lv, strt, "STRT size must be >= 4 and 4-aligned");
    }
    {
        const uint8_t* sp = buf + (size_t)strt->offset;
        uint32_t total = rr__rd_u32(sp);
        if ((uint64_t)total != strt->size) {
            return fail_sec(lv, strt, "STRT total_size does not match section size");
        }
        const uint8_t* ip = buf + (size_t)info->offset;
        uint32_t name_off = rr__rd_u32(ip + 0);
        uint32_t desc_off = rr__rd_u32(ip + 4);
        uint32_t author_off = rr__rd_u32(ip + 8);
        if (!rr__str_valid(sp, (size_t)strt->size, name_off) ||
            !rr__str_valid(sp, (size_t)strt->size, desc_off) ||
            !rr__str_valid(sp, (size_t)strt->size, author_off)) {
            return fail_sec(lv, info, "INFO string offset outside STRT or not NUL-terminated");
        }
        const char* nm = (const char*)(sp + name_off);
        uint32_t k = 0;
        while (k < 63u && nm[k] != '\0') {
            lv->info.name[k] = nm[k];
            k++;
        }
        lv->info.name[k] = '\0';
    }
    {
        const uint8_t* ip = buf + (size_t)info->offset;
        static const uint32_t foffs[26] = {
            28, 32, 44, 48, 52, 56, 60, 64, 68, 72, 76, 80,
            84, 88, 92, 96, 100, 104, 108, 132, 136, 140, 144,
            148, 152, 156
        };
        for (unsigned i = 0; i < 26u; i++) {
            if (!f_finite(buf, info->offset + foffs[i])) {
                return fail_sec(lv, info, "INFO contains non-finite float");
            }
        }
        if (rr__rd_u32(ip + 112) != gate_count) {
            return fail_sec(lv, info, "INFO gate_count != GATE.count");
        }
        if (rr__rd_u32(ip + 116) != ckpt_count) {
            return fail_sec(lv, info, "INFO checkpoint_count != CKPT.count");
        }
        if (rr__rd_u32(ip + 120) != trig_count) {
            return fail_sec(lv, info, "INFO trigger_count != TRIG.count");
        }
        uint32_t sd = rr__rd_u32(ip + 36);
        uint32_t sf = rr__rd_u32(ip + 40);
        if (sd != 0xFFFFFFFFu && sd >= spwn_count) {
            return fail_sec(lv, info, "INFO spawn_default out of SPWN range");
        }
        if (sf != 0xFFFFFFFFu && sf >= spwn_count) {
            return fail_sec(lv, info, "INFO spawn_freestyle out of SPWN range");
        }
    }

    /* fixed element sizes */
    if (!check_fixed(lv, matl, 64u) || !check_fixed(lv, mesi, 64u) ||
        !check_fixed(lv, texi, 40u) || !check_fixed(lv, lmpi, 32u) ||
        !check_fixed(lv, surf, 48u) || !check_fixed(lv, bspl, 32u) ||
        !check_fixed(lv, leaf, 48u) || !check_fixed(lv, prop, 80u) ||
        !check_fixed(lv, octr, 24u) || !check_fixed(lv, gate, 96u) ||
        !check_fixed(lv, ckpt, 64u) || !check_fixed(lv, spwn, 64u) ||
        !check_fixed(lv, cbvh, 32u) || !check_fixed(lv, audi, 64u)) {
        return 0;
    }
    if (!check_variable(lv, mesd) || !check_variable(lv, texd) ||
        !check_variable(lv, lmpd) || !check_variable(lv, pvsd) ||
        !check_variable(lv, grid) || !check_variable(lv, navg)) {
        return 0;
    }

    if ((bspl != NULL) != (leaf != NULL)) {
        rr__set_error("BSPL and LEAF sections must be present together");
        return 0;
    }
    if (bspl && leaf && leaf_count == 0u) {
        return fail_sec(lv, leaf, "LEAF count is zero while BSPL is present");
    }

    /* MATL */
    if (matl) {
        for (uint32_t i = 0; i < matl->count; i++) {
            const uint8_t* p = buf + (size_t)(matl->offset + 64ull * i);
            if (rr__rd_u32(p + 4) > 7u) return fail_el(lv, matl, i, "mat_class > 7");
            uint32_t dt = rr__rd_u32(p + 8);
            uint32_t d2 = rr__rd_u32(p + 12);
            if ((dt != 0xFFFFFFFFu && dt >= tex_count) ||
                (d2 != 0xFFFFFFFFu && d2 >= tex_count)) {
                return fail_el(lv, matl, i, "material texture index out of TEXI range");
            }
            if (!finite_vec(buf, matl->offset + 64ull * i + 20, 1) ||
                !finite_vec(buf, matl->offset + 64ull * i + 24, 4) ||
                !finite_vec(buf, matl->offset + 64ull * i + 40, 1) ||
                !finite_vec(buf, matl->offset + 64ull * i + 44, 2) ||
                !finite_vec(buf, matl->offset + 64ull * i + 52, 2)) {
                return fail_el(lv, matl, i, "material contains non-finite float");
            }
        }
    }

    /* MESI (+ MESD bounds) */
    uint64_t sum_tris = 0;
    uint64_t sum_verts = 0;
    if (mesi) {
        for (uint32_t i = 0; i < mesi->count; i++) {
            uint64_t base = mesi->offset + 64ull * i;
            const uint8_t* p = buf + (size_t)base;
            uint32_t mesh_id = rr__rd_u32(p + 0);
            uint32_t vfmt = rr__rd_u32(p + 4);
            uint32_t vc = rr__rd_u32(p + 8);
            uint32_t ic = rr__rd_u32(p + 12);
            uint64_t voff = rr__rd_u64(p + 16);
            uint64_t ioff = rr__rd_u64(p + 24);
            uint32_t lod_next = rr__rd_u32(p + 56);
            if (mesh_id >= mesh_count) return fail_el(lv, mesi, i, "mesh_id out of range");
            if (vfmt > 2u) return fail_el(lv, mesi, i, "vertex_format > 2");
            if (vc > 60000u) return fail_el(lv, mesi, i, "vertex_count > 60000");
            if ((ic % 3u) != 0u) return fail_el(lv, mesi, i, "index_count not multiple of 3");
            if (!finite_vec(buf, base + 32, 6) || !f_finite(buf, base + 60)) {
                return fail_el(lv, mesi, i, "mesh bounds/lod distance not finite");
            }
            if (lod_next != 0xFFFFFFFFu && lod_next >= mesh_count) {
                return fail_el(lv, mesi, i, "lod_next out of range");
            }
            if (lod_next == i) {
                return fail_el(lv, mesi, i, "lod_next references itself");
            }
            if (rr__rd_f32(p + 60) < 0.0f) {
                return fail_el(lv, mesi, i, "lod_distance_m is negative");
            }
            uint64_t stride = (vfmt == 2u) ? 20ull : 32ull;
            if (mesd) {
                if (voff > mesd_size || (uint64_t)vc * stride > mesd_size - voff) {
                    return fail_el(lv, mesi, i, "vertices outside MESD");
                }
                if (ioff > mesd_size || (uint64_t)ic * 2ull > mesd_size - ioff) {
                    return fail_el(lv, mesi, i, "indices outside MESD");
                }
                if (vc > 0u && (voff % 16ull) != 0ull) {
                    return fail_el(lv, mesi, i, "vertex block not 16-aligned");
                }
                if (ic > 0u && (ioff % 16ull) != 0ull) {
                    return fail_el(lv, mesi, i, "index block not 16-aligned");
                }
                if (vc > 0u) {
                    uint64_t voff_abs = mesd->offset + voff;
                    uint64_t uv_rel = (vfmt == 0u) ? 16ull : ((vfmt == 1u) ? 20ull : 12ull);
                    unsigned uv_n = (vfmt == 0u) ? 4u : 2u;
                    for (uint32_t j = 0; j < vc; j++) {
                        uint64_t vb = voff_abs + stride * (uint64_t)j;
                        if (!finite_vec(buf, vb, 3u)) {
                            return fail_el(lv, mesi, i, "vertex position non-finite");
                        }
                        if (!finite_vec(buf, vb + uv_rel, uv_n)) {
                            return fail_el(lv, mesi, i, "vertex UV non-finite");
                        }
                    }
                }
                if (ic > 0u) {
                    if (vc == 0u) {
                        return fail_el(lv, mesi, i, "indices present with zero vertex_count");
                    }
                    const uint8_t* ibase = buf + (size_t)(mesd->offset + ioff);
                    for (uint32_t k = 0; k < ic; k++) {
                        uint32_t idx = rd_u16(ibase + 2u * (size_t)k);
                        if (idx >= vc) {
                            return fail_el(lv, mesi, i, "mesh index out of vertex range");
                        }
                    }
                }
            } else if (vc != 0u || ic != 0u || voff != 0ull || ioff != 0ull) {
                return fail_el(lv, mesi, i, "mesh references geometry but MESD is absent");
            }
            sum_tris += (uint64_t)(ic / 3u);
            sum_verts += (uint64_t)vc;
        }
        /* LOD chains must be acyclic (follow lod_next up to mesh_count steps). */
        for (uint32_t i = 0; i < mesi->count; i++) {
            uint32_t cur = rr__rd_u32(buf + (size_t)(mesi->offset + 64ull * i) + 56);
            uint32_t steps = 0;
            while (cur != 0xFFFFFFFFu) {
                if (cur >= mesi->count || steps >= mesi->count) {
                    return fail_el(lv, mesi, i, "lod_next chain cycles");
                }
                if (cur == i) {
                    return fail_el(lv, mesi, i, "lod_next chain cycles");
                }
                cur = rr__rd_u32(buf + (size_t)(mesi->offset + 64ull * cur) + 56);
                steps++;
            }
        }
    }
    if ((uint64_t)rr__rd_u32(buf + 96) != sum_tris) {
        rr__set_error("header tri_count %u != sum(mesh.index_count/3) %llu",
                      rr__rd_u32(buf + 96), (unsigned long long)sum_tris);
        return 0;
    }

    /* TEXI/TEXD */
    if (texi) {
        for (uint32_t i = 0; i < texi->count; i++) {
            uint64_t base = texi->offset + 40ull * i;
            const uint8_t* p = buf + (size_t)base;
            uint32_t tex_id = rr__rd_u32(p + 0);
            uint32_t fmt = rr__rd_u32(p + 4);
            uint32_t w = rr__rd_u32(p + 8);
            uint32_t h = rr__rd_u32(p + 12);
            uint32_t mips = rr__rd_u32(p + 16);
            uint32_t tflags = rr__rd_u32(p + 20);
            uint64_t doff = rr__rd_u64(p + 24);
            uint32_t dsz = rr__rd_u32(p + 32);
            uint32_t reserved = rr__rd_u32(p + 36);
            if (tex_id >= texi->count) return fail_el(lv, texi, i, "tex_id out of range");
            if (fmt > 7u) return fail_el(lv, texi, i, "texture format > 7");
            if ((tflags & ~0x7Fu) != 0u) return fail_el(lv, texi, i, "texture flags reserved bits set");
            if (reserved != 0u) return fail_el(lv, texi, i, "texture reserved != 0");
            if (w == 0u || h == 0u) return fail_el(lv, texi, i, "texture size is zero");
            if (mips < 1u || mips > 32u) return fail_el(lv, texi, i, "bad mip_count");
            if (doff > texd_size || (uint64_t)dsz > texd_size - doff) {
                return fail_el(lv, texi, i, "texture data outside TEXD");
            }
            if (dsz > 0u && (doff % 16ull) != 0ull) {
                return fail_el(lv, texi, i, "texture data not 16-aligned");
            }
            if (tex_mip_sum(w, h, mips, fmt) != (uint64_t)dsz) {
                return fail_el(lv, texi, i, "sum(mip sizes) != data_size");
            }
        }
    }

    /* LMPI/LMPD */
    if (lmpi) {
        for (uint32_t i = 0; i < lmpi->count; i++) {
            uint64_t base = lmpi->offset + 32ull * i;
            const uint8_t* p = buf + (size_t)base;
            uint32_t page_id = rr__rd_u32(p + 0);
            uint32_t w = rr__rd_u32(p + 4);
            uint32_t h = rr__rd_u32(p + 8);
            uint32_t fmt = rr__rd_u32(p + 12);
            uint64_t doff = rr__rd_u64(p + 16);
            uint32_t dsz = rr__rd_u32(p + 24);
            if (page_id >= lmpi->count) return fail_el(lv, lmpi, i, "page_id out of range");
            if (!(w == 256u || w == 512u || w == 1024u || w == 2048u) ||
                !(h == 256u || h == 512u || h == 1024u || h == 2048u)) {
                return fail_el(lv, lmpi, i, "lightmap page size invalid");
            }
            if (fmt > 2u) return fail_el(lv, lmpi, i, "lightmap format > 2");
            if (doff > lmpd_size || (uint64_t)dsz > lmpd_size - doff) {
                return fail_el(lv, lmpi, i, "lightmap data outside LMPD");
            }
            if (dsz > 0u && (doff % 16ull) != 0ull) {
                return fail_el(lv, lmpi, i, "lightmap data not 16-aligned");
            }
            uint64_t expect;
            if (fmt == 1u) {
                uint64_t bw = (uint64_t)(w / 4u); uint64_t bh = (uint64_t)(h / 4u);
                if (bw == 0u) bw = 1u;
                if (bh == 0u) bh = 1u;
                expect = bw * bh * 8ull;
            } else {
                expect = (uint64_t)w * (uint64_t)h * 2ull;
            }
            if (expect != (uint64_t)dsz) {
                return fail_el(lv, lmpi, i, "lightmap data_size mismatch");
            }
        }
    }

    /* SURF */
    if (surf) {
        for (uint32_t i = 0; i < surf->count; i++) {
            uint64_t base = surf->offset + 48ull * i;
            const uint8_t* p = buf + (size_t)base;
            uint32_t mesh_id = rr__rd_u32(p + 0);
            uint32_t mat_id = rd_u16(p + 8);
            uint32_t lm_page = rd_u16(p + 10);
            if (mesh_id >= mesh_count) return fail_el(lv, surf, i, "SURF.mesh_id out of range");
            if (mat_id >= mat_count) return fail_el(lv, surf, i, "SURF.material_id out of range");
            if (lm_page != 0xFFFFu && lm_page >= lm_count) {
                return fail_el(lv, surf, i, "SURF.lightmap_page out of range");
            }
            if (!finite_vec(buf, base + 12, 4)) {
                return fail_el(lv, surf, i, "lightmap_rect contains non-finite float");
            }
            uint32_t first_idx = rr__rd_u32(p + 28);
            uint32_t ic = rr__rd_u32(p + 32);
            if (ic > 0u) {
                if (!mesi) return fail_el(lv, surf, i, "SURF indices without MESI");
                const uint8_t* mp = buf + (size_t)(mesi->offset + 64ull * mesh_id);
                uint32_t mic = rr__rd_u32(mp + 12);
                if ((ic % 3u) != 0u) return fail_el(lv, surf, i, "index_count not multiple of 3");
                if (first_idx > mic || ic > mic - first_idx) {
                    return fail_el(lv, surf, i, "SURF index range outside mesh");
                }
            }
            uint32_t leaf_idx = rr__rd_u32(p + 40);
            if (leaf_idx != 0xFFFFFFFFu && leaf_idx >= leaf_count) {
                return fail_el(lv, surf, i, "SURF.leaf_index out of range");
            }
        }
    }

    /* BSPL */
    if (bspl) {
        for (uint32_t i = 0; i < bspl->count; i++) {
            uint64_t base = bspl->offset + 32ull * i;
            const uint8_t* p = buf + (size_t)base;
            if (!finite_vec(buf, base, 4)) {
                return fail_el(lv, bspl, i, "BSP plane contains non-finite float");
            }
            float nx = rr__rd_f32(p + 0);
            float ny = rr__rd_f32(p + 4);
            float nz = rr__rd_f32(p + 8);
            float nlen2 = nx * nx + ny * ny + nz * nz;
            if (!(nlen2 >= 0.99f && nlen2 <= 1.01f)) {
                return fail_el(lv, bspl, i, "BSP plane normal is not unit length");
            }
            int32_t front = (int32_t)rr__rd_u32(p + 16);
            int32_t back = (int32_t)rr__rd_u32(p + 20);
            if (front != -1 && (front < 0 || (uint32_t)front >= bspl_count)) {
                return fail_el(lv, bspl, i, "BSP front index out of range");
            }
            if (back != -1 && (back < 0 || (uint32_t)back >= bspl_count)) {
                return fail_el(lv, bspl, i, "BSP back index out of range");
            }
            if (front == (int32_t)i || back == (int32_t)i) {
                return fail_el(lv, bspl, i, "BSP node references itself");
            }
            uint32_t li = rr__rd_u32(p + 24);
            uint32_t reserved = rr__rd_u32(p + 28);
            if (reserved != 0u) return fail_el(lv, bspl, i, "BSP reserved != 0");
            if (li != 0xFFFFFFFFu && li >= leaf_count) {
                return fail_el(lv, bspl, i, "BSP leaf_index out of range");
            }
            if (li != 0xFFFFFFFFu) {
                if (front != -1 || back != -1) {
                    return fail_el(lv, bspl, i, "BSP leaf entry must have front/back == -1");
                }
            } else if (front == -1 && back == -1) {
                return fail_el(lv, bspl, i, "BSP internal node has no children");
            }
        }
    }

    /* LEAF + PVSD RLE */
    if (leaf) {
        uint64_t expect_pvs = ((uint64_t)leaf->count + 7ull) / 8ull;
        for (uint32_t i = 0; i < leaf->count; i++) {
            uint64_t base = leaf->offset + 48ull * i;
            const uint8_t* p = buf + (size_t)base;
            uint32_t first_s = rr__rd_u32(p + 0);
            uint32_t sc = rr__rd_u32(p + 4);
            if ((uint64_t)first_s + (uint64_t)sc > (uint64_t)surf_count) {
                return fail_el(lv, leaf, i, "leaf surface range outside SURF");
            }
            if (!finite_vec(buf, base + 8, 6)) {
                return fail_el(lv, leaf, i, "leaf mins/maxs non-finite");
            }
            for (int ax = 0; ax < 3; ax++) {
                float mnv = rr__rd_f32(p + 8 + 4 * ax);
                float mxv = rr__rd_f32(p + 20 + 4 * ax);
                if (mnv > mxv) {
                    return fail_el(lv, leaf, i, "leaf mins > maxs");
                }
            }
            uint32_t lflags = rr__rd_u32(p + 44);
            if ((lflags & ~7u) != 0u) {
                return fail_el(lv, leaf, i, "leaf flags reserved bits set");
            }
            uint32_t pvs_off = rr__rd_u32(p + 32);
            uint32_t pvs_sz = rr__rd_u32(p + 36);
            if (pvs_sz > 0u) {
                if (!pvsd) return fail_el(lv, leaf, i, "PVS data without PVSD section");
                if ((uint64_t)pvs_off + (uint64_t)pvs_sz > pvsd_size) {
                    return fail_el(lv, leaf, i, "PVS range outside PVSD");
                }
                if ((pvs_sz % 2u) != 0u) {
                    return fail_el(lv, leaf, i, "PVS RLE size is not even");
                }
                uint64_t sum = 0;
                const uint8_t* pp = buf + (size_t)(pvsd->offset + pvs_off);
                for (uint32_t k = 0; k + 1u < pvs_sz; k += 2u) {
                    uint32_t run = pp[k];
                    if (run == 0u) return fail_el(lv, leaf, i, "PVS RLE run_len == 0");
                    sum += run;
                    if (sum > expect_pvs) break;
                }
                if (sum != expect_pvs) {
                    return fail_el(lv, leaf, i, "PVS RLE sum != ceil(leaf_count/8)");
                }
            }
        }
    }

    /* GRID */
    if (grid) {
        if (grid->size < 32ull) return fail_sec(lv, grid, "GRID header truncated");
        const uint8_t* gp = buf + (size_t)grid->offset;
        if (!f_finite(buf, grid->offset) || !f_finite(buf, grid->offset + 4) ||
            !f_finite(buf, grid->offset + 16)) {
            return fail_sec(lv, grid, "GRID header contains non-finite float");
        }
        uint32_t dim_x = rr__rd_u32(gp + 8);
        uint32_t dim_z = rr__rd_u32(gp + 12);
        uint32_t cell_count = rr__rd_u32(gp + 20);
        uint64_t reserved = rr__rd_u64(gp + 24);
        float cell_size = rr__rd_f32(gp + 16);
        if (dim_x == 0u || dim_z == 0u) return fail_sec(lv, grid, "GRID dimensions are zero");
        if (!(cell_size > 0.0f)) return fail_sec(lv, grid, "GRID cell_size_m must be > 0");
        if (reserved != 0ull) return fail_sec(lv, grid, "GRID reserved != 0");
        if ((uint64_t)dim_x * (uint64_t)dim_z != (uint64_t)cell_count) {
            return fail_sec(lv, grid, "GRID cell_count != dim_x*dim_z");
        }
        if ((uint64_t)grid->size != 32ull + 16ull * (uint64_t)cell_count) {
            return fail_sec(lv, grid, "GRID size != 32 + 16*cell_count");
        }
        if (grid->count != cell_count) return fail_sec(lv, grid, "GRID count != cell_count");
        grid_cell_count = cell_count;
        uint64_t need_pvs = ((uint64_t)cell_count + 7ull) / 8ull;
        uint64_t prev_end = 0ull;
        uint64_t total_sc = 0ull;
        for (uint32_t i = 0; i < cell_count; i++) {
            uint64_t base = grid->offset + 32ull + 16ull * i;
            const uint8_t* p = buf + (size_t)base;
            int32_t cx = (int32_t)(int16_t)(uint16_t)rd_u16(p + 0);
            int32_t cz = (int32_t)(int16_t)(uint16_t)rd_u16(p + 2);
            uint32_t first_s = rr__rd_u32(p + 4);
            uint32_t sc = rr__rd_u32(p + 8);
            uint32_t voff = rr__rd_u32(p + 12);
            if (cx < 0 || (uint32_t)cx >= dim_x || cz < 0 || (uint32_t)cz >= dim_z) {
                return fail_el(lv, grid, i, "grid cell cx/cz out of dimension range");
            }
            if ((uint64_t)first_s + (uint64_t)sc > (uint64_t)surf_count) {
                return fail_el(lv, grid, i, "grid cell surface range outside SURF");
            }
            if ((uint64_t)first_s < prev_end) {
                return fail_el(lv, grid, i, "grid cell surface ranges overlap or are unsorted");
            }
            prev_end = (uint64_t)first_s + (uint64_t)sc;
            total_sc += (uint64_t)sc;
            if (total_sc > (uint64_t)surf_count) {
                return fail_el(lv, grid, i, "grid cell surface ranges cover SURF more than once");
            }
            if (voff != 0u) {
                if (!pvsd || (uint64_t)voff >= pvsd_size) {
                    return fail_el(lv, grid, i, "grid cell vis_offset outside PVSD");
                }
                uint32_t pos = voff;
                uint64_t sum = 0ull;
                for (;;) {
                    if ((uint64_t)pos + 2ull > pvsd_size) {
                        return fail_el(lv, grid, i, "grid PVS RLE truncated at PVSD end");
                    }
                    uint32_t run = buf[(size_t)(pvsd->offset + (uint64_t)pos)];
                    if (run == 0u) {
                        return fail_el(lv, grid, i, "grid PVS RLE run_len == 0");
                    }
                    sum += (uint64_t)run;
                    pos += 2u;
                    if (sum >= need_pvs) break;
                }
                if (sum != need_pvs) {
                    return fail_el(lv, grid, i, "grid PVS RLE sum != ceil(cell_count/8)");
                }
            }
        }
        /* Compiler output covers all SURF; tolerate legacy all-empty bindings
         * (all cells first_surf=0, surf_count=0) from pre-T-030 fixtures. */
        if (total_sc != 0ull && total_sc != (uint64_t)surf_count) {
            return fail_sec(lv, grid, "grid cell surface ranges do not cover all SURF");
        }
        (void)prev_end;
    }

    /* PROP */
    if (prop) {
        for (uint32_t i = 0; i < prop->count; i++) {
            uint64_t base = prop->offset + 80ull * i;
            const uint8_t* p = buf + (size_t)base;
            uint32_t mesh_id = rr__rd_u32(p + 4);
            uint32_t mat_id = rd_u16(p + 8);
            uint32_t akind = p[11];
            if (mesh_id >= mesh_count) return fail_el(lv, prop, i, "PROP.mesh_id out of range");
            if (mat_id >= mat_count) return fail_el(lv, prop, i, "PROP.material_id out of range");
            if (akind > 4u) return fail_el(lv, prop, i, "PROP.anim_kind > 4");
            if (!finite_vec(buf, base + 12, 3) || !finite_vec(buf, base + 24, 4) ||
                !finite_vec(buf, base + 40, 3) || !finite_vec(buf, base + 52, 2) ||
                !finite_vec(buf, base + 64, 3)) {
                return fail_el(lv, prop, i, "PROP contains non-finite float");
            }
            uint32_t cid = rr__rd_u32(p + 60);
            if (cid != 0xFFFFFFFFu && cid >= coll_count) {
                return fail_el(lv, prop, i, "PROP.collider_id out of range");
            }
        }
    }

    /* OCTR (recursive octree; canon §4.14: BFS node order, children stored
     * contiguously by increasing octant bit, max 8 levels -> depth 0..7) */
    if (octr) {
        if (octr->count == 0u) {
            return fail_sec(lv, octr, "OCTR section is empty");
        }
        uint32_t child_cursor = 1u; /* next unassigned child index (nodes are BFS) */
        for (uint32_t i = 0; i < octr->count; i++) {
            if (i >= child_cursor) {
                return fail_el(lv, octr, i, "OCTR node is disconnected (not a child of any parent)");
            }
            uint64_t base = octr->offset + 24ull * i;
            const uint8_t* p = buf + (size_t)base;
            if (!finite_vec(buf, base, 4)) {
                return fail_el(lv, octr, i, "OCTR contains non-finite float");
            }
            float pcx = rr__rd_f32(p + 0);
            float pcy = rr__rd_f32(p + 4);
            float pcz = rr__rd_f32(p + 8);
            float phalf = rr__rd_f32(p + 12);
            uint32_t first_prop = rr__rd_u32(p + 16);
            uint32_t prop_cnt = rd_u16(p + 20);
            uint32_t mask = p[22];
            uint32_t depth = p[23];
            if (!(phalf > 0.0f)) {
                return fail_el(lv, octr, i, "OCTR half_extent must be > 0");
            }
            if ((uint64_t)first_prop + (uint64_t)prop_cnt > (uint64_t)prop_count) {
                return fail_el(lv, octr, i, "OCTR prop range outside PROP");
            }
            if (depth >= 8u) {
                return fail_el(lv, octr, i, "OCTR depth >= 8 (max 8 levels: depth 0..7)");
            }
            if (i == 0u && depth != 0u) {
                return fail_el(lv, octr, i, "OCTR root depth must be 0");
            }
            uint32_t nchild = popcount8(mask);
            if ((uint64_t)child_cursor + (uint64_t)nchild > (uint64_t)octr->count) {
                return fail_el(lv, octr, i, "OCTR child_mask points outside OCTR section");
            }
            for (uint32_t bit = 0; bit < 8u; bit++) {
                if ((mask & (1u << bit)) == 0u) continue;
                uint32_t ci = child_cursor++;
                uint64_t cbase = octr->offset + 24ull * ci;
                const uint8_t* cp = buf + (size_t)cbase;
                float ccx = rr__rd_f32(cp + 0);
                float ccy = rr__rd_f32(cp + 4);
                float ccz = rr__rd_f32(cp + 8);
                float chalf = rr__rd_f32(cp + 12);
                uint32_t cdepth = cp[23];
                if (cdepth != depth + 1u) {
                    return fail_el(lv, octr, ci, "OCTR child depth != parent depth + 1");
                }
                if (ci <= i) {
                    return fail_el(lv, octr, ci, "OCTR child index is not forward (cycle)");
                }
                float tol = 1e-4f * (1.0f + f_absf(phalf));
                if (!f_near(chalf, phalf * 0.5f, tol)) {
                    return fail_el(lv, octr, ci, "OCTR child half_extent != parent/2");
                }
                float ex = pcx + ((bit & 1u) ? chalf : -chalf);
                float ey = pcy + ((bit & 2u) ? chalf : -chalf);
                float ez = pcz + ((bit & 4u) ? chalf : -chalf);
                if (!f_near(ccx, ex, tol) || !f_near(ccy, ey, tol) || !f_near(ccz, ez, tol)) {
                    return fail_el(lv, octr, ci, "OCTR child center is not parent octant center");
                }
            }
        }
        if (child_cursor != octr->count) {
            return fail_sec(lv, octr, "OCTR has unassigned trailing nodes");
        }
    }

    /* GATE */
    if (gate) {
        for (uint32_t i = 0; i < gate->count; i++) {
            uint64_t base = gate->offset + 96ull * i;
            const uint8_t* p = buf + (size_t)base;
            if (rr__rd_u32(p + 4) > 2u) return fail_el(lv, gate, i, "GATE.kind > 2");
            if (!finite_vec(buf, base + 8, 3) || !finite_vec(buf, base + 20, 4) ||
                !finite_vec(buf, base + 36, 2) || !finite_vec(buf, base + 44, 3) ||
                !finite_vec(buf, base + 56, 3) || !finite_vec(buf, base + 76, 3)) {
                return fail_el(lv, gate, i, "GATE contains non-finite float");
            }
            uint32_t ci = rr__rd_u32(p + 68);
            if (ci >= ckpt_count) return fail_el(lv, gate, i, "GATE.checkpoint_index out of range");
            uint32_t bt = rr__rd_u32(p + 88);
            if (bt != 0xFFFFFFFFu && bt >= tex_count) {
                return fail_el(lv, gate, i, "GATE.banner_tex out of range");
            }
        }
    }

    /* CKPT */
    if (ckpt) {
        for (uint32_t i = 0; i < ckpt->count; i++) {
            uint64_t base = ckpt->offset + 64ull * i;
            const uint8_t* p = buf + (size_t)base;
            uint32_t gid = rr__rd_u32(p + 4);
            if (gid != 0xFFFFFFFFu && gid >= gate_count) {
                return fail_el(lv, ckpt, i, "CKPT.gate_id out of range");
            }
            if (!finite_vec(buf, base + 8, 3) || !finite_vec(buf, base + 20, 4) ||
                !finite_vec(buf, base + 36, 1) || !finite_vec(buf, base + 40, 3) ||
                !finite_vec(buf, base + 52, 1)) {
                return fail_el(lv, ckpt, i, "CKPT contains non-finite float");
            }
            if (rr__rd_u32(p + 56) > 1u) return fail_el(lv, ckpt, i, "CKPT.kind > 1");
        }
    }

    /* SPWN */
    if (spwn) {
        for (uint32_t i = 0; i < spwn->count; i++) {
            uint64_t base = spwn->offset + 64ull * i;
            const uint8_t* p = buf + (size_t)base;
            if (rr__rd_u32(p + 4) > 2u) return fail_el(lv, spwn, i, "SPWN.kind > 2");
            if (rr__rd_u32(p + 36) > 4u) return fail_el(lv, spwn, i, "SPWN.drone_class > 4");
            if (!finite_vec(buf, base + 8, 3) || !finite_vec(buf, base + 20, 4) ||
                !finite_vec(buf, base + 40, 1)) {
                return fail_el(lv, spwn, i, "SPWN contains non-finite float");
            }
        }
    }

    /* TRIG */
    if (trig) {
        if (trig->elem_size != 0u && trig->elem_size != 80u) {
            return fail_sec(lv, trig, "TRIG elem_size must be 80 or 0 (plane tail)");
        }
        uint64_t hdr_bytes = 80ull * (uint64_t)trig->count;
        if (trig->size < hdr_bytes) return fail_sec(lv, trig, "TRIG smaller than count*80");
        uint64_t tail_bytes = trig->size - hdr_bytes;
        if ((tail_bytes % 16ull) != 0ull) {
            return fail_sec(lv, trig, "TRIG plane tail is not multiple of 16");
        }
        if (trig->elem_size == 80u && tail_bytes != 0ull) {
            return fail_sec(lv, trig, "TRIG elem_size=80 but plane tail present");
        }
        uint64_t tail_planes = tail_bytes / 16ull;
        for (uint64_t k = 0; k < tail_planes; k++) {
            if (!finite_vec(buf, trig->offset + hdr_bytes + 16ull * k, 4)) {
                return fail_sec(lv, trig, "TRIG plane tail contains non-finite float");
            }
        }
        for (uint32_t i = 0; i < trig->count; i++) {
            uint64_t base = trig->offset + 80ull * i;
            const uint8_t* p = buf + (size_t)base;
            uint32_t shape = p[4];
            uint32_t action = p[5];
            uint32_t once = p[6];
            if (shape > 2u) return fail_el(lv, trig, i, "TRIG.shape > 2");
            if (action > 6u) return fail_el(lv, trig, i, "TRIG.action > 6");
            if (once > 1u) return fail_el(lv, trig, i, "TRIG.once > 1");
            if (!finite_vec(buf, base + 8, 3) || !finite_vec(buf, base + 20, 4) ||
                !finite_vec(buf, base + 36, 3) || !finite_vec(buf, base + 48, 1) ||
                !finite_vec(buf, base + 56, 1)) {
                return fail_el(lv, trig, i, "TRIG contains non-finite float");
            }
            uint32_t ai = rr__rd_u32(p + 52);
            if (action == 0u && ai >= ckpt_count) {
                return fail_el(lv, trig, i, "checkpoint action_index out of range");
            }
            if ((action == 3u || action == 6u) && ai >= strt->size) {
                return fail_el(lv, trig, i, "audio/message action_index outside STRT");
            }
            if ((action == 4u || action == 5u) && ai != 0xFFFFFFFFu && ai >= spwn_count) {
                return fail_el(lv, trig, i, "teleport/respawn action_index out of range");
            }
            uint32_t sid = rr__rd_u32(p + 60);
            if (sid != 0xFFFFFFFFu && !rr__str_valid(buf + (size_t)strt->offset,
                                                       (size_t)strt->size, sid)) {
                return fail_el(lv, trig, i, "TRIG.sound_id is not a valid STRT offset");
            }
            uint32_t po = rr__rd_u32(p + 64);
            uint32_t pc = rr__rd_u32(p + 68);
            if ((uint64_t)po + (uint64_t)pc > tail_planes) {
                return fail_el(lv, trig, i, "TRIG plane_offset/count outside plane tail");
            }
        }
    }

    /* COLL */
    uint64_t total_prims = 0;
    if (coll) {
        if (coll->elem_size != 0u && coll->elem_size != 64u) {
            return fail_sec(lv, coll, "COLL elem_size must be 64 or 0 (tail)");
        }
        if (coll->size < 64ull * (uint64_t)coll->count) {
            return fail_sec(lv, coll, "COLL smaller than count*64");
        }
        for (uint32_t i = 0; i < coll->count; i++) {
            uint64_t base = coll->offset + 64ull * i;
            const uint8_t* p = buf + (size_t)base;
            if (p[4] > 2u) return fail_el(lv, coll, i, "COLL.type > 2");
            if (p[5] > 7u) return fail_el(lv, coll, i, "COLL.surface > 7");
            if (!finite_vec(buf, base + 8, 3) || !finite_vec(buf, base + 20, 4) ||
                !finite_vec(buf, base + 36, 3) || !finite_vec(buf, base + 48, 2)) {
                return fail_el(lv, coll, i, "COLL contains non-finite float");
            }
            uint32_t pc = rr__rd_u32(p + 60);
            if (total_prims > UINT64_MAX - (uint64_t)pc) {
                return fail_el(lv, coll, i, "COLL prim_count overflow");
            }
            total_prims += (uint64_t)pc;
        }
        for (uint32_t i = 0; i < coll->count; i++) {
            const uint8_t* p = buf + (size_t)(coll->offset + 64ull * i);
            uint32_t po = rr__rd_u32(p + 56);
            uint32_t pc = rr__rd_u32(p + 60);
            if (pc > 0u && ((uint64_t)po >= total_prims ||
                            (uint64_t)pc > total_prims - (uint64_t)po)) {
                return fail_el(lv, coll, i, "COLL prim range outside primitive set");
            }
        }
    }
    lv->total_prims = total_prims;

    /* CBVH */
    if (cbvh) {
        for (uint32_t i = 0; i < cbvh->count; i++) {
            uint64_t base = cbvh->offset + 32ull * i;
            const uint8_t* p = buf + (size_t)base;
            if (!finite_vec(buf, base, 6)) {
                return fail_el(lv, cbvh, i, "CBVH contains non-finite float");
            }
            uint32_t a = rr__rd_u32(p + 24);
            uint32_t b = rr__rd_u32(p + 28);
            if ((b & 0x80000000u) != 0u) {
                uint64_t cnt = (uint64_t)(b & 0x7FFFFFFFu);
                if ((uint64_t)a > total_prims || cnt > total_prims - (uint64_t)a) {
                    return fail_el(lv, cbvh, i, "CBVH leaf prim range out of bounds");
                }
            } else {
                if (a >= cbvh->count || b >= cbvh->count) {
                    return fail_el(lv, cbvh, i, "CBVH child index out of bounds");
                }
                if (a == i || b == i) {
                    return fail_el(lv, cbvh, i, "CBVH node references itself");
                }
            }
        }
    }

    /* AUDI */
    if (audi) {
        for (uint32_t i = 0; i < audi->count; i++) {
            uint64_t base = audi->offset + 64ull * i;
            const uint8_t* p = buf + (size_t)base;
            if (!finite_vec(buf, base + 4, 3) || !finite_vec(buf, base + 20, 2) ||
                !finite_vec(buf, base + 32, 3) || !finite_vec(buf, base + 44, 4)) {
                return fail_el(lv, audi, i, "AUDI contains non-finite float");
            }
            if (p[28] > 1u || p[29] > 1u) return fail_el(lv, audi, i, "AUDI loop/has_cone > 1");
            uint32_t sid = rr__rd_u32(p + 16);
            if (!rr__str_valid(buf + (size_t)strt->offset, (size_t)strt->size, sid)) {
                return fail_el(lv, audi, i, "AUDI.sound_id is not a valid STRT offset");
            }
        }
    }

    /* NAVG */
    if (navg) {
        if (navg->size < 16ull) return fail_sec(lv, navg, "NAVG header truncated");
        if (!finite_vec(buf, navg->offset, 2)) {
            return fail_sec(lv, navg, "NAVG header contains non-finite float");
        }
        const uint8_t* np = buf + (size_t)navg->offset;
        uint32_t nodes = rr__rd_u32(np + 8);
        uint32_t edges = rr__rd_u32(np + 12);
        uint64_t expect = 16ull + 24ull * (uint64_t)nodes + 12ull * (uint64_t)edges;
        if (expect != navg->size) {
            return fail_sec(lv, navg, "NAVG size != 16 + 24*nodes + 12*edges");
        }
        for (uint32_t i = 0; i < nodes; i++) {
            uint64_t base = navg->offset + 16ull + 24ull * i;
            if (!finite_vec(buf, base, 4)) {
                return fail_el(lv, navg, i, "NAVG node contains non-finite float");
            }
        }
        uint64_t ebase = navg->offset + 16ull + 24ull * (uint64_t)nodes;
        for (uint32_t i = 0; i < edges; i++) {
            uint64_t base = ebase + 12ull * i;
            const uint8_t* p = buf + (size_t)base;
            if (rd_u16(p) >= nodes || rd_u16(p + 2) >= nodes) {
                return fail_el(lv, navg, i, "NAVG edge node index out of range");
            }
            if (!f_finite(buf, base + 4)) {
                return fail_el(lv, navg, i, "NAVG edge speed is non-finite");
            }
        }
    }

    /* asset-section pointers (into the image copy; no allocation) */
    lv->mesi_data = mesi ? buf + (size_t)mesi->offset : NULL;
    lv->mesh_count = mesh_count;
    lv->mesd_data = mesd ? buf + (size_t)mesd->offset : NULL;
    lv->mesd_size = (size_t)mesd_size;
    lv->texi_data = texi ? buf + (size_t)texi->offset : NULL;
    lv->texture_count = tex_count;
    lv->texd_data = texd ? buf + (size_t)texd->offset : NULL;
    lv->texd_size = (size_t)texd_size;
    lv->lmpi_data = lmpi ? buf + (size_t)lmpi->offset : NULL;
    lv->lightmap_count = lm_count;
    lv->lmpd_data = lmpd ? buf + (size_t)lmpd->offset : NULL;
    lv->lmpd_size = (size_t)lmpd_size;
    lv->bspl_data = bspl ? buf + (size_t)bspl->offset : NULL;
    lv->bsp_count = bspl_count;
    lv->leaf_data = leaf ? buf + (size_t)leaf->offset : NULL;
    lv->leaf_count = leaf_count;
    lv->pvsd_data = pvsd ? buf + (size_t)pvsd->offset : NULL;
    lv->pvsd_size = (size_t)pvsd_size;
    lv->grid_data = grid ? buf + (size_t)grid->offset : NULL;
    lv->grid_size = grid ? (size_t)grid->size : 0u;
    lv->grid_cell_count = grid_cell_count;
    lv->prop_data = prop ? buf + (size_t)prop->offset : NULL;
    lv->prop_count = prop_count;
    lv->octr_data = octr ? buf + (size_t)octr->offset : NULL;
    lv->octr_count = octr ? octr->count : 0u;
    lv->surf_data = surf ? buf + (size_t)surf->offset : NULL;
    lv->surf_count = surf_count;

    /* fill rr_level_info (lv was zeroed by rr__level_parse_validate; name stays) */
    rr_level_info* li = &lv->info;
    li->struct_size = (uint32_t)sizeof(rr_level_info);
    li->format_version = rr__rd_u32(buf + 8);
    li->build_tool_version = rr__rd_u32(buf + 48);
    li->flags = flags;
    li->content_hash = rr__rd_u64(buf + 32);
    li->source_hash = rr__rd_u64(buf + 40);
    li->tri_count = rr__rd_u32(buf + 96);
    li->vertex_count = (sum_verts > 0xFFFFFFFFull) ? 0xFFFFFFFFu : (uint32_t)sum_verts;
    li->draw_calls_est = surf_count;
    li->lightmap_pages = lm_count;
    li->gate_count = gate_count;
    li->checkpoint_count = ckpt_count;
    li->trigger_count = trig_count;
    li->texture_bytes = texd_size;
    li->geometry_bytes = mesd_size;
    li->lightmap_bytes = lmpd_size;
    for (int ax = 0; ax < 3; ax++) {
        li->bounds_min[ax] = rr__rd_f32(buf + 56 + 4 * ax);
        li->bounds_max[ax] = rr__rd_f32(buf + 68 + 4 * ax);
    }
    return 1;
}

/* -------------------------------------------------- asset views (no alloc) */

uint32_t rr__level_mesh_count(const rr_level_gpu* lv) {
    return lv ? lv->mesh_count : 0u;
}

uint32_t rr__level_texture_count(const rr_level_gpu* lv) {
    return lv ? lv->texture_count : 0u;
}

uint32_t rr__level_lightmap_count(const rr_level_gpu* lv) {
    return lv ? lv->lightmap_count : 0u;
}

int rr__level_mesh_get(const rr_level_gpu* lv, uint32_t index, rr__mesh_view* out) {
    if (!out) return 0;
    memset(out, 0, sizeof(*out));
    if (!lv || !lv->mesi_data || index >= lv->mesh_count) return 0;
    const uint8_t* p = lv->mesi_data + 64u * (size_t)index;
    out->mesh_id = rr__rd_u32(p + 0);
    out->vertex_format = rr__rd_u32(p + 4);
    out->vertex_count = rr__rd_u32(p + 8);
    out->index_count = rr__rd_u32(p + 12);
    out->vertex_offset = rr__rd_u64(p + 16);
    out->index_offset = rr__rd_u64(p + 24);
    for (int k = 0; k < 3; k++) {
        out->aabb_min[k] = rr__rd_f32(p + 32 + 4 * k);
        out->aabb_max[k] = rr__rd_f32(p + 44 + 4 * k);
    }
    out->lod_next = rr__rd_u32(p + 56);
    out->lod_distance_m = rr__rd_f32(p + 60);
    if (lv->mesd_data) {
        if (out->vertex_count > 0u && out->vertex_offset <= lv->mesd_size) {
            out->vertices = lv->mesd_data + (size_t)out->vertex_offset;
        }
        if (out->index_count > 0u && out->index_offset <= lv->mesd_size) {
            out->indices = lv->mesd_data + (size_t)out->index_offset;
        }
    }
    return 1;
}

int rr__level_texture_get(const rr_level_gpu* lv, uint32_t index, rr__texture_view* out) {
    if (!out) return 0;
    memset(out, 0, sizeof(*out));
    if (!lv || !lv->texi_data || index >= lv->texture_count) return 0;
    const uint8_t* p = lv->texi_data + 40u * (size_t)index;
    out->tex_id = rr__rd_u32(p + 0);
    out->format = rr__rd_u32(p + 4);
    out->width = rr__rd_u32(p + 8);
    out->height = rr__rd_u32(p + 12);
    out->mip_count = rr__rd_u32(p + 16);
    out->flags = rr__rd_u32(p + 20);
    out->data_offset = rr__rd_u64(p + 24);
    out->data_size = rr__rd_u32(p + 32);
    out->reserved = rr__rd_u32(p + 36);
    if (lv->texd_data && out->data_size > 0u && out->data_offset <= lv->texd_size) {
        out->data = lv->texd_data + (size_t)out->data_offset;
    }
    return 1;
}

int rr__level_lightmap_get(const rr_level_gpu* lv, uint32_t index, rr__lightmap_view* out) {
    if (!out) return 0;
    memset(out, 0, sizeof(*out));
    if (!lv || !lv->lmpi_data || index >= lv->lightmap_count) return 0;
    const uint8_t* p = lv->lmpi_data + 32u * (size_t)index;
    out->page_id = rr__rd_u32(p + 0);
    out->width = rr__rd_u32(p + 4);
    out->height = rr__rd_u32(p + 8);
    out->format = rr__rd_u32(p + 12);
    out->data_offset = rr__rd_u64(p + 16);
    out->data_size = rr__rd_u32(p + 24);
    out->overbright_scale_q8 = rr__rd_u32(p + 28);
    if (lv->lmpd_data && out->data_size > 0u && out->data_offset <= lv->lmpd_size) {
        out->data = lv->lmpd_data + (size_t)out->data_offset;
    }
    return 1;
}

/* -------------------------------------------------- BSP/PVS views (no alloc) */

uint32_t rr__level_bsp_count(const rr_level_gpu* lv) {
    return lv ? lv->bsp_count : 0u;
}

uint32_t rr__level_leaf_count(const rr_level_gpu* lv) {
    return lv ? lv->leaf_count : 0u;
}

size_t rr__level_pvs_size(const rr_level_gpu* lv) {
    return lv ? lv->pvsd_size : 0u;
}

int rr__level_geometry_is_bsp(const rr_level_gpu* lv) {
    if (!lv) return 0;
    return (lv->bspl_data != NULL || lv->leaf_data != NULL) ? 1 : 0;
}

int rr__level_bsp_get(const rr_level_gpu* lv, uint32_t index, rr__bsp_view* out) {
    if (!out) return 0;
    memset(out, 0, sizeof(*out));
    if (!lv || !lv->bspl_data || index >= lv->bsp_count) return 0;
    const uint8_t* p = lv->bspl_data + 32u * (size_t)index;
    for (int k = 0; k < 4; k++) out->plane[k] = rr__rd_f32(p + 4 * k);
    out->front = (int32_t)rr__rd_u32(p + 16);
    out->back = (int32_t)rr__rd_u32(p + 20);
    out->leaf_index = rr__rd_u32(p + 24);
    out->reserved = rr__rd_u32(p + 28);
    return 1;
}

int rr__level_leaf_get(const rr_level_gpu* lv, uint32_t index, rr__leaf_view* out) {
    if (!out) return 0;
    memset(out, 0, sizeof(*out));
    if (!lv || !lv->leaf_data || index >= lv->leaf_count) return 0;
    const uint8_t* p = lv->leaf_data + 48u * (size_t)index;
    out->first_surface = rr__rd_u32(p + 0);
    out->surface_count = rr__rd_u32(p + 4);
    for (int k = 0; k < 3; k++) out->mins[k] = rr__rd_f32(p + 8 + 4 * k);
    for (int k = 0; k < 3; k++) out->maxs[k] = rr__rd_f32(p + 20 + 4 * k);
    out->pvs_offset = rr__rd_u32(p + 32);
    out->pvs_size = rr__rd_u32(p + 36);
    out->cluster_id = rr__rd_u32(p + 40);
    out->flags = rr__rd_u32(p + 44);
    return 1;
}

int rr__level_leaf_pvs_expand(const rr_level_gpu* lv, uint32_t leaf_index,
                              uint8_t* out_bits, size_t out_size) {
    if (!lv || !lv->leaf_data || leaf_index >= lv->leaf_count) return 0;
    uint64_t need = ((uint64_t)lv->leaf_count + 7ull) / 8ull;
    if (need > (uint64_t)out_size) return 0;
    if (need > 0ull && !out_bits) return 0;
    if (need > 0ull) memset(out_bits, 0, (size_t)need);
    const uint8_t* p = lv->leaf_data + 48u * (size_t)leaf_index;
    uint32_t pvs_off = rr__rd_u32(p + 32);
    uint32_t pvs_sz = rr__rd_u32(p + 36);
    if (pvs_sz == 0u) {
        if (need > 0ull) memset(out_bits, 0xFF, (size_t)need);
        if (need > 0ull && (lv->leaf_count & 7u) != 0u) {
            out_bits[need - 1u] &= (uint8_t)((1u << (lv->leaf_count & 7u)) - 1u);
        }
        return 1;
    }
    if (!lv->pvsd_data) return 0;
    if ((uint64_t)pvs_off + (uint64_t)pvs_sz > (uint64_t)lv->pvsd_size) return 0;
    if ((pvs_sz % 2u) != 0u) return 0;
    const uint8_t* pp = lv->pvsd_data + (size_t)pvs_off;
    uint64_t pos = 0;
    for (uint32_t k = 0; k + 1u < pvs_sz; k += 2u) {
        uint32_t run = pp[k];
        uint8_t bits = pp[k + 1u];
        if (run == 0u || (uint64_t)run > need - pos) return 0;
        memset(out_bits + (size_t)pos, bits, (size_t)run);
        pos += (uint64_t)run;
    }
    if (pos != need) return 0;
    if ((lv->leaf_count & 7u) != 0u) {
        out_bits[need - 1u] &= (uint8_t)((1u << (lv->leaf_count & 7u)) - 1u);
    }
    return 1;
}

/* -------------------------------------------------- OCTR/PROP/SURF views (no alloc) */

uint32_t rr__level_octr_count(const rr_level_gpu* lv) {
    return lv ? lv->octr_count : 0u;
}

int rr__level_octr_get(const rr_level_gpu* lv, uint32_t index, rr__octr_view* out) {
    if (!out) return 0;
    memset(out, 0, sizeof(*out));
    if (!lv || !lv->octr_data || index >= lv->octr_count) return 0;
    const uint8_t* p = lv->octr_data + 24u * (size_t)index;
    for (int k = 0; k < 3; k++) out->center[k] = rr__rd_f32(p + 4 * k);
    out->half_extent = rr__rd_f32(p + 12);
    out->first_prop = rr__rd_u32(p + 16);
    out->prop_count = (uint16_t)rd_u16(p + 20);
    out->child_mask = p[22];
    out->depth = p[23];
    return 1;
}

int rr__level_octr_children(const rr_level_gpu* lv, uint32_t index,
                            uint32_t* out_indices, unsigned max_out) {
    if (!lv || !lv->octr_data || index >= lv->octr_count) return -1;
    uint32_t start = 1u;
    for (uint32_t j = 0; j < index; j++) {
        start += popcount8(lv->octr_data[24u * (size_t)j + 22u]);
    }
    uint32_t mask = lv->octr_data[24u * (size_t)index + 22u];
    uint32_t cnt = popcount8(mask);
    if (cnt > (uint32_t)max_out) return -1;
    if (cnt > 0u && !out_indices) return -1;
    for (uint32_t k = 0; k < cnt; k++) out_indices[k] = start + k;
    return (int)cnt;
}

uint32_t rr__level_prop_count(const rr_level_gpu* lv) {
    return lv ? lv->prop_count : 0u;
}

int rr__level_prop_get(const rr_level_gpu* lv, uint32_t index, rr__prop_view* out) {
    if (!out) return 0;
    memset(out, 0, sizeof(*out));
    if (!lv || !lv->prop_data || index >= lv->prop_count) return 0;
    const uint8_t* p = lv->prop_data + 80u * (size_t)index;
    out->prop_id = rr__rd_u32(p + 0);
    out->mesh_id = rr__rd_u32(p + 4);
    out->material_id = (uint16_t)rd_u16(p + 8);
    out->flags = p[10];
    out->anim_kind = p[11];
    for (int k = 0; k < 3; k++) out->position[k] = rr__rd_f32(p + 12 + 4 * k);
    for (int k = 0; k < 4; k++) out->rotation[k] = rr__rd_f32(p + 24 + 4 * k);
    for (int k = 0; k < 3; k++) out->scale[k] = rr__rd_f32(p + 40 + 4 * k);
    out->anim_amplitude = rr__rd_f32(p + 52);
    out->anim_frequency_hz = rr__rd_f32(p + 56);
    out->collider_id = rr__rd_u32(p + 60);
    for (int k = 0; k < 3; k++) out->collider_half[k] = rr__rd_f32(p + 64 + 4 * k);
    out->batch_group = rr__rd_u32(p + 76);
    return 1;
}

uint32_t rr__level_surf_count(const rr_level_gpu* lv) {
    return lv ? lv->surf_count : 0u;
}

int rr__level_surf_get(const rr_level_gpu* lv, uint32_t index, rr__surf_view* out) {
    if (!out) return 0;
    memset(out, 0, sizeof(*out));
    if (!lv || !lv->surf_data || index >= lv->surf_count) return 0;
    const uint8_t* p = lv->surf_data + 48u * (size_t)index;
    out->surface_id = rr__rd_u32(p + 0);
    out->mesh_id = rr__rd_u32(p + 4);
    out->material_id = (uint16_t)rd_u16(p + 8);
    out->lightmap_page = (uint16_t)rd_u16(p + 10);
    for (int k = 0; k < 4; k++) out->lightmap_rect[k] = rr__rd_f32(p + 12 + 4 * k);
    out->first_index = rr__rd_u32(p + 28);
    out->index_count = rr__rd_u32(p + 32);
    out->flags = rr__rd_u32(p + 36);
    out->leaf_index = rr__rd_u32(p + 40);
    out->batch_group = rr__rd_u32(p + 44);
    return 1;
}

int rr__level_geometry_is_grid(const rr_level_gpu* lv) {
    return (lv && lv->grid_data) ? 1 : 0;
}

int rr__level_grid_get(const rr_level_gpu* lv, rr__grid_view* out) {
    if (!out) return 0;
    memset(out, 0, sizeof(*out));
    if (!lv || !lv->grid_data || lv->grid_size < 32u) return 0;
    const uint8_t* p = lv->grid_data;
    out->origin_x = rr__rd_f32(p + 0);
    out->origin_z = rr__rd_f32(p + 4);
    out->dim_x = rr__rd_u32(p + 8);
    out->dim_z = rr__rd_u32(p + 12);
    out->cell_size_m = rr__rd_f32(p + 16);
    out->cell_count = rr__rd_u32(p + 20);
    out->reserved = rr__rd_u64(p + 24);
    return 1;
}

uint32_t rr__level_grid_cell_count(const rr_level_gpu* lv) {
    return lv ? lv->grid_cell_count : 0u;
}

int rr__level_grid_cell_get(const rr_level_gpu* lv, uint32_t index,
                            rr__grid_cell_view* out) {
    if (!out) return 0;
    memset(out, 0, sizeof(*out));
    if (!lv || !lv->grid_data || index >= lv->grid_cell_count) return 0;
    const uint8_t* p = lv->grid_data + 32u + 16u * (size_t)index;
    out->cx = (int16_t)(uint16_t)rd_u16(p + 0);
    out->cz = (int16_t)(uint16_t)rd_u16(p + 2);
    out->first_surf = rr__rd_u32(p + 4);
    out->surf_count = rr__rd_u32(p + 8);
    out->vis_offset = rr__rd_u32(p + 12);
    return 1;
}

int rr__level_grid_vis_expand(const rr_level_gpu* lv, uint32_t cell_index,
                              uint8_t* out_bits, size_t out_size) {
    if (!lv || !lv->grid_data || cell_index >= lv->grid_cell_count) return 0;
    uint64_t need = ((uint64_t)lv->grid_cell_count + 7ull) / 8ull;
    if (need > (uint64_t)out_size) return 0;
    if (need > 0ull && !out_bits) return 0;
    if (need > 0ull) memset(out_bits, 0, (size_t)need);
    const uint8_t* p = lv->grid_data + 32u + 16u * (size_t)cell_index;
    uint32_t off = rr__rd_u32(p + 12);
    if (off == 0u) {
        if (need > 0ull) memset(out_bits, 0xFF, (size_t)need);
        if (need > 0ull && (lv->grid_cell_count & 7u) != 0u) {
            out_bits[need - 1u] &= (uint8_t)((1u << (lv->grid_cell_count & 7u)) - 1u);
        }
        return 1;
    }
    if (!lv->pvsd_data) return 0;
    if ((uint64_t)off >= (uint64_t)lv->pvsd_size) return 0;
    uint64_t pos = 0;
    uint64_t file_pos = (uint64_t)off;
    while (pos < need) {
        if (file_pos + 2ull > (uint64_t)lv->pvsd_size) return 0;
        uint32_t run = lv->pvsd_data[(size_t)file_pos];
        uint8_t bits = lv->pvsd_data[(size_t)file_pos + 1u];
        file_pos += 2ull;
        if (run == 0u || (uint64_t)run > need - pos) return 0;
        memset(out_bits + (size_t)pos, bits, (size_t)run);
        pos += (uint64_t)run;
    }
    if ((lv->grid_cell_count & 7u) != 0u) {
        out_bits[need - 1u] &= (uint8_t)((1u << (lv->grid_cell_count & 7u)) - 1u);
    }
    return 1;
}
