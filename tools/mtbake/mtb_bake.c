/* mtb_bake.c — deterministic BVH, chart rasterisation, lighting, dilate, packing. */
#include "mtbake.h"
#include "mt_xxh64.h"

#include <limits.h>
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

static void eval_irradiance(MtbBakeCtx* ctx, const MtbSurface* surf, const MtbChart* chart,
                            const float pos[3], const float n[3], int count_rays,
                            float out_e[3]) {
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
            if (count_rays) ctx->rays_sun += (uint64_t)nsun;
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
    if (receive_shadow && count_rays) ctx->rays_ao += (uint64_t)nao;
    float ao = vis_sum / (float)nao;
    for (int c = 0; c < 3; c++) {
        float sky_avg = sky_acc[c] / (float)nao;
        float e_amb = st->ambient_color[c] * st->ambient_intensity * MTB_PI_F;
        float e_sky_raw = sky_avg * MTB_PI_F;
        float e_sky = ao * (e_amb + 0.5f * e_sky_raw);
        out_e[c] = e_direct[c] + e_sky;
    }
}

static void finalize_luxel_rgb(const MtbSurface* surf, const float e_base[3],
                               const float e_ind[3], float out[3]) {
    for (int c = 0; c < 3; c++) {
        float e_total = e_base[c] + e_ind[c];
        float v = surf->albedo[c] * (e_total * MTB_INV_PI_F) + surf->emissive;
        if (!mtb_f32_finite(v)) v = 0.0f;
        if (v < 0.0f) v = 0.0f;
        out[c] = v;
    }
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

typedef struct MtbChartLux {
    uint8_t* valid;
    float* pos;
    float* nrm;
    float* e_base;
    float* rgb;
    uint8_t* hero;
    uint32_t valid_count;
    size_t ncell;
} MtbChartLux;

static void chart_lux_free(MtbChartLux* lx) {
    if (!lx) return;
    free(lx->valid);
    free(lx->pos);
    free(lx->nrm);
    free(lx->e_base);
    free(lx->rgb);
    free(lx->hero);
    memset(lx, 0, sizeof(*lx));
}

static int rasterize_chart(const MtbScene* scene, MtbChart* ch, MtbChartLux* lx, MtbErr* err) {
    uint32_t w = ch->width_luxels;
    uint32_t h = ch->height_luxels;
    size_t ncell = (size_t)w * (size_t)h;
    lx->ncell = ncell;
    lx->valid = (uint8_t*)calloc(ncell ? ncell : 1, 1);
    lx->pos = (float*)calloc(ncell ? ncell * 3 : 3, sizeof(float));
    lx->nrm = (float*)calloc(ncell ? ncell * 3 : 3, sizeof(float));
    lx->e_base = (float*)calloc(ncell ? ncell * 3 : 3, sizeof(float));
    lx->rgb = (float*)calloc(ncell ? ncell * 3 : 3, sizeof(float));
    lx->hero = (uint8_t*)calloc(ncell ? ncell : 1, 1);
    if (!lx->valid || !lx->pos || !lx->nrm || !lx->e_base || !lx->rgb || !lx->hero) {
        chart_lux_free(lx);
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
                if (lx->valid[idx]) continue;
                lx->valid[idx] = 1;
                valid_count++;
                for (int c = 0; c < 3; c++) {
                    lx->pos[idx * 3 + (size_t)c] =
                        w0 * t->p[0][c] + w1 * t->p[1][c] + w2 * t->p[2][c];
                    lx->nrm[idx * 3 + (size_t)c] = t->n[c];
                }
            }
        }
    }
    lx->valid_count = valid_count;
    ch->valid_luxels = valid_count;
    return 1;
}

static void light_chart_direct(MtbBakeCtx* ctx, const MtbSurface* surf, const MtbChart* ch,
                               MtbChartLux* lx) {
    for (size_t idx = 0; idx < lx->ncell; idx++) {
        if (!lx->valid[idx]) continue;
        float e[3];
        eval_irradiance(ctx, surf, ch, &lx->pos[idx * 3], &lx->nrm[idx * 3], 1, e);
        lx->e_base[idx * 3 + 0] = e[0];
        lx->e_base[idx * 3 + 1] = e[1];
        lx->e_base[idx * 3 + 2] = e[2];
    }
}

/* Dilate 2 texels and encode the chart rectangle into the RGB565 page. */
static int encode_chart(const MtbSettings* st, const MtbChart* ch, MtbPage* page,
                        const uint8_t* valid, const float* rgb, uint32_t w, uint32_t h,
                        MtbErr* err) {
    const uint32_t pad = MTB_DILATE_TEXELS;
    uint32_t ew = w + 2u * pad;
    uint32_t eh = h + 2u * pad;
    size_t ext_n = (size_t)ew * (size_t)eh;
    uint8_t* filled = (uint8_t*)calloc(ext_n, 1);
    float* ext_rgb = (float*)calloc(ext_n * 3, sizeof(float));
    uint32_t* queue = (uint32_t*)malloc(ext_n * sizeof(uint32_t));
    if (!filled || !ext_rgb || !queue) {
        free(filled);
        free(ext_rgb);
        free(queue);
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
    free(filled);
    free(ext_rgb);
    free(queue);
    return 1;
}

/* ------------------------------------------------------- radiosity patches */

typedef struct MtbPatch {
    float center[3];
    float normal[3];
    float area;
    float albedo[3];
    float emissive;
    uint32_t surface_id;
    uint32_t surface_index;
    uint32_t chart_index;
    uint32_t row;
    uint32_t col;
} MtbPatch;

/* T-049: uniform XZ grid over patch centres for radius-limited queries.
 * Any patch that can pass the exact `d <= bounce_radius_m` test has
 * |dx| <= rb and |dz| <= rb, so its cell is inside the query box; the grid
 * only prunes pairs that the original distance check would reject, and every
 * surviving candidate takes the unchanged exact code path. */
typedef struct MtbPatchGrid {
    float cell;
    int nx, nz;
    float minx, minz;
    uint32_t* start; /* nx*nz + 1 */
    uint32_t* items;
} MtbPatchGrid;

static void patch_grid_free(MtbPatchGrid* g) {
    if (!g) return;
    free(g->start);
    free(g->items);
    memset(g, 0, sizeof(*g));
}

static int patch_grid_build(MtbPatchGrid* g, const MtbPatch* patches, uint32_t count,
                            float radius, MtbErr* err) {
    memset(g, 0, sizeof(*g));
    if (count == 0) return 1;
    float cell = radius * 0.25f;
    if (!(cell > 0.0f)) cell = 1.0f;
    float minx = patches[0].center[0], maxx = minx;
    float minz = patches[0].center[2], maxz = minz;
    for (uint32_t i = 1; i < count; i++) {
        float x = patches[i].center[0], z = patches[i].center[2];
        if (x < minx) minx = x;
        if (x > maxx) maxx = x;
        if (z < minz) minz = z;
        if (z > maxz) maxz = z;
    }
    double inv = 1.0 / (double)cell;
    double nxd = floor(((double)maxx - (double)minx) * inv) + 1.0;
    double nzd = floor(((double)maxz - (double)minz) * inv) + 1.0;
    if (!(nxd >= 1.0)) nxd = 1.0;
    if (!(nzd >= 1.0)) nzd = 1.0;
    if (nxd * nzd > 4000000.0 || nxd > 100000.0 || nzd > 100000.0) {
        float spanx = maxx - minx;
        float spanz = maxz - minz;
        cell = (spanx > spanz ? spanx : spanz) + 1.0f;
        nxd = 1.0;
        nzd = 1.0;
        inv = 1.0 / (double)cell;
    }
    int nx = (int)nxd;
    int nz = (int)nzd;
    size_t ncells = (size_t)nx * (size_t)nz;
    g->cell = cell;
    g->nx = nx;
    g->nz = nz;
    g->minx = minx;
    g->minz = minz;
    g->start = (uint32_t*)calloc(ncells + 1u, sizeof(uint32_t));
    g->items = (uint32_t*)malloc((size_t)count * sizeof(uint32_t));
    uint32_t* cur = (uint32_t*)malloc(ncells * sizeof(uint32_t));
    if (!g->start || !g->items || !cur) {
        free(cur);
        patch_grid_free(g);
        mtb_err_set(err, 4, "MT-E-INTERNAL", "out of memory building patch grid");
        return 0;
    }
    for (uint32_t i = 0; i < count; i++) {
        int ix = (int)floor(((double)patches[i].center[0] - (double)minx) * inv);
        int iz = (int)floor(((double)patches[i].center[2] - (double)minz) * inv);
        if (ix < 0) ix = 0;
        if (ix >= nx) ix = nx - 1;
        if (iz < 0) iz = 0;
        if (iz >= nz) iz = nz - 1;
        g->start[(size_t)iz * (size_t)nx + (size_t)ix + 1u]++;
    }
    for (size_t c = 1; c <= ncells; c++) g->start[c] += g->start[c - 1];
    memcpy(cur, g->start, ncells * sizeof(uint32_t));
    for (uint32_t i = 0; i < count; i++) {
        int ix = (int)floor(((double)patches[i].center[0] - (double)minx) * inv);
        int iz = (int)floor(((double)patches[i].center[2] - (double)minz) * inv);
        if (ix < 0) ix = 0;
        if (ix >= nx) ix = nx - 1;
        if (iz < 0) iz = 0;
        if (iz >= nz) iz = nz - 1;
        size_t c = (size_t)iz * (size_t)nx + (size_t)ix;
        g->items[cur[c]++] = i;
    }
    free(cur);
    return 1;
}

static void patch_grid_range(const MtbPatchGrid* g, const float pos[3], float radius,
                             int* ix0, int* ix1, int* iz0, int* iz1) {
    double inv = 1.0 / (double)g->cell;
    double rx = (double)radius + 1e-3;
    int lx = (int)floor(((double)pos[0] - rx - (double)g->minx) * inv);
    int hx = (int)floor(((double)pos[0] + rx - (double)g->minx) * inv);
    int lz = (int)floor(((double)pos[2] - rx - (double)g->minz) * inv);
    int hz = (int)floor(((double)pos[2] + rx - (double)g->minz) * inv);
    if (lx < 0) lx = 0;
    if (lz < 0) lz = 0;
    if (hx > g->nx - 1) hx = g->nx - 1;
    if (hz > g->nz - 1) hz = g->nz - 1;
    if (hx < 0 || lx > g->nx - 1 || lx > hx) { lx = 1; hx = 0; }
    if (hz < 0 || lz > g->nz - 1 || lz > hz) { lz = 1; hz = 0; }
    *ix0 = lx; *ix1 = hx; *iz0 = lz; *iz1 = hz;
}

typedef struct MtbClipVert {
    float u;
    float v;
    float p[3];
} MtbClipVert;

static int patch_floor_int(float v) {
    int i = (int)v;
    if ((float)i > v) i--;
    return i;
}

static int point_in_tri_2d(float u, float v, const float tu[3], const float tv[3]) {
    float area = (tu[1] - tu[0]) * (tv[2] - tv[0]) - (tv[1] - tv[0]) * (tu[2] - tu[0]);
    if (!(fabsf_local(area) > 1e-12f)) return 0;
    float inv = 1.0f / area;
    float w0 = ((tu[1] - u) * (tv[2] - v) - (tv[1] - v) * (tu[2] - u)) * inv;
    float w1 = ((tu[2] - u) * (tv[0] - v) - (tv[2] - v) * (tu[0] - u)) * inv;
    float w2 = 1.0f - w0 - w1;
    return w0 >= -1e-5f && w1 >= -1e-5f && w2 >= -1e-5f;
}

static void clip_poly_plane(const MtbClipVert* in, int in_n, MtbClipVert* out, int* out_n,
                            int axis, float bound, int keep_ge) {
    *out_n = 0;
    for (int i = 0; i < in_n; i++) {
        const MtbClipVert* a = &in[i];
        const MtbClipVert* b = &in[(i + 1) % in_n];
        float va = (axis == 0 ? a->u : a->v) - bound;
        float vb = (axis == 0 ? b->u : b->v) - bound;
        int in_a = keep_ge ? (va >= 0.0f) : (va <= 0.0f);
        int in_b = keep_ge ? (vb >= 0.0f) : (vb <= 0.0f);
        if (in_a) {
            if (*out_n < 16) out[(*out_n)++] = *a;
        }
        if (in_a != in_b) {
            float denom = va - vb;
            float t = fabsf_local(denom) > 1e-20f ? (va / denom) : 0.0f;
            MtbClipVert v;
            v.u = a->u + (b->u - a->u) * t;
            v.v = a->v + (b->v - a->v) * t;
            for (int c = 0; c < 3; c++) v.p[c] = a->p[c] + (b->p[c] - a->p[c]) * t;
            if (*out_n < 16) out[(*out_n)++] = v;
        }
    }
}

static int clip_tri_cell(const float tu[3], const float tv[3], const float tp[3][3],
                         float u0, float u1, float v0, float v1,
                         float* out_area2, float out_centroid[3]) {
    MtbClipVert a[16], b[16];
    for (int i = 0; i < 3; i++) {
        a[i].u = tu[i];
        a[i].v = tv[i];
        a[i].p[0] = tp[i][0];
        a[i].p[1] = tp[i][1];
        a[i].p[2] = tp[i][2];
    }
    int n = 3;
    clip_poly_plane(a, n, b, &n, 0, u0, 1);
    if (n < 3) return 0;
    clip_poly_plane(b, n, a, &n, 0, u1, 0);
    if (n < 3) return 0;
    clip_poly_plane(a, n, b, &n, 1, v0, 1);
    if (n < 3) return 0;
    clip_poly_plane(b, n, a, &n, 1, v1, 0);
    if (n < 3) return 0;
    float sum_w = 0.0f;
    float cen[3] = { 0.0f, 0.0f, 0.0f };
    for (int i = 1; i + 1 < n; i++) {
        float cross = (a[i].u - a[0].u) * (a[i + 1].v - a[0].v) -
                      (a[i].v - a[0].v) * (a[i + 1].u - a[0].u);
        float wgt = fabsf_local(cross) * 0.5f;
        if (!(wgt > 0.0f)) continue;
        for (int c = 0; c < 3; c++) {
            cen[c] += wgt * (a[0].p[c] + a[i].p[c] + a[i + 1].p[c]) * (1.0f / 3.0f);
        }
        sum_w += wgt;
    }
    if (!(sum_w > 1e-12f)) return 0;
    for (int c = 0; c < 3; c++) out_centroid[c] = cen[c] / sum_w;
    *out_area2 = sum_w;
    return 1;
}

static int build_patches(const MtbScene* scene, MtbPatch** out_patches,
                         uint32_t* out_count, MtbErr* err) {
    const MtbSettings* st = &scene->settings;
    float step = st->patch_size_m;
    if (!(step > 0.0f)) step = 1.0f;
    MtbPatch* patches = NULL;
    uint32_t count = 0;
    uint32_t cap = 0;
    for (uint32_t oi = 0; oi < scene->surface_count; oi++) {
        uint32_t si = scene->surface_order[oi];
        const MtbSurface* s = &scene->surfaces[si];
        if (s->mode != MTB_FMT_BAKE) continue;
        MtbChart* ch = &scene->charts[s->baked_chart];
        int min_c = INT_MAX, max_c = INT_MIN, min_r = INT_MAX, max_r = INT_MIN;
        for (uint32_t k = 0; k < ch->tri_count; k++) {
            const MtbTri* t = &scene->tris[(size_t)ch->tri_first + k];
            if (t->degenerate) continue;
            for (int v = 0; v < 3; v++) {
                float rel[3];
                for (int c = 0; c < 3; c++) rel[c] = t->p[v][c] - ch->origin[c];
                float pu = mtb_dot3(rel, ch->axis_u) - ch->min_p[0];
                float pv = mtb_dot3(rel, ch->axis_v) - ch->min_p[1];
                if (!(fabsf_local(pu) < 1e7f) || !(fabsf_local(pv) < 1e7f)) continue;
                int cc = patch_floor_int(pu / step);
                int rr = patch_floor_int(pv / step);
                if (cc < min_c) min_c = cc;
                if (cc > max_c) max_c = cc;
                if (rr < min_r) min_r = rr;
                if (rr > max_r) max_r = rr;
            }
        }
        if (min_c < 0) min_c = 0;
        if (min_r < 0) min_r = 0;
        if (max_c < min_c || max_r < min_r) continue;
        uint64_t cols64 = (uint64_t)(max_c - min_c + 1);
        uint64_t rows64 = (uint64_t)(max_r - min_r + 1);
        if (cols64 > 100000ULL || rows64 > 100000ULL ||
            cols64 * rows64 > 16777216ULL) {
            free(patches);
            mtb_err_set(err, 2, "MT-E-BUDGET", "patch grid too large on surface %u", s->surface_id);
            return 0;
        }
        uint32_t cols = (uint32_t)cols64;
        uint32_t rows = (uint32_t)rows64;
        size_t cells = (size_t)cols * (size_t)rows;
        float* area = (float*)calloc(cells, sizeof(float));
        float* psum = (float*)calloc(cells * 3, sizeof(float));
        float* nsum = (float*)calloc(cells * 3, sizeof(float));
        uint8_t* cov = (uint8_t*)calloc(cells, 1);
        if (!area || !psum || !nsum || !cov) {
            free(area); free(psum); free(nsum); free(cov); free(patches);
            mtb_err_set(err, 4, "MT-E-INTERNAL", "out of memory building patches");
            return 0;
        }
        for (uint32_t k = 0; k < ch->tri_count; k++) {
            const MtbTri* t = &scene->tris[(size_t)ch->tri_first + k];
            if (t->degenerate) continue;
            float tu[3], tv[3];
            for (int v = 0; v < 3; v++) {
                float rel[3];
                for (int c = 0; c < 3; c++) rel[c] = t->p[v][c] - ch->origin[c];
                tu[v] = mtb_dot3(rel, ch->axis_u) - ch->min_p[0];
                tv[v] = mtb_dot3(rel, ch->axis_v) - ch->min_p[1];
            }
            if (!(mtb_f32_finite(tu[0]) && mtb_f32_finite(tu[1]) && mtb_f32_finite(tu[2]) &&
                  mtb_f32_finite(tv[0]) && mtb_f32_finite(tv[1]) && mtb_f32_finite(tv[2])))
                continue;
            float area2 = (tu[1] - tu[0]) * (tv[2] - tv[0]) - (tv[1] - tv[0]) * (tu[2] - tu[0]);
            if (!(fabsf_local(area2) > 1e-12f)) continue;
            float e1[3], e2[3], n3[3];
            for (int c = 0; c < 3; c++) {
                e1[c] = t->p[1][c] - t->p[0][c];
                e2[c] = t->p[2][c] - t->p[0][c];
            }
            mtb_cross3(e1, e2, n3);
            float world_area = 0.5f * mtb_vec3_len(n3);
            float tri_2d_area = 0.5f * fabsf_local(area2);
            if (!(world_area > 1e-12f) || !(tri_2d_area > 1e-12f)) continue;
            float scale_2d = world_area / tri_2d_area;
            float minu = tu[0], maxu = tu[0], minv = tv[0], maxv = tv[0];
            for (int v = 1; v < 3; v++) {
                if (tu[v] < minu) minu = tu[v];
                if (tu[v] > maxu) maxu = tu[v];
                if (tv[v] < minv) minv = tv[v];
                if (tv[v] > maxv) maxv = tv[v];
            }
            int c0 = patch_floor_int(minu / step);
            int c1 = patch_floor_int(maxu / step);
            int r0 = patch_floor_int(minv / step);
            int r1 = patch_floor_int(maxv / step);
            if (c0 < min_c) c0 = min_c;
            if (c1 > max_c) c1 = max_c;
            if (r0 < min_r) r0 = min_r;
            if (r1 > max_r) r1 = max_r;
            if (c0 > c1 || r0 > r1) continue;
            for (int r = r0; r <= r1; r++) {
                float v0 = (float)r * step;
                float v1 = v0 + step;
                float cv = v0 + 0.5f * step;
                for (int c = c0; c <= c1; c++) {
                    float u0 = (float)c * step;
                    float u1 = u0 + step;
                    float cu = u0 + 0.5f * step;
                    size_t ci = (size_t)(r - min_r) * (size_t)cols + (size_t)(c - min_c);
                    if (point_in_tri_2d(cu, cv, tu, tv)) cov[ci] = 1;
                    float ca2 = 0.0f;
                    float cen[3];
                    if (!clip_tri_cell(tu, tv, t->p, u0, u1, v0, v1, &ca2, cen)) continue;
                    float ca_world = ca2 * scale_2d;
                    if (!(ca_world > 0.0f)) continue;
                    area[ci] += ca_world;
                    for (int ch_i = 0; ch_i < 3; ch_i++) {
                        psum[ci * 3 + (size_t)ch_i] += ca_world * cen[ch_i];
                        nsum[ci * 3 + (size_t)ch_i] += ca_world * t->n[ch_i];
                    }
                }
            }
        }
        for (uint32_t r = 0; r < rows; r++) {
            for (uint32_t c = 0; c < cols; c++) {
                size_t ci = (size_t)r * (size_t)cols + (size_t)c;
                if (!cov[ci] || !(area[ci] > 1e-8f)) continue;
                if (count == cap) {
                    uint32_t ncap = cap ? cap * 2u : 64u;
                    MtbPatch* np = (MtbPatch*)realloc(patches, (size_t)ncap * sizeof(MtbPatch));
                    if (!np) {
                        free(area); free(psum); free(nsum); free(cov); free(patches);
                        mtb_err_set(err, 4, "MT-E-INTERNAL", "out of memory building patches");
                        return 0;
                    }
                    patches = np;
                    cap = ncap;
                }
                MtbPatch* p = &patches[count];
                memset(p, 0, sizeof(*p));
                float inv = 1.0f / area[ci];
                for (int ch_i = 0; ch_i < 3; ch_i++) {
                    p->center[ch_i] = psum[ci * 3 + (size_t)ch_i] * inv;
                    p->normal[ch_i] = nsum[ci * 3 + (size_t)ch_i] * inv;
                    p->albedo[ch_i] = s->albedo[ch_i];
                }
                if (!mtb_vec3_normalize(p->normal)) {
                    p->normal[0] = 0.0f; p->normal[1] = 1.0f; p->normal[2] = 0.0f;
                }
                p->area = area[ci];
                p->emissive = s->emissive;
                p->surface_id = s->surface_id;
                p->surface_index = si;
                p->chart_index = s->baked_chart;
                p->row = (uint32_t)(min_r + (int)r);
                p->col = (uint32_t)(min_c + (int)c);
                count++;
            }
        }
        free(area);
        free(psum);
        free(nsum);
        free(cov);
    }
    *out_patches = patches;
    *out_count = count;
    return 1;
}

static void patch_initial_radiance(MtbBakeCtx* ctx, const MtbScene* scene,
                                   const MtbPatch* patches, uint32_t count, float* l0) {
    for (uint32_t i = 0; i < count; i++) {
        const MtbPatch* p = &patches[i];
        const MtbSurface* s = &scene->surfaces[p->surface_index];
        const MtbChart* ch = &scene->charts[p->chart_index];
        float e[3];
        eval_irradiance(ctx, s, ch, p->center, p->normal, 0, e);
        for (int c = 0; c < 3; c++) {
            float v = p->albedo[c] * (e[c] * MTB_INV_PI_F) + p->emissive;
            if (!mtb_f32_finite(v) || v < 0.0f) v = 0.0f;
            l0[(size_t)i * 3 + (size_t)c] = v;
        }
    }
}

/* T-049: one patch-pair of the bounce pass. Callers still visit j in strict
 * ascending order (stamp scan over the grid candidate set) so the float
 * accumulation into acc is bit-identical to the original O(N^2) loop. */
static inline void bounce_consider(const MtbBvh* bvh, float rb, double rbsq_safe,
                                   const MtbPatch* pi, const MtbPatch* pj, uint32_t j,
                                   const float* l_src, float acc[3],
                                   uint64_t* ray_counter) {
    float dx[3];
    for (int c = 0; c < 3; c++) dx[c] = pj->center[c] - pi->center[c];
    float d2 = dx[0] * dx[0] + dx[1] * dx[1] + dx[2] * dx[2];
    if (!(d2 > 1e-12f)) return;
    if ((double)d2 > rbsq_safe) return;
    float d = sqrtf(d2);
    if (d > rb) return;
    if (pi->surface_index == pj->surface_index && d < 0.75f) return;
    float inv_d = 1.0f / d;
    float dir[3] = { dx[0] * inv_d, dx[1] * inv_d, dx[2] * inv_d };
    float cos_i = mtb_dot3(pi->normal, dir);
    if (!(cos_i > 0.0f)) return;
    float neg_dir[3] = { -dir[0], -dir[1], -dir[2] };
    float cos_j = mtb_dot3(pj->normal, neg_dir);
    if (!(cos_j > 0.0f)) return;
    float origin[3];
    for (int c = 0; c < 3; c++) {
        origin[c] = pi->center[c] + pi->normal[c] * 1e-3f + dir[c] * 1e-3f;
    }
    float tmax = d - 1e-3f;
    if (!(tmax > 1e-4f)) return;
    (*ray_counter)++;
    if (bvh_occluded(bvh, origin, dir, tmax)) return;
    float factor = pj->area * cos_i * cos_j / (MTB_PI_F * d2);
    for (int c = 0; c < 3; c++) {
        acc[c] += l_src[(size_t)j * 3 + (size_t)c] * factor;
    }
}

static void patch_bounce_pass(const MtbBvh* bvh, const MtbSettings* st,
                              const MtbPatch* patches, uint32_t count,
                              const MtbPatchGrid* grid,
                              const float* l_src, float* e_ind, uint64_t* ray_counter) {
    float rb = st->bounce_radius_m;
    /* Conservative pre-check: when d2 exceeds this bound, sqrtf(d2) > rb is
     * guaranteed, so the exact `d > rb` branch would reject the pair anyway.
     * Near the boundary we still compute sqrtf and compare exactly. */
    double rbsq_safe = (double)rb * (double)rb * (1.0 + 1e-6);
    uint32_t* stamp = NULL;
    if (grid && count > 0) {
        stamp = (uint32_t*)calloc((size_t)count, sizeof(uint32_t));
    }
    for (uint32_t i = 0; i < count; i++) {
        const MtbPatch* pi = &patches[i];
        float acc[3] = { 0.0f, 0.0f, 0.0f };
        if (grid && stamp) {
            int ix0, ix1, iz0, iz1;
            patch_grid_range(grid, pi->center, rb, &ix0, &ix1, &iz0, &iz1);
            uint32_t tag = i + 1u;
            for (int iz = iz0; iz <= iz1; iz++) {
                for (int ix = ix0; ix <= ix1; ix++) {
                    uint32_t c = (uint32_t)(iz * grid->nx + ix);
                    for (uint32_t t = grid->start[c]; t < grid->start[c + 1]; t++) {
                        stamp[grid->items[t]] = tag;
                    }
                }
            }
            for (uint32_t j = 0; j < count; j++) {
                if (stamp[j] != tag) continue;
                if (j == i) continue;
                bounce_consider(bvh, rb, rbsq_safe, pi, &patches[j], j,
                                l_src, acc, ray_counter);
            }
        } else {
            for (uint32_t j = 0; j < count; j++) {
                if (j == i) continue;
                bounce_consider(bvh, rb, rbsq_safe, pi, &patches[j], j,
                                l_src, acc, ray_counter);
            }
        }
        for (int c = 0; c < 3; c++) {
            float v = acc[c];
            if (!mtb_f32_finite(v) || v < 0.0f) v = 0.0f;
            e_ind[(size_t)i * 3 + (size_t)c] = v;
        }
    }
    free(stamp);
}

/* T-049: one candidate of the 3-NN transfer. The top-3 selection uses the
 * total order (weight desc, patch index asc) — identical to the original
 * ascending-j insertion with strict `w > bw[k]`, including ties — so the
 * candidate iteration order from the spatial grid does not change bw/bi. */
static inline void transfer_consider(const MtbPatch* p, uint32_t j,
                                     const float pos[3],
                                     const float n[3], float rb, double rbsq_safe,
                                     float bw[3], uint32_t bi[3]) {
    float dx[3];
    for (int c = 0; c < 3; c++) dx[c] = p->center[c] - pos[c];
    float d2 = dx[0] * dx[0] + dx[1] * dx[1] + dx[2] * dx[2];
    if (!(d2 > 1e-12f)) return;
    if ((double)d2 > rbsq_safe) return;
    float d = sqrtf(d2);
    if (d > rb) return;
    float inv_d = 1.0f / d;
    float dir[3] = { dx[0] * inv_d, dx[1] * inv_d, dx[2] * inv_d };
    float cos_x = mtb_dot3(n, dir);
    if (cos_x < 0.0f) return;
    float neg_dir[3] = { -dir[0], -dir[1], -dir[2] };
    float cos_j = mtb_dot3(p->normal, neg_dir);
    if (!(cos_j > 0.0f)) return;
    float denom = d2 > 0.25f ? d2 : 0.25f;
    float w = cos_j / denom;
    if (!(w > 0.0f)) return;
    int slot = -1;
    for (int k = 0; k < 3; k++) {
        if (w > bw[k] || (w == bw[k] && j < bi[k])) { slot = k; break; }
    }
    if (slot < 0) return;
    for (int k = 2; k > slot; k--) {
        bw[k] = bw[k - 1];
        bi[k] = bi[k - 1];
    }
    bw[slot] = w;
    bi[slot] = j;
}

static void transfer_3nn(const MtbPatch* patches, uint32_t count, const float* e_ind,
                         const float pos[3], const float n[3], float rb,
                         const MtbPatchGrid* grid, float out[3]) {
    float bw[3] = { 0.0f, 0.0f, 0.0f };
    uint32_t bi[3] = { 0, 0, 0 };
    double rbsq_safe = (double)rb * (double)rb * (1.0 + 1e-6);
    if (grid) {
        int ix0, ix1, iz0, iz1;
        patch_grid_range(grid, pos, rb, &ix0, &ix1, &iz0, &iz1);
        for (int iz = iz0; iz <= iz1; iz++) {
            for (int ix = ix0; ix <= ix1; ix++) {
                uint32_t c = (uint32_t)(iz * grid->nx + ix);
                for (uint32_t t = grid->start[c]; t < grid->start[c + 1]; t++) {
                    uint32_t j = grid->items[t];
                    transfer_consider(&patches[j], j, pos, n, rb,
                                      rbsq_safe, bw, bi);
                }
            }
        }
    } else {
        for (uint32_t j = 0; j < count; j++) {
            transfer_consider(&patches[j], j, pos, n, rb,
                              rbsq_safe, bw, bi);
        }
    }
    float sumw = bw[0] + bw[1] + bw[2];
    if (!(sumw > 0.0f)) {
        out[0] = 0.0f; out[1] = 0.0f; out[2] = 0.0f;
        return;
    }
    int nbest = (bw[0] > 0.0f ? 1 : 0) + (bw[1] > 0.0f ? 1 : 0) + (bw[2] > 0.0f ? 1 : 0);
    for (int c = 0; c < 3; c++) {
        float v = 0.0f;
        for (int k = 0; k < nbest; k++) {
            v += bw[k] * e_ind[(size_t)bi[k] * 3 + (size_t)c];
        }
        v /= sumw;
        if (!mtb_f32_finite(v) || v < 0.0f) v = 0.0f;
        out[c] = v;
    }
}

typedef struct MtbHeroCand {
    float weight;
    uint32_t surface_id;
    uint32_t chart_index;
    uint32_t luxel_idx;
} MtbHeroCand;

static int cmp_hero_cand(const MtbHeroCand* a, const MtbHeroCand* b) {
    if (a->weight > b->weight) return -1;
    if (a->weight < b->weight) return 1;
    if (a->surface_id != b->surface_id) return a->surface_id < b->surface_id ? -1 : 1;
    if (a->luxel_idx != b->luxel_idx) return a->luxel_idx < b->luxel_idx ? -1 : 1;
    if (a->chart_index != b->chart_index) return a->chart_index < b->chart_index ? -1 : 1;
    return 0;
}

static void hero_merge_sort(MtbHeroCand* arr, MtbHeroCand* tmp, uint32_t lo, uint32_t hi) {
    if (hi - lo <= 1) return;
    uint32_t mid = lo + (hi - lo) / 2;
    hero_merge_sort(arr, tmp, lo, mid);
    hero_merge_sort(arr, tmp, mid, hi);
    uint32_t i = lo, j = mid, k = lo;
    while (i < mid && j < hi) {
        if (cmp_hero_cand(&arr[i], &arr[j]) <= 0) tmp[k++] = arr[i++];
        else tmp[k++] = arr[j++];
    }
    while (i < mid) tmp[k++] = arr[i++];
    while (j < hi) tmp[k++] = arr[j++];
    memcpy(arr + lo, tmp + lo, (size_t)(hi - lo) * sizeof(MtbHeroCand));
}

static int hero_worse(float sa, uint32_t ia, float sb, uint32_t ib) {
    if (sa < sb) return 1;
    if (sa > sb) return 0;
    return ia > ib;
}

static void hero_heap_sift_up(uint32_t* ids, float* scores, uint32_t idx) {
    while (idx > 0) {
        uint32_t par = (idx - 1) / 2;
        if (!hero_worse(scores[idx], ids[idx], scores[par], ids[par])) break;
        float ts = scores[idx]; scores[idx] = scores[par]; scores[par] = ts;
        uint32_t ti = ids[idx]; ids[idx] = ids[par]; ids[par] = ti;
        idx = par;
    }
}

static void hero_heap_sift_down(uint32_t* ids, float* scores, uint32_t heap_size, uint32_t idx) {
    for (;;) {
        uint32_t l = idx * 2 + 1;
        uint32_t r = idx * 2 + 2;
        uint32_t worst = idx;
        if (l < heap_size && hero_worse(scores[l], ids[l], scores[worst], ids[worst])) worst = l;
        if (r < heap_size && hero_worse(scores[r], ids[r], scores[worst], ids[worst])) worst = r;
        if (worst == idx) break;
        float ts = scores[idx]; scores[idx] = scores[worst]; scores[worst] = ts;
        uint32_t ti = ids[idx]; ids[idx] = ids[worst]; ids[worst] = ti;
        idx = worst;
    }
}

/* T-049: one hero candidate; the heap keeps the top-k under the total order
 * (score desc, patch index asc), so candidate order from the grid does not
 * affect the selected set. */
static inline void hero_consider(const MtbPatch* p, uint32_t j, const float* l_lum,
                                 const float pos[3], const float n[3], float rb,
                                 double rbsq_safe, int k, uint32_t* heap_ids,
                                 float* heap_scores, uint32_t* heap_size) {
    float lum = l_lum[j];
    if (!(lum > 0.0f) || !mtb_f32_finite(lum)) return;
    float dx[3];
    for (int c = 0; c < 3; c++) dx[c] = p->center[c] - pos[c];
    float d2 = dx[0] * dx[0] + dx[1] * dx[1] + dx[2] * dx[2];
    if (!(d2 > 1e-12f)) return;
    if ((double)d2 > rbsq_safe) return;
    float d = sqrtf(d2);
    if (d > rb) return;
    float inv_d = 1.0f / d;
    float dir[3] = { dx[0] * inv_d, dx[1] * inv_d, dx[2] * inv_d };
    float cos_x = mtb_dot3(n, dir);
    if (!(cos_x > 0.0f)) return;
    float neg_dir[3] = { -dir[0], -dir[1], -dir[2] };
    float cos_j = mtb_dot3(p->normal, neg_dir);
    if (!(cos_j > 0.0f)) return;
    float denom = d2 > 0.25f ? d2 : 0.25f;
    float score = lum * p->area * cos_x * cos_j / denom;
    if (!(score > 0.0f) || !mtb_f32_finite(score)) return;
    if (*heap_size < (uint32_t)k) {
        heap_ids[*heap_size] = j;
        heap_scores[*heap_size] = score;
        (*heap_size)++;
        hero_heap_sift_up(heap_ids, heap_scores, *heap_size - 1);
    } else if (hero_worse(heap_scores[0], heap_ids[0], score, j)) {
        heap_ids[0] = j;
        heap_scores[0] = score;
        hero_heap_sift_down(heap_ids, heap_scores, *heap_size, 0);
    }
}

static void hero_select(const MtbPatch* patches, uint32_t count, const float* l_lum,
                        const float pos[3], const float n[3], float rb, int k,
                        const MtbPatchGrid* grid,
                        uint32_t* heap_ids, float* heap_scores, uint32_t* out_n) {
    uint32_t heap_size = 0;
    double rbsq_safe = (double)rb * (double)rb * (1.0 + 1e-6);
    if (grid) {
        int ix0, ix1, iz0, iz1;
        patch_grid_range(grid, pos, rb, &ix0, &ix1, &iz0, &iz1);
        for (int iz = iz0; iz <= iz1; iz++) {
            for (int ix = ix0; ix <= ix1; ix++) {
                uint32_t c = (uint32_t)(iz * grid->nx + ix);
                for (uint32_t t = grid->start[c]; t < grid->start[c + 1]; t++) {
                    uint32_t j = grid->items[t];
                    hero_consider(&patches[j], j, l_lum, pos, n, rb, rbsq_safe,
                                  k, heap_ids, heap_scores, &heap_size);
                }
            }
        }
    } else {
        for (uint32_t j = 0; j < count; j++) {
            hero_consider(&patches[j], j, l_lum, pos, n, rb, rbsq_safe,
                          k, heap_ids, heap_scores, &heap_size);
        }
    }
    for (uint32_t i = 1; i < heap_size; i++) {
        uint32_t id = heap_ids[i];
        float sc = heap_scores[i];
        uint32_t j = i;
        while (j > 0 && heap_ids[j - 1] > id) {
            heap_ids[j] = heap_ids[j - 1];
            heap_scores[j] = heap_scores[j - 1];
            j--;
        }
        heap_ids[j] = id;
        heap_scores[j] = sc;
    }
    *out_n = heap_size;
}

static void hero_exact_sum(const MtbBvh* bvh, const MtbPatch* patches,
                           const float* l_total, const float pos[3], const float n[3],
                           const uint32_t* sel, uint32_t sel_n, float out[3],
                           uint64_t* hero_rays) {
    float acc[3] = { 0.0f, 0.0f, 0.0f };
    for (uint32_t s = 0; s < sel_n; s++) {
        uint32_t j = sel[s];
        const MtbPatch* p = &patches[j];
        float dx[3];
        for (int c = 0; c < 3; c++) dx[c] = p->center[c] - pos[c];
        float d2 = dx[0] * dx[0] + dx[1] * dx[1] + dx[2] * dx[2];
        if (!(d2 > 1e-12f)) continue;
        float d = sqrtf(d2);
        float inv_d = 1.0f / d;
        float dir[3] = { dx[0] * inv_d, dx[1] * inv_d, dx[2] * inv_d };
        float cos_x = mtb_dot3(n, dir);
        float neg_dir[3] = { -dir[0], -dir[1], -dir[2] };
        float cos_j = mtb_dot3(p->normal, neg_dir);
        if (!(cos_x > 0.0f) || !(cos_j > 0.0f)) continue;
        float origin[3];
        for (int c = 0; c < 3; c++) origin[c] = pos[c] + n[c] * 1e-3f + dir[c] * 1e-3f;
        float tmax = d - 1e-3f;
        if (!(tmax > 1e-4f)) continue;
        (*hero_rays)++;
        if (bvh_occluded(bvh, origin, dir, tmax)) continue;
        float denom = d2 > 0.25f ? d2 : 0.25f;
        float factor = p->area * cos_x * cos_j / (MTB_PI_F * denom);
        for (int c = 0; c < 3; c++) {
            acc[c] += l_total[(size_t)j * 3 + (size_t)c] * factor;
        }
    }
    for (int c = 0; c < 3; c++) {
        float v = acc[c];
        if (!mtb_f32_finite(v) || v < 0.0f) v = 0.0f;
        out[c] = v;
    }
}

static void bench_run(const MtbBvh* bvh);

static void free_chart_lux_array(const MtbScene* scene, MtbChartLux* lux) {
    if (!lux) return;
    for (uint32_t i = 0; i < scene->chart_count; i++) chart_lux_free(&lux[i]);
    free(lux);
}

int mtb_bake_pages(MtbScene* scene, MtbBakeResult* res, MtbErr* err) {
    const MtbSettings* st = &scene->settings;
    MtbBvh bvh;
    if (!bvh_build(scene, &bvh, err)) {
        bvh_free(&bvh);
        return 0;
    }
    int ok = 0;
    MtbChartLux* lux = NULL;
    MtbPatch* patches = NULL;
    float* l0 = NULL;
    float* e1 = NULL;
    float* l2 = NULL;
    float* e2 = NULL;
    float* e_total_arr = NULL;
    float* l_total_arr = NULL;
    float* l_lum = NULL;
    uint32_t* heap_ids = NULL;
    float* heap_scores = NULL;
    MtbHeroCand* cands = NULL;
    MtbHeroCand* cands_tmp = NULL;
    MtbPatchGrid pgrid;
    int e_total_all_zero = 0;
    memset(&pgrid, 0, sizeof(pgrid));

    uint32_t page_size = (uint32_t)st->page_size;
    for (int i = 0; i < res->page_count; i++) {
        size_t bytes = (size_t)page_size * (size_t)page_size * 2u;
        res->pages[i].data = (uint8_t*)calloc(bytes ? bytes : 1, 1);
        if (!res->pages[i].data) {
            mtb_err_set(err, 4, "MT-E-INTERNAL", "out of memory allocating lightmap pages");
            goto cleanup;
        }
    }
    lux = (MtbChartLux*)calloc(scene->chart_count ? scene->chart_count : 1u, sizeof(MtbChartLux));
    if (!lux) {
        mtb_err_set(err, 4, "MT-E-INTERNAL", "out of memory allocating chart luxels");
        goto cleanup;
    }

    MtbBakeCtx ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.scene = scene;
    ctx.set = st;
    ctx.bvh = &bvh;
    memcpy(ctx.sun_dir, st->sun_dir, sizeof(ctx.sun_dir));
    mtb_vec3_normalize(ctx.sun_dir);
    ortho_basis(ctx.sun_dir, ctx.sun_t1, ctx.sun_t2);
    double alpha = (double)st->sun_angular_radius_deg * (MTB_PI_D / 180.0);
    ctx.cos_alpha = (float)mtb_cos_d(alpha);
    ctx.ao_radius = st->ao_radius_m;

    for (uint32_t oi = 0; oi < scene->surface_count; oi++) {
        MtbSurface* s = &scene->surfaces[scene->surface_order[oi]];
        if (s->mode != MTB_FMT_BAKE) continue;
        MtbChart* ch = &scene->charts[s->baked_chart];
        MtbChartLux* lx = &lux[s->baked_chart];
        if (!rasterize_chart(scene, ch, lx, err)) goto cleanup;
        light_chart_direct(&ctx, s, ch, lx);
        ctx.luxels_total += ch->valid_luxels;
    }

    uint32_t patch_count = 0;
    uint32_t hero_count = 0;
    uint64_t bounce_rays = 0;
    uint64_t hero_rays = 0;
    int do_transfer = 0;
    const float* e_total = NULL;
    const float* l_total = NULL;

    if (st->bounce > 0) {
        if (!build_patches(scene, &patches, &patch_count, err)) goto cleanup;
        if (patch_count > 0) {
            if (!patch_grid_build(&pgrid, patches, patch_count, st->bounce_radius_m, err))
                goto cleanup;
            size_t n3 = (size_t)patch_count * 3u;
            l0 = (float*)calloc(n3, sizeof(float));
            e1 = (float*)calloc(n3, sizeof(float));
            if (!l0 || !e1) {
                mtb_err_set(err, 4, "MT-E-INTERNAL", "out of memory in radiosity");
                goto cleanup;
            }
            patch_initial_radiance(&ctx, scene, patches, patch_count, l0);
            patch_bounce_pass(&bvh, st, patches, patch_count, &pgrid, l0, e1, &bounce_rays);
            e_total = e1;
            l_total = l0;
            if (st->bounce >= 2) {
                l2 = (float*)calloc(n3, sizeof(float));
                e2 = (float*)calloc(n3, sizeof(float));
                e_total_arr = (float*)calloc(n3, sizeof(float));
                l_total_arr = (float*)calloc(n3, sizeof(float));
                if (!l2 || !e2 || !e_total_arr || !l_total_arr) {
                    mtb_err_set(err, 4, "MT-E-INTERNAL", "out of memory in radiosity bounce 2");
                    goto cleanup;
                }
                for (uint32_t i = 0; i < patch_count; i++) {
                    for (int c = 0; c < 3; c++) {
                        float v = patches[i].albedo[c] *
                                  (e1[(size_t)i * 3 + (size_t)c] * MTB_INV_PI_F);
                        if (!mtb_f32_finite(v) || v < 0.0f) v = 0.0f;
                        l2[(size_t)i * 3 + (size_t)c] = v;
                    }
                }
                patch_bounce_pass(&bvh, st, patches, patch_count, &pgrid, l2, e2, &bounce_rays);
                for (size_t k = 0; k < n3; k++) {
                    float ev = e1[k] + e2[k];
                    if (!mtb_f32_finite(ev) || ev < 0.0f) ev = 0.0f;
                    e_total_arr[k] = ev;
                    float lv = l0[k] + l2[k];
                    if (!mtb_f32_finite(lv) || lv < 0.0f) lv = 0.0f;
                    l_total_arr[k] = lv;
                }
                e_total = e_total_arr;
                l_total = l_total_arr;
            }
            do_transfer = 1;
            if (st->samples_hero > 0 && !st->no_hero && st->hero_luxel_limit > 0 &&
                st->hero_share > 0.0f && ctx.luxels_total > 0) {
                double sc = (double)st->hero_share * (double)ctx.luxels_total;
                uint64_t budget = sc > 0.0 ? (uint64_t)sc : 0u;
                if (budget > (uint64_t)st->hero_luxel_limit) budget = (uint64_t)st->hero_luxel_limit;
                if (budget > (uint64_t)ctx.luxels_total) budget = (uint64_t)ctx.luxels_total;
                uint32_t hero_budget = (uint32_t)budget;
                if (hero_budget > 0) {
                    cands = (MtbHeroCand*)calloc(ctx.luxels_total, sizeof(MtbHeroCand));
                    cands_tmp = (MtbHeroCand*)calloc(ctx.luxels_total, sizeof(MtbHeroCand));
                    if (!cands || !cands_tmp) {
                        mtb_err_set(err, 4, "MT-E-INTERNAL", "out of memory selecting hero luxels");
                        goto cleanup;
                    }
                    uint32_t n = 0;
                    for (uint32_t oi = 0; oi < scene->surface_count; oi++) {
                        MtbSurface* s = &scene->surfaces[scene->surface_order[oi]];
                        if (s->mode != MTB_FMT_BAKE) continue;
                        uint32_t ci = s->baked_chart;
                        MtbChartLux* lx = &lux[ci];
                        for (size_t idx = 0; idx < lx->ncell; idx++) {
                            if (!lx->valid[idx]) continue;
                            float wsum = 0.0f;
                            for (int c = 0; c < 3; c++) {
                                float v = s->albedo[c] *
                                          (lx->e_base[idx * 3 + (size_t)c] * MTB_INV_PI_F) +
                                          s->emissive;
                                if (!mtb_f32_finite(v) || v < 0.0f) v = 0.0f;
                                wsum += v;
                            }
                            cands[n].weight = wsum;
                            cands[n].surface_id = s->surface_id;
                            cands[n].chart_index = ci;
                            cands[n].luxel_idx = (uint32_t)idx;
                            n++;
                        }
                    }
                    hero_merge_sort(cands, cands_tmp, 0, n);
                    if (hero_budget > n) hero_budget = n;
                    for (uint32_t i = 0; i < hero_budget; i++) {
                        lux[cands[i].chart_index].hero[cands[i].luxel_idx] = 1;
                    }
                    hero_count = hero_budget;
                    free(cands); cands = NULL;
                    free(cands_tmp); cands_tmp = NULL;
                }
            }
            if (hero_count > 0 && st->samples_hero > 0) {
                int K = st->samples_hero;
                heap_ids = (uint32_t*)calloc((size_t)K, sizeof(uint32_t));
                heap_scores = (float*)calloc((size_t)K, sizeof(float));
                l_lum = (float*)calloc(patch_count, sizeof(float));
                if (!heap_ids || !heap_scores || !l_lum) {
                    mtb_err_set(err, 4, "MT-E-INTERNAL", "out of memory in hero radiosity");
                    goto cleanup;
                }
                for (uint32_t j = 0; j < patch_count; j++) {
                    l_lum[j] = l_total[(size_t)j * 3 + 0] +
                               l_total[(size_t)j * 3 + 1] +
                               l_total[(size_t)j * 3 + 2];
                }
            }
        }
    }

    /* T-049: radius-limited indirect queries use the patch grid; if the whole
     * indirect irradiance buffer is exactly +0.0f, transfer_3nn is guaranteed
     * to return +0 for every luxel (weights are positive), so skip it. */
    if (do_transfer && patch_count > 0) {
        e_total_all_zero = 1;
        for (size_t k = 0; k < (size_t)patch_count * 3u; k++) {
            uint32_t bits;
            memcpy(&bits, &e_total[k], sizeof(bits));
            if (bits != 0u) { e_total_all_zero = 0; break; }
        }
    }

    /* Finalize every valid luxel: bounce transfer / hero exact sum + radiance. */
    for (uint32_t oi = 0; oi < scene->surface_count; oi++) {
        MtbSurface* s = &scene->surfaces[scene->surface_order[oi]];
        if (s->mode != MTB_FMT_BAKE) continue;
        uint32_t ci = s->baked_chart;
        MtbChartLux* lx = &lux[ci];
        for (size_t idx = 0; idx < lx->ncell; idx++) {
            if (!lx->valid[idx]) continue;
            float e_ind[3] = { 0.0f, 0.0f, 0.0f };
            const float* pos = &lx->pos[idx * 3];
            const float* nrm = &lx->nrm[idx * 3];
            if (do_transfer) {
                if (!e_total_all_zero) {
                    transfer_3nn(patches, patch_count, e_total, pos, nrm,
                                 st->bounce_radius_m, &pgrid, e_ind);
                }
                if (lx->hero[idx] && heap_ids && st->samples_hero > 0) {
                    uint32_t sel_n = 0;
                    hero_select(patches, patch_count, l_lum, pos, nrm,
                                st->bounce_radius_m, st->samples_hero,
                                &pgrid, heap_ids, heap_scores, &sel_n);
                    float e_hero[3];
                    hero_exact_sum(&bvh, patches, l_total, pos, nrm,
                                   heap_ids, sel_n, e_hero, &hero_rays);
                    e_ind[0] = e_hero[0];
                    e_ind[1] = e_hero[1];
                    e_ind[2] = e_hero[2];
                }
            }
            float out[3];
            finalize_luxel_rgb(s, &lx->e_base[idx * 3], e_ind, out);
            lx->rgb[idx * 3 + 0] = out[0];
            lx->rgb[idx * 3 + 1] = out[1];
            lx->rgb[idx * 3 + 2] = out[2];
        }
    }

    for (uint32_t oi = 0; oi < scene->surface_count; oi++) {
        MtbSurface* s = &scene->surfaces[scene->surface_order[oi]];
        if (s->mode != MTB_FMT_BAKE) continue;
        MtbChart* ch = &scene->charts[s->baked_chart];
        MtbChartLux* lx = &lux[s->baked_chart];
        MtbPage* page = &res->pages[ch->page_id];
        if (!encode_chart(st, ch, page, lx->valid, lx->rgb,
                          ch->width_luxels, ch->height_luxels, err)) {
            goto cleanup;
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
    }

    res->rays_sun = ctx.rays_sun;
    res->rays_ao = ctx.rays_ao;
    res->bounce_patch_pairs = bounce_rays;
    res->bounce_hero_rays = hero_rays;
    res->total_rays = ctx.rays_sun + ctx.rays_ao + bounce_rays + hero_rays;
    res->patch_count = patch_count;
    res->luxels_total = ctx.luxels_total;
    res->luxels_hero = hero_count;
    res->triangles_raycast = bvh.prim_count;
    res->bvh_nodes = bvh.node_count;
    if (st->bench) bench_run(&bvh);
    ok = 1;
cleanup:
    patch_grid_free(&pgrid);
    free_chart_lux_array(scene, lux);
    free(patches);
    free(l0);
    free(e1);
    free(l2);
    free(e2);
    free(e_total_arr);
    free(l_total_arr);
    free(l_lum);
    free(heap_ids);
    free(heap_scores);
    free(cands);
    free(cands_tmp);
    bvh_free(&bvh);
    return ok;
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
