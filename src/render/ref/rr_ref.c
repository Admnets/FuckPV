/* rr_ref.c — deterministic CPU reference rasteriser (no GL/SDL/window).
 *
 * Implements the public rr_ref_* surface from include/mt_api/render_retro.h.
 * The renderer consumes the read-only CPU level image through the private
 * rr_level_internal.h views (no changes to T-025/T-027 files).
 *
 * Supported subset (honest scope):
 *   - clear to a sky gradient (zenith -> horizon) or a dark fallback colour;
 *   - static SURF world triangles from MESD (vertex formats 0/1), SURF
 *     first_index/index_count, with index_count == 0 interpreted as the whole
 *     mesh (T-025 compiler leaves SURF index_count at 0);
 *   - PROP instances with position/rotation/scale and vertex format 1/0;
 *   - perspective-correct UV/1-w interpolation, 24.8 fixed-point edge
 *     functions, 16-bit depth buffer, frustum clipping (near/far/4 sides);
 *   - nearest-texel sampling of mip 0 for texture formats RGBA8 (0), RGB565 (1),
 *     DXT1 (2) and R8 (7); unsupported formats sample opaque white;
 *   - lightmap pages RGB565 (0), DXT1 (1), RGBA4444 (2) with overbright scale,
 *     SURF lightmap_rect and ambient term; fallback sun N.L when no lightmap;
 *   - material tint, uv_scale/uv_offset, alpha_test, unlit, linear fog;
 *   - RGBA8 (format 0) and RGB8 (format 1) outputs, arbitrary stride, viewport.
 *
 * Not supported (documented in docs/handoff/render_retro.md):
 *   - backface culling (double-sided rasterisation), ETC1/DXT5/ASTC textures,
 *     mip filtering/bilinear, transparent/additive passes, sprites (format 2),
 *     gates/sky meshes/decal/particles, OSD/UI/draw-lists, post-processing,
 *     cp_state snapshots. Flags RR_FLAG_* are accepted but ignored.
 *
 * Determinism: integer edge functions, explicit LE reads, strict-FP float math
 * (no libm except sqrtf), no time/rand/getenv, no allocation in render.
 * Scratch (depth buffer) is allocated once in rr_ref_create; maximum output is
 * RR_REF_MAX_PIXELS pixels (larger images return RR_ERR_BUDGET).
 */
#include "mt_api/render_retro.h"
#include "rr_hash.h"
#include "rr_internal.h"
#include "rr_level_internal.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define RR_REF_MAX_PIXELS   3686400u /* 2560x1440 */
#define RR_REF_MAX_DIM      4096
#define RR_REF_FP_ONE       256
#define RR_REF_DEPTH_CLEAR  0xFFFFu

typedef struct {
    float cx, cy, cz, cw;
    float u0, v0, u1, v1;
    float ca;
    float cr, cg, cb;
    float nx, ny, nz;
    float fog;
} rr_clip_vtx;

typedef struct {
    int32_t x, y;         /* 24.8 fixed point screen coordinates */
    float inv_w;
    float ndc_z;
    float u0, v0, u1, v1;
    float ca;
    float cr, cg, cb;
    float nx, ny, nz;
    float fog;
} rr_screen_vtx;

typedef struct {
    int has_tex;
    uint32_t fmt, w, h, flags, mip_count;
    const uint8_t* data;
    uint32_t size;
} rr_tex_view;

typedef struct {
    float tint[3];
    float uv_scale[2];
    float uv_off[2];
    float alpha_ref;
    float emissive;
    uint32_t mat_class;
    uint32_t mat_flags;
    int unlit;
    int alpha_test;
    rr_tex_view tex;
    rr_tex_view detail;
    int detail_on;
    int has_lm;
    int lm_attr_ok;
    uint32_t lm_fmt, lm_w, lm_h;
    const uint8_t* lm_data;
    uint32_t lm_size;
    float lm_scale;
    float lm_rect[4];
} rr_mat_desc;

struct rr_ref {
    const rr_level_gpu* lvl;
    uint16_t* zbuf;
    uint32_t zbuf_pixels;
    float ambient[3];
    float ambient_intensity;
    float sun_dir[3];
    float sun_color[3];
    float sun_intensity;
    float fog_start, fog_end, fog_density;
    float fog_color[3];
    float sky_zenith[3];
    float sky_horizon[3];
};

static int rr_finite(float v) {
    uint32_t u;
    memcpy(&u, &v, sizeof(u));
    return rr__f32_finite_bits(u);
}

static float rr_clampf(float v, float lo, float hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static float rr_maxf(float a, float b) { return a > b ? a : b; }

static void rr_mat4_mul(const float a[16], const float b[16], float out[16]) {
    for (int c = 0; c < 4; c++) {
        for (int r = 0; r < 4; r++) {
            float s = 0.0f;
            for (int k = 0; k < 4; k++) s += a[k * 4 + r] * b[c * 4 + k];
            out[c * 4 + r] = s;
        }
    }
}

/* Same cofactor inverse as rr_core.c frame_mat4_invert (strict-FP float). */
static int rr_mat4_invert(const float m[16], float out[16]) {
    float a00 = m[0], a01 = m[1], a02 = m[2], a03 = m[3];
    float a10 = m[4], a11 = m[5], a12 = m[6], a13 = m[7];
    float a20 = m[8], a21 = m[9], a22 = m[10], a23 = m[11];
    float a30 = m[12], a31 = m[13], a32 = m[14], a33 = m[15];
    float b00 = a00 * a11 - a01 * a10;
    float b01 = a00 * a12 - a02 * a10;
    float b02 = a00 * a13 - a03 * a10;
    float b03 = a01 * a12 - a02 * a11;
    float b04 = a01 * a13 - a03 * a11;
    float b05 = a02 * a13 - a03 * a12;
    float b06 = a20 * a31 - a21 * a30;
    float b07 = a20 * a32 - a22 * a30;
    float b08 = a20 * a33 - a23 * a30;
    float b09 = a21 * a32 - a22 * a31;
    float b10 = a21 * a33 - a23 * a31;
    float b11 = a22 * a33 - a23 * a32;
    float det = b00 * b11 - b01 * b10 + b02 * b09 + b03 * b08 -
                b04 * b07 + b05 * b06;
    float invdet;
    if (det == 0.0f) return 0;
    invdet = 1.0f / det;
    out[0] = (a11 * b11 - a12 * b10 + a13 * b09) * invdet;
    out[1] = (a02 * b10 - a01 * b11 - a03 * b09) * invdet;
    out[2] = (a31 * b05 - a32 * b04 + a33 * b03) * invdet;
    out[3] = (a22 * b04 - a21 * b05 - a23 * b03) * invdet;
    out[4] = (a12 * b08 - a10 * b11 - a13 * b07) * invdet;
    out[5] = (a00 * b11 - a02 * b08 + a03 * b07) * invdet;
    out[6] = (a32 * b02 - a30 * b05 - a33 * b01) * invdet;
    out[7] = (a20 * b05 - a22 * b02 + a23 * b01) * invdet;
    out[8] = (a10 * b10 - a11 * b08 + a13 * b06) * invdet;
    out[9] = (a01 * b08 - a00 * b10 - a03 * b06) * invdet;
    out[10] = (a30 * b04 - a31 * b02 + a33 * b00) * invdet;
    out[11] = (a21 * b02 - a20 * b04 - a23 * b00) * invdet;
    out[12] = (a11 * b07 - a10 * b09 - a12 * b06) * invdet;
    out[13] = (a00 * b09 - a01 * b07 + a02 * b06) * invdet;
    out[14] = (a31 * b01 - a30 * b03 - a32 * b00) * invdet;
    out[15] = (a20 * b03 - a21 * b01 + a22 * b00) * invdet;
    return 1;
}

/* Minimal float log2/exp2/pow helpers (no libm; strict-FP deterministic). */
static float rr_log2f(float x) {
    uint32_t bits;
    memcpy(&bits, &x, sizeof(bits));
    int e = (int)((bits >> 23) & 0xFFu) - 127;
    bits = (bits & 0x007FFFFFu) | 0x3F800000u; /* mantissa in [1,2) */
    float m;
    memcpy(&m, &bits, sizeof(m));
    float t = (m - 1.0f) / (m + 1.0f);
    float t2 = t * t;
    float p = t * (2.0f + t2 * (0.66666667f + t2 * (0.4f +
              t2 * (0.28571429f + t2 * 0.22222222f))));
    return (float)e + p * 1.44269504f;
}

static float rr_exp2f(float y) {
    if (y <= -126.0f) return 0.0f;
    if (y >= 127.0f) return 3.4e38f;
    int n = (int)y;
    if ((float)n > y) n--;
    float f = y - (float)n; /* [0,1) */
    float z = f * 0.69314718f;
    float p = 1.0f + z * (1.0f + z * (0.5f + z * (0.16666667f +
              z * (0.04166667f + z * (0.00833333f + z * 0.00138889f)))));
    uint32_t bits = (uint32_t)(n + 127) << 23;
    float scale;
    memcpy(&scale, &bits, sizeof(scale));
    return p * scale;
}

static float rr_pow_unit(float x, float e) {
    if (!(x > 1.0e-30f)) return 0.0f;
    if (x >= 1.0f) return 1.0f;
    return rr_exp2f(e * rr_log2f(x));
}

static float rr_pow_n(float x, int n) {
    float r = 1.0f;
    float b = x;
    while (n > 0) {
        if (n & 1) r *= b;
        b *= b;
        n >>= 1;
    }
    return r;
}

static void rr_quat_rot(float qx, float qy, float qz, float qw,
                        float vx, float vy, float vz,
                        float* ox, float* oy, float* oz) {
    float tx = 2.0f * (qy * vz - qz * vy);
    float ty = 2.0f * (qz * vx - qx * vz);
    float tz = 2.0f * (qx * vy - qy * vx);
    *ox = vx + qw * tx + (qy * tz - qz * ty);
    *oy = vy + qw * ty + (qz * tx - qx * tz);
    *oz = vz + qw * tz + (qx * ty - qy * tx);
}

/* ------------------------------------------------------------- texture decode */

static int rr_read_u16_ok(const uint8_t* data, uint32_t size, uint32_t off, uint16_t* out) {
    if (!data || off > size || size - off < 2u) return 0;
    *out = (uint16_t)((uint16_t)data[off] | ((uint16_t)data[off + 1u] << 8));
    return 1;
}

static uint32_t rr_rd32le(const uint8_t* p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

static void rr_rgb565_rgb(uint16_t c, uint8_t rgb[3]) {
    uint32_t r5 = (uint32_t)((c >> 11) & 0x1Fu);
    uint32_t g6 = (uint32_t)((c >> 5) & 0x3Fu);
    uint32_t b5 = (uint32_t)(c & 0x1Fu);
    rgb[0] = (uint8_t)((r5 << 3) | (r5 >> 2));
    rgb[1] = (uint8_t)((g6 << 2) | (g6 >> 4));
    rgb[2] = (uint8_t)((b5 << 3) | (b5 >> 2));
}

static void rr_dxt1_texel(const uint8_t* data, uint32_t size, uint32_t w, uint32_t h,
                          uint32_t px, uint32_t py, uint8_t rgba[4]) {
    rgba[0] = 255; rgba[1] = 255; rgba[2] = 255; rgba[3] = 255;
    if (!data) return;
    uint32_t blocks_x = (w + 3u) / 4u;
    uint32_t bx = px / 4u, by = py / 4u;
    uint32_t off = (by * blocks_x + bx) * 8u;
    if (off > size || size - off < 8u) return;
    uint16_t c0 = (uint16_t)((uint16_t)data[off] | ((uint16_t)data[off + 1u] << 8));
    uint16_t c1 = (uint16_t)((uint16_t)data[off + 2u] | ((uint16_t)data[off + 3u] << 8));
    uint32_t bits = rr_rd32le(data + off + 4u);
    uint32_t lx = px & 3u, ly = py & 3u;
    uint32_t idx = (bits >> (2u * (ly * 4u + lx))) & 3u;
    uint8_t p0[3], p1[3], p2[3], p3[3];
    rr_rgb565_rgb(c0, p0);
    rr_rgb565_rgb(c1, p1);
    if (c0 > c1) {
        for (int k = 0; k < 3; k++) {
            p2[k] = (uint8_t)((2u * p0[k] + p1[k]) / 3u);
            p3[k] = (uint8_t)((p0[k] + 2u * p1[k]) / 3u);
        }
        const uint8_t* pal[4] = { p0, p1, p2, p3 };
        rgba[0] = pal[idx][0]; rgba[1] = pal[idx][1]; rgba[2] = pal[idx][2]; rgba[3] = 255;
    } else {
        for (int k = 0; k < 3; k++) p2[k] = (uint8_t)((p0[k] + p1[k]) / 2u);
        if (idx == 3u) {
            rgba[0] = 0; rgba[1] = 0; rgba[2] = 0; rgba[3] = 0;
        } else {
            const uint8_t* pal[3] = { p0, p1, p2 };
            rgba[0] = pal[idx][0]; rgba[1] = pal[idx][1]; rgba[2] = pal[idx][2]; rgba[3] = 255;
        }
    }
    (void)h;
}

static int rr_tex_coord_floor(float x) {
    if (!(x > -1.0e7f)) x = -1.0e7f;
    if (!(x < 1.0e7f)) x = 1.0e7f;
    int i = (int)x;
    if ((float)i > x) i--;
    return i;
}

static int rr_wrap_coord(int i, int n, uint32_t flags) {
    if (n <= 0) return 0;
    if ((flags & RR_TEX_WRAP_CLAMP) != 0u) {
        if (i < 0) i = 0;
        if (i >= n) i = n - 1;
        return i;
    }
    if ((flags & RR_TEX_WRAP_MIRROR) != 0u) {
        int p = n * 2;
        i %= p;
        if (i < 0) i += p;
        if (i >= n) i = p - 1 - i;
        return i;
    }
    i %= n;
    if (i < 0) i += n;
    return i;
}

static uint32_t rr_mip_dim(uint32_t v, uint32_t m) {
    uint32_t r = (m >= 31u) ? 1u : (v >> m);
    return (r != 0u) ? r : 1u;
}

static uint64_t rr_mip_bytes_fmt(uint32_t fmt, uint32_t w, uint32_t h, uint32_t m) {
    uint32_t ww = rr_mip_dim(w, m);
    uint32_t hh = rr_mip_dim(h, m);
    switch (fmt) {
        case 0u: return (uint64_t)ww * (uint64_t)hh * 4u;
        case 1u: return (uint64_t)ww * (uint64_t)hh * 2u;
        case 2u: {
            uint32_t bw = ww / 4u;
            uint32_t bh = hh / 4u;
            if (bw == 0u) bw = 1u;
            if (bh == 0u) bh = 1u;
            return (uint64_t)bw * (uint64_t)bh * 8u;
        }
        case 7u: return (uint64_t)ww * (uint64_t)hh;
        default: return 0u;
    }
}

static int rr_mip_view(const rr_tex_view* t, uint32_t mip, uint32_t* ww,
                       uint32_t* hh, const uint8_t** data, uint32_t* size) {
    uint64_t off = 0u;
    uint64_t sz;
    if (!t->data || mip >= t->mip_count) return 0;
    for (uint32_t i = 0u; i < mip; i++) {
        uint64_t b = rr_mip_bytes_fmt(t->fmt, t->w, t->h, i);
        if (b == 0u || off > (uint64_t)t->size || b > (uint64_t)t->size - off) return 0;
        off += b;
    }
    sz = rr_mip_bytes_fmt(t->fmt, t->w, t->h, mip);
    if (sz == 0u || off > (uint64_t)t->size || sz > (uint64_t)t->size - off) return 0;
    *ww = rr_mip_dim(t->w, mip);
    *hh = rr_mip_dim(t->h, mip);
    *data = t->data + (size_t)off;
    *size = (uint32_t)sz;
    return 1;
}

static void rr_texture_texel_mip(const rr_tex_view* t, uint32_t mip, int ix, int iy,
                                 uint8_t rgba[4]) {
    rgba[0] = 255; rgba[1] = 255; rgba[2] = 255; rgba[3] = 255;
    uint32_t ww, hh, sz;
    const uint8_t* d;
    if (!rr_mip_view(t, mip, &ww, &hh, &d, &sz)) return;
    int wx = rr_wrap_coord(ix, (int)ww, t->flags);
    int wy = rr_wrap_coord(iy, (int)hh, t->flags);
    uint32_t px = (uint32_t)wx, py = (uint32_t)wy;
    switch (t->fmt) {
        case 0u: {
            uint32_t off = (py * ww + px) * 4u;
            if (off <= sz && sz - off >= 4u) {
                rgba[0] = d[off]; rgba[1] = d[off + 1u];
                rgba[2] = d[off + 2u]; rgba[3] = d[off + 3u];
            }
            break;
        }
        case 1u: {
            uint16_t c;
            if (rr_read_u16_ok(d, sz, (py * ww + px) * 2u, &c)) {
                rr_rgb565_rgb(c, rgba);
                rgba[3] = 255;
            }
            break;
        }
        case 2u:
            rr_dxt1_texel(d, sz, ww, hh, px, py, rgba);
            break;
        case 7u: {
            uint32_t off = py * ww + px;
            if (off < sz) {
                rgba[0] = d[off]; rgba[1] = d[off]; rgba[2] = d[off]; rgba[3] = 255;
            }
            break;
        }
        default:
            break; /* unsupported -> opaque white */
    }
}

static void rr_sample_mip_bilinear(const rr_tex_view* t, uint32_t mip, float u,
                                   float v, uint8_t rgba[4]) {
    rgba[0] = 255; rgba[1] = 255; rgba[2] = 255; rgba[3] = 255;
    uint32_t ww = rr_mip_dim(t->w, mip);
    uint32_t hh = rr_mip_dim(t->h, mip);
    float fu = u * (float)ww - 0.5f;
    float fv = v * (float)hh - 0.5f;
    int ix0 = rr_tex_coord_floor(fu);
    int iy0 = rr_tex_coord_floor(fv);
    float tx = fu - (float)ix0;
    float ty = fv - (float)iy0;
    uint8_t c00[4], c10[4], c01[4], c11[4];
    rr_texture_texel_mip(t, mip, ix0, iy0, c00);
    rr_texture_texel_mip(t, mip, ix0 + 1, iy0, c10);
    rr_texture_texel_mip(t, mip, ix0, iy0 + 1, c01);
    rr_texture_texel_mip(t, mip, ix0 + 1, iy0 + 1, c11);
    for (int k = 0; k < 4; k++) {
        float top = (float)c00[k] + ((float)c10[k] - (float)c00[k]) * tx;
        float bot = (float)c01[k] + ((float)c11[k] - (float)c01[k]) * tx;
        float val = top + (bot - top) * ty;
        rgba[k] = (uint8_t)rr_clampf(val + 0.5f, 0.0f, 255.0f);
    }
}

/* Texture filtering matches the GL sampler configured from TEXI.flags:
 * nearest or bilinear, plus GL LINEAR_MIPMAP_LINEAR trilinear selection when
 * the texture carries a mip chain (mip_count > 1). */
static void rr_sample_texture(const rr_tex_view* t, float u, float v, float lod,
                              uint8_t rgba[4]) {
    uint32_t mips = (t->mip_count > 1u) ? t->mip_count : 1u;
    int nearest = (t->flags & RR_TEX_FILTER_NEAREST) != 0u;
    rgba[0] = 255; rgba[1] = 255; rgba[2] = 255; rgba[3] = 255;
    if (!t->has_tex || !t->data || t->w == 0u || t->h == 0u) return;
    if (mips <= 1u) {
        if (nearest) {
            rr_texture_texel_mip(t, 0u, rr_tex_coord_floor(u * (float)t->w),
                                 rr_tex_coord_floor(v * (float)t->h), rgba);
        } else {
            rr_sample_mip_bilinear(t, 0u, u, v, rgba);
        }
        return;
    }
    {
        float lam = lod;
        float maxl = (float)(mips - 1u);
        if (!(lam > 0.0f)) lam = 0.0f;
        if (lam > maxl) lam = maxl;
        if (nearest) {
            uint32_t mi = (uint32_t)(lam + 0.5f);
            uint32_t ww, hh;
            if (mi >= mips) mi = mips - 1u;
            ww = rr_mip_dim(t->w, mi);
            hh = rr_mip_dim(t->h, mi);
            rr_texture_texel_mip(t, mi, rr_tex_coord_floor(u * (float)ww),
                                 rr_tex_coord_floor(v * (float)hh), rgba);
        } else {
            uint32_t m0 = (uint32_t)lam;
            float frac = lam - (float)m0;
            uint8_t c0[4];
            if (m0 >= mips - 1u) {
                m0 = mips - 1u;
                frac = 0.0f;
            }
            rr_sample_mip_bilinear(t, m0, u, v, c0);
            if (frac > 0.0f) {
                uint8_t c1[4];
                rr_sample_mip_bilinear(t, m0 + 1u, u, v, c1);
                for (int k = 0; k < 4; k++) {
                    float val = (float)c0[k] + ((float)c1[k] - (float)c0[k]) * frac;
                    rgba[k] = (uint8_t)rr_clampf(val + 0.5f, 0.0f, 255.0f);
                }
            } else {
                rgba[0] = c0[0]; rgba[1] = c0[1]; rgba[2] = c0[2]; rgba[3] = c0[3];
            }
        }
    }
}

static void rr_lightmap_texel(const rr_mat_desc* m, int ix, int iy, uint8_t rgb[3]) {
    rgb[0] = 0; rgb[1] = 0; rgb[2] = 0;
    if (ix < 0) ix = 0;
    if (ix >= (int)m->lm_w) ix = (int)m->lm_w - 1;
    if (iy < 0) iy = 0;
    if (iy >= (int)m->lm_h) iy = (int)m->lm_h - 1;
    uint32_t px = (uint32_t)ix, py = (uint32_t)iy;
    const uint8_t* d = m->lm_data;
    uint32_t sz = m->lm_size;
    if (m->lm_fmt == 0u) {
        uint16_t c;
        if (rr_read_u16_ok(d, sz, (py * m->lm_w + px) * 2u, &c)) rr_rgb565_rgb(c, rgb);
    } else if (m->lm_fmt == 1u) {
        uint8_t rgba[4];
        rr_dxt1_texel(d, sz, m->lm_w, m->lm_h, px, py, rgba);
        rgb[0] = rgba[0]; rgb[1] = rgba[1]; rgb[2] = rgba[2];
    } else if (m->lm_fmt == 2u) {
        uint16_t c;
        if (rr_read_u16_ok(d, sz, (py * m->lm_w + px) * 2u, &c)) {
            uint32_t r4 = (c >> 12) & 15u, g4 = (c >> 8) & 15u;
            uint32_t b4 = (c >> 4) & 15u;
            rgb[0] = (uint8_t)((r4 << 4) | r4);
            rgb[1] = (uint8_t)((g4 << 4) | g4);
            rgb[2] = (uint8_t)((b4 << 4) | b4);
        }
    }
}

/* Bilinear CLAMP_TO_EDGE sampling: matches the GL LINEAR upload used by
 * rr_core.c for lightmap pages (canon: lightmap charts are padded for
 * bilinear sampling, research/05_graphics_levels/report.md §5). */
static void rr_sample_lightmap(const rr_mat_desc* m, float u, float v, uint8_t rgb[3]) {
    rgb[0] = 0; rgb[1] = 0; rgb[2] = 0;
    if (!m->has_lm || !m->lm_data || m->lm_w == 0u || m->lm_h == 0u) return;
    float fu = u * (float)m->lm_w - 0.5f;
    float fv = v * (float)m->lm_h - 0.5f;
    int ix0 = rr_tex_coord_floor(fu);
    int iy0 = rr_tex_coord_floor(fv);
    float tx = fu - (float)ix0;
    float ty = fv - (float)iy0;
    uint8_t c00[3], c10[3], c01[3], c11[3];
    rr_lightmap_texel(m, ix0, iy0, c00);
    rr_lightmap_texel(m, ix0 + 1, iy0, c10);
    rr_lightmap_texel(m, ix0, iy0 + 1, c01);
    rr_lightmap_texel(m, ix0 + 1, iy0 + 1, c11);
    for (int k = 0; k < 3; k++) {
        float top = (float)c00[k] + ((float)c10[k] - (float)c00[k]) * tx;
        float bot = (float)c01[k] + ((float)c11[k] - (float)c01[k]) * tx;
        float val = top + (bot - top) * ty;
        rgb[k] = (uint8_t)rr_clampf(val + 0.5f, 0.0f, 255.0f);
    }
}

/* ------------------------------------------------------------ level reading */

static void rr_read_vec3(const uint8_t* p, float out[3]) {
    out[0] = rr__rd_f32(p + 0);
    out[1] = rr__rd_f32(p + 4);
    out[2] = rr__rd_f32(p + 8);
}

static void rr_load_tex_view(const rr_level_gpu* lvl, uint32_t tex_id,
                             rr_tex_view* out) {
    rr__texture_view tv;
    memset(out, 0, sizeof(*out));
    if (tex_id == 0xFFFFFFFFu) return;
    if (rr__level_texture_get(lvl, tex_id, &tv) == 1 && tv.data && tv.data_size > 0u) {
        out->has_tex = 1;
        out->fmt = tv.format;
        out->w = tv.width;
        out->h = tv.height;
        out->flags = tv.flags;
        out->mip_count = (tv.mip_count > 1u) ? tv.mip_count : 1u;
        out->data = tv.data;
        out->size = tv.data_size;
    }
}

static void rr_prepare_material(const rr_ref* rr, const rr_sec* matl, uint32_t mat_id,
                                uint32_t lm_page, const float lm_rect[4], int lm_attr_ok,
                                uint32_t surf_flags, rr_mat_desc* out) {
    memset(out, 0, sizeof(*out));
    out->tint[0] = 1.0f; out->tint[1] = 1.0f; out->tint[2] = 1.0f;
    out->uv_scale[0] = 1.0f; out->uv_scale[1] = 1.0f;
    out->alpha_ref = 0.5f;
    out->lm_rect[0] = 0.0f; out->lm_rect[1] = 0.0f;
    out->lm_rect[2] = 1.0f; out->lm_rect[3] = 1.0f;
    out->lm_attr_ok = lm_attr_ok;
    uint32_t flags = 0u;
    uint32_t diffuse_tex = 0xFFFFFFFFu;
    uint32_t detail_tex = 0xFFFFFFFFu;
    if (matl && mat_id < matl->count) {
        const uint8_t* p = rr->lvl->image + (size_t)(matl->offset + 64ull * (uint64_t)mat_id);
        flags = rr__rd_u32(p + 16);
        diffuse_tex = rr__rd_u32(p + 8);
        detail_tex = rr__rd_u32(p + 12);
        out->alpha_ref = rr__rd_f32(p + 20);
        out->tint[0] = rr__rd_f32(p + 24);
        out->tint[1] = rr__rd_f32(p + 28);
        out->tint[2] = rr__rd_f32(p + 32);
        out->emissive = rr__rd_f32(p + 40);
        out->uv_scale[0] = rr__rd_f32(p + 44);
        out->uv_scale[1] = rr__rd_f32(p + 48);
        out->uv_off[0] = rr__rd_f32(p + 52);
        out->uv_off[1] = rr__rd_f32(p + 56);
    }
    if (matl && mat_id < matl->count) {
        const uint8_t* p = rr->lvl->image + (size_t)(matl->offset + 64ull * (uint64_t)mat_id);
        out->mat_class = rr__rd_u32(p + 4);
        out->mat_flags = flags;
    }
    out->unlit = ((flags & 2u) != 0u) || ((surf_flags & 4u) != 0u);
    out->alpha_test = (flags & 8u) != 0u;
    rr_load_tex_view(rr->lvl, diffuse_tex, &out->tex);
    rr_load_tex_view(rr->lvl, detail_tex, &out->detail);
    /* T-060: mirrors rr_core.c — detail variant for world materials with a
     * valid detail texture (SURF.flags bit 0 or MATERIAL.detail_tex). */
    out->detail_on = (out->mat_class == 0u && out->detail.has_tex) ? 1 : 0;
    if (lm_page != 0xFFFFu && lm_rect) {
        rr__lightmap_view lv;
        if (rr__level_lightmap_get(rr->lvl, lm_page, &lv) == 1 && lv.data && lv.data_size > 0u) {
            out->has_lm = 1;
            out->lm_fmt = lv.format;
            out->lm_w = lv.width;
            out->lm_h = lv.height;
            out->lm_data = lv.data;
            out->lm_size = lv.data_size;
            float q8 = (float)lv.overbright_scale_q8;
            out->lm_scale = (q8 > 0.0f) ? (q8 / 256.0f) : 1.0f;
            if (lm_rect[2] > lm_rect[0] && lm_rect[3] > lm_rect[1]) {
                out->lm_rect[0] = lm_rect[0]; out->lm_rect[1] = lm_rect[1];
                out->lm_rect[2] = lm_rect[2]; out->lm_rect[3] = lm_rect[3];
            }
        }
    }
}

static int rr_read_vertex(const uint8_t* base, uint32_t vfmt, uint32_t stride,
                          uint32_t idx, float pos[3], float uv0[2], float uv1[2],
                          float* ca, float col[3], float nrm[3]) {
    const uint8_t* p = base + (size_t)idx * (size_t)stride;
    pos[0] = rr__rd_f32(p + 0);
    pos[1] = rr__rd_f32(p + 4);
    pos[2] = rr__rd_f32(p + 8);
    col[0] = 1.0f; col[1] = 1.0f; col[2] = 1.0f;
    nrm[0] = 0.0f; nrm[1] = 1.0f; nrm[2] = 0.0f;
    uv1[0] = 0.0f; uv1[1] = 0.0f;
    {
        int8_t bx = (int8_t)p[12];
        int8_t by = (int8_t)p[13];
        int8_t bz = (int8_t)p[14];
        nrm[0] = rr_clampf((float)bx / 127.0f, -1.0f, 1.0f);
        nrm[1] = rr_clampf((float)by / 127.0f, -1.0f, 1.0f);
        nrm[2] = rr_clampf((float)bz / 127.0f, -1.0f, 1.0f);
    }
    if (vfmt == 0u) {
        *ca = (float)p[15] / 255.0f;
        uv0[0] = rr__rd_f32(p + 16);
        uv0[1] = rr__rd_f32(p + 20);
        uv1[0] = rr__rd_f32(p + 24);
        uv1[1] = rr__rd_f32(p + 28);
    } else if (vfmt == 1u) {
        col[0] = (float)p[16] / 255.0f;
        col[1] = (float)p[17] / 255.0f;
        col[2] = (float)p[18] / 255.0f;
        *ca = (float)p[19] / 255.0f;
        uv0[0] = rr__rd_f32(p + 20);
        uv0[1] = rr__rd_f32(p + 24);
        uv1[0] = uv0[0];
        uv1[1] = uv0[1];
    } else {
        return 0;
    }
    return 1;
}

/* ------------------------------------------------------- clip / projection */

static float rr_clip_dist(const rr_clip_vtx* v, int plane) {
    switch (plane) {
        case 0: return v->cz + v->cw;  /* near: z >= -w */
        case 1: return v->cx + v->cw;  /* left: x >= -w */
        case 2: return v->cw - v->cx;  /* right: x <= w */
        case 3: return v->cy + v->cw;  /* bottom: y >= -w */
        case 4: return v->cw - v->cy;  /* top: y <= w */
        default: return v->cw - v->cz; /* far: z <= w */
    }
}

static rr_clip_vtx rr_lerp_clip(const rr_clip_vtx* a, const rr_clip_vtx* b, float t) {
    rr_clip_vtx v;
    float d = 1.0f - t;
    v.cx = a->cx * d + b->cx * t;
    v.cy = a->cy * d + b->cy * t;
    v.cz = a->cz * d + b->cz * t;
    v.cw = a->cw * d + b->cw * t;
    v.u0 = a->u0 * d + b->u0 * t;
    v.v0 = a->v0 * d + b->v0 * t;
    v.u1 = a->u1 * d + b->u1 * t;
    v.v1 = a->v1 * d + b->v1 * t;
    v.ca = a->ca * d + b->ca * t;
    v.cr = a->cr * d + b->cr * t;
    v.cg = a->cg * d + b->cg * t;
    v.cb = a->cb * d + b->cb * t;
    v.nx = a->nx * d + b->nx * t;
    v.ny = a->ny * d + b->ny * t;
    v.nz = a->nz * d + b->nz * t;
    v.fog = a->fog * d + b->fog * t;
    return v;
}

static int rr_clip_poly(const rr_clip_vtx* in, int n, rr_clip_vtx* out, int plane) {
    int outn = 0;
    for (int i = 0; i < n; i++) {
        const rr_clip_vtx* a = &in[i];
        const rr_clip_vtx* b = &in[(i + 1) % n];
        float da = rr_clip_dist(a, plane);
        float db = rr_clip_dist(b, plane);
        int ina = da >= 0.0f;
        int inb = db >= 0.0f;
        if (ina) {
            if (outn >= 12) return 0;
            out[outn++] = *a;
        }
        if (ina != inb) {
            float t = da / (da - db);
            if (t > 0.0f && t < 1.0f) {
                if (outn >= 12) return 0;
                out[outn++] = rr_lerp_clip(a, b, t);
            }
        }
    }
    return outn;
}

static int32_t rr_f2fp(float v) {
    if (!(v > -1000000.0f)) v = -1000000.0f;
    if (!(v < 1000000.0f)) v = 1000000.0f;
    float s = v * (float)RR_REF_FP_ONE;
    return (int32_t)(s + (s >= 0.0f ? 0.5f : -0.5f));
}

static int rr_project_vtx(const rr_clip_vtx* v, int vx, int vy, int vw, int vh,
                          rr_screen_vtx* out) {
    if (!(v->cw > 1.0e-12f)) return 0;
    float invw = 1.0f / v->cw;
    float ndcx = v->cx * invw;
    float ndcy = v->cy * invw;
    float ndcz = v->cz * invw;
    float sx = (float)vx + (ndcx * 0.5f + 0.5f) * (float)vw;
    float sy = (float)vy + (0.5f - ndcy * 0.5f) * (float)vh;
    out->x = rr_f2fp(sx);
    out->y = rr_f2fp(sy);
    out->inv_w = invw;
    out->ndc_z = ndcz;
    out->u0 = v->u0; out->v0 = v->v0;
    out->u1 = v->u1; out->v1 = v->v1;
    out->ca = v->ca;
    out->cr = v->cr; out->cg = v->cg; out->cb = v->cb;
    out->nx = v->nx; out->ny = v->ny; out->nz = v->nz;
    out->fog = v->fog;
    return 1;
}

/* -------------------------------------------------------------- pixel shade */

typedef struct {
    const rr_ref* rr;
    const rr_mat_desc* m;
    int is_prop;
    int cull_back;
    int flip_backface;
} rr_draw_ctx;

static int rr_shade_pixel(const rr_draw_ctx* ctx, float u0, float v0,
                          float u1, float v1, float ca, float cr, float cg,
                          float cb, float nx, float ny, float nz, float lod,
                          float lod_det, float fog, uint8_t out[3]) {
    const rr_ref* rr = ctx->rr;
    const rr_mat_desc* m = ctx->m;
    uint8_t tex[4];
    rr_sample_texture(&m->tex, u0, v0, lod, tex);
    if (m->alpha_test) {
        float a = (float)tex[3] / 255.0f;
        if (a < m->alpha_ref) return 0;
    }
    float alb_r = ((float)tex[0] / 255.0f) * m->tint[0];
    float alb_g = ((float)tex[1] / 255.0f) * m->tint[1];
    float alb_b = ((float)tex[2] / 255.0f) * m->tint[2];
    if (m->detail_on) {
        uint8_t dtex[4];
        rr_sample_texture(&m->detail, u0, v0, lod_det, dtex);
        float dr = ((float)dtex[0] / 255.0f) * 2.0f;
        float dg = ((float)dtex[1] / 255.0f) * 2.0f;
        float db = ((float)dtex[2] / 255.0f) * 2.0f;
        alb_r *= dr;
        alb_g *= dg;
        alb_b *= db;
    }
    float nlen2 = nx * nx + ny * ny + nz * nz;
    if (nlen2 > 1.0e-20f) {
        float inv = 1.0f / sqrtf(nlen2);
        nx *= inv;
        ny *= inv;
        nz *= inv;
    } else {
        nx = 0.0f;
        ny = 1.0f;
        nz = 0.0f;
    }
    float r, g, b;
    if (m->unlit || m->mat_class == 3u) {
        float scale = (m->mat_class == 3u)
                          ? (m->emissive > 0.0f ? m->emissive : 1.0f)
                          : (1.0f + m->emissive);
        r = alb_r * scale;
        g = alb_g * scale;
        b = alb_b * scale;
    } else if (ctx->is_prop) {
        float coeff = (m->mat_class == 2u) ? 0.35f : 0.5f;
        float ndl = rr_maxf(rr->sun_dir[0] * nx + rr->sun_dir[1] * ny +
                            rr->sun_dir[2] * nz, 0.0f) * rr->sun_intensity;
        float sr = rr->sun_color[0] * ndl * coeff;
        float sg = rr->sun_color[1] * ndl * coeff;
        float sb = rr->sun_color[2] * ndl * coeff;
        float ar = rr->ambient[0] * rr->ambient_intensity * ca;
        float ag = rr->ambient[1] * rr->ambient_intensity * ca;
        float ab = rr->ambient[2] * rr->ambient_intensity * ca;
        float lr = cr + sr + ar;
        float lg = cg + sg + ag;
        float lb = cb + sb + ab;
        r = alb_r * lr;
        g = alb_g * lg;
        b = alb_b * lb;
    } else {
        float ar = rr->ambient[0] * rr->ambient_intensity * ca;
        float ag = rr->ambient[1] * rr->ambient_intensity * ca;
        float ab = rr->ambient[2] * rr->ambient_intensity * ca;
        float lr = ar, lg = ag, lb = ab;
        if (m->has_lm && m->lm_attr_ok) {
            float lu = m->lm_rect[0] + u1 * (m->lm_rect[2] - m->lm_rect[0]);
            float lv = m->lm_rect[1] + v1 * (m->lm_rect[3] - m->lm_rect[1]);
            uint8_t lm[3];
            rr_sample_lightmap(m, lu, lv, lm);
            float s = m->lm_scale * ca;
            lr += ((float)lm[0] / 255.0f) * s;
            lg += ((float)lm[1] / 255.0f) * s;
            lb += ((float)lm[2] / 255.0f) * s;
        } else {
            float ndl = rr_maxf(rr->sun_dir[0] * nx + rr->sun_dir[1] * ny +
                                rr->sun_dir[2] * nz, 0.0f) * rr->sun_intensity;
            lr += rr->sun_color[0] * ndl * ca;
            lg += rr->sun_color[1] * ndl * ca;
            lb += rr->sun_color[2] * ndl * ca;
        }
        r = alb_r * lr;
        g = alb_g * lg;
        b = alb_b * lb;
        if ((m->emissive > 0.0f)) {
            r += alb_r * m->emissive;
            g += alb_g * m->emissive;
            b += alb_b * m->emissive;
        }
    }
    {
        float f = rr_clampf(fog, 0.0f, 1.0f);
        if (f > 0.0f) {
            r = r + (rr->fog_color[0] - r) * f;
            g = g + (rr->fog_color[1] - g) * f;
            b = b + (rr->fog_color[2] - b) * f;
        }
    }
    out[0] = (uint8_t)rr_clampf(r * 255.0f + 0.5f, 0.0f, 255.0f);
    out[1] = (uint8_t)rr_clampf(g * 255.0f + 0.5f, 0.0f, 255.0f);
    out[2] = (uint8_t)rr_clampf(b * 255.0f + 0.5f, 0.0f, 255.0f);
    return 1;
}

/* -------------------------------------------------------------- rasterizer */

static int64_t rr_edge(int32_t ax, int32_t ay, int32_t bx, int32_t by,
                       int32_t px, int32_t py) {
    return ((int64_t)bx - (int64_t)ax) * ((int64_t)py - (int64_t)ay) -
           ((int64_t)by - (int64_t)ay) * ((int64_t)px - (int64_t)ax);
}

static void rr_put_rgb(rr_image* out, uint32_t x, uint32_t y,
                       uint8_t r, uint8_t g, uint8_t b, int with_alpha) {
    uint8_t* p = out->data + (size_t)y * (size_t)out->stride +
                 (size_t)x * (with_alpha ? 4u : 3u);
    p[0] = r; p[1] = g; p[2] = b;
    if (with_alpha) p[3] = 255u;
}

static void rr_raster_tri(rr_ref* rr, rr_image* out, const rr_draw_ctx* ctx,
                          int vx, int vy, int vw, int vh,
                          rr_screen_vtx a, rr_screen_vtx b, rr_screen_vtx c) {
    int64_t area = rr_edge(a.x, a.y, b.x, b.y, c.x, c.y);
    int back = (area > 0);
    if (area == 0) return;
    if (ctx->cull_back) {
        /* GL front_face(CCW) + cull(BACK): front faces have negative edge
         * area in the y-down image rasteriser. */
        if (area >= 0) return;
        {
            rr_screen_vtx tmp = b; b = c; c = tmp;
            area = -area;
        }
    } else if (area < 0) {
        rr_screen_vtx tmp = b; b = c; c = tmp;
        area = -area;
    }
    int32_t minx = a.x < b.x ? a.x : b.x;
    if (c.x < minx) minx = c.x;
    int32_t maxx = a.x > b.x ? a.x : b.x;
    if (c.x > maxx) maxx = c.x;
    int32_t miny = a.y < b.y ? a.y : b.y;
    if (c.y < miny) miny = c.y;
    int32_t maxy = a.y > b.y ? a.y : b.y;
    if (c.y > maxy) maxy = c.y;
    int x0 = minx >> 8;
    int y0 = miny >> 8;
    int x1 = maxx >> 8;
    int y1 = maxy >> 8;
    if ((minx & 255) != 0 && minx < 0) x0--;
    if ((miny & 255) != 0 && miny < 0) y0--;
    if (x0 < vx) x0 = vx;
    if (y0 < vy) y0 = vy;
    if (x1 > vx + vw - 1) x1 = vx + vw - 1;
    if (y1 > vy + vh - 1) y1 = vy + vh - 1;
    if (x1 < x0 || y1 < y0) return;
    float area_f = (float)area;
    int with_alpha = (out->format == 0u);
    uint32_t bpp = with_alpha ? 4u : 3u;
    float ax = (float)a.x * (1.0f / 256.0f);
    float ay = (float)a.y * (1.0f / 256.0f);
    float bx = (float)b.x * (1.0f / 256.0f);
    float by = (float)b.y * (1.0f / 256.0f);
    float cx = (float)c.x * (1.0f / 256.0f);
    float cy = (float)c.y * (1.0f / 256.0f);
    float sarea = (bx - ax) * (cy - ay) - (by - ay) * (cx - ax);
    float inv_sarea = (sarea != 0.0f) ? (1.0f / sarea) : 0.0f;
    float dw0_dx = (by - cy) * inv_sarea;
    float dw0_dy = (cx - bx) * inv_sarea;
    float dw1_dx = (cy - ay) * inv_sarea;
    float dw1_dy = (ax - cx) * inv_sarea;
    float dw2_dx = (ay - by) * inv_sarea;
    float dw2_dy = (bx - ax) * inv_sarea;
    int use_lod = (ctx->m->tex.has_tex && ctx->m->tex.mip_count > 1u &&
                   ctx->m->tex.w > 0u && ctx->m->tex.h > 0u) ? 1 : 0;
    int use_dlod = (ctx->m->detail_on && ctx->m->detail.has_tex &&
                    ctx->m->detail.mip_count > 1u &&
                    ctx->m->detail.w > 0u && ctx->m->detail.h > 0u) ? 1 : 0;
    float qa = a.inv_w, qb = b.inv_w, qc = c.inv_w;
    float tw = (float)ctx->m->tex.w, th = (float)ctx->m->tex.h;
    float dtw = (float)ctx->m->detail.w, dth = (float)ctx->m->detail.h;
    for (int y = y0; y <= y1; y++) {
        int32_t py = (int32_t)((int64_t)y * RR_REF_FP_ONE) + 128;
        for (int x = x0; x <= x1; x++) {
            int32_t px = (int32_t)((int64_t)x * RR_REF_FP_ONE) + 128;
            int64_t e0 = rr_edge(b.x, b.y, c.x, c.y, px, py);
            if (e0 < 0) continue;
            int64_t e1 = rr_edge(c.x, c.y, a.x, a.y, px, py);
            if (e1 < 0) continue;
            int64_t e2 = rr_edge(a.x, a.y, b.x, b.y, px, py);
            if (e2 < 0) continue;
            float w0 = (float)e0 / area_f;
            float w1 = (float)e1 / area_f;
            float w2 = (float)e2 / area_f;
            float z = w0 * a.ndc_z + w1 * b.ndc_z + w2 * c.ndc_z;
            float zt = z * 0.5f + 0.5f;
            zt = rr_clampf(zt, 0.0f, 1.0f);
            uint32_t dz32 = (uint32_t)(zt * 65535.0f + 0.5f);
            uint16_t dz = (uint16_t)(dz32 > 0xFFFFu ? 0xFFFFu : dz32);
            uint32_t zi = (uint32_t)(y - vy) * (uint32_t)vw + (uint32_t)(x - vx);
            if (dz >= rr->zbuf[zi]) continue;
            float inv_w = w0 * a.inv_w + w1 * b.inv_w + w2 * c.inv_w;
            if (!(inv_w > 0.0f)) continue;
            float invw_den = 1.0f / inv_w;
            float u0 = (w0 * a.u0 * a.inv_w + w1 * b.u0 * b.inv_w +
                        w2 * c.u0 * c.inv_w) * invw_den;
            float v0 = (w0 * a.v0 * a.inv_w + w1 * b.v0 * b.inv_w +
                        w2 * c.v0 * c.inv_w) * invw_den;
            float u1 = (w0 * a.u1 * a.inv_w + w1 * b.u1 * b.inv_w +
                        w2 * c.u1 * c.inv_w) * invw_den;
            float v1 = (w0 * a.v1 * a.inv_w + w1 * b.v1 * b.inv_w +
                        w2 * c.v1 * c.inv_w) * invw_den;
            float lod = 0.0f;
            float lod_det = 0.0f;
            if (use_lod || use_dlod) {
                float aux_dx = dw0_dx * a.u0 * qa + dw1_dx * b.u0 * qb + dw2_dx * c.u0 * qc;
                float aux_dy = dw0_dy * a.u0 * qa + dw1_dy * b.u0 * qb + dw2_dy * c.u0 * qc;
                float avx_dx = dw0_dx * a.v0 * qa + dw1_dx * b.v0 * qb + dw2_dx * c.v0 * qc;
                float avx_dy = dw0_dy * a.v0 * qa + dw1_dy * b.v0 * qb + dw2_dy * c.v0 * qc;
                float ddx = dw0_dx * qa + dw1_dx * qb + dw2_dx * qc;
                float ddy = dw0_dy * qa + dw1_dy * qb + dw2_dy * qc;
                float uu = (w0 * a.u0 * qa + w1 * b.u0 * qb + w2 * c.u0 * qc) * invw_den;
                float vv = (w0 * a.v0 * qa + w1 * b.v0 * qb + w2 * c.v0 * qc) * invw_den;
                float du_dx = (aux_dx - uu * ddx) * invw_den;
                float du_dy = (aux_dy - uu * ddy) * invw_den;
                float dv_dx = (avx_dx - vv * ddx) * invw_den;
                float dv_dy = (avx_dy - vv * ddy) * invw_den;
                if (use_lod) {
                    float rx = du_dx * tw;
                    float ry = dv_dx * th;
                    float sx = du_dy * tw;
                    float sy = dv_dy * th;
                    float r2x = rx * rx + ry * ry;
                    float r2y = sx * sx + sy * sy;
                    float rho = sqrtf(r2x > r2y ? r2x : r2y);
                    lod = (rho > 0.0f) ? rr_log2f(rho) : 0.0f;
                }
                if (use_dlod) {
                    float rx = du_dx * dtw;
                    float ry = dv_dx * dth;
                    float sx = du_dy * dtw;
                    float sy = dv_dy * dth;
                    float r2x = rx * rx + ry * ry;
                    float r2y = sx * sx + sy * sy;
                    float rho = sqrtf(r2x > r2y ? r2x : r2y);
                    lod_det = (rho > 0.0f) ? rr_log2f(rho) : 0.0f;
                }
            }
            float ca = (w0 * a.ca * a.inv_w + w1 * b.ca * b.inv_w +
                        w2 * c.ca * c.inv_w) * invw_den;
            float cr = (w0 * a.cr * a.inv_w + w1 * b.cr * b.inv_w +
                        w2 * c.cr * c.inv_w) * invw_den;
            float cg = (w0 * a.cg * a.inv_w + w1 * b.cg * b.inv_w +
                        w2 * c.cg * c.inv_w) * invw_den;
            float cb = (w0 * a.cb * a.inv_w + w1 * b.cb * b.inv_w +
                        w2 * c.cb * c.inv_w) * invw_den;
            float nx = (w0 * a.nx * a.inv_w + w1 * b.nx * b.inv_w +
                        w2 * c.nx * c.inv_w) * invw_den;
            float ny = (w0 * a.ny * a.inv_w + w1 * b.ny * b.inv_w +
                        w2 * c.ny * c.inv_w) * invw_den;
            float nz = (w0 * a.nz * a.inv_w + w1 * b.nz * b.inv_w +
                        w2 * c.nz * c.inv_w) * invw_den;
            float fg = (w0 * a.fog * a.inv_w + w1 * b.fog * b.inv_w +
                        w2 * c.fog * c.inv_w) * invw_den;
            if (!ctx->cull_back && ctx->flip_backface && back) {
                nx = -nx;
                ny = -ny;
                nz = -nz;
            }
            uint8_t rgb[3];
            if (!rr_shade_pixel(ctx, u0, v0, u1, v1, ca, cr, cg, cb,
                                nx, ny, nz, lod, lod_det, fg, rgb)) {
                continue;
            }
            rr->zbuf[zi] = dz;
            uint8_t* dst = out->data + (size_t)y * (size_t)out->stride +
                           (size_t)x * (size_t)bpp;
            dst[0] = rgb[0]; dst[1] = rgb[1]; dst[2] = rgb[2];
            if (with_alpha) dst[3] = 255u;
        }
    }
}

static void rr_emit_triangle(rr_ref* rr, rr_image* out, const rr_draw_ctx* ctx,
                             const rr_clip_vtx tri[3], int vx, int vy, int vw, int vh) {
    rr_clip_vtx buf_a[12], buf_b[12];
    int n = 3;
    for (int i = 0; i < 3; i++) buf_a[i] = tri[i];
    for (int plane = 0; plane < 6; plane++) {
        n = rr_clip_poly(buf_a, n, buf_b, plane);
        if (n < 3) return;
        memcpy(buf_a, buf_b, (size_t)n * sizeof(rr_clip_vtx));
    }
    rr_screen_vtx scr[12];
    for (int i = 0; i < n; i++) {
        if (!rr_project_vtx(&buf_a[i], vx, vy, vw, vh, &scr[i])) return;
    }
    for (int i = 1; i + 1 < n; i++) {
        rr_raster_tri(rr, out, ctx, vx, vy, vw, vh, scr[0], scr[i], scr[i + 1]);
    }
}

static void rr_transform_vertex(const float mvp[16], float x, float y, float z,
                                float u0, float v0, float u1, float v1,
                                float ca, float cr, float cg, float cb,
                                float nx, float ny, float nz,
                                rr_clip_vtx* out) {
    out->cx = mvp[0] * x + mvp[4] * y + mvp[8] * z + mvp[12];
    out->cy = mvp[1] * x + mvp[5] * y + mvp[9] * z + mvp[13];
    out->cz = mvp[2] * x + mvp[6] * y + mvp[10] * z + mvp[14];
    out->cw = mvp[3] * x + mvp[7] * y + mvp[11] * z + mvp[15];
    out->u0 = u0; out->v0 = v0; out->u1 = u1; out->v1 = v1;
    out->ca = ca;
    out->cr = cr; out->cg = cg; out->cb = cb;
    out->nx = nx; out->ny = ny; out->nz = nz;
}

/* ------------------------------------------------------------------ public */

mt_status rr_ref_create(const rr_level_gpu* lvl, rr_ref** out) {
    rr__clear_error();
    if (!out) {
        rr__set_error("rr_ref_create: out is NULL");
        return (mt_status)RR_ERR_INVALID;
    }
    *out = NULL;
    if (!lvl) {
        rr__set_error("rr_ref_create: level is NULL");
        return (mt_status)RR_ERR_INVALID;
    }
    const rr_sec* info = rr__find_section(lvl, "INFO");
    if (!info || !lvl->image) {
        rr__set_error("rr_ref_create: level has no INFO section");
        return (mt_status)RR_ERR_INVALID;
    }
    rr_ref* r = (rr_ref*)calloc(1u, sizeof(rr_ref));
    if (!r) {
        rr__set_error("rr_ref_create: out of memory (instance)");
        return (mt_status)RR_ERR_NOMEM;
    }
    r->zbuf = (uint16_t*)malloc((size_t)RR_REF_MAX_PIXELS * sizeof(uint16_t));
    if (!r->zbuf) {
        free(r);
        rr__set_error("rr_ref_create: out of memory (depth buffer)");
        return (mt_status)RR_ERR_NOMEM;
    }
    r->zbuf_pixels = RR_REF_MAX_PIXELS;
    r->lvl = lvl;
    const uint8_t* ip = lvl->image + (size_t)info->offset;
    r->fog_start = rr__rd_f32(ip + 44);
    r->fog_end = rr__rd_f32(ip + 48);
    r->fog_density = rr__rd_f32(ip + 52);
    rr_read_vec3(ip + 56, r->fog_color);
    rr_read_vec3(ip + 68, r->ambient);
    r->ambient_intensity = rr__rd_f32(ip + 80);
    rr_read_vec3(ip + 84, r->sun_dir);
    rr_read_vec3(ip + 96, r->sun_color);
    r->sun_intensity = rr__rd_f32(ip + 108);
    rr_read_vec3(ip + 132, r->sky_zenith);
    rr_read_vec3(ip + 144, r->sky_horizon);
    *out = r;
    return (mt_status)RR_OK;
}

void rr_ref_destroy(rr_ref* r) {
    if (!r) return;
    free(r->zbuf);
    r->zbuf = NULL;
    r->zbuf_pixels = 0;
    r->lvl = NULL;
    free(r);
}

static int rr_camera_ok(const float* m) {
    int any = 0;
    for (int i = 0; i < 16; i++) {
        if (!rr_finite(m[i])) return 0;
        if (m[i] != 0.0f) any = 1;
    }
    return any;
}

/* Canonical sky function: mirrors shaders/src/sky.glsl (no_clouds variant used
 * by rr_render_frame).  The fragment shader reconstructs the world view ray
 * through u_inv_vp, blends horizon/zenith by direction, darkens below the
 * horizon and adds the analytic sun glow.  rr_ref evaluates the same formula
 * per pixel so the CPU reference and the GL pipeline agree on the sky. */
static void rr_sky_color(const rr_ref* r, int has_sky, const float cam_pos[3],
                         const float inv_vp[16], float ndcx, float ndcy,
                         uint8_t out[3]) {
    float col[3];
    if (!has_sky) {
        col[0] = 0.0706f; col[1] = 0.0863f; col[2] = 0.1176f;
    } else {
        float fx = inv_vp[0] * ndcx + inv_vp[4] * ndcy + inv_vp[8] + inv_vp[12];
        float fy = inv_vp[1] * ndcx + inv_vp[5] * ndcy + inv_vp[9] + inv_vp[13];
        float fz = inv_vp[2] * ndcx + inv_vp[6] * ndcy + inv_vp[10] + inv_vp[14];
        float fw = inv_vp[3] * ndcx + inv_vp[7] * ndcy + inv_vp[11] + inv_vp[15];
        float dx = 0.0f, dy = 1.0f, dz = 0.0f;
        if (fw > 1.0e-12f || fw < -1.0e-12f) {
            float iw = 1.0f / fw;
            dx = fx * iw - cam_pos[0];
            dy = fy * iw - cam_pos[1];
            dz = fz * iw - cam_pos[2];
            float len2 = dx * dx + dy * dy + dz * dz;
            if (len2 > 1.0e-20f) {
                float inv = 1.0f / sqrtf(len2);
                dx *= inv; dy *= inv; dz *= inv;
            } else {
                dx = 0.0f; dy = 1.0f; dz = 0.0f;
            }
        }
        /* T-060: horizon is INFO.horizon_color (shaders/src/sky.glsl u_horizon). */
        const float* horizon = r->sky_horizon;
        float h = rr_clampf(dy * 0.5f + 0.5f, 0.0f, 1.0f);
        float w = rr_pow_unit(h, 0.55f);
        for (int k = 0; k < 3; k++) {
            col[k] = horizon[k] * (1.0f - w) + r->sky_zenith[k] * w;
        }
        if (dy < 0.0f) {
            float t = rr_clampf(-dy * 2.5f, 0.0f, 1.0f);
            for (int k = 0; k < 3; k++) {
                col[k] = horizon[k] * (1.0f - t) +
                         (horizon[k] * 0.55f) * t;
            }
        }
        float sd = dx * r->sun_dir[0] + dy * r->sun_dir[1] +
                   dz * r->sun_dir[2];
        if (sd < 0.0f) sd = 0.0f;
        float s256 = rr_pow_n(sd, 256);
        float s8 = rr_pow_n(sd, 8);
        float sun_k = (s256 * 1.5f + s8 * 0.18f) * r->sun_intensity;
        for (int k = 0; k < 3; k++) {
            col[k] = rr_clampf(col[k] + r->sun_color[k] * sun_k, 0.0f, 1.0f);
        }
    }
    out[0] = (uint8_t)rr_clampf(col[0] * 255.0f + 0.5f, 0.0f, 255.0f);
    out[1] = (uint8_t)rr_clampf(col[1] * 255.0f + 0.5f, 0.0f, 255.0f);
    out[2] = (uint8_t)rr_clampf(col[2] * 255.0f + 0.5f, 0.0f, 255.0f);
}

static void rr_draw_sky(const rr_ref* r, const rr_frame_desc* f, rr_image* out,
                        const float inv_vp[16], int vx, int vy, int vw, int vh,
                        int with_alpha) {
    int has_sky = 0;
    float cam_pos[3];
    for (int k = 0; k < 3; k++) {
        if (r->sky_zenith[k] != 0.0f || r->sky_horizon[k] != 0.0f) has_sky = 1;
    }
    cam_pos[0] = f->cam.pos.x;
    cam_pos[1] = f->cam.pos.y;
    cam_pos[2] = f->cam.pos.z;
    for (int y = 0; y < out->height; y++) {
        float ndcy = 1.0f - ((float)(y - vy) + 0.5f) / (float)vh * 2.0f;
        for (int x = 0; x < out->width; x++) {
            float ndcx = ((float)(x - vx) + 0.5f) / (float)vw * 2.0f - 1.0f;
            uint8_t rgb[3];
            rr_sky_color(r, has_sky, cam_pos, inv_vp, ndcx, ndcy, rgb);
            rr_put_rgb(out, (uint32_t)x, (uint32_t)y, rgb[0], rgb[1], rgb[2],
                       with_alpha);
        }
    }
}

static float rr_vertex_fog(const rr_ref* r, float w) {
    if (r->fog_end > r->fog_start) {
        float f = (w - r->fog_start) / (r->fog_end - r->fog_start);
        return rr_clampf(f, 0.0f, 1.0f);
    }
    return 0.0f;
}

static void rr_draw_mesh_triangles(rr_ref* rr, rr_image* out, const rr_draw_ctx* ctx,
                                   const rr__mesh_view* mv, uint32_t first_idx,
                                   uint32_t idx_count, const float model_quat[4],
                                   const float model_pos[3], const float model_scale[3],
                                   const float mvp[16], const rr_mat_desc* mat,
                                   int vx, int vy, int vw, int vh) {
    if (!mv->vertices || !mv->indices || idx_count < 3u) return;
    uint32_t vfmt = mv->vertex_format;
    if (vfmt > 1u) return;
    uint32_t stride = (vfmt == 2u) ? 20u : 32u;
    int is_prop = (model_quat != NULL) || (ctx->is_prop != 0);
    (void)mat;
    for (uint32_t t = first_idx; t + 2u < first_idx + idx_count; t += 3u) {
        uint32_t id[3];
        id[0] = rr__mesh_index_at(mv, t);
        id[1] = rr__mesh_index_at(mv, t + 1u);
        id[2] = rr__mesh_index_at(mv, t + 2u);
        float wp[3][3];
        float uv0[3][2], uv1[3][2], ca[3], col[3][3], nrm[3][3];
        rr_clip_vtx tri[3];
        int bad = 0;
        for (int k = 0; k < 3; k++) {
            if (id[k] >= mv->vertex_count) { bad = 1; break; }
            float lp[3], lu0[2], lu1[2], ln[3];
            float lca = 1.0f, lcol[3] = { 1.0f, 1.0f, 1.0f };
            if (!rr_read_vertex(mv->vertices, vfmt, stride, id[k], lp, lu0, lu1,
                                &lca, lcol, ln)) {
                bad = 1;
                break;
            }
            if (is_prop) {
                float sx = model_scale ? model_scale[0] : 1.0f;
                float sy = model_scale ? model_scale[1] : 1.0f;
                float sz = model_scale ? model_scale[2] : 1.0f;
                float isx = (sx > 1.0e-8f || sx < -1.0e-8f) ? (1.0f / sx) : 1.0f;
                float isy = (sy > 1.0e-8f || sy < -1.0e-8f) ? (1.0f / sy) : 1.0f;
                float isz = (sz > 1.0e-8f || sz < -1.0e-8f) ? (1.0f / sz) : 1.0f;
                float rx, ry, rz;
                rr_quat_rot(model_quat[0], model_quat[1], model_quat[2], model_quat[3],
                            lp[0] * sx, lp[1] * sy, lp[2] * sz, &rx, &ry, &rz);
                wp[k][0] = model_pos[0] + rx;
                wp[k][1] = model_pos[1] + ry;
                wp[k][2] = model_pos[2] + rz;
                rr_quat_rot(model_quat[0], model_quat[1], model_quat[2], model_quat[3],
                            ln[0] * isx, ln[1] * isy, ln[2] * isz,
                            &nrm[k][0], &nrm[k][1], &nrm[k][2]);
            } else {
                wp[k][0] = lp[0]; wp[k][1] = lp[1]; wp[k][2] = lp[2];
                lu0[0] = lu0[0] * mat->uv_scale[0] + mat->uv_off[0];
                lu0[1] = lu0[1] * mat->uv_scale[1] + mat->uv_off[1];
                nrm[k][0] = ln[0]; nrm[k][1] = ln[1]; nrm[k][2] = ln[2];
            }
            uv0[k][0] = lu0[0]; uv0[k][1] = lu0[1];
            uv1[k][0] = lu1[0]; uv1[k][1] = lu1[1];
            ca[k] = lca;
            col[k][0] = lcol[0]; col[k][1] = lcol[1]; col[k][2] = lcol[2];
        }
        if (bad) continue;
        (void)uv1; (void)col;
        for (int k = 0; k < 3; k++) {
            rr_transform_vertex(mvp, wp[k][0], wp[k][1], wp[k][2],
                                uv0[k][0], uv0[k][1], uv1[k][0], uv1[k][1],
                                ca[k], col[k][0], col[k][1], col[k][2],
                                nrm[k][0], nrm[k][1], nrm[k][2], &tri[k]);
            tri[k].fog = rr_vertex_fog(rr, tri[k].cw);
        }
        rr_emit_triangle(rr, out, ctx, tri, vx, vy, vw, vh);
    }
}

mt_status rr_ref_render(rr_ref* r, const rr_frame_desc* f, rr_image* out) {
    rr__clear_error();
    if (!r || !f || !out) {
        rr__set_error("rr_ref_render: NULL argument");
        return (mt_status)RR_ERR_INVALID;
    }
    if (f->struct_size != (uint32_t)sizeof(rr_frame_desc)) {
        rr__set_error("rr_ref_render: frame struct_size mismatch");
        return (mt_status)RR_ERR_INVALID;
    }
    if (out->struct_size != (uint32_t)sizeof(rr_image)) {
        rr__set_error("rr_ref_render: image struct_size mismatch");
        return (mt_status)RR_ERR_INVALID;
    }
    if (out->format > 1u) {
        rr__set_error("rr_ref_render: unsupported image format %u", (unsigned)out->format);
        return (mt_status)RR_ERR_INVALID;
    }
    if (out->width <= 0 || out->height <= 0) {
        rr__set_error("rr_ref_render: image size must be positive");
        return (mt_status)RR_ERR_INVALID;
    }
    if (!out->data) {
        rr__set_error("rr_ref_render: image data is NULL");
        return (mt_status)RR_ERR_INVALID;
    }
    uint32_t bpp = (out->format == 0u) ? 4u : 3u;
    if (out->width > RR_REF_MAX_DIM || out->height > RR_REF_MAX_DIM ||
        (uint64_t)(uint32_t)out->width * (uint64_t)(uint32_t)out->height >
            (uint64_t)r->zbuf_pixels) {
        rr__set_error("rr_ref_render: image exceeds rr_ref limits");
        return (mt_status)RR_ERR_BUDGET;
    }
    if (out->stride < (int32_t)((uint32_t)out->width * bpp)) {
        rr__set_error("rr_ref_render: stride too small for width");
        return (mt_status)RR_ERR_INVALID;
    }
    {
        uint64_t need = (uint64_t)(uint32_t)out->stride * (uint64_t)(uint32_t)(out->height - 1) +
                        (uint64_t)(uint32_t)out->width * bpp;
        if (out->capacity < need) {
            rr__set_error("rr_ref_render: image capacity %llu < required %llu",
                          (unsigned long long)out->capacity,
                          (unsigned long long)need);
            return (mt_status)RR_ERR_INVALID;
        }
    }
    if (!rr_camera_ok(f->cam.view) || !rr_camera_ok(f->cam.proj)) {
        rr__set_error("rr_ref_render: camera view/proj is zero or non-finite");
        return (mt_status)RR_ERR_INVALID;
    }
    int vx = 0, vy = 0, vw = out->width, vh = out->height;
    if (!(f->viewport[0] == 0u && f->viewport[1] == 0u &&
          f->viewport[2] == 0u && f->viewport[3] == 0u)) {
        if (f->viewport[2] == 0u || f->viewport[3] == 0u ||
            f->viewport[0] >= (uint32_t)out->width ||
            f->viewport[1] >= (uint32_t)out->height ||
            f->viewport[0] + f->viewport[2] > (uint32_t)out->width ||
            f->viewport[1] + f->viewport[3] > (uint32_t)out->height) {
            rr__set_error("rr_ref_render: viewport outside image");
            return (mt_status)RR_ERR_INVALID;
        }
        vx = (int)f->viewport[0];
        vy = (int)f->viewport[1];
        vw = (int)f->viewport[2];
        vh = (int)f->viewport[3];
    }
    int with_alpha = (out->format == 0u);
    float mvp[16];
    float inv_vp[16];
    rr_mat4_mul(f->cam.proj, f->cam.view, mvp);
    if (!rr_mat4_invert(mvp, inv_vp)) {
        memset(inv_vp, 0, sizeof(inv_vp));
        inv_vp[0] = 1.0f;
        inv_vp[5] = 1.0f;
        inv_vp[10] = 1.0f;
        inv_vp[15] = 1.0f;
    }
    rr_draw_sky(r, f, out, inv_vp, vx, vy, vw, vh, with_alpha);
    for (int i = 0; i < vw * vh; i++) r->zbuf[i] = RR_REF_DEPTH_CLEAR;

    const rr_level_gpu* lvl = r->lvl;
    const rr_sec* sec_surf = rr__find_section(lvl, "SURF");
    const rr_sec* sec_matl = rr__find_section(lvl, "MATL");
    const uint8_t* img = lvl->image;

    if (sec_surf) {
        for (uint32_t si = 0; si < sec_surf->count; si++) {
            const uint8_t* sp = img + (size_t)(sec_surf->offset + 48ull * (uint64_t)si);
            uint32_t mesh_id = rr__rd_u32(sp + 4);
            uint32_t mat_id = (uint32_t)sp[8] | ((uint32_t)sp[9] << 8);
            uint32_t lm_page = (uint32_t)sp[10] | ((uint32_t)sp[11] << 8);
            float lm_rect[4];
            lm_rect[0] = rr__rd_f32(sp + 12);
            lm_rect[1] = rr__rd_f32(sp + 16);
            lm_rect[2] = rr__rd_f32(sp + 20);
            lm_rect[3] = rr__rd_f32(sp + 24);
            uint32_t first_idx = rr__rd_u32(sp + 28);
            uint32_t idx_count = rr__rd_u32(sp + 32);
            uint32_t sflags = rr__rd_u32(sp + 36);
            rr__mesh_view mv;
            if (rr__level_mesh_get(lvl, mesh_id, &mv) != 1) continue;
            if (!mv.vertices || !mv.indices || mv.index_count == 0u) continue;
            if (idx_count == 0u) {
                first_idx = 0u;
                idx_count = mv.index_count;
            }
            if (first_idx > mv.index_count || idx_count > mv.index_count - first_idx) continue;
            rr_mat_desc mat;
            rr_prepare_material(r, sec_matl, mat_id, lm_page, lm_rect,
                                (mv.vertex_format == 0u), sflags, &mat);
            rr_draw_ctx ctx;
            ctx.rr = r;
            ctx.m = &mat;
            ctx.is_prop = 0;
            ctx.cull_back = (!mat.alpha_test);
            ctx.flip_backface = (mat.mat_class == 2u) ? 1 : 0;
            rr_draw_mesh_triangles(r, out, &ctx, &mv, first_idx, idx_count,
                                   NULL, NULL, NULL, mvp, &mat, vx, vy, vw, vh);
        }
    }

    const rr_sec* sec_prop = rr__find_section(lvl, "PROP");
    if (sec_prop) {
        for (uint32_t pi = 0; pi < sec_prop->count; pi++) {
            const uint8_t* pp = img + (size_t)(sec_prop->offset + 80ull * (uint64_t)pi);
            uint32_t mesh_id = rr__rd_u32(pp + 4);
            uint32_t mat_id = (uint32_t)pp[8] | ((uint32_t)pp[9] << 8);
            float pos[3], rot[4], scale[3];
            rr_read_vec3(pp + 12, pos);
            rot[0] = rr__rd_f32(pp + 24); rot[1] = rr__rd_f32(pp + 28);
            rot[2] = rr__rd_f32(pp + 32); rot[3] = rr__rd_f32(pp + 36);
            rr_read_vec3(pp + 40, scale);
            rr__mesh_view mv;
            if (rr__level_mesh_get(lvl, mesh_id, &mv) != 1) continue;
            if (!mv.vertices || !mv.indices || mv.index_count == 0u) continue;
            rr_mat_desc mat;
            rr_prepare_material(r, sec_matl, mat_id, 0xFFFFu, NULL, 0, 0u, &mat);
            rr_draw_ctx ctx;
            ctx.rr = r;
            ctx.m = &mat;
            ctx.is_prop = 1;
            ctx.cull_back = (!mat.alpha_test);
            ctx.flip_backface = (mat.mat_class == 2u) ? 1 : 0;
            rr_draw_mesh_triangles(r, out, &ctx, &mv, 0u, mv.index_count,
                                   rot, pos, scale, mvp, &mat, vx, vy, vw, vh);
        }
    }
    return (mt_status)RR_OK;
}

/* ------------------------------------------------------------ streaming hash */

typedef struct {
    uint64_t v1, v2, v3, v4;
    uint64_t seed;
    uint64_t total;
    uint8_t buf[32];
    uint32_t buflen;
} rr_xxh_state;

#define RR_XP1 11400714785074694791ULL
#define RR_XP2 14029467366897019727ULL
#define RR_XP3 1609587929392839161ULL
#define RR_XP4 9650029242287828579ULL
#define RR_XP5 2870177450012600261ULL

static uint64_t rr_xrotl(uint64_t x, int r) {
    return (x << r) | (x >> (64 - r));
}

static uint64_t rr_xrd64(const uint8_t* p) {
    uint64_t v = 0;
    for (int i = 0; i < 8; i++) v |= (uint64_t)p[i] << (8 * i);
    return v;
}

static uint64_t rr_xround(uint64_t acc, uint64_t input) {
    acc += input * RR_XP2;
    acc = rr_xrotl(acc, 31);
    acc *= RR_XP1;
    return acc;
}

static void rr_xh_init(rr_xxh_state* s, uint64_t seed) {
    s->seed = seed;
    s->v1 = seed + RR_XP1 + RR_XP2;
    s->v2 = seed + RR_XP2;
    s->v3 = seed;
    s->v4 = seed - RR_XP1;
    s->total = 0;
    s->buflen = 0;
}

static void rr_xh_stripe(rr_xxh_state* s, const uint8_t* p) {
    s->v1 = rr_xround(s->v1, rr_xrd64(p + 0));
    s->v2 = rr_xround(s->v2, rr_xrd64(p + 8));
    s->v3 = rr_xround(s->v3, rr_xrd64(p + 16));
    s->v4 = rr_xround(s->v4, rr_xrd64(p + 24));
}

static void rr_xh_update(rr_xxh_state* s, const uint8_t* data, size_t len) {
    s->total += (uint64_t)len;
    if (len == 0u) return;
    if (s->buflen + len < 32u) {
        memcpy(s->buf + s->buflen, data, len);
        s->buflen += (uint32_t)len;
        return;
    }
    if (s->buflen > 0u) {
        uint32_t need = 32u - s->buflen;
        memcpy(s->buf + s->buflen, data, need);
        rr_xh_stripe(s, s->buf);
        data += need;
        len -= need;
        s->buflen = 0;
    }
    while (len >= 32u) {
        rr_xh_stripe(s, data);
        data += 32;
        len -= 32u;
    }
    if (len > 0u) {
        memcpy(s->buf, data, len);
        s->buflen = (uint32_t)len;
    }
}

static uint64_t rr_xh_digest(rr_xxh_state* s) {
    uint64_t h;
    if (s->total >= 32u) {
        h = rr_xrotl(s->v1, 1) + rr_xrotl(s->v2, 7) + rr_xrotl(s->v3, 12) +
            rr_xrotl(s->v4, 18);
        const uint64_t vs[4] = { s->v1, s->v2, s->v3, s->v4 };
        for (int i = 0; i < 4; i++) {
            uint64_t k = vs[i] * RR_XP2;
            k = rr_xrotl(k, 31) * RR_XP1;
            h ^= k;
            h = h * RR_XP1 + RR_XP4;
        }
    } else {
        h = s->seed + RR_XP5;
    }
    h += s->total;
    const uint8_t* p = s->buf;
    const uint8_t* end = s->buf + s->buflen;
    while (p + 8 <= end) {
        uint64_t k = rr_xrd64(p) * RR_XP2;
        k = rr_xrotl(k, 31) * RR_XP1;
        h ^= k;
        h = rr_xrotl(h, 27) * RR_XP1 + RR_XP4;
        p += 8;
    }
    if (p + 4 <= end) {
        uint32_t v = rr_rd32le(p);
        h ^= (uint64_t)v * RR_XP1;
        h = rr_xrotl(h, 23) * RR_XP2 + RR_XP3;
        p += 4;
    }
    while (p < end) {
        h ^= (uint64_t)(*p) * RR_XP5;
        h = rr_xrotl(h, 11) * RR_XP1;
        p++;
    }
    h ^= h >> 33;
    h *= RR_XP2;
    h ^= h >> 29;
    h *= RR_XP3;
    h ^= h >> 32;
    return h;
}

uint64_t rr_ref_hash(const rr_image* img) {
    if (!img || !img->data) return 0u;
    if (img->width <= 0 || img->height <= 0) return 0u;
    if (img->format > 1u) return 0u;
    uint32_t bpp = (img->format == 0u) ? 4u : 3u;
    uint64_t row_bytes = (uint64_t)(uint32_t)img->width * bpp;
    if (img->stride < 0 || (uint64_t)(uint32_t)img->stride < row_bytes) return 0u;
    uint64_t need = (uint64_t)(uint32_t)img->stride * (uint64_t)(uint32_t)(img->height - 1) +
                    row_bytes;
    if (img->capacity < need) return 0u;
    uint8_t hdr[16];
    uint32_t vals[4] = { img->format, (uint32_t)img->width, (uint32_t)img->height,
                         (uint32_t)img->stride };
    for (int i = 0; i < 4; i++) {
        hdr[i * 4 + 0] = (uint8_t)(vals[i] & 0xFFu);
        hdr[i * 4 + 1] = (uint8_t)((vals[i] >> 8) & 0xFFu);
        hdr[i * 4 + 2] = (uint8_t)((vals[i] >> 16) & 0xFFu);
        hdr[i * 4 + 3] = (uint8_t)((vals[i] >> 24) & 0xFFu);
    }
    rr_xxh_state st;
    rr_xh_init(&st, 0u);
    rr_xh_update(&st, hdr, sizeof(hdr));
    for (int y = 0; y < img->height; y++) {
        const uint8_t* row = img->data + (size_t)y * (size_t)(uint32_t)img->stride;
        rr_xh_update(&st, row, (size_t)row_bytes);
    }
    return rr_xh_digest(&st);
}
