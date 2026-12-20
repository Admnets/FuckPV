/* test_rr_post_gl.c — real-GL test for render_retro T-070 post + draw-list.
 *
 * Brings up the minimal mt_platform hidden window + GL 2.1 context, loads the
 * synthetic fixture, and exercises:
 *   - NO_POST bit-exactness (analog/lens ignored; deterministic),
 *   - two post passes (lens LUT changes pixels; clean analog reproducible),
 *   - analog parameters (noise seed influence, clean == NULL),
 *   - UI draw list (QUAD/LINE/TEXT/GLYPH) after post, UI under NO_POST,
 *   - rr_capture of the presented default-framebuffer frame after post.
 *
 * Returns 77 (SKIP) when no GL 2.1 context is available. On non-Windows the
 * mt_platform EGL headless surface is a 1x1 pbuffer, so default-framebuffer
 * capture is not exercised there; only post shader compilation/render is
 * checked and the test reports SKIP-capable partial coverage.
 */
#include "mt_api/mt_platform.h"
#include "mt_api/render_retro.h"
#include "rr_core.h"
#include "rr_gl_loader.h"

#include <math.h>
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

static const int W = 320;
static const int H = 240;

static unsigned char* slurp(const char* path, size_t* out_len) {
    FILE* f = fopen(path, "rb");
    long sz;
    unsigned char* buf;
    size_t rd;
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        return NULL;
    }
    sz = ftell(f);
    if (sz < 0) {
        fclose(f);
        return NULL;
    }
    if (fseek(f, 0, SEEK_SET) != 0) {
        fclose(f);
        return NULL;
    }
    buf = (unsigned char*)malloc((size_t)sz + 1u);
    if (!buf) {
        fclose(f);
        return NULL;
    }
    rd = fread(buf, 1u, (size_t)sz, f);
    fclose(f);
    if (rd != (size_t)sz) {
        free(buf);
        return NULL;
    }
    buf[sz] = 0u;
    if (out_len) *out_len = (size_t)sz;
    return buf;
}

static void make_camera(rr_camera* cam) {
    const float px = 0.0f, py = 1.5f, pz = 7.0f;
    const float fov_deg = 120.0f;
    const float aspect = (float)W / (float)H;
    const float near_m = 0.05f;
    const float far_m = 400.0f;
    const float fovx = fov_deg * (3.14159265358979323846f / 180.0f);
    const float fy = 1.0f / tanf(fovx * 0.5f);
    memset(cam, 0, sizeof(*cam));
    cam->view[0] = 1.0f;
    cam->view[5] = 1.0f;
    cam->view[10] = 1.0f;
    cam->view[12] = -px;
    cam->view[13] = -py;
    cam->view[14] = -pz;
    cam->view[15] = 1.0f;
    cam->proj[0] = fy / aspect;
    cam->proj[5] = fy;
    cam->proj[10] = -(far_m + near_m) / (far_m - near_m);
    cam->proj[11] = -1.0f;
    cam->proj[14] = -2.0f * far_m * near_m / (far_m - near_m);
    cam->fov_deg = fov_deg;
    cam->cam_tilt_deg = 0.0f;
    cam->lens_k1 = 0.0f;
    cam->lens_k2 = 0.0f;
    cam->pos.x = px;
    cam->pos.y = py;
    cam->pos.z = pz;
    cam->forward.x = 0.0f;
    cam->forward.y = 0.0f;
    cam->forward.z = -1.0f;
    cam->near_m = near_m;
    cam->far_m = far_m;
    cam->aspect = aspect;
}

static void make_frame(rr_frame_desc* fd, const rr_camera* cam,
                       uint32_t level_id) {
    memset(fd, 0, sizeof(*fd));
    fd->struct_size = (uint32_t)sizeof(*fd);
    fd->states = NULL;
    fd->states_prev = NULL;
    fd->state_count = 0;
    fd->alpha = 0.0f;
    fd->osd = NULL;
    fd->cam = *cam;
    fd->level_id = level_id;
    fd->time_of_day = 12.0f;
    fd->time_s = 1.5f;
    fd->flags = RR_FLAG_CAPTURE;
    fd->viewport[0] = 0u;
    fd->viewport[1] = 0u;
    fd->viewport[2] = 0u;
    fd->viewport[3] = 0u;
    fd->analog = NULL;
}

static int render_capture(const rr_frame_desc* fd, unsigned char* pixels,
                          size_t cap, uint64_t* out_hash) {
    rr_image img;
    mt_status st;
    st = rr_render_frame(fd);
    if (st != MT_OK) {
        printf("rr_render_frame failed: %s (%s)\n",
               rr_status_string((rr_status)st), rr_last_error());
        return 0;
    }
    memset(&img, 0, sizeof(img));
    img.struct_size = (uint32_t)sizeof(img);
    img.width = W;
    img.height = H;
    img.stride = W * 4;
    img.format = 0u;
    img.data = pixels;
    img.capacity = cap;
    st = rr_capture(&img);
    if (st != MT_OK) {
        printf("rr_capture failed: %s (%s)\n",
               rr_status_string((rr_status)st), rr_last_error());
        return 0;
    }
    if (out_hash) *out_hash = rr_ref_hash(&img);
    return 1;
}

static void fill_analog(mt_analog_params* a) {
    memset(a, 0, sizeof(*a));
    a->noise = 0.6f;
    a->snow = 0.2f;
    a->chroma_bleed = 0.5f;
    a->ringing = 0.3f;
    a->ghost = 0.4f;
    a->ghost_offset_px = 5.0f;
    a->sync_jitter = 0.4f;
    a->tear = 0.05f;
    a->roll_lines_s = 12.0f;
    a->saturation = 0.6f;
    a->vignette = 0.4f;
    a->chroma_shift_px = 2.0f;
    a->dirt = 0.3f;
    a->agc_gain = 1.15f;
    a->interlace = 0.3f;
    a->noise_seed = 0.25f;
    a->flags = MT_POSTF_NOISE | MT_POSTF_SNOW | MT_POSTF_CHROMA |
               MT_POSTF_RINGING | MT_POSTF_GHOST | MT_POSTF_SYNC |
               MT_POSTF_VIGNETTE | MT_POSTF_CA | MT_POSTF_DIRT |
               MT_POSTF_INTERLACE | MT_POSTF_AGC;
}

static void fill_clean_analog(mt_analog_params* a) {
    memset(a, 0, sizeof(*a));
    a->saturation = 1.0f;
    a->agc_gain = 1.0f;
    a->flags = 0u;
}

static void post_osd_font_set_px(unsigned char* font, uint32_t glyph,
                                 uint32_t row, uint32_t x, uint32_t code) {
    unsigned char* g = font + (size_t)glyph * 54u + (size_t)row * 3u + x / 4u;
    uint32_t shift = 6u - 2u * (x % 4u);
    *g = (unsigned char)((*g & ~(3u << shift)) | ((code & 3u) << shift));
}

/* Synthetic font independent of the built-in fc_sitl font encoding (T-077).
 * glyph 2 and 'A' are full white blocks; glyph 3 repeats a 12-column decode
 * pattern: cols 0..2 code 1, 3..5 code 3 (both transparent), 6..8 code 0
 * (background), 9..11 code 2 (white). memset 0xFF = code 3 transparent. */
static void post_make_osd_font(unsigned char* font) {
    uint32_t r;
    uint32_t x;
    memset(font, 0xFF, (size_t)FC_OSD_FONT_BYTES);
    for (r = 0u; r < 18u; r++) {
        for (x = 0u; x < 12u; x++) {
            uint32_t code = (x < 3u) ? 1u
                                     : ((x < 6u) ? 3u
                                                 : ((x < 9u) ? 0u : 2u));
            post_osd_font_set_px(font, 2u, r, x, 2u);
            post_osd_font_set_px(font, 0x41u, r, x, 2u);
            post_osd_font_set_px(font, 3u, r, x, code);
        }
    }
}

static void post_osd_frame_init(fc_osd_frame* fr, uint32_t seq) {
    memset(fr, 0, sizeof(*fr));
    fr->mode = (uint8_t)FC_OSD_MODE_MAX7456;
    fr->cols = (uint8_t)FC_OSD_COLS;
    fr->rows = (uint8_t)FC_OSD_ROWS;
    fr->seq = seq;
    fr->blink_phase = 0u;
}

static void post_osd_put(fc_osd_frame* fr, uint32_t row, uint32_t col,
                         uint8_t glyph, uint8_t attr) {
    if (row < (uint32_t)FC_OSD_ROWS && col < (uint32_t)FC_OSD_COLS) {
        fr->ch[row][col] = glyph;
        fr->attr[row][col] = attr;
    }
}

static int post_pixel_near(const unsigned char* pix, int x, int y, int r,
                           int g, int b, int tol) {
    int i = (y * W + x) * 4;
    int dr = (int)pix[i] - r;
    int dg = (int)pix[i + 1] - g;
    int db = (int)pix[i + 2] - b;
    if (dr < 0) dr = -dr;
    if (dg < 0) dg = -dg;
    if (db < 0) db = -db;
    return dr <= tol && dg <= tol && db <= tol;
}

/* Count pixels close to the OSD foreground colour in a rectangle and return
 * their bounding box; used to compare the realistic/readable OSD layout. */
static int post_fg_bbox(const unsigned char* pix, int x0, int y0, int x1,
                        int y1, int tol, int bbox[4]) {
    int x;
    int y;
    int n = 0;
    bbox[0] = W;
    bbox[1] = H;
    bbox[2] = -1;
    bbox[3] = -1;
    for (y = y0; y < y1; y++) {
        for (x = x0; x < x1; x++) {
            if (post_pixel_near(pix, x, y, 0xF2, 0xF5, 0xFA, tol)) {
                n++;
                if (x < bbox[0]) bbox[0] = x;
                if (y < bbox[1]) bbox[1] = y;
                if (x > bbox[2]) bbox[2] = x;
                if (y > bbox[3]) bbox[3] = y;
            }
        }
    }
    return n;
}

static int post_rect_mean_abs_diff_fg(const unsigned char* pix, int x0,
                                      int y0, int x1, int y1) {
    int x;
    int y;
    long sum = 0;
    int n = 0;
    for (y = y0; y < y1; y++) {
        for (x = x0; x < x1; x++) {
            int i = (y * W + x) * 4;
            sum += (int)pix[i] - 0xF2 < 0 ? 0xF2 - (int)pix[i]
                                          : (int)pix[i] - 0xF2;
            sum += (int)pix[i + 1] - 0xF5 < 0 ? 0xF5 - (int)pix[i + 1]
                                              : (int)pix[i + 1] - 0xF5;
            sum += (int)pix[i + 2] - 0xFA < 0 ? 0xFA - (int)pix[i + 2]
                                              : (int)pix[i + 2] - 0xFA;
            n += 3;
        }
    }
    return n > 0 ? (int)(sum / n) : 0;
}

static long long post_edge_energy_x(const unsigned char* pix) {
    long long e = 0;
    int x;
    int y;
    for (y = 0; y < H; y++) {
        for (x = 0; x + 1 < W; x++) {
            int i = (y * W + x) * 4;
            int j = (y * W + x + 1) * 4;
            e += abs((int)pix[i] - (int)pix[j]) +
                 abs((int)pix[i + 1] - (int)pix[j + 1]) +
                 abs((int)pix[i + 2] - (int)pix[j + 2]);
        }
    }
    return e;
}

static long long post_edge_energy_y(const unsigned char* pix) {
    long long e = 0;
    int x;
    int y;
    for (y = 0; y + 1 < H; y++) {
        for (x = 0; x < W; x++) {
            int i = (y * W + x) * 4;
            int j = ((y + 1) * W + x) * 4;
            e += abs((int)pix[i] - (int)pix[j]) +
                 abs((int)pix[i + 1] - (int)pix[j + 1]) +
                 abs((int)pix[i + 2] - (int)pix[j + 2]);
        }
    }
    return e;
}

static void post_image_diff(const unsigned char* a, const unsigned char* b,
                            long long* out_changed, long long* out_sum) {
    long long changed = 0;
    long long sum = 0;
    int x;
    int y;
    for (y = 0; y < H; y++) {
        for (x = 0; x < W; x++) {
            int i = (y * W + x) * 4;
            if (memcmp(&a[i], &b[i], 3u) != 0) {
                changed++;
                sum += abs((int)a[i] - (int)b[i]) +
                       abs((int)a[i + 1] - (int)b[i + 1]) +
                       abs((int)a[i + 2] - (int)b[i + 2]);
            }
        }
    }
    *out_changed = changed;
    *out_sum = sum;
}

/* T-118: max absolute RGB channel difference between two frames. */
static int post_max_abs_diff(const unsigned char* a, const unsigned char* b) {
    int maxd = 0;
    int x;
    int y;
    for (y = 0; y < H; y++) {
        for (x = 0; x < W; x++) {
            int i = (y * W + x) * 4;
            int c;
            for (c = 0; c < 3; c++) {
                int d = abs((int)a[i + c] - (int)b[i + c]);
                if (d > maxd) maxd = d;
            }
        }
    }
    return maxd;
}

/* T-116 metrics: luma spread around mid-grey (contrast) and total absolute
 * edge energy (presharp). */
static long long post_luma_abs_dev(const unsigned char* pix) {
    long long s = 0;
    int x;
    int y;
    for (y = 0; y < H; y++) {
        for (x = 0; x < W; x++) {
            int i = (y * W + x) * 4;
            int luma = (77 * (int)pix[i] + 150 * (int)pix[i + 1] +
                        29 * (int)pix[i + 2]) >> 8;
            s += abs(luma - 128);
        }
    }
    return s;
}

static void post_first_diff_pixel(const unsigned char* a,
                                  const unsigned char* b, int* out_x,
                                  int* out_y) {
    int x;
    int y;
    *out_x = -1;
    *out_y = -1;
    for (y = 0; y < H && *out_x < 0; y++) {
        for (x = 0; x < W; x++) {
            int i = (y * W + x) * 4;
            if (memcmp(&a[i], &b[i], 3u) != 0) {
                *out_x = x;
                *out_y = y;
                break;
            }
        }
    }
}


static int post_pc_set(uint8_t enabled, uint32_t passes, uint32_t effects) {
    rr__post_controls c;
    memset(&c, 0, sizeof(c));
    c.struct_size = (uint32_t)sizeof(c);
    c.enabled = enabled;
    c.passes = passes;
    c.effects = effects;
    return rr__core_post_controls_set(&c) == RR_OK ? 1 : 0;
}

int main(int argc, char** argv) {
    const char* level_path;
    unsigned char* bytes = NULL;
    size_t size = 0;
    rr_level_gpu* lvl = NULL;
    mt_window* win = NULL;
    mt_gl_context* glctx = NULL;
    rr_gl_api api;
    rr_config cfg;
    rr_frame_desc fd;
    rr_camera cam;
    uint32_t id;
    unsigned char* pix_a = NULL;
    unsigned char* pix_b = NULL;
    unsigned char* pix_c = NULL;
    size_t pix_cap;
    uint64_t h0, h1, h_clean, h_clean2, h_lens, h_lens2, h_an, h_an2, h_ui;
    uint64_t h_nopost_lens, h_ui_nopost, h_ui_clean;
    mt_analog_params analog;
    rr_stats stats_clean, stats_ui;

    if (argc < 2) {
        fprintf(stderr, "usage: test_rr_post_gl <synthetic_assets.mtlvl>\n");
        return 1;
    }
    level_path = argv[1];
    bytes = slurp(level_path, &size);
    if (!bytes) {
        fprintf(stderr, "cannot read %s\n", level_path);
        return 1;
    }
    if ((rr_status)rr_level_load(bytes, size, &lvl) != RR_OK) {
        fprintf(stderr, "cannot load level: %s\n", rr_last_error());
        free(bytes);
        return 1;
    }
    free(bytes);

    if (mt_platform_init() != 0) {
        printf("SKIP: mt_platform_init failed\n");
        rr_level_free(lvl);
        return 77;
    }
    {
        mt_window_desc wd;
        memset(&wd, 0, sizeof(wd));
        wd.title = "test_rr_post_gl";
        /* Outer window size includes non-client chrome in mt_platform's Win32
         * hidden window; keep the client area >= W x H. */
        wd.width = W + 80;
        wd.height = H + 80;
        wd.flags = 0u;
        if (mt_window_create(&wd, &win) != MT_OK) {
            printf("SKIP: mt_window_create failed\n");
            mt_platform_shutdown();
            rr_level_free(lvl);
            return 77;
        }
    }
    {
        mt_gl_desc gd;
        memset(&gd, 0, sizeof(gd));
        gd.struct_size = (uint32_t)sizeof(gd);
        gd.opengl_major = 2;
        gd.opengl_minor = 1;
        gd.samples = 0;
        gd.webgl = 0u;
        if (mt_gl_create(win, &gd, &glctx) != MT_OK) {
            printf("SKIP: mt_gl_create failed\n");
            mt_window_destroy(win);
            mt_platform_shutdown();
            rr_level_free(lvl);
            return 77;
        }
    }
    if (rr_gl_api_load(&api) != RR_OK) {
        printf("SKIP: rr_gl_api_load failed: %s\n", rr_last_error());
        mt_gl_destroy(glctx);
        mt_window_destroy(win);
        mt_platform_shutdown();
        rr_level_free(lvl);
        return 77;
    }
    CHECK(rr__core_bind_gl(&api) == RR_OK, "bind GL table");
    memset(&cfg, 0, sizeof(cfg));
    cfg.struct_size = (uint32_t)sizeof(cfg);
    cfg.window = win;
    cfg.gl = glctx;
    cfg.dialect = RR_SHADER_GLSL120;
    cfg.quality = RR_QUALITY_MEDIUM;
    cfg.width = W;
    cfg.height = H;
    cfg.internal_scale_pct = 100;
    CHECK(rr_init(&cfg) == MT_OK, "rr_init");
    CHECK(rr_upload_level(lvl) == MT_OK, "rr_upload_level");
    id = rr_level_id();
    CHECK(id != 0u, "level id");

    make_camera(&cam);
    pix_cap = (size_t)W * (size_t)H * 4u;
    pix_a = (unsigned char*)malloc(pix_cap);
    pix_b = (unsigned char*)malloc(pix_cap);
    pix_c = (unsigned char*)malloc(pix_cap);
    CHECK(pix_a != NULL && pix_b != NULL && pix_c != NULL, "pixel buffers");
    if (!pix_a || !pix_b || !pix_c) goto done;

    /* 1. NO_POST: analog and lens ignored, bit-exact between runs. */
    make_frame(&fd, &cam, id);
    fd.flags = RR_FLAG_CAPTURE | RR_FLAG_NO_POST;
    fd.analog = NULL;
    CHECK(render_capture(&fd, pix_a, pix_cap, &h0), "NO_POST render 0");
    CHECK(render_capture(&fd, pix_b, pix_cap, &h1), "NO_POST render 1");
    CHECK(h0 == h1 && memcmp(pix_a, pix_b, pix_cap) == 0,
          "NO_POST deterministic bit-exact");
    fill_analog(&analog);
    fd.analog = &analog;
    fd.cam.lens_k1 = 0.3f;
    fd.cam.lens_k2 = 0.1f;
    CHECK(render_capture(&fd, pix_b, pix_cap, &h_nopost_lens),
          "NO_POST with analog/lens render");
    CHECK(h_nopost_lens == h0 && memcmp(pix_a, pix_b, pix_cap) == 0,
          "NO_POST ignores analog and lens_k1/k2 bit-exactly");
    fd.cam.lens_k1 = 0.0f;
    fd.cam.lens_k2 = 0.0f;
    fd.analog = NULL;

#if !defined(_WIN32)
    /* mt_platform's non-Windows headless context is an EGL/GLX pbuffer (1x1);
     * default-framebuffer readback at 320x240 is not meaningful there. Still
     * compile and run the post/analog/UI shaders so llvmpipe catches GLSL
     * regressions, then stop before the capture-based checks. */
    make_frame(&fd, &cam, id);
    fill_analog(&analog);
    fd.analog = &analog;
    {
        rr_draw_list* dl = rr_draw_list_begin(RR_PASS_UI);
        rr_draw_cmd ucmd;
        if (dl) {
            memset(&ucmd, 0, sizeof(ucmd));
            ucmd.struct_size = (uint32_t)sizeof(ucmd);
            ucmd.kind = (uint32_t)RR_CMD_QUAD;
            ucmd.rect[2] = 10.0f;
            ucmd.rect[3] = 10.0f;
            ucmd.color = 0xFF00FFFFu;
            (void)rr_draw_list_push(dl, &ucmd);
            rr_draw_list_end(dl);
        }
    }
    fd.flags = RR_FLAG_UI;
    CHECK(rr_render_frame(&fd) == MT_OK, "post+analog+UI shaders run headless");
    printf("INFO: non-Windows headless pbuffer: default-framebuffer capture "
           "checks skipped after post shader execution\n");
    printf("checks=%d fails=%d\n", checks, fails);
    goto done;
#endif

    /* 2. Clean post path (analog == NULL) deterministic; UI flag with no
     *    draw list is a safe no-op and does not change pixels/stats. */
    make_frame(&fd, &cam, id);
    CHECK(render_capture(&fd, pix_a, pix_cap, &h_clean), "clean post render");
    CHECK(render_capture(&fd, pix_b, pix_cap, &h_clean2), "clean post repeat");
    CHECK(h_clean == h_clean2 && memcmp(pix_a, pix_b, pix_cap) == 0,
          "clean post deterministic");
    memset(&stats_clean, 0, sizeof(stats_clean));
    stats_clean.struct_size = (uint32_t)sizeof(stats_clean);
    rr_get_stats(&stats_clean);
    fd.flags = RR_FLAG_CAPTURE | RR_FLAG_UI;
    CHECK(render_capture(&fd, pix_b, pix_cap, &h_ui_clean),
          "post + UI without list safe");
    CHECK(h_ui_clean == h_clean && memcmp(pix_a, pix_b, pix_cap) == 0,
          "UI flag without open/closed list is a no-op");

    /* 3. Lens LUT changes pixels; clean analog params match NULL case. */
    fd.flags = RR_FLAG_CAPTURE;
    fd.cam.lens_k1 = 0.25f;
    fd.cam.lens_k2 = 0.08f;
    CHECK(render_capture(&fd, pix_b, pix_cap, &h_lens), "lens post render");
    CHECK(h_lens != h_clean, "lens_k1/k2 changes post pixels");
    CHECK(render_capture(&fd, pix_b, pix_cap, &h_lens2), "lens repeat");
    CHECK(h_lens == h_lens2, "lens post deterministic");
    fd.cam.lens_k1 = 0.0f;
    fd.cam.lens_k2 = 0.0f;
    fill_clean_analog(&analog);
    fd.analog = &analog;
    CHECK(render_capture(&fd, pix_b, pix_cap, &h1), "clean analog render");
    CHECK(h1 == h_clean, "clean analog params equal analog == NULL");
    fd.analog = NULL;

    /* 4. Analog params deterministic; noise_seed changes pixels. */
    fill_analog(&analog);
    fd.analog = &analog;
    CHECK(render_capture(&fd, pix_a, pix_cap, &h_an), "analog render");
    CHECK(render_capture(&fd, pix_b, pix_cap, &h_an2), "analog repeat");
    CHECK(h_an == h_an2 && memcmp(pix_a, pix_b, pix_cap) == 0,
          "analog deterministic for same inputs");
    CHECK(h_an != h_clean, "analog changes pixels vs clean");
    analog.noise_seed = 0.75f;
    CHECK(render_capture(&fd, pix_b, pix_cap, &h1),
          "analog alternate seed render");
    CHECK(h1 != h_an, "different noise_seed changes noise pixels");
    fd.analog = NULL;

    /* 5. UI draw list after grade/OSD. */
    {
        rr_draw_list* dl;
        rr_draw_cmd cmd;
        uint32_t toff;
        dl = rr_draw_list_begin(RR_PASS_UI);
        CHECK(dl != NULL, "draw_list_begin(UI)");
        if (dl) {
            memset(&cmd, 0, sizeof(cmd));
            cmd.struct_size = (uint32_t)sizeof(cmd);
            cmd.kind = (uint32_t)RR_CMD_QUAD;
            cmd.layer = 2u;
            cmd.rect[0] = 10.0f;
            cmd.rect[1] = 10.0f;
            cmd.rect[2] = 40.0f;
            cmd.rect[3] = 20.0f;
            cmd.uv[2] = 1.0f;
            cmd.uv[3] = 1.0f;
            cmd.color = 0xFF0000FFu; /* R=255 G=0 B=0 A=255 */
            CHECK(rr_draw_list_push(dl, &cmd) == (mt_status)RR_OK,
                  "draw_list_push QUAD");
            cmd.kind = (uint32_t)RR_CMD_LINE;
            cmd.layer = 1u;
            cmd.rect[0] = 5.0f;
            cmd.rect[1] = 30.0f;
            cmd.rect[2] = 60.0f;
            cmd.rect[3] = 40.0f;
            cmd.color = 0xFF00FF00u;
            CHECK(rr_draw_list_push(dl, &cmd) == (mt_status)RR_OK,
                  "draw_list_push LINE");
            toff = rr_draw_list_text(dl, "Hi", 2u);
            memset(&cmd, 0, sizeof(cmd));
            cmd.struct_size = (uint32_t)sizeof(cmd);
            cmd.kind = (uint32_t)RR_CMD_TEXT;
            cmd.layer = 3u;
            cmd.rect[0] = 20.0f;
            cmd.rect[1] = 50.0f;
            cmd.rect[2] = 80.0f;
            cmd.rect[3] = 12.0f;
            cmd.color = 0xFFFFFFFFu;
            cmd.text_offset = toff;
            cmd.text_len = 2u;
            CHECK(rr_draw_list_push(dl, &cmd) == (mt_status)RR_OK,
                  "draw_list_push TEXT");
            cmd.kind = (uint32_t)RR_CMD_GLYPH;
            cmd.layer = 4u;
            cmd.text_offset = 0u;
            cmd.text_len = 0u;
            CHECK(rr_draw_list_push(dl, &cmd) == (mt_status)RR_OK,
                  "draw_list_push GLYPH");
            rr_draw_list_end(dl);
        }
    }
    fd.flags = RR_FLAG_CAPTURE | RR_FLAG_UI;
    CHECK(render_capture(&fd, pix_b, pix_cap, &h_ui), "post + UI render");
    CHECK(h_ui != h_clean, "UI list changes final pixels");
    CHECK(render_capture(&fd, pix_b, pix_cap, &h1), "post + UI repeat");
    CHECK(h1 == h_ui, "UI + post deterministic");
    memset(&stats_ui, 0, sizeof(stats_ui));
    stats_ui.struct_size = (uint32_t)sizeof(stats_ui);
    rr_get_stats(&stats_ui);
    /* T-119: LINE batch + one merged solid triangle batch (quad + fallback
     * text boxes) = 2 UI draw calls instead of one draw per quad. */
    CHECK(stats_ui.draw_calls == stats_clean.draw_calls + 2u,
          "UI pass batched into 2 draw calls");
    CHECK(stats_ui.triangles >= stats_clean.triangles + 6u,
          "UI quads/text counted in triangles");
    CHECK(stats_ui.state_changes >= stats_clean.state_changes,
          "UI pass state_changes tracked");

    /* 5b. T-119 UI batching on real GL: consecutive solid quads collapse
     * into one indexed draw call; painter order is preserved for overlapping
     * quads inside the batch; repeated frames are bit-exact. */
    {
        rr_draw_list* dl;
        rr_draw_cmd c;
        rr_stats st_np;
        rr_stats st_b;
        uint64_t h_np;
        uint64_t h_b;
        uint64_t h_b2;
        int qi;
        make_frame(&fd, &cam, id);
        fd.flags = RR_FLAG_CAPTURE | RR_FLAG_NO_POST;
        CHECK(render_capture(&fd, pix_a, pix_cap, &h_np), "t119 ui base nopost");
        memset(&st_np, 0, sizeof(st_np));
        st_np.struct_size = (uint32_t)sizeof(st_np);
        rr_get_stats(&st_np);
        dl = rr_draw_list_begin(RR_PASS_UI);
        CHECK(dl != NULL, "t119 ui list begin");
        if (dl) {
            for (qi = 0; qi < 64; qi++) {
                memset(&c, 0, sizeof(c));
                c.struct_size = (uint32_t)sizeof(c);
                c.kind = (uint32_t)RR_CMD_QUAD;
                c.layer = 2u;
                c.rect[0] = (float)(2 + (qi % 16) * 4);
                c.rect[1] = (float)(2 + (qi / 16) * 4);
                c.rect[2] = 2.0f;
                c.rect[3] = 2.0f;
                c.uv[2] = 1.0f;
                c.uv[3] = 1.0f;
                c.color = 0xFF0000FFu;
                CHECK(rr_draw_list_push(dl, &c) == (mt_status)RR_OK,
                      "t119 push solid quad");
            }
            memset(&c, 0, sizeof(c));
            c.struct_size = (uint32_t)sizeof(c);
            c.kind = (uint32_t)RR_CMD_QUAD;
            c.layer = 2u;
            c.rect[0] = 200.0f;
            c.rect[1] = 100.0f;
            c.rect[2] = 20.0f;
            c.rect[3] = 20.0f;
            c.uv[2] = 1.0f;
            c.uv[3] = 1.0f;
            c.color = 0xFF0000FFu;
            CHECK(rr_draw_list_push(dl, &c) == (mt_status)RR_OK,
                  "t119 push red overlap quad");
            c.color = 0xFF00FF00u;
            CHECK(rr_draw_list_push(dl, &c) == (mt_status)RR_OK,
                  "t119 push green overlap quad");
            rr_draw_list_end(dl);
        }
        fd.flags = RR_FLAG_CAPTURE | RR_FLAG_NO_POST | RR_FLAG_UI;
        CHECK(render_capture(&fd, pix_b, pix_cap, &h_b),
              "t119 batched UI render");
        memset(&st_b, 0, sizeof(st_b));
        st_b.struct_size = (uint32_t)sizeof(st_b);
        rr_get_stats(&st_b);
        CHECK(st_b.draw_calls == st_np.draw_calls + 1u,
              "t119 66 solid quads one draw call");
        CHECK(st_b.triangles == st_np.triangles + 66u * 2u,
              "t119 batched quads keep all triangles");
        CHECK(post_pixel_near(pix_b, 3, 3, 255, 0, 0, 1),
              "t119 batched solid quad pixel");
        CHECK(post_pixel_near(pix_b, 210, 110, 0, 255, 0, 1),
              "t119 painter order green over red inside batch");
        CHECK(render_capture(&fd, pix_c, pix_cap, &h_b2), "t119 repeat render");
        CHECK(h_b2 == h_b && memcmp(pix_b, pix_c, pix_cap) == 0,
              "t119 batched UI deterministic");
        CHECK(h_b != h_np, "t119 UI changes captured frame");
    }

    /* 6. UI under NO_POST renders into the scene target. */
    fd.flags = RR_FLAG_CAPTURE | RR_FLAG_UI | RR_FLAG_NO_POST;
    CHECK(render_capture(&fd, pix_b, pix_cap, &h_ui_nopost),
          "NO_POST + UI render");
    CHECK(h_ui_nopost != h0, "UI under NO_POST changes captured scene");
    /* 7. T-071 OSD composite: synthetic font (glyph 2 white, glyph 3 decode
     *    pattern), 2 modes, palette/invert/blink, NO_POST, capture and UI
     *    GLYPH/TEXT through the loaded OSD atlas. */
    {
        static unsigned char osd_font[FC_OSD_FONT_BYTES];
        static unsigned char osd_font2[FC_OSD_FONT_BYTES];
        fc_osd_frame ofr;
        fc_osd_frame bfr;
        uint64_t h_base_np, h_osd_np, h_osd_np2;
        uint64_t h_post0, h_real, h_read, h_read_an;
        uint64_t h_real2, h_osd_ui, h_ui_base;
        uint64_t oh1, oh2, oh3;
        rr_stats st_osd;
        int x;
        int y;
        float ba;

        post_make_osd_font(osd_font);
        CHECK((rr_status)rr_osd_set_font(osd_font,
                                         (size_t)FC_OSD_FONT_BYTES) == RR_OK,
              "osd real set_font");
        CHECK((rr_status)rr_osd_set_mode(RR_OSD_SD) == RR_OK,
              "osd real set_mode SD");
        rr_osd_set_enabled(1u);
        rr_osd_set_invert(0u);
        rr_osd_set_palette(0xFFFAF5F2u, 0xE6140E0Bu, 0xB3BDA79Au);
        rr_osd_set_layout(0.0f, 0.0f, 60.0f, 48.0f);

        post_osd_frame_init(&ofr, 1u);
        post_osd_put(&ofr, 2u, 3u, 3u, 0u); /* decode pattern cell */
        post_osd_put(&ofr, 4u, 5u, 2u, 0u); /* full white cell */
        CHECK(rr_osd_upload(&ofr) == 1u, "osd real upload seq 1");

        /* 7a. NO_POST: OSD in scene FBO, bit-exact, analog/lens ignored. */
        make_frame(&fd, &cam, id);
        fd.flags = RR_FLAG_CAPTURE | RR_FLAG_NO_POST;
        fd.osd = NULL;
        CHECK(render_capture(&fd, pix_a, pix_cap, &h_base_np),
              "osd np baseline");
        fd.osd = &ofr;
        fd.flags = RR_FLAG_CAPTURE | RR_FLAG_NO_POST | RR_FLAG_OSD;
        CHECK(render_capture(&fd, pix_b, pix_cap, &h_osd_np),
              "osd np OSD frame");
        CHECK(h_osd_np != h_base_np, "OSD changes NO_POST pixels");
        CHECK(render_capture(&fd, pix_c, pix_cap, &h_osd_np2),
              "osd np repeat");
        CHECK(h_osd_np2 == h_osd_np && memcmp(pix_b, pix_c, pix_cap) == 0,
              "OSD NO_POST deterministic");
        CHECK(memcmp(&pix_b[(50 * W + 85) * 4], &pix_a[(50 * W + 85) * 4],
                     4u) == 0,
              "OSD code 1 transparent keeps scene pixel");
        CHECK(memcmp(&pix_b[(50 * W + 90) * 4], &pix_a[(50 * W + 90) * 4],
                     4u) == 0,
              "OSD code 3 transparent keeps scene pixel");
        ba = (float)0xE6 * (1.0f / 255.0f);
        {
            int i = (50 * W + 96) * 4;
            int er = (int)((float)0x0B * ba +
                           (float)pix_a[i] * (1.0f - ba) + 0.5f);
            int eg = (int)((float)0x0E * ba +
                           (float)pix_a[i + 1] * (1.0f - ba) + 0.5f);
            int eb = (int)((float)0x14 * ba +
                           (float)pix_a[i + 2] * (1.0f - ba) + 0.5f);
            int dr = (int)pix_b[i] - er;
            int dg = (int)pix_b[i + 1] - eg;
            int db = (int)pix_b[i + 2] - eb;
            if (dr < 0) dr = -dr;
            if (dg < 0) dg = -dg;
            if (db < 0) db = -db;
            CHECK(dr <= 4 && dg <= 4 && db <= 4 && pix_b[i] < 90,
                  "OSD code 0 draws palette background");
        }
        CHECK(post_pixel_near(pix_b, 103, 50, 0xF2, 0xF5, 0xFA, 1),
              "OSD code 2 draws palette foreground white");
        fill_analog(&analog);
        fd.analog = &analog;
        fd.cam.lens_k1 = 0.3f;
        fd.cam.lens_k2 = 0.1f;
        CHECK(render_capture(&fd, pix_a, pix_cap, &oh1),
              "osd np analog frame");
        CHECK(oh1 == h_osd_np,
              "OSD NO_POST ignores analog/lens bit-exactly");
        fd.analog = NULL;
        fd.cam.lens_k1 = 0.0f;
        fd.cam.lens_k2 = 0.0f;

        /* 7b. Post: realistic after A (FBO post -> effects B), readable
         *     after B (default fb, clean overlay, independent of analog). */
        make_frame(&fd, &cam, id);
        fd.flags = RR_FLAG_CAPTURE;
        fd.osd = NULL;
        CHECK(render_capture(&fd, pix_a, pix_cap, &h_post0),
              "osd post baseline");
        fd.osd = &ofr;
        fd.flags = RR_FLAG_CAPTURE | RR_FLAG_OSD;
        CHECK(render_capture(&fd, pix_b, pix_cap, &h_real),
              "osd realistic post frame");
        CHECK(h_real != h_post0, "realistic OSD changes post frame");
        CHECK(memcmp(&pix_b[(50 * W + 85) * 4], &pix_a[(50 * W + 85) * 4],
                     4u) == 0,
              "realistic OSD transparent pixel equals post baseline");
        CHECK(post_pixel_near(pix_b, 146, 90, 0xF2, 0xF5, 0xFA, 3),
              "realistic OSD white cell in FBO post (post B applied)");
        fd.flags = RR_FLAG_CAPTURE | RR_FLAG_OSD | RR_FLAG_OSD_READABLE;
        CHECK(render_capture(&fd, pix_c, pix_cap, &h_read),
              "osd readable post frame");
        CHECK(h_read != h_post0 && h_read != h_real,
              "readable frame differs from baseline and realistic");
        CHECK(post_pixel_near(pix_c, 146, 90, 0xF2, 0xF5, 0xFA, 1),
              "readable OSD white cell exact foreground");
        {
            int diff = 0;
            for (y = 81; y < 99; y++) {
                for (x = 134; x < 160; x++) {
                    if (memcmp(&pix_b[(y * W + x) * 4],
                               &pix_c[(y * W + x) * 4], 3u) != 0) {
                        diff++;
                    }
                }
            }
            CHECK(diff > 0,
                  "realistic vs readable OSD pixels differ under post");
        }
        fd.flags = RR_FLAG_CAPTURE | RR_FLAG_OSD;
        CHECK(render_capture(&fd, pix_a, pix_cap, &h_real2),
              "osd realistic repeat");
        CHECK(h_real2 == h_real, "realistic OSD deterministic");

        fill_analog(&analog);
        fd.analog = &analog;
        fd.flags = RR_FLAG_CAPTURE | RR_FLAG_OSD | RR_FLAG_OSD_READABLE;
        CHECK(render_capture(&fd, pix_a, pix_cap, &h_read_an),
              "osd readable analog frame");
        CHECK(h_read_an != h_read, "readable scene changes with analog");
        {
            int same = 1;
            for (y = 82; y < 98; y++) {
                if (memcmp(&pix_a[(y * W + 136) * 4],
                           &pix_c[(y * W + 136) * 4],
                           (size_t)(152 - 136) * 4u) != 0) {
                    same = 0;
                }
            }
            CHECK(same, "readable OSD opaque region independent of analog");
        }
        CHECK(post_pixel_near(pix_a, 146, 90, 0xF2, 0xF5, 0xFA, 1),
              "readable OSD stays clean under analog noise");
        fd.analog = NULL;

        /* 7b-bis. T-081 / ADR-035: three fullscreen passes (optics -> OSD ->
         *        VTX -> grade); optics does not distort the realistic OSD,
         *        VTX noise/snow covers the realistic OSD but not readable. */
        {
            rr_stats st_post;
            uint64_t th_real, th_lens;
            uint64_t th_snow_real, th_snow_read;
            int bbox_real[4];
            int bbox_read[4];
            int n_real;
            int n_read;
            make_frame(&fd, &cam, id);
            fd.osd = NULL;
            fd.flags = RR_FLAG_CAPTURE;
            CHECK(render_capture(&fd, pix_a, pix_cap, &h_post0),
                  "t081 post baseline");
            memset(&st_post, 0, sizeof(st_post));
            st_post.struct_size = (uint32_t)sizeof(st_post);
            rr_get_stats(&st_post);
            CHECK(st_post.draw_calls == 5u && st_post.triangles == 30u &&
                      st_post.batches == 5u,
                  "T-118 fused clean final counted (3 scene + optics + final)");

            fd.osd = &ofr;
            fd.flags = RR_FLAG_CAPTURE | RR_FLAG_OSD;
            CHECK(render_capture(&fd, pix_a, pix_cap, &th_real),
                  "t081 realistic clean");
            CHECK(h_real == th_real,
                  "realistic clean frame unchanged by three-pass split");
            fd.flags = RR_FLAG_CAPTURE | RR_FLAG_OSD | RR_FLAG_OSD_READABLE;
            CHECK(render_capture(&fd, pix_b, pix_cap, &h_read),
                  "t081 readable clean");

            /* Lens optics before OSD: the white glyph block keeps the exact
             * same screen position/coverage under strong distortion. */
            fd.cam.lens_k1 = 0.35f;
            fd.cam.lens_k2 = 0.12f;
            fd.flags = RR_FLAG_CAPTURE | RR_FLAG_OSD;
            CHECK(render_capture(&fd, pix_c, pix_cap, &th_lens),
                  "t081 realistic lens frame");
            CHECK(th_lens != th_real, "lens changes scene behind OSD");
            n_real = post_fg_bbox(pix_c, 130, 78, 166, 104, 8, bbox_real);
            n_read = post_fg_bbox(pix_b, 130, 78, 166, 104, 8, bbox_read);
            CHECK(n_real > 100 && n_real == n_read,
                  "lens optics does not warp/shift realistic OSD coverage");
            CHECK(bbox_real[0] == bbox_read[0] &&
                      bbox_real[1] == bbox_read[1] &&
                      bbox_real[2] == bbox_read[2] &&
                      bbox_real[3] == bbox_read[3],
                  "realistic OSD bbox equals clean readable OSD bbox");
            fd.cam.lens_k1 = 0.0f;
            fd.cam.lens_k2 = 0.0f;

            /* Heavy VTX noise/snow (low SNR): realistic OSD is covered by
             * the VTX pass, readable stays a clean overlay. */
            fill_clean_analog(&analog);
            analog.noise = 1.0f;
            analog.snow = 1.0f;
            analog.noise_seed = 0.25f;
            analog.flags = MT_POSTF_NOISE | MT_POSTF_SNOW;
            fd.analog = &analog;
            fd.flags = RR_FLAG_CAPTURE | RR_FLAG_OSD;
            CHECK(render_capture(&fd, pix_a, pix_cap, &th_snow_real),
                  "t081 realistic snow frame");
            CHECK(th_snow_real != th_real,
                  "VTX snow/noise changes realistic OSD frame");
            fd.flags = RR_FLAG_CAPTURE | RR_FLAG_OSD | RR_FLAG_OSD_READABLE;
            CHECK(render_capture(&fd, pix_b, pix_cap, &th_snow_read),
                  "t081 readable snow frame");
            CHECK(th_snow_read != th_snow_real,
                  "readable differs from realistic under snow");
            n_real = post_fg_bbox(pix_a, 143, 87, 149, 93, 12, bbox_real);
            n_read = post_fg_bbox(pix_b, 143, 87, 149, 93, 1, bbox_read);
            CHECK(n_read == 36, "readable OSD white cell stays clean under snow");
            CHECK(n_real < 10,
                  "realistic OSD white cell is covered by VTX snow/noise");
            CHECK(post_rect_mean_abs_diff_fg(pix_a, 143, 87, 149, 93) > 20,
                  "realistic OSD region differs strongly from foreground (VTX)");
            CHECK(post_rect_mean_abs_diff_fg(pix_b, 143, 87, 149, 93) <= 1,
                  "readable OSD region stays exact foreground (clean overlay)");
            fd.analog = NULL;
            fd.osd = &ofr;
            fd.flags = RR_FLAG_CAPTURE | RR_FLAG_OSD;
        }

        /* 7c. RR_FLAG_OSD_READABLE without RR_FLAG_OSD is a no-op. */
        make_frame(&fd, &cam, id);
        fd.osd = &ofr;
        fd.flags = RR_FLAG_CAPTURE;
        CHECK(render_capture(&fd, pix_a, pix_cap, &oh1), "readable base");
        fd.flags = RR_FLAG_CAPTURE | RR_FLAG_OSD_READABLE;
        CHECK(render_capture(&fd, pix_b, pix_cap, &oh2),
              "readable no-flag post");
        CHECK(oh2 == oh1 && memcmp(pix_a, pix_b, pix_cap) == 0,
              "RR_FLAG_OSD_READABLE without OSD flag no-op (post)");
        fd.flags = RR_FLAG_CAPTURE | RR_FLAG_NO_POST;
        CHECK(render_capture(&fd, pix_a, pix_cap, &oh1), "readable np base");
        fd.flags = RR_FLAG_CAPTURE | RR_FLAG_OSD_READABLE | RR_FLAG_NO_POST;
        CHECK(render_capture(&fd, pix_b, pix_cap, &oh2),
              "readable no-flag np");
        CHECK(oh2 == oh1 && memcmp(pix_a, pix_b, pix_cap) == 0,
              "RR_FLAG_OSD_READABLE without OSD flag no-op (NO_POST)");

        /* 7d. Palette / invert / frame invert / blink. */
        fd.osd = &ofr;
        fd.flags = RR_FLAG_CAPTURE | RR_FLAG_OSD | RR_FLAG_OSD_READABLE;
        rr_osd_set_palette(0xFF0000FFu, 0xFF00FF00u, 0xFF0000FFu);
        CHECK(render_capture(&fd, pix_a, pix_cap, &oh1),
              "osd palette red frame");
        CHECK(post_pixel_near(pix_a, 146, 90, 255, 0, 0, 2),
              "palette foreground red applied");
        rr_osd_set_invert(1u);
        CHECK(render_capture(&fd, pix_b, pix_cap, &oh2),
              "osd inverted palette frame");
        CHECK(oh2 != oh1 && post_pixel_near(pix_b, 146, 90, 0, 255, 0, 2),
              "invert swaps fg/bg palette (green)");
        rr_osd_set_invert(0u);
        rr_osd_set_palette(0xFFFAF5F2u, 0xE6140E0Bu, 0xB3BDA79Au);
        ofr.flags = (uint8_t)FC_OSD_FLAG_INVERT;
        ofr.seq = 2u;
        CHECK(rr_osd_upload(&ofr) == 2u, "osd frame invert upload");
        CHECK(render_capture(&fd, pix_a, pix_cap, &oh3),
              "osd FC_OSD_FLAG_INVERT frame");
        {
            int i = (90 * W + 146) * 4;
            CHECK(pix_a[i] < 90 && pix_a[i + 1] < 90 && pix_a[i + 2] < 90,
                  "FC_OSD_FLAG_INVERT renders dark background in white cell");
        }
        ofr.flags = 0u;
        ofr.seq = 3u;
        CHECK(rr_osd_upload(&ofr) == 3u, "osd frame clear invert upload");

        /* 7c-bis. T-078: смена шрифта при том же seq кадра: атлас обновляется,
         * пиксели кадра меняются (глиф 3 становится белым вместо прозрачного). */
        {
            uint64_t h_font_a, h_font_b, h_font_c;
            const uint32_t saved_flags = fd.flags;
            fd.osd = &ofr;
            fd.flags = RR_FLAG_CAPTURE | RR_FLAG_NO_POST | RR_FLAG_OSD;
            CHECK(render_capture(&fd, pix_a, pix_cap, &h_font_a),
                  "font swap base frame");
            memcpy(osd_font2, osd_font, (size_t)FC_OSD_FONT_BYTES);
            for (x = 0; x < 18; x++) {
                for (y = 0; y < 12; y++) {
                    post_osd_font_set_px(osd_font2, 3u, (uint32_t)x,
                                         (uint32_t)y, 2u);
                }
            }
            CHECK((rr_status)rr_osd_set_font(osd_font2,
                                             (size_t)FC_OSD_FONT_BYTES) == RR_OK,
                  "font swap set_font OK");
            CHECK(rr_osd_upload(&ofr) == 3u,
                  "font swap same seq upload returns 3");
            CHECK(render_capture(&fd, pix_b, pix_cap, &h_font_b),
                  "font swap same seq render");
            CHECK(h_font_b != h_font_a,
                  "font swap same seq changes OSD pixels");
            CHECK(post_pixel_near(pix_b, 85, 50, 0xF2, 0xF5, 0xFA, 1),
                  "font swap renders updated white glyph");
            CHECK(render_capture(&fd, pix_c, pix_cap, &h_font_c),
                  "font swap repeat render");
            CHECK(h_font_c == h_font_b &&
                      memcmp(pix_b, pix_c, pix_cap) == 0,
                  "font swap deterministic");
            CHECK((rr_status)rr_osd_set_font(osd_font,
                                             (size_t)FC_OSD_FONT_BYTES) == RR_OK,
                  "font swap restore font");
            CHECK(rr_osd_upload(&ofr) == 3u,
                  "font swap restore same seq upload");
            fd.flags = saved_flags;
        }

        post_osd_frame_init(&bfr, 10u);
        post_osd_put(&bfr, 4u, 5u, 2u, (uint8_t)FC_OSD_ATTR_BLINK);
        bfr.blink_phase = 0u;
        CHECK(rr_osd_upload(&bfr) == 10u, "osd blink on upload");
        fd.osd = &bfr;
        CHECK(render_capture(&fd, pix_a, pix_cap, &oh1),
              "osd blink phase 0 frame");
        CHECK(post_pixel_near(pix_a, 146, 90, 0xF2, 0xF5, 0xFA, 1),
              "blink phase 0 visible");
        bfr.blink_phase = 1u;
        bfr.seq = 11u;
        CHECK(rr_osd_upload(&bfr) == 11u, "osd blink off upload");
        CHECK(render_capture(&fd, pix_b, pix_cap, &oh2),
              "osd blink phase 1 frame");
        CHECK(oh2 == h_post0, "blink phase 1 equals no-OSD post frame");

        /* 7e. Draw-list GLYPH/TEXT via the OSD atlas (real GL). */
        {
            rr_draw_list* dl = rr_draw_list_begin(RR_PASS_UI);
            rr_draw_cmd c;
            uint32_t toff;
            CHECK(dl != NULL, "osd ui begin");
            if (dl) {
                memset(&c, 0, sizeof(c));
                c.struct_size = (uint32_t)sizeof(c);
                c.kind = (uint32_t)RR_CMD_GLYPH;
                c.layer = 1u;
                c.rect[0] = 20.0f;
                c.rect[1] = 20.0f;
                c.rect[2] = 30.0f;
                c.rect[3] = 45.0f;
                c.color = (uint32_t)2u << 8;
                CHECK(rr_draw_list_push(dl, &c) == (mt_status)RR_OK,
                      "osd ui glyph push");
                toff = rr_draw_list_text(dl, "A", 1u);
                memset(&c, 0, sizeof(c));
                c.struct_size = (uint32_t)sizeof(c);
                c.kind = (uint32_t)RR_CMD_TEXT;
                c.layer = 2u;
                c.rect[0] = 80.0f;
                c.rect[1] = 20.0f;
                c.rect[2] = 200.0f;
                c.rect[3] = 30.0f;
                c.color = 0xFFFFFFFFu;
                c.text_offset = toff;
                c.text_len = 1u;
                CHECK(rr_draw_list_push(dl, &c) == (mt_status)RR_OK,
                      "osd ui text push");
                rr_draw_list_end(dl);
            }
        }
        make_frame(&fd, &cam, id);
        fd.osd = NULL;
        fd.flags = RR_FLAG_CAPTURE | RR_FLAG_NO_POST;
        CHECK(render_capture(&fd, pix_a, pix_cap, &h_ui_base),
              "osd ui base");
        fd.flags = RR_FLAG_CAPTURE | RR_FLAG_NO_POST | RR_FLAG_UI;
        CHECK(render_capture(&fd, pix_b, pix_cap, &h_osd_ui),
              "osd ui glyph/text frame");
        CHECK(h_osd_ui != h_ui_base, "UI GLYPH/TEXT changes frame");
        CHECK(post_pixel_near(pix_b, 35, 42, 0xF2, 0xF5, 0xFA, 1),
              "UI GLYPH draws atlas glyph in rect");
        CHECK(post_pixel_near(pix_b, 90, 35, 0xF2, 0xF5, 0xFA, 1),
              "UI TEXT draws atlas glyph in cell");
        CHECK(render_capture(&fd, pix_c, pix_cap, &oh1), "osd ui repeat");
        CHECK(oh1 == h_osd_ui && memcmp(pix_b, pix_c, pix_cap) == 0,
              "UI GLYPH/TEXT deterministic");

        /* 7f. Stats/budget and capture include OSD. */
        ofr.seq = 12u;
        CHECK(rr_osd_upload(&ofr) == 12u, "osd restore frame upload");
        make_frame(&fd, &cam, id);
        fd.osd = &ofr;
        fd.flags = RR_FLAG_CAPTURE | RR_FLAG_NO_POST | RR_FLAG_OSD;
        CHECK(render_capture(&fd, pix_a, pix_cap, &oh1), "osd stats frame");
        memset(&st_osd, 0, sizeof(st_osd));
        st_osd.struct_size = (uint32_t)sizeof(st_osd);
        rr_get_stats(&st_osd);
        CHECK(st_osd.draw_calls <= 250u && st_osd.draw_calls >= 4u,
              "OSD frame within 250 draw-call budget");
        CHECK(st_osd.batches >= 4u && st_osd.triangles >= 30u,
              "OSD batch/triangle stats counted");
        CHECK(st_osd.gpu_ms_osd == 0.0f && st_osd.cpu_ms_osd == 0.0f,
              "deterministic OSD timing fields are zero");

        /* 7g. T-095 / HR-002-2a: the full 30x16 OSD canvas is rendered (the
         * old 80% safe-area crop dropped edge cells).  Default SD layout
         * 24x36 in the 720x576 raster; corner cells (0,0) and (15,29). */
        {
            fc_osd_frame cfr;
            uint64_t hc_base, hc_osd;
            int bb[4];
            rr_osd_set_layout(0.0f, 0.0f, 24.0f, 36.0f);
            post_osd_frame_init(&cfr, 13u);
            post_osd_put(&cfr, 0u, 0u, 2u, 0u);
            post_osd_put(&cfr, 15u, 29u, 2u, 0u);
            CHECK(rr_osd_upload(&cfr) == 13u, "osd full-canvas upload");
            make_frame(&fd, &cam, id);
            fd.osd = NULL;
            fd.analog = NULL;
            fd.flags = RR_FLAG_CAPTURE | RR_FLAG_NO_POST;
            CHECK(render_capture(&fd, pix_a, pix_cap, &hc_base),
                  "osd full-canvas baseline");
            fd.osd = &cfr;
            fd.flags = RR_FLAG_CAPTURE | RR_FLAG_NO_POST | RR_FLAG_OSD;
            CHECK(render_capture(&fd, pix_b, pix_cap, &hc_osd),
                  "osd full-canvas frame");
            CHECK(hc_osd != hc_base, "full-canvas OSD changes frame");
            CHECK(post_fg_bbox(pix_b, 0, 0, 14, 20, 2, bb) > 20,
                  "OSD cell (row 0,col 0) drawn in top-left corner");
            CHECK(post_fg_bbox(pix_b, 305, 220, 320, 240, 2, bb) > 20,
                  "OSD cell (row 15,col 29) drawn in bottom-right corner");
            CHECK(post_fg_bbox(pix_a, 0, 0, 14, 20, 2, bb) == 0,
                  "baseline top-left corner has no OSD foreground");
            rr_osd_set_layout(0.0f, 0.0f, 60.0f, 48.0f);
            ofr.seq = 12u;
            CHECK(rr_osd_upload(&ofr) == 12u, "osd restore layout/frame");
        }

        /* 8. T-083 / ADR-036: motion blur and rolling shutter. */
        {
            uint64_t th_base, th_zero, th_x, th_y, th_rep, th_flag0, th_null;
            uint64_t th_np_base, th_np_fx, th_roll_s, th_roll_y, th_roll0;
            uint64_t th_roll_rep, th_osd_ref, th_osd_fx, th_osd_roll;
            long long ex_base, ey_base, ex_x, ey_x, ex_y, ey_y;
            long long changed, sum;
            int bbox_real[4];
            int bbox_read[4];
            int n_real;
            int n_read;

            make_frame(&fd, &cam, id);
            fd.osd = NULL;
            fd.flags = RR_FLAG_CAPTURE;
            fd.analog = NULL;
            CHECK(render_capture(&fd, pix_a, pix_cap, &th_base),
                  "t083 motion base render");
            ex_base = post_edge_energy_x(pix_a);
            ey_base = post_edge_energy_y(pix_a);

            /* Clean analog, flag + zero vector: identical to base. */
            fill_clean_analog(&analog);
            analog.flags = MT_POSTF_MOTION_BLUR | MT_POSTF_ROLLING_SHUT;
            fd.analog = &analog;
            fd.motion_x = 0.0f;
            fd.motion_y = 0.0f;
            fd.roll_shear = 0.0f;
            fd.roll_shift_y = 0.0f;
            CHECK(render_capture(&fd, pix_b, pix_cap, &th_zero),
                  "t083 zero vector render");
            CHECK(th_zero == th_base && memcmp(pix_a, pix_b, pix_cap) == 0,
                  "flags with zero motion/roll are bit-exact base");

            /* Flag with zero vector and analog NULL ignore vector. */
            fd.motion_x = 0.2f;
            fd.roll_shear = 0.2f;
            analog.flags = 0u;
            CHECK(render_capture(&fd, pix_b, pix_cap, &th_flag0),
                  "t083 flag0 nonzero render");
            CHECK(th_flag0 == th_base && memcmp(pix_a, pix_b, pix_cap) == 0,
                  "flag 0 ignores nonzero motion/roll vector");
            fd.analog = NULL;
            CHECK(render_capture(&fd, pix_b, pix_cap, &th_null),
                  "t083 analog NULL nonzero render");
            CHECK(th_null == th_base && memcmp(pix_a, pix_b, pix_cap) == 0,
                  "analog NULL ignores nonzero motion/roll vector");

            /* Motion blur along X and Y. */
            fill_clean_analog(&analog);
            analog.flags = MT_POSTF_MOTION_BLUR;
            fd.analog = &analog;
            fd.motion_x = 0.2f;
            fd.motion_y = 0.0f;
            fd.roll_shear = 0.0f;
            fd.roll_shift_y = 0.0f;
            CHECK(render_capture(&fd, pix_b, pix_cap, &th_x),
                  "t083 motion x render");
            CHECK(th_x != th_base, "motion blur changes pixels");
            ex_x = post_edge_energy_x(pix_b);
            ey_x = post_edge_energy_y(pix_b);
            {
                long long ch, sm;
                post_image_diff(pix_a, pix_b, &ch, &sm);
                changed = ch;
                sum = sm;
            }
            CHECK(changed > 100 && sum > changed * 3,
                  "motion blur x changes a meaningful pixel area");
            CHECK(ex_x < ex_base && ey_x > (ey_base / 4),
                  "motion x blurs horizontally (edges along x reduced)");
            CHECK((ex_base - ex_x) * ey_base >
                      (ey_base - ey_x) * ex_base,
                  "motion x reduces horizontal edges more than vertical");
            CHECK(render_capture(&fd, pix_c, pix_cap, &th_rep),
                  "t083 motion x repeat");
            CHECK(th_rep == th_x && memcmp(pix_b, pix_c, pix_cap) == 0,
                  "motion blur deterministic");

            fd.motion_x = 0.0f;
            fd.motion_y = 0.2f;
            CHECK(render_capture(&fd, pix_b, pix_cap, &th_y),
                  "t083 motion y render");
            CHECK(th_y != th_base && th_y != th_x,
                  "motion y differs from base and motion x");
            ex_y = post_edge_energy_x(pix_b);
            ey_y = post_edge_energy_y(pix_b);
            CHECK(ey_y < ey_base && ex_y > (ex_base / 4),
                  "motion y blurs vertically (edges along y reduced)");
            CHECK((ey_base - ey_y) * ex_base >
                      (ex_base - ex_y) * ey_base,
                  "motion y reduces vertical edges more than horizontal");

            /* NO_POST ignores motion/roll effects bit-exactly. */
            make_frame(&fd, &cam, id);
            fd.osd = NULL;
            fd.flags = RR_FLAG_CAPTURE | RR_FLAG_NO_POST;
            fd.analog = NULL;
            CHECK(render_capture(&fd, pix_a, pix_cap, &th_np_base),
                  "t083 NO_POST base");
            fill_clean_analog(&analog);
            analog.flags = MT_POSTF_MOTION_BLUR | MT_POSTF_ROLLING_SHUT;
            fd.analog = &analog;
            fd.motion_x = 0.2f;
            fd.motion_y = 0.1f;
            fd.roll_shear = 0.2f;
            fd.roll_shift_y = 0.1f;
            CHECK(render_capture(&fd, pix_b, pix_cap, &th_np_fx),
                  "t083 NO_POST effects");
            CHECK(th_np_fx == th_np_base && memcmp(pix_a, pix_b, pix_cap) == 0,
                  "NO_POST ignores motion/roll bit-exactly");

            /* Rolling shutter: shear/shift changes geometry. */
            make_frame(&fd, &cam, id);
            fd.osd = NULL;
            fd.flags = RR_FLAG_CAPTURE;
            CHECK(render_capture(&fd, pix_a, pix_cap, &th_base),
                  "t083 roll base");
            fill_clean_analog(&analog);
            analog.flags = MT_POSTF_ROLLING_SHUT;
            fd.analog = &analog;
            CHECK(render_capture(&fd, pix_b, pix_cap, &th_roll0),
                  "t083 roll zero render");
            CHECK(th_roll0 == th_base && memcmp(pix_a, pix_b, pix_cap) == 0,
                  "rolling shutter zero coefficients bit-exact base");
            fd.roll_shear = 0.25f;
            fd.roll_shift_y = 0.0f;
            CHECK(render_capture(&fd, pix_b, pix_cap, &th_roll_s),
                  "t083 roll shear render");
            CHECK(th_roll_s != th_base, "rolling shear changes geometry");
            post_image_diff(pix_a, pix_b, &changed, &sum);
            CHECK(changed > 1000 && sum > changed * 2,
                  "rolling shear shifts a meaningful pixel area");
            CHECK(render_capture(&fd, pix_c, pix_cap, &th_roll_rep),
                  "t083 roll shear repeat");
            CHECK(th_roll_rep == th_roll_s && memcmp(pix_b, pix_c, pix_cap) == 0,
                  "rolling shutter deterministic");
            fd.roll_shear = 0.0f;
            fd.roll_shift_y = 0.2f;
            CHECK(render_capture(&fd, pix_b, pix_cap, &th_roll_y),
                  "t083 roll shift render");
            CHECK(th_roll_y != th_base && th_roll_y != th_roll_s,
                  "rolling vertical shift changes geometry differently");

            /* OSD stays sharp and unshifted under motion blur + roll. */
            make_frame(&fd, &cam, id);
            fd.osd = NULL;
            fd.flags = RR_FLAG_CAPTURE;
            CHECK(render_capture(&fd, pix_a, pix_cap, &th_osd_ref),
                  "t083 osd ref base");
            make_frame(&fd, &cam, id);
            fd.osd = &ofr;
            fd.flags = RR_FLAG_CAPTURE | RR_FLAG_OSD | RR_FLAG_OSD_READABLE;
            fill_clean_analog(&analog);
            analog.flags = 0u;
            fd.analog = &analog;
            CHECK(render_capture(&fd, pix_b, pix_cap, &th_osd_fx),
                  "t083 osd readable ref");
            n_read = post_fg_bbox(pix_b, 130, 78, 166, 104, 8, bbox_read);
            CHECK(n_read > 100, "t083 readable OSD white cell visible");

            make_frame(&fd, &cam, id);
            fd.osd = &ofr;
            fd.flags = RR_FLAG_CAPTURE | RR_FLAG_OSD;
            fill_clean_analog(&analog);
            analog.flags = MT_POSTF_MOTION_BLUR | MT_POSTF_ROLLING_SHUT;
            fd.analog = &analog;
            fd.motion_x = 0.2f;
            fd.motion_y = 0.0f;
            fd.roll_shear = 0.25f;
            fd.roll_shift_y = 0.1f;
            CHECK(render_capture(&fd, pix_c, pix_cap, &th_osd_roll),
                  "t083 osd realistic with motion+roll");
            CHECK(th_osd_roll != th_osd_ref,
                  "motion+roll changes scene behind OSD");
            n_real = post_fg_bbox(pix_c, 130, 78, 166, 104, 8, bbox_real);
            CHECK(n_real > 100 && n_real == n_read,
                  "OSD coverage unchanged by motion blur/rolling shutter");
            CHECK(bbox_real[0] == bbox_read[0] &&
                      bbox_real[1] == bbox_read[1] &&
                      bbox_real[2] == bbox_read[2] &&
                      bbox_real[3] == bbox_read[3],
                  "OSD bbox unshifted and unblurred under motion+roll");
            CHECK(post_pixel_near(pix_c, 146, 90, 0xF2, 0xF5, 0xFA, 3),
                  "OSD white cell stays sharp under motion+roll");
            CHECK(post_rect_mean_abs_diff_fg(pix_c, 143, 87, 149, 93) <= 3,
                  "OSD cell region stays foreground under motion+roll");

            /* Don't leave stale state for any later checks. */
            fd.analog = NULL;
            fd.osd = NULL;
            fd.flags = RR_FLAG_CAPTURE;
            fd.motion_x = 0.0f;
            fd.motion_y = 0.0f;
            fd.roll_shear = 0.0f;
            fd.roll_shift_y = 0.0f;
            (void)th_rep;
            (void)th_roll_rep;
        }
    }

    /* 9. T-115: post controls + compile-time post specializations on real GL.
     *    - master off / empty pass mask are the NO_POST fast path bit-exactly;
     *    - partial pass chains reconnect without changing clean pixels;
     *    - dither/AGC/vignette toggles change pixels deterministically;
     *    - OSD burn-in survives partial chains (no grade pass);
     *    - all new specialized variants compile on the real GLSL driver. */
    {
        uint64_t th_all, th_np, th_off, th_novtx, th_optvtx, th_optics;
        uint64_t th_nd, th_nd2, th_aoff, th_aoff2, th_osd_all, th_osd_part;
        uint64_t th_med, th_med_novig;
        static unsigned char t115_font[FC_OSD_FONT_BYTES];
        fc_osd_frame tfr;
        mt_analog_params med;

        CHECK(post_pc_set(1u, (uint32_t)RR__POST_PASS_ALL,
                          (uint32_t)RR__POST_FX_ALL),
              "t115 set default controls");
        make_frame(&fd, &cam, id);
        fd.osd = NULL;
        fd.analog = NULL;
        fd.flags = RR_FLAG_CAPTURE;
        CHECK(render_capture(&fd, pix_a, pix_cap, &th_all),
              "t115 all passes render");
        CHECK(render_capture(&fd, pix_b, pix_cap, &th_np),
              "t115 all passes repeat");
        CHECK(th_all == th_np && memcmp(pix_a, pix_b, pix_cap) == 0,
              "t115 default post deterministic");

        /* NO_POST baseline vs master off / empty pass mask. */
        fd.flags = RR_FLAG_CAPTURE | RR_FLAG_NO_POST;
        CHECK(render_capture(&fd, pix_b, pix_cap, &th_np),
              "t115 NO_POST baseline");
        CHECK(post_pc_set(0u, (uint32_t)RR__POST_PASS_ALL,
                          (uint32_t)RR__POST_FX_ALL),
              "t115 set master off");
        fd.flags = RR_FLAG_CAPTURE;
        CHECK(render_capture(&fd, pix_c, pix_cap, &th_off),
              "t115 master off render");
        CHECK(th_off == th_np && memcmp(pix_b, pix_c, pix_cap) == 0,
              "t115 master off equals NO_POST bit-exact");
        CHECK(post_pc_set(1u, 0u, (uint32_t)RR__POST_FX_ALL),
              "t115 set empty pass mask");
        CHECK(render_capture(&fd, pix_c, pix_cap, &th_off),
              "t115 empty passes render");
        CHECK(th_off == th_np && memcmp(pix_b, pix_c, pix_cap) == 0,
              "t115 empty pass mask equals NO_POST bit-exact");

        /* Clean analog: disabling VTX (pure copy) keeps pixels identical. */
        CHECK(post_pc_set(1u, (uint32_t)(RR__POST_PASS_OPTICS |
                                         RR__POST_PASS_GRADE),
                          (uint32_t)RR__POST_FX_ALL),
              "t115 set optics+grade");
        CHECK(render_capture(&fd, pix_b, pix_cap, &th_novtx),
              "t115 optics+grade render");
        CHECK(th_novtx == th_all && memcmp(pix_a, pix_b, pix_cap) == 0,
              "t115 optics+grade equals all passes with clean VTX");

        /* Dither off: identity grade becomes a pure copy; optics+vtx (no
         * grade) and optics-only also match the full chain bit-exactly. */
        CHECK(post_pc_set(1u, (uint32_t)RR__POST_PASS_ALL,
                          (uint32_t)(RR__POST_FX_ALL & ~RR__POST_FX_DITHER)),
              "t115 set dither off");
        CHECK(render_capture(&fd, pix_b, pix_cap, &th_nd),
              "t115 dither off render");
        CHECK(th_nd != th_all, "t115 dither toggle changes pixels");
        CHECK(render_capture(&fd, pix_c, pix_cap, &th_nd2),
              "t115 dither off repeat");
        CHECK(th_nd2 == th_nd && memcmp(pix_b, pix_c, pix_cap) == 0,
              "t115 dither off deterministic");

        CHECK(post_pc_set(1u, (uint32_t)(RR__POST_PASS_OPTICS |
                                         RR__POST_PASS_VTX),
                          (uint32_t)(RR__POST_FX_ALL & ~RR__POST_FX_DITHER)),
              "t115 set optics+vtx");
        CHECK(render_capture(&fd, pix_c, pix_cap, &th_optvtx),
              "t115 optics+vtx render");
        CHECK(th_optvtx == th_nd && memcmp(pix_b, pix_c, pix_cap) == 0,
              "t115 optics+vtx equals full chain without dither");

        CHECK(post_pc_set(1u, (uint32_t)RR__POST_PASS_OPTICS,
                          (uint32_t)(RR__POST_FX_ALL & ~RR__POST_FX_DITHER)),
              "t115 set optics only");
        CHECK(render_capture(&fd, pix_c, pix_cap, &th_optics),
              "t115 optics only render");
        CHECK(th_optics == th_nd && memcmp(pix_b, pix_c, pix_cap) == 0,
              "t115 optics only equals full chain without dither");

        /* OSD burn-in survives a partial chain (grade disabled). */
        post_make_osd_font(t115_font);
        CHECK((rr_status)rr_osd_set_font(t115_font,
                                         (size_t)FC_OSD_FONT_BYTES) == RR_OK,
              "t115 osd font");
        post_osd_frame_init(&tfr, 21u);
        post_osd_put(&tfr, 2u, 3u, 2u, 0u);
        post_osd_put(&tfr, 4u, 5u, 2u, 0u);
        CHECK(rr_osd_upload(&tfr) == 21u, "t115 osd upload");
        make_frame(&fd, &cam, id);
        fd.osd = &tfr;
        fd.analog = NULL;
        fd.flags = RR_FLAG_CAPTURE | RR_FLAG_OSD;
        CHECK(post_pc_set(1u, (uint32_t)RR__POST_PASS_ALL,
                          (uint32_t)(RR__POST_FX_ALL & ~RR__POST_FX_DITHER)),
              "t115 osd set all passes no dither");
        CHECK(render_capture(&fd, pix_a, pix_cap, &th_osd_all),
              "t115 osd all passes render");
        CHECK(post_pc_set(1u, (uint32_t)(RR__POST_PASS_OPTICS |
                                         RR__POST_PASS_VTX),
                          (uint32_t)(RR__POST_FX_ALL & ~RR__POST_FX_DITHER)),
              "t115 osd set optics+vtx");
        CHECK(render_capture(&fd, pix_b, pix_cap, &th_osd_part),
              "t115 osd optics+vtx render");
        CHECK(th_osd_part == th_osd_all &&
                  memcmp(pix_a, pix_b, pix_cap) == 0,
              "t115 osd burn-in identical without grade pass");
        CHECK(th_osd_all != th_nd, "t115 OSD burn-in changes pixels");

        /* AGC/vignette toggles on medium@40dB-like analog; new specialized
         * variants (vignette_interlace / _agc) compile and render. */
        make_frame(&fd, &cam, id);
        fd.osd = NULL;
        memset(&med, 0, sizeof(med));
        med.saturation = 1.0f;
        med.agc_gain = 1.25f;
        med.vignette = 0.35f;
        med.interlace = 0.25f;
        med.flags = (uint32_t)(MT_POSTF_VIGNETTE | MT_POSTF_INTERLACE |
                               MT_POSTF_AGC);
        fd.analog = &med;
        fd.flags = RR_FLAG_CAPTURE;
        CHECK(post_pc_set(1u, (uint32_t)RR__POST_PASS_ALL,
                          (uint32_t)RR__POST_FX_ALL),
              "t115 med set all effects");
        CHECK(render_capture(&fd, pix_a, pix_cap, &th_med),
              "t115 medium analog render");
        med.agc_gain = 1.0f;
        CHECK(render_capture(&fd, pix_b, pix_cap, &th_np),
              "t115 medium unity AGC render");
        CHECK(th_np != th_med, "t115 AGC gain changes pixels");
        med.agc_gain = 1.25f;
        CHECK(post_pc_set(1u, (uint32_t)RR__POST_PASS_ALL,
                          (uint32_t)(RR__POST_FX_ALL & ~RR__POST_FX_AGC)),
              "t115 med set AGC off");
        CHECK(render_capture(&fd, pix_b, pix_cap, &th_aoff),
              "t115 AGC off render");
        CHECK(th_aoff == th_np,
              "t115 FX_AGC off equals unity AGC render");
        CHECK(render_capture(&fd, pix_c, pix_cap, &th_aoff2),
              "t115 AGC off repeat");
        CHECK(th_aoff2 == th_aoff && memcmp(pix_b, pix_c, pix_cap) == 0,
              "t115 AGC off deterministic");
        CHECK(post_pc_set(1u, (uint32_t)RR__POST_PASS_ALL,
                          (uint32_t)(RR__POST_FX_ALL & ~RR__POST_FX_VIGNETTE)),
              "t115 med set vignette off");
        CHECK(render_capture(&fd, pix_c, pix_cap, &th_med_novig),
              "t115 vignette off render");
        CHECK(th_med_novig != th_med,
              "t115 FX_VIGNETTE off changes pixels");

        CHECK(post_pc_set(1u, (uint32_t)RR__POST_PASS_ALL,
                          (uint32_t)RR__POST_FX_ALL),
              "t115 restore default controls");
        fd.analog = NULL;
        fd.osd = NULL;
    }

    /* 9b. T-116: visibility prep (contrast + 5-tap presharp) at internal RT
     *     25% (80x60 -> 320x240). Real GL pixel checks:
     *     - defaults/off are bit-exact; zero strengths == off;
     *     - contrast raises luma spread, presharp raises edge energy, combo
     *       differs from both and is deterministic (no extra fullscreen pass);
     *     - burn-in OSD, readable OSD and UI pixels are not affected by prep. */
    {
        static unsigned char t116_font[FC_OSD_FONT_BYTES];
        fc_osd_frame t116_fr;
        rr__visibility_controls vc;
        rr_stats vst;
        uint64_t hv_off, hv_off2, hv_c, hv_c2, hv_p, hv_p2, hv_cp, hv_cp2;
        uint64_t hv_vis;
        long long base_dev, c_dev, cp_dev;
        long long base_edge, p_edge, cp_edge;
        long long changed, sum;
        int bb_off[4];
        int bb_vis[4];
        int n_off, n_vis;
        int ux, uy;
        int ok_px;

        rr_shutdown();
        cfg.internal_scale_pct = 25;
        CHECK(rr_init(&cfg) == MT_OK, "t116 init 25%");
        CHECK(rr_upload_level(lvl) == MT_OK, "t116 upload 25%");
        id = rr_level_id();
        CHECK(id != 0u, "t116 level id");
        rr__core_post_controls_reset();
        rr__core_visibility_controls_reset();

        make_frame(&fd, &cam, id);
        fd.osd = NULL;
        fd.analog = NULL;
        fd.flags = RR_FLAG_CAPTURE;
        fd.cam.lens_k1 = 0.0f;
        fd.cam.lens_k2 = 0.0f;

        /* Baseline off + repeat. */
        CHECK(render_capture(&fd, pix_a, pix_cap, &hv_off),
              "t116 off render");
        CHECK(render_capture(&fd, pix_b, pix_cap, &hv_off2),
              "t116 off repeat");
        CHECK(hv_off == hv_off2 && memcmp(pix_a, pix_b, pix_cap) == 0,
              "t116 off deterministic");
        memset(&vst, 0, sizeof(vst));
        vst.struct_size = (uint32_t)sizeof(vst);
        rr_get_stats(&vst);
        CHECK(vst.draw_calls == 5u && vst.batches == 5u,
              "t116 off keeps fused final draws (no extra pass)");
        base_dev = post_luma_abs_dev(pix_a);
        base_edge = post_edge_energy_x(pix_a) + post_edge_energy_y(pix_a);

        /* Disabled with defaults strengths -> bit-exact off. */
        memset(&vc, 0, sizeof(vc));
        vc.struct_size = (uint32_t)sizeof(vc);
        vc.enabled = 0u;
        vc.contrast_strength = 1.5f;
        vc.presharp_strength = 1.0f;
        CHECK(rr__core_visibility_controls_set(&vc) == RR_OK,
              "t116 set disabled combo");
        CHECK(render_capture(&fd, pix_b, pix_cap, &hv_off2),
              "t116 disabled render");
        CHECK(hv_off2 == hv_off && memcmp(pix_a, pix_b, pix_cap) == 0,
              "t116 disabled mirrors off bit-exact");

        /* Enabled but both strengths zero -> bit-exact off. */
        vc.enabled = 1u;
        vc.contrast_strength = 0.0f;
        vc.presharp_strength = 0.0f;
        CHECK(rr__core_visibility_controls_set(&vc) == RR_OK,
              "t116 set zero strengths");
        CHECK(render_capture(&fd, pix_b, pix_cap, &hv_off2),
              "t116 zero strengths render");
        CHECK(hv_off2 == hv_off && memcmp(pix_a, pix_b, pix_cap) == 0,
              "t116 zero strengths mirrors off bit-exact");

        /* Contrast only (1.5). */
        vc.enabled = 1u;
        vc.contrast_strength = 1.5f;
        vc.presharp_strength = 0.0f;
        CHECK(rr__core_visibility_controls_set(&vc) == RR_OK,
              "t116 set contrast");
        CHECK(render_capture(&fd, pix_b, pix_cap, &hv_c),
              "t116 contrast render");
        CHECK(hv_c != hv_off, "t116 contrast changes pixels");
        CHECK(render_capture(&fd, pix_c, pix_cap, &hv_c2),
              "t116 contrast repeat");
        CHECK(hv_c2 == hv_c && memcmp(pix_b, pix_c, pix_cap) == 0,
              "t116 contrast deterministic");
        memset(&vst, 0, sizeof(vst));
        vst.struct_size = (uint32_t)sizeof(vst);
        rr_get_stats(&vst);
        CHECK(vst.draw_calls == 5u && vst.batches == 5u,
              "t116 contrast adds no fullscreen pass");
        post_image_diff(pix_a, pix_b, &changed, &sum);
        CHECK(changed > 1000 && sum > changed * 2,
              "t116 contrast changes a meaningful pixel area");
        c_dev = post_luma_abs_dev(pix_b);
        CHECK(c_dev > base_dev,
              "t116 contrast increases luma spread around mid-grey");

        /* Presharp only (1.0). */
        vc.contrast_strength = 0.0f;
        vc.presharp_strength = 1.0f;
        CHECK(rr__core_visibility_controls_set(&vc) == RR_OK,
              "t116 set presharp");
        CHECK(render_capture(&fd, pix_b, pix_cap, &hv_p),
              "t116 presharp render");
        CHECK(hv_p != hv_off, "t116 presharp changes pixels");
        CHECK(hv_p != hv_c, "t116 presharp differs from contrast");
        CHECK(render_capture(&fd, pix_c, pix_cap, &hv_p2),
              "t116 presharp repeat");
        CHECK(hv_p2 == hv_p && memcmp(pix_b, pix_c, pix_cap) == 0,
              "t116 presharp deterministic");
        p_edge = post_edge_energy_x(pix_b) + post_edge_energy_y(pix_b);
        CHECK(p_edge > base_edge,
              "t116 presharp increases total edge energy");

        /* PO combination contrast+presharp (1.5/1.0). */
        vc.contrast_strength = 1.5f;
        vc.presharp_strength = 1.0f;
        CHECK(rr__core_visibility_controls_set(&vc) == RR_OK,
              "t116 set combo");
        CHECK(render_capture(&fd, pix_b, pix_cap, &hv_cp),
              "t116 combo render");
        CHECK(hv_cp != hv_off && hv_cp != hv_c && hv_cp != hv_p,
              "t116 combo differs from off/contrast/presharp");
        CHECK(render_capture(&fd, pix_c, pix_cap, &hv_cp2),
              "t116 combo repeat");
        CHECK(hv_cp2 == hv_cp && memcmp(pix_b, pix_c, pix_cap) == 0,
              "t116 combo deterministic");
        cp_dev = post_luma_abs_dev(pix_b);
        cp_edge = post_edge_energy_x(pix_b) + post_edge_energy_y(pix_b);
        CHECK(cp_dev > base_dev && cp_edge > base_edge,
              "t116 combo raises contrast spread and edge energy");

        /* OSD burn-in + readable OSD + UI: drawn after prep, not touched.
         * Dither disabled so grade is an exact copy and non-OSD/UI pixels are
         * determined only by scene/prep. */
        CHECK(post_pc_set(1u, (uint32_t)RR__POST_PASS_ALL,
                          (uint32_t)(RR__POST_FX_ALL & ~RR__POST_FX_DITHER)),
              "t116 set post without dither");
        post_make_osd_font(t116_font);
        CHECK((rr_status)rr_osd_set_font(t116_font,
                                         (size_t)FC_OSD_FONT_BYTES) == RR_OK,
              "t116 osd font");
        CHECK((rr_status)rr_osd_set_mode(RR_OSD_SD) == RR_OK,
              "t116 osd mode");
        rr_osd_set_enabled(1u);
        rr_osd_set_invert(0u);
        rr_osd_set_palette(0xFFFAF5F2u, 0xE6140E0Bu, 0xB3BDA79Au);
        rr_osd_set_layout(0.0f, 0.0f, 60.0f, 48.0f);
        post_osd_frame_init(&t116_fr, 31u);
        post_osd_put(&t116_fr, 4u, 5u, 2u, 0u); /* full white cell */
        CHECK(rr_osd_upload(&t116_fr) == 31u, "t116 osd upload");

        /* Burn-in OSD: visibility off vs combo. */
        rr__core_visibility_controls_reset();
        make_frame(&fd, &cam, id);
        fd.osd = &t116_fr;
        fd.analog = NULL;
        fd.flags = RR_FLAG_CAPTURE | RR_FLAG_OSD;
        CHECK(render_capture(&fd, pix_a, pix_cap, &hv_off),
              "t116 osd burn-in off render");
        CHECK(rr__core_visibility_controls_set(&vc) == RR_OK,
              "t116 osd combo set");
        CHECK(render_capture(&fd, pix_b, pix_cap, &hv_vis),
              "t116 osd burn-in combo render");
        CHECK(hv_vis != hv_off, "t116 prep changes scene behind burn-in OSD");
        n_off = post_fg_bbox(pix_a, 128, 72, 166, 108, 8, bb_off);
        n_vis = post_fg_bbox(pix_b, 128, 72, 166, 108, 8, bb_vis);
        CHECK(n_off > 0 && n_off == n_vis,
              "t116 burn-in OSD foreground coverage unchanged by prep");
        CHECK(bb_off[0] == bb_vis[0] && bb_off[1] == bb_vis[1] &&
                  bb_off[2] == bb_vis[2] && bb_off[3] == bb_vis[3],
              "t116 burn-in OSD bbox unchanged by prep");
        {
            int i = (90 * W + 146) * 4;
            CHECK(memcmp(&pix_a[i], &pix_b[i], 3u) == 0,
                  "t116 burn-in OSD cell pixels identical under prep");
        }

        /* Readable OSD: always drawn after post in the default framebuffer. */
        rr__core_visibility_controls_reset();
        make_frame(&fd, &cam, id);
        fd.osd = &t116_fr;
        fd.analog = NULL;
        fd.flags = RR_FLAG_CAPTURE | RR_FLAG_OSD | RR_FLAG_OSD_READABLE;
        CHECK(render_capture(&fd, pix_a, pix_cap, &hv_off),
              "t116 osd readable off render");
        CHECK(rr__core_visibility_controls_set(&vc) == RR_OK,
              "t116 readable combo set");
        CHECK(render_capture(&fd, pix_b, pix_cap, &hv_vis),
              "t116 osd readable combo render");
        CHECK(post_pixel_near(pix_b, 146, 90, 0xF2, 0xF5, 0xFA, 1),
              "t116 readable OSD stays sharp under prep");
        {
            int i = (90 * W + 146) * 4;
            CHECK(memcmp(&pix_a[i], &pix_b[i], 3u) == 0,
                  "t116 readable OSD pixel identical under prep");
        }

        /* UI quad: drawn after post; its pixels are identical under prep. */
        {
            rr_draw_list* dl = rr_draw_list_begin(RR_PASS_UI);
            rr_draw_cmd ucmd;
            CHECK(dl != NULL, "t116 ui begin");
            if (dl) {
                memset(&ucmd, 0, sizeof(ucmd));
                ucmd.struct_size = (uint32_t)sizeof(ucmd);
                ucmd.kind = (uint32_t)RR_CMD_QUAD;
                ucmd.layer = 1u;
                ucmd.rect[0] = 10.0f;
                ucmd.rect[1] = 10.0f;
                ucmd.rect[2] = 40.0f;
                ucmd.rect[3] = 20.0f;
                ucmd.color = 0xFF00FFFFu;
                CHECK(rr_draw_list_push(dl, &ucmd) == (mt_status)RR_OK,
                      "t116 ui push");
                rr_draw_list_end(dl);
            }
        }
        rr__core_visibility_controls_reset();
        make_frame(&fd, &cam, id);
        fd.osd = NULL;
        fd.analog = NULL;
        fd.flags = RR_FLAG_CAPTURE | RR_FLAG_UI;
        CHECK(render_capture(&fd, pix_a, pix_cap, &hv_off),
              "t116 ui off render");
        CHECK(rr__core_visibility_controls_set(&vc) == RR_OK,
              "t116 ui combo set");
        CHECK(render_capture(&fd, pix_b, pix_cap, &hv_vis),
              "t116 ui combo render");
        CHECK(hv_vis != hv_off, "t116 prep changes scene behind UI");
        /* Locate a pixel changed by the UI quad (combo+UI vs combo no-UI),
         * then require that exact pixel to be identical with prep on/off. */
        fd.flags = RR_FLAG_CAPTURE;
        CHECK(render_capture(&fd, pix_c, pix_cap, &hv_c),
              "t116 ui combo no-ui render");
        post_first_diff_pixel(pix_b, pix_c, &ux, &uy);
        CHECK(ux >= 0 && uy >= 0, "t116 ui quad changes pixels");
        ok_px = 0;
        if (ux >= 0 && uy >= 0) {
            int i = (uy * W + ux) * 4;
            ok_px = memcmp(&pix_a[i], &pix_b[i], 3u) == 0;
        }
        CHECK(ok_px, "t116 UI pixel identical under prep");

        rr__core_visibility_controls_reset();
        rr__core_post_controls_reset();
        fd.osd = NULL;
        fd.flags = RR_FLAG_CAPTURE;
    }

    /* 10. T-118: final 1080p composite optimizations on real GL at 25%
     *     internal scale (80x60 -> 320x240):
     *     - clean VTX + identity grade fused into post_final (no postB),
     *       bit-exact vs the legacy post_vtx -> postB -> post_grade chain;
     *     - specialized VTX effects (vignette/interlace) stay in the
     *       internal-RT post_vtx pass (hook-independent, deterministic);
     *     - dither-off pure upscale uses glBlitFramebuffer (no 1080p shader
     *       draw), within 1 LSB of the shader grade path;
     *     - partial pass chains, OSD burn-in/readable and visibility prep
     *       keep the same pixels; readable OSD stays sharp;
     *     - HIGH scanlines + dither fused variant matches the legacy chain. */
    {
        static unsigned char t118_font[FC_OSD_FONT_BYTES];
        fc_osd_frame t118_fr;
        mt_analog_params med118;
        rr_stats s118;
        rr_draw_list* dl118;
        rr_draw_cmd ucmd118;
        uint64_t ha, hb, hc;
        int md118;
        long long ch118, sum118;
        int ok118;

        rr_shutdown();
        cfg.internal_scale_pct = 25;
        CHECK(rr_init(&cfg) == MT_OK, "t118 init 25%");
        CHECK(rr_upload_level(lvl) == MT_OK, "t118 upload 25%");
        id = rr_level_id();
        CHECK(id != 0u, "t118 level id");
        rr__core_post_controls_reset();
        rr__core_visibility_controls_reset();
        CHECK(rr__core_post_legacy_final_get() == 0,
              "t118 legacy final hook default off");
        rr__core_post_legacy_final_set(1);
        CHECK(rr__core_post_legacy_final_get() == 1,
              "t118 legacy final hook set/get");
        rr__core_post_legacy_final_set(0);

        make_frame(&fd, &cam, id);
        fd.osd = NULL;
        fd.analog = NULL;
        fd.flags = RR_FLAG_CAPTURE;
        fd.cam.lens_k1 = 0.0f;
        fd.cam.lens_k2 = 0.0f;

        /* (a) clean analog + dither: legacy two-pass vs fused post_final. */
        rr__core_post_legacy_final_set(1);
        CHECK(render_capture(&fd, pix_a, pix_cap, &ha),
              "t118 legacy clean render");
        memset(&s118, 0, sizeof(s118));
        s118.struct_size = (uint32_t)sizeof(s118);
        rr_get_stats(&s118);
        CHECK(s118.draw_calls == 6u && s118.batches == 6u,
              "t118 legacy clean uses vtx+grade draws");
        rr__core_post_legacy_final_set(0);
        CHECK(render_capture(&fd, pix_b, pix_cap, &hb),
              "t118 fused clean render");
        memset(&s118, 0, sizeof(s118));
        s118.struct_size = (uint32_t)sizeof(s118);
        rr_get_stats(&s118);
        CHECK(s118.draw_calls == 5u && s118.batches == 5u,
              "t118 fused clean saves one fullscreen pass");
        CHECK(ha == hb && memcmp(pix_a, pix_b, pix_cap) == 0,
              "t118 fused clean dither bit-exact vs legacy chain");

        /* (b) medium@40dB (vignette+interlace, unity AGC): effects stay in
         * the internal-RT post_vtx; hook is a no-op and frames match. */
        memset(&med118, 0, sizeof(med118));
        med118.saturation = 1.0f;
        med118.agc_gain = 1.0f;
        med118.vignette = 0.35f;
        med118.interlace = 0.25f;
        med118.flags = (uint32_t)(MT_POSTF_VIGNETTE | MT_POSTF_INTERLACE |
                                  MT_POSTF_AGC);
        fd.analog = &med118;
        CHECK(post_pc_set(1u, (uint32_t)RR__POST_PASS_ALL,
                          (uint32_t)RR__POST_FX_ALL),
              "t118 med set all effects");
        rr__core_post_legacy_final_set(1);
        CHECK(render_capture(&fd, pix_a, pix_cap, &ha),
              "t118 med legacy render");
        memset(&s118, 0, sizeof(s118));
        s118.struct_size = (uint32_t)sizeof(s118);
        rr_get_stats(&s118);
        CHECK(s118.draw_calls == 6u,
              "t118 med keeps RT vtx + grade (not fused at 1080p)");
        rr__core_post_legacy_final_set(0);
        CHECK(render_capture(&fd, pix_b, pix_cap, &hb),
              "t118 med optimized render");
        CHECK(ha == hb && memcmp(pix_a, pix_b, pix_cap) == 0,
              "t118 med optimized equals legacy chain bit-exact");
        CHECK(render_capture(&fd, pix_c, pix_cap, &hc),
              "t118 med repeat");
        CHECK(hb == hc && memcmp(pix_b, pix_c, pix_cap) == 0,
              "t118 med optimized deterministic");
        fd.analog = NULL;

        /* (c) dither off + clean: hardware blit vs legacy shader upscale. */
        CHECK(post_pc_set(1u, (uint32_t)RR__POST_PASS_ALL,
                          (uint32_t)(RR__POST_FX_ALL & ~RR__POST_FX_DITHER)),
              "t118 set all passes no dither");
        rr__core_post_legacy_final_set(1);
        CHECK(render_capture(&fd, pix_a, pix_cap, &ha),
              "t118 no-dither legacy render");
        memset(&s118, 0, sizeof(s118));
        s118.struct_size = (uint32_t)sizeof(s118);
        rr_get_stats(&s118);
        CHECK(s118.draw_calls == 6u,
              "t118 no-dither legacy uses vtx+grade draws");
        rr__core_post_legacy_final_set(0);
        CHECK(render_capture(&fd, pix_b, pix_cap, &hb),
              "t118 no-dither blit render");
        memset(&s118, 0, sizeof(s118));
        s118.struct_size = (uint32_t)sizeof(s118);
        rr_get_stats(&s118);
        CHECK(s118.draw_calls == 4u && s118.batches == 4u,
              "t118 blit replaces the 1080p shader draw (3 scene + optics)");
        post_image_diff(pix_a, pix_b, &ch118, &sum118);
        md118 = post_max_abs_diff(pix_a, pix_b);
        CHECK(md118 <= 1,
              "t118 blit upscale within 1 LSB of shader upscale");

        /* optics+vtx (grade off) clean no dither -> blit. */
        CHECK(post_pc_set(1u, (uint32_t)(RR__POST_PASS_OPTICS |
                                         RR__POST_PASS_VTX),
                          (uint32_t)(RR__POST_FX_ALL & ~RR__POST_FX_DITHER)),
              "t118 set optics+vtx");
        rr__core_post_legacy_final_set(1);
        CHECK(render_capture(&fd, pix_a, pix_cap, &ha),
              "t118 optics+vtx legacy render");
        rr__core_post_legacy_final_set(0);
        CHECK(render_capture(&fd, pix_b, pix_cap, &hb),
              "t118 optics+vtx blit render");
        md118 = post_max_abs_diff(pix_a, pix_b);
        CHECK(md118 <= 1,
              "t118 optics+vtx blit within 1 LSB of vtx clean upscale");

        /* vtx+grade (optics off) clean no dither -> blit from scene. */
        CHECK(post_pc_set(1u, (uint32_t)(RR__POST_PASS_VTX |
                                         RR__POST_PASS_GRADE),
                          (uint32_t)(RR__POST_FX_ALL & ~RR__POST_FX_DITHER)),
              "t118 set vtx+grade no dither");
        rr__core_post_legacy_final_set(1);
        CHECK(render_capture(&fd, pix_a, pix_cap, &ha),
              "t118 vtx+grade no-dither legacy render");
        rr__core_post_legacy_final_set(0);
        CHECK(render_capture(&fd, pix_b, pix_cap, &hb),
              "t118 vtx+grade no-dither blit render");
        md118 = post_max_abs_diff(pix_a, pix_b);
        CHECK(md118 <= 1,
              "t118 vtx+grade blit from scene within 1 LSB");

        /* vtx+grade (optics off) clean + dither -> fused post_final. */
        CHECK(post_pc_set(1u, (uint32_t)(RR__POST_PASS_VTX |
                                         RR__POST_PASS_GRADE),
                          (uint32_t)RR__POST_FX_ALL),
              "t118 set vtx+grade dither");
        rr__core_post_legacy_final_set(1);
        CHECK(render_capture(&fd, pix_a, pix_cap, &ha),
              "t118 vtx+grade dither legacy render");
        memset(&s118, 0, sizeof(s118));
        s118.struct_size = (uint32_t)sizeof(s118);
        rr_get_stats(&s118);
        CHECK(s118.draw_calls == 5u,
              "t118 vtx+grade legacy draws vtx+grade");
        rr__core_post_legacy_final_set(0);
        CHECK(render_capture(&fd, pix_b, pix_cap, &hb),
              "t118 vtx+grade dither fused render");
        memset(&s118, 0, sizeof(s118));
        s118.struct_size = (uint32_t)sizeof(s118);
        rr_get_stats(&s118);
        CHECK(s118.draw_calls == 4u,
              "t118 vtx+grade fused from scene saves one pass");
        CHECK(ha == hb && memcmp(pix_a, pix_b, pix_cap) == 0,
              "t118 fused from scene bit-exact vs legacy");

        /* optics+grade (vtx off) dither on: same path either way. */
        CHECK(post_pc_set(1u, (uint32_t)(RR__POST_PASS_OPTICS |
                                         RR__POST_PASS_GRADE),
                          (uint32_t)RR__POST_FX_ALL),
              "t118 set optics+grade");
        rr__core_post_legacy_final_set(1);
        CHECK(render_capture(&fd, pix_a, pix_cap, &ha),
              "t118 optics+grade legacy render");
        rr__core_post_legacy_final_set(0);
        CHECK(render_capture(&fd, pix_b, pix_cap, &hb),
              "t118 optics+grade optimized render");
        CHECK(ha == hb && memcmp(pix_a, pix_b, pix_cap) == 0,
              "t118 optics+grade unchanged by T-118");
        CHECK(post_pc_set(1u, (uint32_t)RR__POST_PASS_ALL,
                          (uint32_t)RR__POST_FX_ALL),
              "t118 restore all passes");

        /* (d) OSD burn-in + visibility prep + readable OSD at 25%. */
        post_make_osd_font(t118_font);
        CHECK((rr_status)rr_osd_set_font(t118_font,
                                         (size_t)FC_OSD_FONT_BYTES) == RR_OK,
              "t118 osd font");
        CHECK((rr_status)rr_osd_set_mode(RR_OSD_SD) == RR_OK,
              "t118 osd mode");
        rr_osd_set_enabled(1u);
        rr_osd_set_invert(0u);
        rr_osd_set_palette(0xFFFAF5F2u, 0xE6140E0Bu, 0xB3BDA79Au);
        rr_osd_set_layout(0.0f, 0.0f, 60.0f, 48.0f);
        post_osd_frame_init(&t118_fr, 41u);
        post_osd_put(&t118_fr, 4u, 5u, 2u, 0u);
        CHECK(rr_osd_upload(&t118_fr) == 41u, "t118 osd upload");
        make_frame(&fd, &cam, id);
        fd.osd = &t118_fr;
        fd.analog = NULL;
        fd.flags = RR_FLAG_CAPTURE | RR_FLAG_OSD;
        {
            rr__visibility_controls vc118;
            memset(&vc118, 0, sizeof(vc118));
            vc118.struct_size = (uint32_t)sizeof(vc118);
            vc118.enabled = 1u;
            vc118.contrast_strength = 1.5f;
            vc118.presharp_strength = 1.0f;
            CHECK(rr__core_visibility_controls_set(&vc118) == RR_OK,
                  "t118 visibility combo set");
            rr__core_post_legacy_final_set(1);
            CHECK(render_capture(&fd, pix_a, pix_cap, &ha),
                  "t118 osd burn-in legacy render");
            rr__core_post_legacy_final_set(0);
            CHECK(render_capture(&fd, pix_b, pix_cap, &hb),
                  "t118 osd burn-in fused render");
            CHECK(ha == hb && memcmp(pix_a, pix_b, pix_cap) == 0,
                  "t118 burn-in OSD + visibility fused bit-exact");
            rr__core_visibility_controls_reset();
            CHECK(render_capture(&fd, pix_c, pix_cap, &hc),
                  "t118 osd burn-in visibility off render");
            CHECK(hc != hb, "t118 visibility prep still changes scene");
            rr__core_visibility_controls_set(&vc118);
        }
        /* readable OSD drawn after fused post stays sharp and identical. */
        fd.flags = RR_FLAG_CAPTURE | RR_FLAG_OSD | RR_FLAG_OSD_READABLE;
        rr__core_post_legacy_final_set(1);
        CHECK(render_capture(&fd, pix_a, pix_cap, &ha),
              "t118 readable OSD legacy render");
        rr__core_post_legacy_final_set(0);
        CHECK(render_capture(&fd, pix_b, pix_cap, &hb),
              "t118 readable OSD fused render");
        CHECK(ha == hb && memcmp(pix_a, pix_b, pix_cap) == 0,
              "t118 readable OSD identical with fused post");
        CHECK(post_pixel_near(pix_b, 146, 90, 0xF2, 0xF5, 0xFA, 1),
              "t118 readable OSD sharp after fused post");
        rr__core_visibility_controls_reset();
        fd.osd = NULL;
        fd.flags = RR_FLAG_CAPTURE;

        /* (e) UI list after fused post: identical pixels. */
        dl118 = rr_draw_list_begin(RR_PASS_UI);
        CHECK(dl118 != NULL, "t118 ui begin");
        if (dl118) {
            memset(&ucmd118, 0, sizeof(ucmd118));
            ucmd118.struct_size = (uint32_t)sizeof(ucmd118);
            ucmd118.kind = (uint32_t)RR_CMD_QUAD;
            ucmd118.layer = 1u;
            ucmd118.rect[0] = 10.0f;
            ucmd118.rect[1] = 10.0f;
            ucmd118.rect[2] = 40.0f;
            ucmd118.rect[3] = 20.0f;
            ucmd118.color = 0xFF00FFFFu;
            CHECK(rr_draw_list_push(dl118, &ucmd118) == (mt_status)RR_OK,
                  "t118 ui push");
            rr_draw_list_end(dl118);
        }
        fd.flags = RR_FLAG_CAPTURE | RR_FLAG_UI;
        rr__core_post_legacy_final_set(1);
        CHECK(render_capture(&fd, pix_a, pix_cap, &ha),
              "t118 ui legacy render");
        rr__core_post_legacy_final_set(0);
        CHECK(render_capture(&fd, pix_b, pix_cap, &hb),
              "t118 ui fused render");
        CHECK(ha == hb && memcmp(pix_a, pix_b, pix_cap) == 0,
              "t118 UI pixels identical after fused post");
        ok118 = 0;
        if (dl118) ok118 = 1;
        (void)ok118;
        fd.flags = RR_FLAG_CAPTURE;
        rr__core_post_legacy_final_set(0);

        /* (f) HIGH quality: scanlines + dither fused clean variant. */
        rr_shutdown();
        cfg.quality = RR_QUALITY_HIGH;
        cfg.internal_scale_pct = 25;
        CHECK(rr_init(&cfg) == MT_OK, "t118 init HIGH 25%");
        CHECK(rr_upload_level(lvl) == MT_OK, "t118 upload HIGH");
        id = rr_level_id();
        rr__core_post_controls_reset();
        rr__core_visibility_controls_reset();
        make_frame(&fd, &cam, id);
        fd.osd = NULL;
        fd.analog = NULL;
        fd.flags = RR_FLAG_CAPTURE;
        fd.cam.lens_k1 = 0.0f;
        fd.cam.lens_k2 = 0.0f;
        rr__core_post_legacy_final_set(1);
        CHECK(render_capture(&fd, pix_a, pix_cap, &ha),
              "t118 HIGH legacy render");
        memset(&s118, 0, sizeof(s118));
        s118.struct_size = (uint32_t)sizeof(s118);
        rr_get_stats(&s118);
        CHECK(s118.draw_calls == 6u, "t118 HIGH legacy draws");
        rr__core_post_legacy_final_set(0);
        CHECK(render_capture(&fd, pix_b, pix_cap, &hb),
              "t118 HIGH fused render");
        memset(&s118, 0, sizeof(s118));
        s118.struct_size = (uint32_t)sizeof(s118);
        rr_get_stats(&s118);
        CHECK(s118.draw_calls == 5u, "t118 HIGH fused saves one pass");
        CHECK(ha == hb && memcmp(pix_a, pix_b, pix_cap) == 0,
              "t118 HIGH scanlines+dither fused bit-exact");
        rr__core_post_legacy_final_set(0);
        rr__core_visibility_controls_reset();
        rr__core_post_controls_reset();
        cfg.quality = RR_QUALITY_MEDIUM;
    }

    mt_gl_swap(glctx);
    CHECK(1, "mt_gl_swap present");
    printf("checks=%d fails=%d\n", checks, fails);

done:
    free(pix_a);
    free(pix_b);
    free(pix_c);
    rr_shutdown();
    rr__core_unbind_gl();
    mt_gl_destroy(glctx);
    mt_window_destroy(win);
    mt_platform_shutdown();
    rr_level_free(lvl);
    return fails == 0 ? 0 : 1;
}
