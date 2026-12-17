/* test_rr_ref.c — CPU reference rasteriser rr_ref unit test (T-026, no GL).
 *
 * Usage: test_rr_ref <example_level.mtlvl> <synthetic_assets.mtlvl>
 */
#include "mt_api/render_retro.h"
#include "rr_hash.h"
#include "rr_internal.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int checks = 0;
static int fails = 0;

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
    uint8_t* buf = (uint8_t*)malloc((size_t)sz + 1u);
    if (!buf) { fclose(f); return NULL; }
    size_t rd = fread(buf, 1u, (size_t)sz, f);
    fclose(f);
    if (rd != (size_t)sz) { free(buf); return NULL; }
    if (out_len) *out_len = (size_t)sz;
    return buf;
}

static float t_sqrt(float x) {
    if (!(x > 0.0f)) return 0.0f;
    float y = x > 1.0f ? x : 1.0f;
    for (int i = 0; i < 24; i++) y = 0.5f * (y + x / y);
    return y;
}

/* Build a simple axis-aligned camera: forward (fx,fy,fz) unit and
 * right = normalize(cross(forward, up)) (no libm; Newton sqrt only). */
static void build_camera(rr_camera* cam, float px, float py, float pz,
                         float fx, float fy, float fz, float fov_deg,
                         int width, int height) {
    memset(cam, 0, sizeof(*cam));
    float fl = fx * fx + fy * fy + fz * fz;
    if (fl > 1e-12f) {
        float inv = 1.0f / t_sqrt(fl);
        fx *= inv; fy *= inv; fz *= inv;
    }
    float sx = -fz, sy = 0.0f, sz = fx;
    if (sx * sx + sy * sy + sz * sz < 1e-12f) {
        sx = 1.0f; sy = 0.0f; sz = 0.0f;
    }
    float sl = sx * sx + sy * sy + sz * sz;
    if (sl > 1e-12f) {
        float inv = 1.0f / t_sqrt(sl);
        sx *= inv; sy *= inv; sz *= inv;
    }
    float ux = sy * fz - sz * fy;
    float uy = sz * fx - sx * fz;
    float uz = sx * fy - sy * fx;
    cam->view[0] = sx; cam->view[4] = sy; cam->view[8] = sz;
    cam->view[12] = -(sx * px + sy * py + sz * pz);
    cam->view[1] = ux; cam->view[5] = uy; cam->view[9] = uz;
    cam->view[13] = -(ux * px + uy * py + uz * pz);
    cam->view[2] = -fx; cam->view[6] = -fy; cam->view[10] = -fz;
    cam->view[14] = fx * px + fy * py + fz * pz;
    cam->view[15] = 1.0f;
    float aspect = (height > 0) ? (float)width / (float)height : 1.0f;
    float f = 1.0f; /* 90 deg horizontal FOV */
    float near_m = 0.05f, far_m = 400.0f;
    cam->proj[0] = f / aspect;
    cam->proj[5] = f;
    cam->proj[10] = -(far_m + near_m) / (far_m - near_m);
    cam->proj[11] = -1.0f;
    cam->proj[14] = -2.0f * far_m * near_m / (far_m - near_m);
    cam->fov_deg = fov_deg;
    cam->pos.x = px; cam->pos.y = py; cam->pos.z = pz;
    cam->forward.x = fx; cam->forward.y = fy; cam->forward.z = fz;
    cam->near_m = near_m;
    cam->far_m = far_m;
    cam->aspect = aspect;
}

static void make_frame(rr_frame_desc* f, const rr_camera* cam) {
    memset(f, 0, sizeof(*f));
    f->struct_size = (uint32_t)sizeof(*f);
    f->cam = *cam;
    f->time_of_day = 12.0f;
    f->flags = RR_FLAG_NO_POST;
}

static void make_image(rr_image* img, uint8_t* data, int w, int h, int stride,
                       uint32_t format, size_t capacity) {
    memset(img, 0, sizeof(*img));
    img->struct_size = (uint32_t)sizeof(*img);
    img->width = w;
    img->height = h;
    img->stride = stride;
    img->format = format;
    img->data = data;
    img->capacity = capacity;
}

/* Counts pixels that differ from the first pixel of their row: a cheap
 * non-empty-content smoke check (the canonical 3D sky varies inside rows). */
static int count_nonbg(const uint8_t* data, int w, int h, int stride, int bpp) {
    int n = 0;
    for (int y = 0; y < h; y++) {
        const uint8_t* row = data + (size_t)y * (size_t)stride;
        for (int x = 0; x < w; x++) {
            const uint8_t* p = row + (size_t)x * (size_t)bpp;
            if (p[0] != row[0] || p[1] != row[1] || p[2] != row[2]) n++;
        }
    }
    return n;
}

/* Pixel helper for the canonical 3D sky checks. */
static int near_u8(uint8_t v, int want, int tol) {
    int d = (int)v - want;
    if (d < 0) d = -d;
    return d <= tol;
}

static uint32_t ref_rd_u32(const uint8_t* p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

static void ref_wr_u64(uint8_t* p, uint64_t v) {
    for (int i = 0; i < 8; i++) p[i] = (uint8_t)((v >> (i * 8)) & 0xFFu);
}

static void ref_wr_u32(uint8_t* p, uint32_t v) {
    for (int i = 0; i < 4; i++) p[i] = (uint8_t)((v >> (i * 8)) & 0xFFu);
}

static int ref_find_sec(const uint8_t* b, const char* tag,
                        size_t* out_off, uint32_t* out_cnt) {
    uint32_t nsec = ref_rd_u32(b + 20);
    for (uint32_t i = 0; i < nsec; i++) {
        size_t e = 128u + 32u * (size_t)i;
        if (memcmp(b + e, tag, 4u) == 0) {
            *out_off = (size_t)((uint64_t)ref_rd_u32(b + e + 8) |
                                ((uint64_t)ref_rd_u32(b + e + 12) << 32));
            *out_cnt = ref_rd_u32(b + e + 24);
            return 1;
        }
    }
    return 0;
}

static void ref_fix_hashes(uint8_t* b, size_t size) {
    uint32_t nsec = ref_rd_u32(b + 20);
    size_t ds = (size_t)(128u + 32u * nsec);
    ds = (ds + 15u) & ~(size_t)15u;
    uint64_t content = rr__xxh64(b + ds, size - 8u - ds, 0ull);
    ref_wr_u64(b + 32, content);
    uint64_t header = rr__xxh64(b, 120u, 0ull);
    ref_wr_u64(b + 120, header);
    uint64_t file = rr__xxh64(b, size - 8u, 0ull);
    ref_wr_u64(b + size - 8u, file);
}

int main(int argc, char** argv) {
    if (argc != 3) {
        fprintf(stderr, "usage: %s <example.mtlvl> <synthetic_assets.mtlvl>\n", argv[0]);
        return 2;
    }
    size_t ex_size = 0, syn_size = 0;
    uint8_t* ex_bytes = slurp(argv[1], &ex_size);
    uint8_t* syn_bytes = slurp(argv[2], &syn_size);
    CHECK(ex_bytes != NULL && ex_size > 0, "example fixture readable");
    CHECK(syn_bytes != NULL && syn_size > 0, "synthetic fixture readable");
    if (!ex_bytes || !syn_bytes) {
        free(ex_bytes);
        free(syn_bytes);
        printf("checks=%d fails=%d\n", checks, fails);
        return 1;
    }

    /* ---- create/destroy argument validation and corrupt/empty levels -------- */
    {
        rr_ref* r = (rr_ref*)0x1;
        CHECK((rr_status)rr_ref_create(NULL, &r) == RR_ERR_INVALID, "create NULL lvl invalid");
        CHECK(r == NULL, "create NULL lvl clears out");
        rr_level_gpu* lvl = NULL;
        CHECK((rr_status)rr_ref_create(lvl, &r) == RR_ERR_INVALID, "create NULL level invalid");
        CHECK((rr_status)rr_ref_create(lvl, NULL) == RR_ERR_INVALID, "create NULL out invalid");
        rr_ref_destroy(NULL);
    }
    {
        uint8_t garbage[64];
        memset(garbage, 0x5A, sizeof(garbage));
        rr_level_gpu* bad = NULL;
        CHECK((rr_status)rr_level_load(garbage, sizeof(garbage), &bad) == RR_ERR_FORMAT,
              "corrupt level rejected by loader");
        CHECK(bad == NULL, "corrupt level yields no handle");
        rr_level_gpu* trunc = NULL;
        CHECK((rr_status)rr_level_load(ex_bytes, ex_size / 2u, &trunc) == RR_ERR_FORMAT,
              "truncated level rejected by loader");
        CHECK(trunc == NULL, "truncated level yields no handle");
    }

    rr_level_gpu* ex_lvl = NULL;
    rr_level_gpu* syn_lvl = NULL;
    CHECK((rr_status)rr_level_load(ex_bytes, ex_size, &ex_lvl) == RR_OK, "example load OK");
    CHECK((rr_status)rr_level_load(syn_bytes, syn_size, &syn_lvl) == RR_OK,
          "synthetic load OK");
    if (!ex_lvl || !syn_lvl) {
        free(ex_bytes); free(syn_bytes);
        printf("checks=%d fails=%d\n", checks, fails);
        return 1;
    }
    {
        rr_level_info info;
        memset(&info, 0, sizeof(info));
        info.struct_size = (uint32_t)sizeof(info);
        CHECK((rr_status)rr_level_info_get(syn_lvl, &info) == RR_OK, "synthetic info OK");
        CHECK(info.tri_count == 24u, "synthetic tri_count 24 (static+prop boxes)");
        CHECK(info.lightmap_pages == 1u, "synthetic lightmap_pages 1");
        CHECK(info.texture_bytes > 0u, "synthetic texture_bytes > 0");
        CHECK(info.geometry_bytes > 0u, "synthetic geometry_bytes > 0");
    }

    const int W = 160, H = 90;
    uint8_t* buf_a = (uint8_t*)malloc((size_t)W * H * 4u);
    uint8_t* buf_b = (uint8_t*)malloc((size_t)W * H * 4u);
    uint8_t* buf_rgb = (uint8_t*)malloc((size_t)W * H * 3u);
    CHECK(buf_a && buf_b && buf_rgb, "test buffers allocated");
    if (!buf_a || !buf_b || !buf_rgb) {
        free(buf_a); free(buf_b); free(buf_rgb);
        rr_level_free(ex_lvl); rr_level_free(syn_lvl);
        free(ex_bytes); free(syn_bytes);
        printf("checks=%d fails=%d\n", checks, fails);
        return 1;
    }

    rr_camera cam_front, cam_side, cam_up, cam_bad;
    build_camera(&cam_front, 0.0f, 1.5f, 8.0f, 0.0f, 0.0f, -1.0f, 90.0f, W, H);
    build_camera(&cam_side, 7.0f, 1.5f, 0.0f, -1.0f, 0.0f, 0.0f, 90.0f, W, H);
    build_camera(&cam_up, 0.0f, 1.5f, 8.0f, 0.0f, 1.0f, 0.0f, 90.0f, W, H);
    build_camera(&cam_bad, 0.0f, 1.5f, 8.0f, 0.0f, 0.0f, -1.0f, 90.0f, W, H);
    memset(cam_bad.proj, 0, sizeof(cam_bad.proj));

    /* ---- empty (no geometry) level: clear background only ------------------ */
    {
        rr_ref* ref = NULL;
        CHECK((rr_status)rr_ref_create(ex_lvl, &ref) == RR_OK, "create on empty level OK");
        CHECK(ref != NULL, "empty level ref handle");
        if (ref) {
            rr_frame_desc fd;
            make_frame(&fd, &cam_front);
            rr_image img;
            make_image(&img, buf_a, W, H, W * 4, 0u, (size_t)W * H * 4u);
            CHECK((rr_status)rr_ref_render(ref, &fd, &img) == RR_OK, "empty render OK");
            int alpha_ok = 1;
            for (int i = 0; i < W * H; i++) {
                if (buf_a[i * 4 + 3] != 255u) alpha_ok = 0;
            }
            CHECK(alpha_ok, "empty render alpha 255");
            /* sky.glsl canonical sky: top and bottom rows differ (gradient). */
            CHECK(buf_a[0] != buf_a[(size_t)(H - 1) * W * 4] ||
                      buf_a[1] != buf_a[(size_t)(H - 1) * W * 4 + 1] ||
                      buf_a[2] != buf_a[(size_t)(H - 1) * W * 4 + 2],
                  "empty render sky has a vertical gradient");
            uint64_t h1 = rr_ref_hash(&img);
            CHECK(h1 != 0u, "empty render hash nonzero");
            make_image(&img, buf_b, W, H, W * 4, 0u, (size_t)W * H * 4u);
            CHECK((rr_status)rr_ref_render(ref, &fd, &img) == RR_OK, "empty render repeat OK");
            CHECK(rr_ref_hash(&img) == h1, "empty render hash stable");
            CHECK(memcmp(buf_a, buf_b, (size_t)W * H * 4u) == 0,
                  "empty render bytes deterministic");
            /* Camera looking straight up: the centre pixel is the zenith plus
             * the analytic sun glow exactly as in shaders/src/sky.glsl
             * (example level: zenith 0.10/0.20/0.42, sun colour 1.0/0.92/0.78,
             * sun dir (-0.42,0.72,0.55), intensity 2.2).  A screen-space
             * vertical gradient (old rr_ref) would give a totally different
             * colour here.  Computed value: (33, 58, 113). */
            make_frame(&fd, &cam_up);
            make_image(&img, buf_b, W, H, W * 4, 0u, (size_t)W * H * 4u);
            CHECK((rr_status)rr_ref_render(ref, &fd, &img) == RR_OK,
                  "empty render sky-up OK");
            {
                const uint8_t* c = buf_b + ((size_t)(H / 2) * W + W / 2) * 4u;
                CHECK(near_u8(c[0], 33, 4) && near_u8(c[1], 58, 4) &&
                          near_u8(c[2], 113, 4),
                      "sky.glsl zenith + sun glow at image centre (up view)");
            }
            /* T-060: horizon comes from INFO.horizon_color (0.62/0.58/0.50),
             * not from a zenith/sun mix.  Looking straight down the centre
             * pixel is horizon * 0.55 (below-horizon darkening), sun glow is 0:
             * (87, 81, 70). */
            rr_camera cam_down;
            build_camera(&cam_down, 0.0f, 1.5f, 8.0f, 0.0f, -1.0f, 0.0f, 90.0f, W, H);
            make_frame(&fd, &cam_down);
            make_image(&img, buf_b, W, H, W * 4, 0u, (size_t)W * H * 4u);
            CHECK((rr_status)rr_ref_render(ref, &fd, &img) == RR_OK,
                  "empty render sky-down OK");
            {
                const uint8_t* c = buf_b + ((size_t)(H / 2) * W + W / 2) * 4u;
                CHECK(near_u8(c[0], 87, 2) && near_u8(c[1], 81, 2) &&
                          near_u8(c[2], 70, 2),
                      "INFO.horizon_color drives the sky horizon (down view)");
            }
            rr_ref_destroy(ref);
        }
    }

    /* ---- synthetic asset level: geometry + texture + lightmap + prop ------- */
    {
        rr_ref* ref = NULL;
        CHECK((rr_status)rr_ref_create(syn_lvl, &ref) == RR_OK, "create synthetic OK");
        CHECK(ref != NULL, "synthetic ref handle");
        if (ref) {
            rr_frame_desc fd;
            make_frame(&fd, &cam_front);
            rr_image img_a, img_b;
            make_image(&img_a, buf_a, W, H, W * 4, 0u, (size_t)W * H * 4u);
            CHECK((rr_status)rr_ref_render(ref, &fd, &img_a) == RR_OK, "synthetic render OK");
            int drawn = count_nonbg(buf_a, W, H, W * 4, 4);
            CHECK(drawn > 200, "synthetic render draws geometry (non-bg pixels)");
            int alpha_ok = 1;
            for (int i = 0; i < W * H; i++) {
                if (buf_a[i * 4 + 3] != 255u) alpha_ok = 0;
            }
            CHECK(alpha_ok, "synthetic render alpha 255");
            uint64_t hash_a = rr_ref_hash(&img_a);
            CHECK(hash_a != 0u, "synthetic hash nonzero");

            make_image(&img_b, buf_b, W, H, W * 4, 0u, (size_t)W * H * 4u);
            CHECK((rr_status)rr_ref_render(ref, &fd, &img_b) == RR_OK, "synthetic render 2 OK");
            CHECK(rr_ref_hash(&img_b) == hash_a, "synthetic hash stable across renders");
            CHECK(memcmp(buf_a, buf_b, (size_t)W * H * 4u) == 0,
                  "synthetic pixels deterministic across renders");

            /* separate instance produces the same frame */
            rr_ref* ref2 = NULL;
            CHECK((rr_status)rr_ref_create(syn_lvl, &ref2) == RR_OK, "create synthetic #2 OK");
            if (ref2) {
                make_image(&img_b, buf_b, W, H, W * 4, 0u, (size_t)W * H * 4u);
                CHECK((rr_status)rr_ref_render(ref2, &fd, &img_b) == RR_OK,
                      "synthetic render instance 2 OK");
                CHECK(rr_ref_hash(&img_b) == hash_a,
                      "synthetic hash same for second instance");
                rr_ref_destroy(ref2);
            }

            /* camera dependence */
            make_frame(&fd, &cam_side);
            make_image(&img_b, buf_b, W, H, W * 4, 0u, (size_t)W * H * 4u);
            CHECK((rr_status)rr_ref_render(ref, &fd, &img_b) == RR_OK, "side camera render OK");
            uint64_t hash_side = rr_ref_hash(&img_b);
            CHECK(hash_side != hash_a, "camera change changes hash");
            CHECK(count_nonbg(buf_b, W, H, W * 4, 4) > 100,
                  "side camera still sees geometry");

            /* scene dependence: same camera, empty level vs synthetic */
            rr_ref* ref_ex = NULL;
            if ((rr_status)rr_ref_create(ex_lvl, &ref_ex) == RR_OK && ref_ex) {
                make_frame(&fd, &cam_front);
                make_image(&img_b, buf_b, W, H, W * 4, 0u, (size_t)W * H * 4u);
                CHECK((rr_status)rr_ref_render(ref_ex, &fd, &img_b) == RR_OK,
                      "empty render for scene compare OK");
                CHECK(rr_ref_hash(&img_b) != hash_a, "scene change changes hash");
                rr_ref_destroy(ref_ex);
            }

            /* RGB8 output: same colours, different format/hash */
            make_frame(&fd, &cam_front);
            make_image(&img_b, buf_rgb, W, H, W * 3, 1u, (size_t)W * H * 3u);
            CHECK((rr_status)rr_ref_render(ref, &fd, &img_b) == RR_OK, "RGB8 render OK");
            int rgb_same = 1;
            for (int y = 0; y < H && rgb_same; y++) {
                for (int x = 0; x < W; x++) {
                    const uint8_t* pa = buf_a + ((size_t)y * W + x) * 4u;
                    const uint8_t* pb = buf_rgb + ((size_t)y * W + x) * 3u;
                    if (pa[0] != pb[0] || pa[1] != pb[1] || pa[2] != pb[2]) {
                        rgb_same = 0;
                        break;
                    }
                }
            }
            CHECK(rgb_same, "RGB8 pixels match RGBA8 colours");
            CHECK(rr_ref_hash(&img_b) != hash_a, "hash distinguishes RGBA8 vs RGB8");

            /* viewport: render into sub-rect; outside stays background */
            make_frame(&fd, &cam_front);
            fd.viewport[0] = 16u; fd.viewport[1] = 8u;
            fd.viewport[2] = 80u; fd.viewport[3] = 45u;
            memset(buf_b, 0x7F, (size_t)W * H * 4u);
            make_image(&img_b, buf_b, W, H, W * 4, 0u, (size_t)W * H * 4u);
            CHECK((rr_status)rr_ref_render(ref, &fd, &img_b) == RR_OK, "viewport render OK");
            CHECK(count_nonbg(buf_b + 8 * W * 4, 80, 45, W * 4, 4) > 0,
                  "viewport draws geometry");
            CHECK(buf_b[0] != 0x7Fu || buf_b[1] != 0x7Fu,
                  "viewport render clears outside pixels");
            /* restore full frame pixels for later checks */
            make_frame(&fd, &cam_front);
            make_image(&img_b, buf_b, W, H, W * 4, 0u, (size_t)W * H * 4u);
            CHECK((rr_status)rr_ref_render(ref, &fd, &img_b) == RR_OK,
                  "restore full render OK");

            /* near clipping + backface culling: from inside the closed box,
             * looking straight up, the top face is back-facing (GL cull BACK)
             * so the centre pixel is the canonical sky zenith + sun glow:
             * synthetic env zenith 0.20/0.35/0.60, white sun, dir (0.3,0.8,0.4)
             * intensity 1 -> (59, 97, 161).  Without culling the interior of
             * the top face would be textured/lightmapped instead. */
            rr_camera cam_inside;
            build_camera(&cam_inside, 1.5f, 1.0f, 1.5f, 0.0f, 1.0f, 0.0f, 90.0f, W, H);
            make_frame(&fd, &cam_inside);
            make_image(&img_b, buf_b, W, H, W * 4, 0u, (size_t)W * H * 4u);
            CHECK((rr_status)rr_ref_render(ref, &fd, &img_b) == RR_OK,
                  "camera inside geometry render OK");
            {
                const uint8_t* c = buf_b + ((size_t)(H / 2) * W + W / 2) * 4u;
                CHECK(near_u8(c[0], 59, 4) && near_u8(c[1], 97, 4) &&
                          near_u8(c[2], 161, 4),
                      "inside closed box sees sky (backface culling)");
            }
            make_frame(&fd, &cam_front);

            /* validation errors */
            rr_frame_desc badf;
            rr_image badimg;
            memset(&badf, 0, sizeof(badf));
            badf.struct_size = 4u;
            make_image(&badimg, buf_b, W, H, W * 4, 0u, (size_t)W * H * 4u);
            CHECK((rr_status)rr_ref_render(ref, &badf, &badimg) == RR_ERR_INVALID,
                  "bad frame struct_size invalid");
            make_frame(&badf, &cam_front);
            make_image(&badimg, buf_b, W, H, W * 4, 0u, (size_t)W * H * 4u);
            badimg.struct_size = 4u;
            CHECK((rr_status)rr_ref_render(ref, &badf, &badimg) == RR_ERR_INVALID,
                  "bad image struct_size invalid");
            make_image(&badimg, buf_b, W, H, W * 4, 0u, (size_t)W * H * 4u);
            badimg.data = NULL;
            CHECK((rr_status)rr_ref_render(ref, &badf, &badimg) == RR_ERR_INVALID,
                  "NULL image data invalid");
            make_image(&badimg, buf_b, W, H, W * 4, 0u, (size_t)W * H * 4u);
            badimg.capacity = 10u;
            CHECK((rr_status)rr_ref_render(ref, &badf, &badimg) == RR_ERR_INVALID,
                  "small capacity invalid");
            make_image(&badimg, buf_b, W, H, W * 4, 2u, (size_t)W * H * 4u);
            CHECK((rr_status)rr_ref_render(ref, &badf, &badimg) == RR_ERR_INVALID,
                  "format 2 invalid");
            make_image(&badimg, buf_b, W, H, 4, 0u, (size_t)W * H * 4u);
            CHECK((rr_status)rr_ref_render(ref, &badf, &badimg) == RR_ERR_INVALID,
                  "stride too small invalid");
            make_image(&badimg, buf_b, 0, H, W * 4, 0u, (size_t)W * H * 4u);
            CHECK((rr_status)rr_ref_render(ref, &badf, &badimg) == RR_ERR_INVALID,
                  "zero width invalid");
            make_frame(&badf, &cam_bad);
            make_image(&badimg, buf_b, W, H, W * 4, 0u, (size_t)W * H * 4u);
            CHECK((rr_status)rr_ref_render(ref, &badf, &badimg) == RR_ERR_INVALID,
                  "zero projection matrix invalid");
            make_frame(&badf, &cam_front);
            badf.viewport[0] = 100u; badf.viewport[1] = 0u;
            badf.viewport[2] = 100u; badf.viewport[3] = 10u;
            make_image(&badimg, buf_b, W, H, W * 4, 0u, (size_t)W * H * 4u);
            CHECK((rr_status)rr_ref_render(ref, &badf, &badimg) == RR_ERR_INVALID,
                  "viewport outside image invalid");
            make_frame(&badf, &cam_front);
            make_image(&badimg, buf_b, 3000, 2000, 3000 * 4, 0u, (size_t)W * H * 4u);
            CHECK((rr_status)rr_ref_render(ref, &badf, &badimg) == RR_ERR_BUDGET,
                  "oversized image returns budget error");
            CHECK((rr_status)rr_ref_render(NULL, &badf, &badimg) == RR_ERR_INVALID,
                  "render NULL ref invalid");
            CHECK((rr_status)rr_ref_render(ref, NULL, &badimg) == RR_ERR_INVALID,
                  "render NULL frame invalid");
            CHECK((rr_status)rr_ref_render(ref, &badf, NULL) == RR_ERR_INVALID,
                  "render NULL image invalid");

            /* hash: stride padding ignored, capacity/format validated */
            {
                int sw = 32, sh = 16, stride_pad = sw * 4 + 12;
                size_t cap = (size_t)stride_pad * (size_t)sh;
                uint8_t* pa = (uint8_t*)malloc(cap);
                uint8_t* pb = (uint8_t*)malloc(cap);
                CHECK(pa && pb, "hash buffers allocated");
                if (pa && pb) {
                    memset(pa, 0, cap);
                    memset(pb, 0, cap);
                    rr_image ia, ib;
                    make_image(&ia, pa, sw, sh, stride_pad, 0u, cap);
                    make_image(&ib, pb, sw, sh, stride_pad, 0u, cap);
                    rr_camera cam_small;
                    build_camera(&cam_small, 0.0f, 1.5f, 8.0f, 0.0f, 0.0f, -1.0f,
                                 90.0f, sw, sh);
                    make_frame(&badf, &cam_small);
                    CHECK((rr_status)rr_ref_render(ref, &badf, &ia) == RR_OK,
                          "padded stride render OK");
                    CHECK((rr_status)rr_ref_render(ref, &badf, &ib) == RR_OK,
                          "padded stride render 2 OK");
                    uint64_t h_pad = rr_ref_hash(&ia);
                    for (int y = 0; y < sh; y++) {
                        memset(pb + (size_t)y * (size_t)stride_pad + sw * 4, 0xAA, 12u);
                    }
                    CHECK(rr_ref_hash(&ib) == h_pad, "hash ignores stride padding bytes");
                    pb[0] ^= 0xFFu;
                    CHECK(rr_ref_hash(&ib) != h_pad, "hash changes on pixel change");
                    pb[0] ^= 0xFFu;
                    ib.format = 1u;
                    CHECK(rr_ref_hash(&ib) != h_pad, "hash includes format");
                    ib.format = 0u;
                    ib.width = sw + 8;
                    CHECK(rr_ref_hash(&ib) == 0u, "hash rejects bad stride/width");
                    CHECK(rr_ref_hash(NULL) == 0u, "hash NULL image returns 0");
                }
                free(pa);
                free(pb);
            }
            rr_ref_destroy(ref);
        }
    }

    /* ---- T-060: material detail_tex enables the detail variant ------------ */
    {
        uint8_t* patched = (uint8_t*)malloc(syn_size);
        CHECK(patched != NULL, "detail fixture copy allocated");
        if (patched) {
            memcpy(patched, syn_bytes, syn_size);
            size_t matl_off = 0;
            uint32_t matl_cnt = 0;
            CHECK(ref_find_sec(patched, "MATL", &matl_off, &matl_cnt) &&
                      matl_cnt >= 1u,
                  "detail MATL section found");
            rr_level_gpu* det_lvl = NULL;
            if (matl_cnt >= 1u) {
                ref_wr_u32(patched + matl_off + 12u, 0u); /* detail_tex = TEXI 0 */
                ref_fix_hashes(patched, syn_size);
                CHECK((rr_status)rr_level_load(patched, syn_size, &det_lvl) == RR_OK,
                      "detail patched synthetic loads");
            }
            if (det_lvl) {
                rr_ref* base_ref = NULL;
                rr_ref* det_ref = NULL;
                CHECK((rr_status)rr_ref_create(syn_lvl, &base_ref) == RR_OK,
                      "detail base ref create");
                CHECK((rr_status)rr_ref_create(det_lvl, &det_ref) == RR_OK,
                      "detail ref create");
                if (base_ref && det_ref) {
                    rr_frame_desc fd;
                    rr_image ia, ib;
                    make_frame(&fd, &cam_front);
                    make_image(&ia, buf_a, W, H, W * 4, 0u, (size_t)W * H * 4u);
                    make_image(&ib, buf_b, W, H, W * 4, 0u, (size_t)W * H * 4u);
                    CHECK((rr_status)rr_ref_render(base_ref, &fd, &ia) == RR_OK,
                          "detail base render OK");
                    CHECK((rr_status)rr_ref_render(det_ref, &fd, &ib) == RR_OK,
                          "detail render OK");
                    int diff = 0;
                    for (int i = 0; i < W * H; i++) {
                        if (buf_a[i * 4] != buf_b[i * 4] ||
                            buf_a[i * 4 + 1] != buf_b[i * 4 + 1] ||
                            buf_a[i * 4 + 2] != buf_b[i * 4 + 2]) {
                            diff++;
                        }
                    }
                    CHECK(diff > 100,
                          "detail texture changes world pixels (rr_ref detail)");
                    CHECK(rr_ref_hash(&ia) != rr_ref_hash(&ib),
                          "detail changes rr_ref_hash");
                }
                rr_ref_destroy(base_ref);
                rr_ref_destroy(det_ref);
                rr_level_free(det_lvl);
            }
            free(patched);
        }
    }

    rr_level_free(ex_lvl);
    rr_level_free(syn_lvl);
    free(ex_bytes);
    free(syn_bytes);
    free(buf_a);
    free(buf_b);
    free(buf_rgb);
    printf("checks=%d fails=%d\n", checks, fails);
    return fails == 0 ? 0 : 1;
}
