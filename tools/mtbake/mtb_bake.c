/* mtb_bake.c — deterministic BVH, chart rasterisation, lighting, dilate, packing. */
#include "mtbake.h"
#include "mt_xxh64.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define MTB_LEAF_MAX 4u
#define MTB_BVH_STACK 128
#define MTB_SKY_BINS 12

/* --------------------------------------------------------------- skyline */

typedef struct MtbSkySeg {
    uint32_t x;
    uint32_t y;
    uint32_t w;
} MtbSkySeg;

typedef struct MtbSky {
    MtbSkySeg* segs;
    int n;
    int cap;
    uint32_t rects;
    uint64_t used_cells;
} MtbSky;

static int sky_init(MtbSky* s, uint32_t W) {
    s->segs = (MtbSkySeg*)malloc(8 * sizeof(MtbSkySeg));
    if (!s->segs) return 0;
    s->cap = 8;
    s->n = 1;
    s->segs[0].x = 0;
    s->segs[0].y = 0;
    s->segs[0].w = W;
    s->rects = 0;
    s->used_cells = 0;
    return 1;
}

static void sky_free(MtbSky* s) {
    free(s->segs);
    s->segs = NULL;
    s->n = 0;
    s->cap = 0;
}

static int sky_place(const MtbSky* s, uint32_t W, uint32_t H, uint32_t aw, uint32_t ah,
                     uint32_t* out_x, uint32_t* out_y) {
    uint32_t best_x = 0, best_y = 0;
    int found = 0;
    for (int ci = -1; ci < s->n; ci++) {
        uint32_t x = (ci < 0) ? 0u : s->segs[ci].x;
        if (x + aw > W) continue;
        uint32_t y = 0;
        int touched = 0;
        for (int i = 0; i < s->n; i++) {
            uint32_t sx = s->segs[i].x;
            uint32_t ex = sx + s->segs[i].w;
            if (sx < x + aw && ex > x) {
                if (!touched || s->segs[i].y > y) y = s->segs[i].y;
                touched = 1;
            }
        }
        if (y + ah > H) continue;
        if (!found || y < best_y || (y == best_y && x < best_x)) {
            found = 1;
            best_x = x;
            best_y = y;
        }
    }
    if (!found) return 0;
    *out_x = best_x;
    *out_y = best_y;
    return 1;
}

static int sky_update(MtbSky* s, uint32_t W, uint32_t x, uint32_t w, uint32_t new_y) {
    (void)W;
    int cap = s->n * 2 + 8;
    MtbSkySeg* tmp = (MtbSkySeg*)malloc((size_t)cap * sizeof(MtbSkySeg));
    if (!tmp) return 0;
    int tn = 0;
    for (int i = 0; i < s->n; i++) {
        uint32_t sx = s->segs[i].x;
        uint32_t ex = sx + s->segs[i].w;
        uint32_t y = s->segs[i].y;
        uint32_t xe = x + w;
        if (ex <= x || sx >= xe) {
            tmp[tn].x = sx; tmp[tn].y = y; tmp[tn].w = s->segs[i].w; tn++;
        } else {
            if (sx < x) {
                tmp[tn].x = sx; tmp[tn].y = y; tmp[tn].w = x - sx; tn++;
            }
            uint32_t ov_s = sx > x ? sx : x;
            uint32_t ov_e = ex < xe ? ex : xe;
            if (ov_e > ov_s) {
                tmp[tn].x = ov_s; tmp[tn].y = new_y; tmp[tn].w = ov_e - ov_s; tn++;
            }
            if (ex > xe) {
                tmp[tn].x = xe; tmp[tn].y = y; tmp[tn].w = ex - xe; tn++;
            }
        }
    }
    /* merge adjacent segments with equal height */
    int mn = 0;
    for (int i = 0; i < tn; i++) {
        if (tmp[i].w == 0) continue;
        if (mn > 0 && tmp[i].y == tmp[mn - 1].y &&
            tmp[mn - 1].x + tmp[mn - 1].w == tmp[i].x) {
            tmp[mn - 1].w += tmp[i].w;
        } else {
            tmp[mn++] = tmp[i];
        }
    }
    free(s->segs);
    s->segs = tmp;
    s->n = mn;
    s->cap = cap;
    return 1;
}

/* ----------------------------------------------------------- chart sorting */

static int cmp_chart_idx(const MtbScene* sc, uint32_t a, uint32_t b) {
    const MtbChart* ca = &sc->charts[a];
    const MtbChart* cb = &sc->charts[b];
    if (ca->height_luxels != cb->height_luxels)
        return ca->height_luxels > cb->height_luxels ? -1 : 1;
    uint64_t aa = (uint64_t)ca->width_luxels * ca->height_luxels;
    uint64_t ab = (uint64_t)cb->width_luxels * cb->height_luxels;
    if (aa != ab) return aa > ab ? -1 : 1;
    if (ca->surface_id != cb->surface_id) return ca->surface_id < cb->surface_id ? -1 : 1;
    if (ca->chart_id != cb->chart_id) return ca->chart_id < cb->chart_id ? -1 : 1;
    if (a != b) return a < b ? -1 : 1;
    return 0;
}

static void chart_merge_sort(const MtbScene* sc, uint32_t* arr, uint32_t* tmp,
                             uint32_t lo, uint32_t hi) {
    if (hi - lo <= 1) return;
    uint32_t mid = lo + (hi - lo) / 2;
    chart_merge_sort(sc, arr, tmp, lo, mid);
    chart_merge_sort(sc, arr, tmp, mid, hi);
    uint32_t i = lo, j = mid, k = lo;
    while (i < mid && j < hi) {
        if (cmp_chart_idx(sc, arr[i], arr[j]) <= 0) tmp[k++] = arr[i++];
        else tmp[k++] = arr[j++];
    }
    while (i < mid) tmp[k++] = arr[i++];
    while (j < hi) tmp[k++] = arr[j++];
    memcpy(arr + lo, tmp + lo, (size_t)(hi - lo) * sizeof(uint32_t));
}

int mtb_pack_charts(MtbScene* scene, MtbBakeResult* res, MtbErr* err) {
    memset(res, 0, sizeof(*res));
    const MtbSettings* st = &scene->settings;
    uint32_t page_size = (uint32_t)st->page_size;
    int max_pages = st->max_pages;
    res->pages_limit = max_pages;

    uint32_t baked = 0;
    for (uint32_t i = 0; i < scene->surface_count; i++) {
        if (scene->surfaces[i].mode == MTB_FMT_BAKE) baked++;
    }
    if (baked == 0) {
        res->page_count = 0;
        res->pages = NULL;
        res->pages_hash = 0;
        return 1;
    }
    uint32_t* order = (uint32_t*)malloc((size_t)baked * sizeof(uint32_t));
    uint32_t* tmp = (uint32_t*)malloc((size_t)baked * sizeof(uint32_t));
    if (!order || !tmp) {
        free(order);
        free(tmp);
        mtb_err_set(err, 4, "MT-E-INTERNAL", "out of memory packing charts");
        return 0;
    }
    uint32_t n = 0;
    for (uint32_t i = 0; i < scene->surface_count; i++) {
        const MtbSurface* s = &scene->surfaces[i];
        if (s->mode == MTB_FMT_BAKE) order[n++] = s->baked_chart;
    }
    chart_merge_sort(scene, order, tmp, 0, n);
    free(tmp);

    MtbSky* skies = (MtbSky*)calloc((size_t)max_pages, sizeof(MtbSky));
    if (!skies) {
        free(order);
        mtb_err_set(err, 4, "MT-E-INTERNAL", "out of memory packing charts");
        return 0;
    }
    int page_count = 0;
    int failed = 0;
    for (uint32_t oi = 0; oi < n; oi++) {
        MtbChart* ch = &scene->charts[order[oi]];
        uint32_t aw = ch->width_luxels + 2u * MTB_DILATE_TEXELS;
        uint32_t ah = ch->height_luxels + 2u * MTB_DILATE_TEXELS;
        if (aw > page_size || ah > page_size) {
            mtb_err_set(err, 2, "MT-E-BUDGET",
                        "chart %u (%ux%u + %u pad) does not fit page %u",
                        ch->chart_id, ch->width_luxels, ch->height_luxels,
                        (unsigned)(2 * MTB_DILATE_TEXELS), page_size);
            failed = 1;
            break;
        }
        if (page_count == 0) {
            if (!sky_init(&skies[0], page_size)) {
                mtb_err_set(err, 4, "MT-E-INTERNAL", "out of memory packing charts");
                failed = 1;
                break;
            }
            page_count = 1;
        }
        uint32_t x = 0, y = 0;
        int placed = sky_place(&skies[page_count - 1], page_size, page_size, aw, ah, &x, &y);
        if (!placed) {
            if (page_count >= max_pages) {
                mtb_err_set(err, 2, "MT-E-BUDGET",
                            "lightmap page budget exceeded: need more than max_pages=%d",
                            max_pages);
                failed = 1;
                break;
            }
            if (!sky_init(&skies[page_count], page_size)) {
                mtb_err_set(err, 4, "MT-E-INTERNAL", "out of memory packing charts");
                failed = 1;
                break;
            }
            page_count++;
            if (!sky_place(&skies[page_count - 1], page_size, page_size, aw, ah, &x, &y)) {
                mtb_err_set(err, 2, "MT-E-BUDGET", "chart %u does not fit page", ch->chart_id);
                failed = 1;
                break;
            }
        }
        if (!sky_update(&skies[page_count - 1], page_size, x, aw, y + ah)) {
            mtb_err_set(err, 4, "MT-E-INTERNAL", "out of memory packing charts");
            failed = 1;
            break;
        }
        ch->page_id = page_count - 1;
        ch->alloc_x = x;
        ch->alloc_y = y;
        ch->rect_x = x + MTB_DILATE_TEXELS;
        ch->rect_y = y + MTB_DILATE_TEXELS;
        skies[page_count - 1].rects++;
        skies[page_count - 1].used_cells += (uint64_t)aw * (uint64_t)ah;
    }
    free(order);
    if (failed) {
        for (int i = 0; i < max_pages; i++) sky_free(&skies[i]);
        free(skies);
        return 0;
    }
    res->pages = (MtbPage*)calloc((size_t)page_count, sizeof(MtbPage));
    if (!res->pages) {
        for (int i = 0; i < page_count; i++) sky_free(&skies[i]);
        free(skies);
        mtb_err_set(err, 4, "MT-E-INTERNAL", "out of memory packing charts");
        return 0;
    }
    res->page_count = page_count;
    for (int i = 0; i < page_count; i++) {
        res->pages[i].page_id = i;
        res->pages[i].width = page_size;
        res->pages[i].height = page_size;
        res->pages[i].data = NULL;
        res->pages[i].rects = skies[i].rects;
        res->pages[i].used_cells = skies[i].used_cells;
        res->pages[i].hash = 0;
        sky_free(&skies[i]);
    }
    free(skies);
    return 1;
}

/* --------------------------------------------------------------------- BVH */

static float box_area(const float bmin[3], const float bmax[3]) {
    float dx = bmax[0] - bmin[0];
    float dy = bmax[1] - bmin[1];
    float dz = bmax[2] - bmin[2];
    if (dx < 0.0f) dx = 0.0f;
    if (dy < 0.0f) dy = 0.0f;
    if (dz < 0.0f) dz = 0.0f;
    return 2.0f * (dx * dy + dy * dz + dz * dx);
}

static float fabsf_local(float v) {
    return v < 0.0f ? -v : v;
}

static void prim_merge_sort(MtbBvh* bvh, uint32_t lo, uint32_t hi, int axis) {
    if (hi - lo <= 1) return;
    uint32_t mid = lo + (hi - lo) / 2;
    prim_merge_sort(bvh, lo, mid, axis);
    prim_merge_sort(bvh, mid, hi, axis);
    uint32_t i = lo, j = mid, k = lo;
    while (i < mid && j < hi) {
        const MtbBvhPrim* a = &bvh->prims[i];
        const MtbBvhPrim* b = &bvh->prims[j];
        int less;
        float ca = a->cen[axis];
        float cb = b->cen[axis];
        if (ca < cb) less = 1;
        else if (ca > cb) less = 0;
        else less = (a->tri <= b->tri);
        if (less) bvh->tmp[k++] = bvh->prims[i++];
        else bvh->tmp[k++] = bvh->prims[j++];
    }
    while (i < mid) bvh->tmp[k++] = bvh->prims[i++];
    while (j < hi) bvh->tmp[k++] = bvh->prims[j++];
    memcpy(bvh->prims + lo, bvh->tmp + lo, (size_t)(hi - lo) * sizeof(MtbBvhPrim));
}

static uint32_t bvh_build_node(MtbBvh* bvh, uint32_t first, uint32_t count, int depth) {
    uint32_t idx = bvh->node_count++;
    MtbBvhNode* node = &bvh->nodes[idx];
    float bmin[3], bmax[3];
    for (int c = 0; c < 3; c++) {
        bmin[c] = bvh->prims[first].bmin[c];
        bmax[c] = bvh->prims[first].bmax[c];
    }
    for (uint32_t i = 1; i < count; i++) {
        const MtbBvhPrim* p = &bvh->prims[first + i];
        for (int c = 0; c < 3; c++) {
            if (p->bmin[c] < bmin[c]) bmin[c] = p->bmin[c];
            if (p->bmax[c] > bmax[c]) bmax[c] = p->bmax[c];
        }
    }
    memcpy(node->bmin, bmin, sizeof(bmin));
    memcpy(node->bmax, bmax, sizeof(bmax));
    if (count <= MTB_LEAF_MAX) {
        node->a = first;
        node->b = 0x80000000u | count;
        return idx;
    }
    float cmin[3], cmax[3];
    for (int c = 0; c < 3; c++) {
        cmin[c] = bvh->prims[first].cen[c];
        cmax[c] = bvh->prims[first].cen[c];
    }
    for (uint32_t i = 1; i < count; i++) {
        const MtbBvhPrim* p = &bvh->prims[first + i];
        for (int c = 0; c < 3; c++) {
            if (p->cen[c] < cmin[c]) cmin[c] = p->cen[c];
            if (p->cen[c] > cmax[c]) cmax[c] = p->cen[c];
        }
    }
    int best_axis = -1;
    uint32_t best_nleft = 0;
    float best_cost = 1.0e30f;
    if (depth < 48) {
        float total_area = box_area(bmin, bmax);
        if (total_area > 0.0f) {
            for (int axis = 0; axis < 3; axis++) {
                float extent = cmax[axis] - cmin[axis];
                if (!(extent > 1e-9f)) continue;
                uint32_t bcnt[MTB_SKY_BINS];
                float bbmin[MTB_SKY_BINS][3];
                float bbmax[MTB_SKY_BINS][3];
                for (int k = 0; k < MTB_SKY_BINS; k++) {
                    bcnt[k] = 0;
                    for (int c = 0; c < 3; c++) { bbmin[k][c] = 0.0f; bbmax[k][c] = 0.0f; }
                }
                for (uint32_t i = 0; i < count; i++) {
                    const MtbBvhPrim* p = &bvh->prims[first + i];
                    float t = (p->cen[axis] - cmin[axis]) / extent;
                    int bi = (int)(t * (float)MTB_SKY_BINS);
                    if (bi < 0) bi = 0;
                    if (bi >= MTB_SKY_BINS) bi = MTB_SKY_BINS - 1;
                    if (bcnt[bi] == 0) {
                        for (int c = 0; c < 3; c++) {
                            bbmin[bi][c] = p->bmin[c];
                            bbmax[bi][c] = p->bmax[c];
                        }
                    } else {
                        for (int c = 0; c < 3; c++) {
                            if (p->bmin[c] < bbmin[bi][c]) bbmin[bi][c] = p->bmin[c];
                            if (p->bmax[c] > bbmax[bi][c]) bbmax[bi][c] = p->bmax[c];
                        }
                    }
                    bcnt[bi]++;
                }
                uint32_t pcnt[MTB_SKY_BINS];
                float pmin[MTB_SKY_BINS][3];
                float pmax[MTB_SKY_BINS][3];
                uint32_t scnt[MTB_SKY_BINS];
                float smin[MTB_SKY_BINS][3];
                float smax[MTB_SKY_BINS][3];
                uint32_t acc = 0;
                float accmin[3] = { 0, 0, 0 }, accmax[3] = { 0, 0, 0 };
                int have = 0;
                for (int k = 0; k < MTB_SKY_BINS; k++) {
                    if (bcnt[k] > 0) {
                        if (!have) {
                            for (int c = 0; c < 3; c++) { accmin[c] = bbmin[k][c]; accmax[c] = bbmax[k][c]; }
                            have = 1;
                        } else {
                            for (int c = 0; c < 3; c++) {
                                if (bbmin[k][c] < accmin[c]) accmin[c] = bbmin[k][c];
                                if (bbmax[k][c] > accmax[c]) accmax[c] = bbmax[k][c];
                            }
                        }
                        acc += bcnt[k];
                    }
                    pcnt[k] = acc;
                    for (int c = 0; c < 3; c++) { pmin[k][c] = accmin[c]; pmax[k][c] = accmax[c]; }
                }
                acc = 0;
                have = 0;
                for (int k = MTB_SKY_BINS - 1; k >= 0; k--) {
                    if (bcnt[k] > 0) {
                        if (!have) {
                            for (int c = 0; c < 3; c++) { accmin[c] = bbmin[k][c]; accmax[c] = bbmax[k][c]; }
                            have = 1;
                        } else {
                            for (int c = 0; c < 3; c++) {
                                if (bbmin[k][c] < accmin[c]) accmin[c] = bbmin[k][c];
                                if (bbmax[k][c] > accmax[c]) accmax[c] = bbmax[k][c];
                            }
                        }
                        acc += bcnt[k];
                    }
                    scnt[k] = acc;
                    for (int c = 0; c < 3; c++) { smin[k][c] = accmin[c]; smax[k][c] = accmax[c]; }
                }
                for (int k = 1; k < MTB_SKY_BINS; k++) {
                    uint32_t nl = pcnt[k - 1];
                    uint32_t nr = scnt[k];
                    if (nl == 0 || nr == 0) continue;
                    float al = box_area(pmin[k - 1], pmax[k - 1]);
                    float ar = box_area(smin[k], smax[k]);
                    float cost = 1.0f + (al / total_area) * (float)nl +
                                 (ar / total_area) * (float)nr;
                    if (cost < best_cost) {
                        best_cost = cost;
                        best_axis = axis;
                        best_nleft = nl;
                    }
                }
            }
        }
    }
    uint32_t mid;
    if (best_axis >= 0) {
        prim_merge_sort(bvh, first, first + count, best_axis);
        mid = first + best_nleft;
    } else {
        int axis = 0;
        float ext0 = cmax[0] - cmin[0];
        float ext1 = cmax[1] - cmin[1];
        float ext2 = cmax[2] - cmin[2];
        if (ext1 > ext0 && ext1 >= ext2) axis = 1;
        else if (ext2 > ext0 && ext2 > ext1) axis = 2;
        prim_merge_sort(bvh, first, first + count, axis);
        mid = first + count / 2;
    }
    if (mid <= first) mid = first + 1;
    if (mid >= first + count) mid = first + count - 1;
    uint32_t left = bvh_build_node(bvh, first, mid - first, depth + 1);
    uint32_t right = bvh_build_node(bvh, mid, first + count - mid, depth + 1);
    bvh->nodes[idx].a = left;
    bvh->nodes[idx].b = right;
    return idx;
}

static int bvh_build(const MtbScene* scene, MtbBvh* bvh, MtbErr* err) {
    memset(bvh, 0, sizeof(*bvh));
    bvh->tris = scene->tris;
    uint32_t count = 0;
    for (uint32_t i = 0; i < scene->tri_count; i++) {
        const MtbTri* t = &scene->tris[i];
        if (t->degenerate) continue;
        const MtbSurface* s = &scene->surfaces[t->surface_index];
        if (!(s->flags & MTB_SURF_CAST_SHADOW)) continue;
        count++;
    }
    if (count == 0) return 1;
    bvh->prims = (MtbBvhPrim*)calloc((size_t)count, sizeof(MtbBvhPrim));
    bvh->tmp = (MtbBvhPrim*)calloc((size_t)count, sizeof(MtbBvhPrim));
    bvh->node_cap = 2u * count + 1u;
    bvh->nodes = (MtbBvhNode*)calloc((size_t)bvh->node_cap, sizeof(MtbBvhNode));
    if (!bvh->prims || !bvh->tmp || !bvh->nodes) {
        free(bvh->prims); free(bvh->tmp); free(bvh->nodes);
        memset(bvh, 0, sizeof(*bvh));
        mtb_err_set(err, 4, "MT-E-INTERNAL", "out of memory building BVH");
        return 0;
    }
    uint32_t pi = 0;
    for (uint32_t i = 0; i < scene->tri_count; i++) {
        const MtbTri* t = &scene->tris[i];
        if (t->degenerate) continue;
        const MtbSurface* s = &scene->surfaces[t->surface_index];
        if (!(s->flags & MTB_SURF_CAST_SHADOW)) continue;
        MtbBvhPrim* p = &bvh->prims[pi++];
        for (int c = 0; c < 3; c++) {
            float mn = t->p[0][c];
            float mx = t->p[0][c];
            for (int v = 1; v < 3; v++) {
                if (t->p[v][c] < mn) mn = t->p[v][c];
                if (t->p[v][c] > mx) mx = t->p[v][c];
            }
            p->bmin[c] = mn;
            p->bmax[c] = mx;
            p->cen[c] = (t->p[0][c] + t->p[1][c] + t->p[2][c]) * (1.0f / 3.0f);
        }
        p->tri = i;
    }
    bvh->prim_count = count;
    bvh->node_count = 0;
    bvh_build_node(bvh, 0, count, 0);
    free(bvh->tmp);
    bvh->tmp = NULL;
    return 1;
}

static void bvh_free(MtbBvh* bvh) {
    free(bvh->nodes);
    free(bvh->prims);
    free(bvh->tmp);
    memset(bvh, 0, sizeof(*bvh));
}

static int aabb_hit(const MtbBvhNode* n, const float o[3], const float d[3], float tmax) {
    float t_enter = 0.0f;
    float t_exit = tmax;
    for (int c = 0; c < 3; c++) {
        if (fabsf_local(d[c]) < 1e-20f) {
            if (o[c] < n->bmin[c] || o[c] > n->bmax[c]) return 0;
        } else {
            float inv = 1.0f / d[c];
            float t0 = (n->bmin[c] - o[c]) * inv;
            float t1 = (n->bmax[c] - o[c]) * inv;
            if (t0 > t1) { float tmp = t0; t0 = t1; t1 = tmp; }
            if (t0 > t_enter) t_enter = t0;
            if (t1 < t_exit) t_exit = t1;
            if (t_enter > t_exit) return 0;
        }
    }
    return 1;
}

static int ray_tri_hit(const MtbTri* t, const float o[3], const float d[3], float tmax) {
    float e1[3], e2[3];
    for (int c = 0; c < 3; c++) {
        e1[c] = t->p[1][c] - t->p[0][c];
        e2[c] = t->p[2][c] - t->p[0][c];
    }
    float pvec[3];
    mtb_cross3(d, e2, pvec);
    float det = mtb_dot3(e1, pvec);
    if (fabsf_local(det) < 1e-12f) return 0;
    float inv_det = 1.0f / det;
    float tvec[3];
    for (int c = 0; c < 3; c++) tvec[c] = o[c] - t->p[0][c];
    float u = mtb_dot3(tvec, pvec) * inv_det;
    if (u < 0.0f || u > 1.0f) return 0;
    float qvec[3];
    mtb_cross3(tvec, e1, qvec);
    float v = mtb_dot3(d, qvec) * inv_det;
    if (v < 0.0f || u + v > 1.0f) return 0;
    float dist = mtb_dot3(e2, qvec) * inv_det;
    return dist > 1e-4f && dist < tmax;
}

static int bvh_occluded(const MtbBvh* bvh, const float o[3], const float d[3], float tmax) {
    if (!bvh || bvh->prim_count == 0 || bvh->node_count == 0) return 0;
    uint32_t stack[MTB_BVH_STACK];
    int sp = 0;
    stack[sp++] = 0;
    while (sp > 0) {
        uint32_t ni = stack[--sp];
        const MtbBvhNode* n = &bvh->nodes[ni];
        if (!aabb_hit(n, o, d, tmax)) continue;
        if (n->b & 0x80000000u) {
            uint32_t first = n->a;
            uint32_t cnt = n->b & 0x7FFFFFFFu;
            for (uint32_t k = 0; k < cnt; k++) {
                const MtbTri* t = &bvh->tris[bvh->prims[first + k].tri];
                if (ray_tri_hit(t, o, d, tmax)) return 1;
            }
        } else {
            if (sp + 2 > MTB_BVH_STACK) return 1;
            stack[sp++] = n->a;
            stack[sp++] = n->b;
        }
    }
    return 0;
}

/* ----------------------------------------------------------------- baking */

typedef struct MtbBakeCtx {
    const MtbScene* scene;
    const MtbSettings* set;
    const MtbBvh* bvh;
    float sun_dir[3];
    float sun_t1[3];
    float sun_t2[3];
    float cos_alpha;
    float ao_radius;
    uint64_t rays_sun;
    uint64_t rays_ao;
    uint32_t luxels_total;
} MtbBakeCtx;

static void ortho_basis(const float n[3], float t1[3], float t2[3]) {
    float up[3];
    if (fabsf_local(n[1]) < 0.999f) {
        up[0] = 0.0f; up[1] = 1.0f; up[2] = 0.0f;
    } else {
        up[0] = 1.0f; up[1] = 0.0f; up[2] = 0.0f;
    }
    mtb_cross3(up, n, t1);
    if (!mtb_vec3_normalize(t1)) {
        t1[0] = 1.0f; t1[1] = 0.0f; t1[2] = 0.0f;
    }
    mtb_cross3(n, t1, t2);
    mtb_vec3_normalize(t2);
}

static void rotation_pair(uint64_t source_hash, uint32_t surface_id, uint32_t chart_id,
                          uint32_t tag, float* rx, float* ry) {
    uint8_t key[12];
    key[0] = (uint8_t)(surface_id & 0xFFu);
    key[1] = (uint8_t)((surface_id >> 8) & 0xFFu);
    key[2] = (uint8_t)((surface_id >> 16) & 0xFFu);
    key[3] = (uint8_t)((surface_id >> 24) & 0xFFu);
    key[4] = (uint8_t)(chart_id & 0xFFu);
    key[5] = (uint8_t)((chart_id >> 8) & 0xFFu);
    key[6] = (uint8_t)((chart_id >> 16) & 0xFFu);
    key[7] = (uint8_t)((chart_id >> 24) & 0xFFu);
    key[8] = (uint8_t)(tag & 0xFFu);
    key[9] = 0; key[10] = 0; key[11] = 0;
    uint64_t h = mt_xxh64(key, 12, 0);
    uint64_t seed = mtb_splitmix64(source_hash ^ h);
    uint64_t s1 = mtb_splitmix64(seed);
    uint64_t s2 = mtb_splitmix64(seed ^ 0x9E3779B97F4A7C15ULL);
    *rx = (float)((double)(s1 >> 11) * (1.0 / 9007199254740992.0));
    *ry = (float)((double)(s2 >> 11) * (1.0 / 9007199254740992.0));
}

static void sky_color(const MtbSettings* st, const float d[3], float out[3]) {
    float t;
    const float* target;
    if (d[1] >= 0.0f) {
        float y = d[1] > 1.0f ? 1.0f : d[1];
        t = (float)mtb_pow_d((double)y, 0.6);
        target = st->sky_zenith;
    } else {
        float y = -d[1];
        if (y > 1.0f) y = 1.0f;
        t = (float)mtb_pow_d((double)y, 0.5);
        target = st->sky_ground;
    }
    for (int c = 0; c < 3; c++) {
        out[c] = st->sky_horizon[c] + (target[c] - st->sky_horizon[c]) * t;
    }
}

static void bake_luxel(MtbBakeCtx* ctx, const MtbSurface* surf, const MtbChart* chart,
                       const float pos[3], const float n[3], float out_rgb[3]) {
    const MtbSettings* st = ctx->set;
    int receive_shadow = (surf->flags & MTB_SURF_RECEIVE_SHADOW) != 0;
    float cos_sun = mtb_dot3(n, ctx->sun_dir);
    if (cos_sun < 0.0f) cos_sun = 0.0f;
    float vis_sun = 0.0f;
    if (cos_sun > 0.0f) {
        int nsun = st->samples_sun;
        if (nsun < 1) nsun = 1;
        if (receive_shadow) {
            float rx, ry;
            rotation_pair(ctx->scene->source_hash, surf->surface_id, chart->chart_id, 1u, &rx, &ry);
            float visible = 0.0f;
            for (int k = 0; k < nsun; k++) {
                float u1 = ((float)k + 0.5f) / (float)nsun;
                float u2 = mtb_radical_inverse_2((uint32_t)k);
                u1 += rx; if (u1 >= 1.0f) u1 -= 1.0f;
                u2 += ry; if (u2 >= 1.0f) u2 -= 1.0f;
                float cos_theta = 1.0f - u1 * (1.0f - ctx->cos_alpha);
                float sin2 = 1.0f - cos_theta * cos_theta;
                if (sin2 < 0.0f) sin2 = 0.0f;
                float sin_theta = sqrtf(sin2);
                double sp_d, cp_d;
                mtb_sin_cos_d((double)((float)(2.0 * MTB_PI_D) * u2), &sp_d, &cp_d);
                float sp = (float)sp_d;
                float cp = (float)cp_d;
                float d[3];
                for (int c = 0; c < 3; c++) {
                    d[c] = ctx->sun_dir[c] * cos_theta +
                           ctx->sun_t1[c] * (sin_theta * cp) +
                           ctx->sun_t2[c] * (sin_theta * sp);
                }
                float o[3];
                for (int c = 0; c < 3; c++) o[c] = pos[c] + n[c] * 1e-3f + d[c] * 1e-3f;
                if (!bvh_occluded(ctx->bvh, o, d, 1e30f)) visible += 1.0f;
            }
            vis_sun = visible / (float)nsun;
            ctx->rays_sun += (uint64_t)nsun;
        } else {
            vis_sun = 1.0f;
        }
    }
    float e_direct[3];
    for (int c = 0; c < 3; c++) {
        e_direct[c] = st->sun_color[c] * st->sun_intensity * cos_sun * vis_sun;
    }
    int nao = st->samples_ao;
    if (nao < 1) nao = 1;
    float t1[3], t2[3];
    ortho_basis(n, t1, t2);
    float rx, ry;
    rotation_pair(ctx->scene->source_hash, surf->surface_id, chart->chart_id, 2u, &rx, &ry);
    float sky_acc[3] = { 0.0f, 0.0f, 0.0f };
    float vis_sum = 0.0f;
    for (int k = 0; k < nao; k++) {
        float u1 = ((float)k + 0.5f) / (float)nao;
        float u2 = mtb_radical_inverse_2((uint32_t)k);
        u1 += rx; if (u1 >= 1.0f) u1 -= 1.0f;
        u2 += ry; if (u2 >= 1.0f) u2 -= 1.0f;
        float r = sqrtf(u1);
        float z2 = 1.0f - u1;
        if (z2 < 0.0f) z2 = 0.0f;
        float z = sqrtf(z2);
        double sp_d, cp_d;
        mtb_sin_cos_d((double)((float)(2.0 * MTB_PI_D) * u2), &sp_d, &cp_d);
        float cp = (float)cp_d;
        float sp = (float)sp_d;
        float d[3];
        for (int c = 0; c < 3; c++) {
            d[c] = t1[c] * (r * cp) + t2[c] * (r * sp) + n[c] * z;
        }
        float v = 1.0f;
        if (receive_shadow) {
            float o[3];
            for (int c = 0; c < 3; c++) o[c] = pos[c] + n[c] * 1e-3f + d[c] * 1e-3f;
            if (bvh_occluded(ctx->bvh, o, d, ctx->ao_radius)) v = 0.0f;
        }
        float sc[3];
        sky_color(st, d, sc);
        vis_sum += v;
        for (int c = 0; c < 3; c++) sky_acc[c] += v * sc[c];
    }
    if (receive_shadow) ctx->rays_ao += (uint64_t)nao;
    float ao = vis_sum / (float)nao;
    float out[3];
    for (int c = 0; c < 3; c++) {
        float sky_avg = sky_acc[c] / (float)nao;
        float e_amb = st->ambient_color[c] * st->ambient_intensity * MTB_PI_F;
        float e_sky_raw = sky_avg * MTB_PI_F;
        float e_sky = ao * (e_amb + 0.5f * e_sky_raw);
        float e_total = e_direct[c] + e_sky;
        out[c] = surf->albedo[c] * (e_total * MTB_INV_PI_F) + surf->emissive;
        if (!mtb_f32_finite(out[c])) out[c] = 0.0f;
        if (out[c] < 0.0f) out[c] = 0.0f;
    }
    out_rgb[0] = out[0];
    out_rgb[1] = out[1];
    out_rgb[2] = out[2];
}

static int clamp_floor_int(float v, int lo, int hi) {
    if (!(v == v)) return lo;
    if (v <= (float)lo) return lo;
    if (v >= (float)hi) return hi;
    int i = (int)v;
    if ((float)i > v) i--;
    if (i < lo) i = lo;
    if (i > hi) i = hi;
    return i;
}

static int bake_chart(MtbBakeCtx* ctx, const MtbSurface* surf, MtbChart* ch, MtbPage* page,
                      MtbErr* err) {
    const MtbScene* scene = ctx->scene;
    const MtbSettings* st = ctx->set;
    uint32_t w = ch->width_luxels;
    uint32_t h = ch->height_luxels;
    const uint32_t pad = MTB_DILATE_TEXELS;
    uint32_t ew = w + 2u * pad;
    uint32_t eh = h + 2u * pad;
    size_t ncell = (size_t)w * (size_t)h;
    uint8_t* valid = (uint8_t*)calloc(ncell ? ncell : 1, 1);
    float* pos = (float*)calloc(ncell ? ncell * 3 : 3, sizeof(float));
    float* nrm = (float*)calloc(ncell ? ncell * 3 : 3, sizeof(float));
    float* rgb = (float*)calloc(ncell ? ncell * 3 : 3, sizeof(float));
    if (!valid || !pos || !nrm || !rgb) {
        free(valid); free(pos); free(nrm); free(rgb);
        mtb_err_set(err, 4, "MT-E-INTERNAL", "out of memory baking chart");
        return 0;
    }
    float density = ch->density;
    uint32_t valid_count = 0;
    for (uint32_t k = 0; k < ch->tri_count; k++) {
        const MtbTri* t = &scene->tris[(size_t)ch->tri_first + k];
        if (t->degenerate) continue;
        float pu[3], pv[3];
        for (int v = 0; v < 3; v++) {
            float rel[3];
            for (int c = 0; c < 3; c++) rel[c] = t->p[v][c] - ch->origin[c];
            pu[v] = mtb_dot3(rel, ch->axis_u);
            pv[v] = mtb_dot3(rel, ch->axis_v);
        }
        float cx[3], cy[3];
        for (int v = 0; v < 3; v++) {
            cx[v] = (pu[v] - ch->min_p[0]) * density;
            cy[v] = (pv[v] - ch->min_p[1]) * density;
        }
        if (!(mtb_f32_finite(cx[0]) && mtb_f32_finite(cx[1]) && mtb_f32_finite(cx[2]) &&
              mtb_f32_finite(cy[0]) && mtb_f32_finite(cy[1]) && mtb_f32_finite(cy[2])))
            continue;
        float area = (cx[1] - cx[0]) * (cy[2] - cy[0]) - (cy[1] - cy[0]) * (cx[2] - cx[0]);
        if (!(fabsf_local(area) > 1e-12f)) continue;
        float minx = cx[0], maxx = cx[0], miny = cy[0], maxy = cy[0];
        for (int v = 1; v < 3; v++) {
            if (cx[v] < minx) minx = cx[v];
            if (cx[v] > maxx) maxx = cx[v];
            if (cy[v] < miny) miny = cy[v];
            if (cy[v] > maxy) maxy = cy[v];
        }
        if (maxx < 0.0f || minx > (float)w || maxy < 0.0f || miny > (float)h) continue;
        int i0 = clamp_floor_int(minx, 0, (int)w - 1);
        int i1 = clamp_floor_int(maxx, 0, (int)w - 1);
        int j0 = clamp_floor_int(miny, 0, (int)h - 1);
        int j1 = clamp_floor_int(maxy, 0, (int)h - 1);
        float inv_area = 1.0f / area;
        for (int j = j0; j <= j1; j++) {
            float py = (float)j + 0.5f;
            for (int i = i0; i <= i1; i++) {
                float px = (float)i + 0.5f;
                float w0 = ((cx[1] - px) * (cy[2] - py) - (cy[1] - py) * (cx[2] - px)) * inv_area;
                float w1 = ((cx[2] - px) * (cy[0] - py) - (cy[2] - py) * (cx[0] - px)) * inv_area;
                float w2 = ((cx[0] - px) * (cy[1] - py) - (cy[0] - py) * (cx[1] - px)) * inv_area;
                if (w0 < -1e-5f || w1 < -1e-5f || w2 < -1e-5f) continue;
                size_t idx = (size_t)j * (size_t)w + (size_t)i;
                if (valid[idx]) continue;
                valid[idx] = 1;
                valid_count++;
                for (int c = 0; c < 3; c++) {
                    pos[idx * 3 + (size_t)c] =
                        w0 * t->p[0][c] + w1 * t->p[1][c] + w2 * t->p[2][c];
                    nrm[idx * 3 + (size_t)c] = t->n[c];
                }
            }
        }
    }
    ch->valid_luxels = valid_count;
    for (size_t idx = 0; idx < ncell; idx++) {
        if (!valid[idx]) continue;
        float out[3];
        bake_luxel(ctx, surf, ch, &pos[idx * 3], &nrm[idx * 3], out);
        rgb[idx * 3 + 0] = out[0];
        rgb[idx * 3 + 1] = out[1];
        rgb[idx * 3 + 2] = out[2];
    }

    size_t ext_n = (size_t)ew * (size_t)eh;
    uint8_t* filled = (uint8_t*)calloc(ext_n, 1);
    float* ext_rgb = (float*)calloc(ext_n * 3, sizeof(float));
    uint32_t* queue = (uint32_t*)malloc(ext_n * sizeof(uint32_t));
    if (!filled || !ext_rgb || !queue) {
        free(valid); free(pos); free(nrm); free(rgb);
        free(filled); free(ext_rgb); free(queue);
        mtb_err_set(err, 4, "MT-E-INTERNAL", "out of memory dilating chart");
        return 0;
    }
    uint32_t tail = 0;
    for (uint32_t j = 0; j < h; j++) {
        for (uint32_t i = 0; i < w; i++) {
            size_t idx = (size_t)j * (size_t)w + (size_t)i;
            if (!valid[idx]) continue;
            size_t ei = (size_t)(j + pad) * ew + (size_t)(i + pad);
            filled[ei] = 1;
            ext_rgb[ei * 3 + 0] = rgb[idx * 3 + 0];
            ext_rgb[ei * 3 + 1] = rgb[idx * 3 + 1];
            ext_rgb[ei * 3 + 2] = rgb[idx * 3 + 2];
            queue[tail++] = (uint32_t)ei;
        }
    }
    uint32_t head = 0;
    for (int iter = 0; iter < MTB_DILATE_TEXELS; iter++) {
        uint32_t level_end = tail;
        while (head < level_end) {
            uint32_t ci = queue[head++];
            int cx = (int)(ci % ew);
            int cy = (int)(ci / ew);
            int nx[4] = { cx - 1, cx + 1, cx, cx };
            int ny[4] = { cy, cy, cy - 1, cy + 1 };
            for (int nb = 0; nb < 4; nb++) {
                if (nx[nb] < 0 || ny[nb] < 0 || nx[nb] >= (int)ew || ny[nb] >= (int)eh) continue;
                uint32_t ni = (uint32_t)(ny[nb] * (int)ew + nx[nb]);
                if (filled[ni]) continue;
                filled[ni] = 1;
                ext_rgb[(size_t)ni * 3 + 0] = ext_rgb[(size_t)ci * 3 + 0];
                ext_rgb[(size_t)ni * 3 + 1] = ext_rgb[(size_t)ci * 3 + 1];
                ext_rgb[(size_t)ni * 3 + 2] = ext_rgb[(size_t)ci * 3 + 2];
                queue[tail++] = ni;
            }
        }
    }

    float scale = st->overbright_scale;
    if (!(scale > 0.0f)) scale = 1.0f;
    for (uint32_t ey = 0; ey < eh; ey++) {
        for (uint32_t ex = 0; ex < ew; ex++) {
            uint32_t px = ch->alloc_x + ex;
            uint32_t py = ch->alloc_y + ey;
            size_t page_idx = (size_t)py * (size_t)page->width + (size_t)px;
            const float* c3 = &ext_rgb[((size_t)ey * ew + ex) * 3];
            int c8[3];
            for (int c = 0; c < 3; c++) {
                float v = c3[c] / scale;
                if (!(v > 0.0f)) v = 0.0f;
                if (v > 1.0f) v = 1.0f;
                int q = (int)(v * 255.0f + 0.5f);
                if (q < 0) q = 0;
                if (q > 255) q = 255;
                c8[c] = q;
            }
            uint16_t r5 = (uint16_t)((c8[0] * 31 + 127) / 255);
            uint16_t g6 = (uint16_t)((c8[1] * 63 + 127) / 255);
            uint16_t b5 = (uint16_t)((c8[2] * 31 + 127) / 255);
            uint16_t u16 = (uint16_t)((r5 << 11) | (g6 << 5) | b5);
            page->data[page_idx * 2 + 0] = (uint8_t)(u16 & 0xFFu);
            page->data[page_idx * 2 + 1] = (uint8_t)((u16 >> 8) & 0xFFu);
        }
    }
    free(valid);
    free(pos);
    free(nrm);
    free(rgb);
    free(filled);
    free(ext_rgb);
    free(queue);
    return 1;
}

static void bench_run(const MtbBvh* bvh);

int mtb_bake_pages(MtbScene* scene, MtbBakeResult* res, MtbErr* err) {
    MtbBvh bvh;
    if (!bvh_build(scene, &bvh, err)) {
        bvh_free(&bvh);
        return 0;
    }
    uint32_t page_size = (uint32_t)scene->settings.page_size;
    for (int i = 0; i < res->page_count; i++) {
        size_t bytes = (size_t)page_size * (size_t)page_size * 2u;
        res->pages[i].data = (uint8_t*)calloc(bytes ? bytes : 1, 1);
        if (!res->pages[i].data) {
            bvh_free(&bvh);
            mtb_err_set(err, 4, "MT-E-INTERNAL", "out of memory allocating lightmap pages");
            return 0;
        }
    }
    MtbBakeCtx ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.scene = scene;
    ctx.set = &scene->settings;
    ctx.bvh = &bvh;
    memcpy(ctx.sun_dir, scene->settings.sun_dir, sizeof(ctx.sun_dir));
    mtb_vec3_normalize(ctx.sun_dir);
    ortho_basis(ctx.sun_dir, ctx.sun_t1, ctx.sun_t2);
    double alpha = (double)scene->settings.sun_angular_radius_deg * (MTB_PI_D / 180.0);
    ctx.cos_alpha = (float)mtb_cos_d(alpha);
    ctx.ao_radius = scene->settings.ao_radius_m;

    for (uint32_t oi = 0; oi < scene->surface_count; oi++) {
        MtbSurface* s = &scene->surfaces[scene->surface_order[oi]];
        if (s->mode != MTB_FMT_BAKE) continue;
        MtbChart* ch = &scene->charts[s->baked_chart];
        MtbPage* page = &res->pages[ch->page_id];
        if (!bake_chart(&ctx, s, ch, page, err)) {
            bvh_free(&bvh);
            return 0;
        }
        s->luxel_count = ch->valid_luxels;
        s->page_id = ch->page_id;
        s->rect_luxels[0] = (int32_t)ch->rect_x;
        s->rect_luxels[1] = (int32_t)ch->rect_y;
        s->rect_luxels[2] = (int32_t)(ch->rect_x + ch->width_luxels);
        s->rect_luxels[3] = (int32_t)(ch->rect_y + ch->height_luxels);
        float inv = 1.0f / (float)page_size;
        s->rect_uv[0] = (float)ch->rect_x * inv;
        s->rect_uv[1] = (float)ch->rect_y * inv;
        s->rect_uv[2] = (float)(ch->rect_x + ch->width_luxels) * inv;
        s->rect_uv[3] = (float)(ch->rect_y + ch->height_luxels) * inv;
        ctx.luxels_total += ch->valid_luxels;
    }
    res->rays_sun = ctx.rays_sun;
    res->rays_ao = ctx.rays_ao;
    res->total_rays = ctx.rays_sun + ctx.rays_ao;
    res->luxels_total = ctx.luxels_total;
    res->luxels_hero = 0;
    res->triangles_raycast = bvh.prim_count;
    res->bvh_nodes = bvh.node_count;
    if (scene->settings.bench) bench_run(&bvh);
    bvh_free(&bvh);
    return 1;
}

void mtb_bake_result_free(MtbBakeResult* res) {
    if (!res) return;
    if (res->pages) {
        for (int i = 0; i < res->page_count; i++) free(res->pages[i].data);
        free(res->pages);
    }
    memset(res, 0, sizeof(*res));
}

static void bench_run(const MtbBvh* bvh) {
    if (!bvh || bvh->prim_count == 0 || bvh->node_count == 0) {
        fprintf(stderr, "bench: rays=0 us_per_ray=0.000\n");
        return;
    }
    const MtbBvhNode* root = &bvh->nodes[0];
    float origin[3];
    for (int c = 0; c < 3; c++) origin[c] = 0.5f * (root->bmin[c] + root->bmax[c]);
    const uint32_t rays = 100000u;
    clock_t t0 = clock();
    uint32_t hits = 0;
    for (uint32_t k = 0; k < rays; k++) {
        float u1 = mtb_radical_inverse_2(k);
        float u2 = mtb_radical_inverse_2(k * 2654435761u + 1u);
        float z = 2.0f * u1 - 1.0f;
        float r = sqrtf(1.0f - z * z);
        double sp_d, cp_d;
        mtb_sin_cos_d(2.0 * MTB_PI_D * (double)u2, &sp_d, &cp_d);
        float d[3];
        d[0] = r * (float)cp_d;
        d[1] = r * (float)sp_d;
        d[2] = z;
        if (bvh_occluded(bvh, origin, d, 1e30f)) hits++;
    }
    clock_t t1 = clock();
    double sec = (double)(t1 - t0) / (double)CLOCKS_PER_SEC;
    double us_per_ray = sec * 1e6 / (double)rays;
    fprintf(stderr, "bench: rays=%u hits=%u us_per_ray=%.3f\n", rays, hits, us_per_ray);
}
