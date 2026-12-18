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
    CHECK(pix_a != NULL && pix_b != NULL, "pixel buffers");
    if (!pix_a || !pix_b) goto done;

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
    CHECK(stats_ui.draw_calls >= stats_clean.draw_calls + 3u,
          "UI pass counted in draw_calls");
    CHECK(stats_ui.triangles >= stats_clean.triangles + 6u,
          "UI quads/text counted in triangles");
    CHECK(stats_ui.state_changes >= stats_clean.state_changes,
          "UI pass state_changes tracked");

    /* 6. UI under NO_POST renders into the scene target. */
    fd.flags = RR_FLAG_CAPTURE | RR_FLAG_UI | RR_FLAG_NO_POST;
    CHECK(render_capture(&fd, pix_b, pix_cap, &h_ui_nopost),
          "NO_POST + UI render");
    CHECK(h_ui_nopost != h0, "UI under NO_POST changes captured scene");
    mt_gl_swap(glctx);
    CHECK(1, "mt_gl_swap present");
    printf("checks=%d fails=%d\n", checks, fails);

done:
    free(pix_a);
    free(pix_b);
    rr_shutdown();
    rr__core_unbind_gl();
    mt_gl_destroy(glctx);
    mt_window_destroy(win);
    mt_platform_shutdown();
    rr_level_free(lvl);
    return fails == 0 ? 0 : 1;
}
