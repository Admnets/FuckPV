/* mt_app.c — первая картинка в видимом окне (T-075, ADR-037).
 *
 * Поток приложения:
 *   пресет дрона (mt_preset) + уровень .mtlvl (render_retro CPU-загрузчик)
 *   -> cp_world + fc_ctx (mt_sim_fc, ADR-023) -> тик 8 кГц по аккумулятору
 *   от монотонного времени платформы -> камера (mt_lens/mt_cam_build_view)
 *   -> радиотракт VTX (video_link T-082) -> OSD (font_rev -> rr_osd_set_font,
 *   rr_osd_upload) -> rr_render_frame (3 прохода оптика/OSD/VTX/грейд) ->
 *   swap (SDL3 окно/GL-контекст из mt_window_sdl.c).
 *
 * --headless/--smoke: без окна и GL; тот же тик/пресет/уровень/камера/
 * video_link/OSD-контракт и проверка конечности кадра (CI/unit smoke).
 *
 * Коды возврата: 0 ok; 1 аргументы/формат/рендер; 2 SDL/GL недоступны;
 * 3 IO (нет файла/не пишется/файл существует); 4 внутренняя ошибка/память.
 *
 * Ядро (core_physics/fc_sitl) не знает о wall clock: время тиков идёт только
 * от счётчика тиков; платформенное время используется лишь для дроутинга
 * аккумулятора и pacing кадров.
 */
#include "mt_api/mt_types.h"
#include "mt_api/core_math.h"
#include "mt_api/core_physics.h"
#include "mt_api/fc_sitl.h"
#include "mt_api/camera.h"
#include "mt_api/render_retro.h"

#include "mt_preset.h"
#include "mt_sim_fc.h"
#include "mt_window_sdl.h"
#include "rr_core.h"
#include "rr_gl_loader.h"
#include "video_link.h"

#include <math.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef MT_DEFAULT_LEVEL
#define MT_DEFAULT_LEVEL "levels/race_ring/race_ring.mtlvl"
#endif
#ifndef MT_DEFAULT_PRESET
#define MT_DEFAULT_PRESET "presets/drone_5_freestyle.json"
#endif
#ifndef MT_PRESETS_DIR
#define MT_PRESETS_DIR "presets"
#endif

#ifdef MT_FC_BACKEND_BETAFLIGHT
#define MT_APP_DEFAULT_THROTTLE_US 1242
#else
#define MT_APP_DEFAULT_THROTTLE_US 1256
#endif

#define APP_MAX_DIM 4096
#define APP_MAX_PIXELS (4096u * 2048u)
#define APP_TICK_NS 125000ull /* 1/8000 c */
#define APP_FRAME_NS_DEFAULT (1000000000ull / 60ull)
#define APP_MAX_STEPS_PER_FRAME 8000ull /* 1 c тиков за кадр (антиспираль) */
#define APP_PI 3.14159265358979323846f

typedef struct {
    const char *level_path;
    const char *preset_path;
    char preset_buf[4096];
    int frames;
    int frames_set;
    int headless;
    int smoke;
    int width;
    int height;
    const char *screenshot_path;
    int force;
    int vsync;
    int osd_readable;
    int throttle_us;
} app_options;

typedef struct {
    cp_world *world;
    fc_ctx *fc;
    cp_state st;
    fc_outputs fcout;
    fc_rc_input rc;
    int have_out;
    uint64_t fc_tick;
    uint64_t tick_count;
    uint32_t nan_count;
} app_sim;

typedef struct {
    mt_lens_desc lens;
    mt_cam_rig rig;
    mt_cam_vib_state vib;
    mt_vl_config vl_cfg;
    mt_vl_home home;
    mt_vl_state vl_state;
    rr_level_gpu *level;
    uint32_t level_id;
    mt_preset_video_link pvl;
} app_scene;

typedef struct {
    app_options opt;
    uint8_t *level_bytes;
    size_t level_size;
    rr_level_gpu *level;
    cp_desc desc;
    app_sim sim;
    app_scene scene;
    mt_vl_frame vl_frame;
    uint32_t last_font_rev;
    uint32_t font_loads;
    int font_loaded;
    uint32_t osd_frames;
    uint32_t last_fc_tick;
    rr_stats stats;
    float last_snr_db;
} app_ctx;

/* ------------------------------------------------------------- utilities */

static void err_msg(const char *tag, const char *fmt, ...) {
    va_list ap;
    fprintf(stderr, "error: %s: ", tag);
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
}

static int f32_finite(float v) {
    uint32_t u;
    memcpy(&u, &v, sizeof(u));
    return (u & 0x7F800000u) != 0x7F800000u;
}

static int vec3_finite(mt_vec3 v) {
    return f32_finite(v.x) && f32_finite(v.y) && f32_finite(v.z);
}

static int quat_finite(mt_quat q) {
    return f32_finite(q.x) && f32_finite(q.y) && f32_finite(q.z) && f32_finite(q.w);
}

static int parse_int_arg(const char *s, int lo, int hi, int *out) {
    char *end = NULL;
    long v;
    if (!s || !*s || !out)
        return 0;
    v = strtol(s, &end, 10);
    if (end == s || *end != '\0')
        return 0;
    if (v < (long)lo || v > (long)hi)
        return 0;
    *out = (int)v;
    return 1;
}

static uint8_t *slurp_file(const char *path, size_t *out_len) {
    FILE *f = fopen(path, "rb");
    long sz;
    uint8_t *buf;
    size_t rd;
    if (!f)
        return NULL;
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
    buf = (uint8_t *)malloc((size_t)sz + 1u);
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
    if (out_len)
        *out_len = (size_t)sz;
    return buf;
}

static int file_exists(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f)
        return 0;
    fclose(f);
    return 1;
}

/* --------------------------------------------------------------- PNG out */

static uint32_t png_crc32_update(uint32_t crc, const uint8_t *data, size_t len) {
    size_t i;
    crc = ~crc;
    for (i = 0; i < len; i++) {
        uint32_t mask;
        int k;
        crc ^= (uint32_t)data[i];
        for (k = 0; k < 8; k++) {
            mask = (uint32_t)(-(int32_t)(crc & 1u));
            crc = (crc >> 1) ^ (0xEDB88320u & mask);
        }
    }
    return ~crc;
}

static uint32_t png_adler32_update(uint32_t adler, const uint8_t *data, size_t len) {
    uint32_t a = adler & 0xFFFFu;
    uint32_t b = (adler >> 16) & 0xFFFFu;
    size_t i;
    for (i = 0; i < len; i++) {
        a += data[i];
        if (a >= 65521u)
            a -= 65521u;
        b += a;
        if (b >= 65521u)
            b -= 65521u;
    }
    return (b << 16) | a;
}

static void png_put_be32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)((v >> 24) & 0xFFu);
    p[1] = (uint8_t)((v >> 16) & 0xFFu);
    p[2] = (uint8_t)((v >> 8) & 0xFFu);
    p[3] = (uint8_t)(v & 0xFFu);
}

static int png_fwrite_chunk(FILE *f, const char *tag, const uint8_t *data, size_t len) {
    uint8_t len_be[4];
    uint8_t crc_be[4];
    uint32_t crc;
    png_put_be32(len_be, (uint32_t)len);
    crc = png_crc32_update(0u, (const uint8_t *)tag, 4u);
    if (data && len > 0u)
        crc = png_crc32_update(crc, data, len);
    png_put_be32(crc_be, crc);
    if (fwrite(len_be, 1u, 4u, f) != 4u)
        return 0;
    if (fwrite(tag, 1u, 4u, f) != 4u)
        return 0;
    if (len > 0u && data && fwrite(data, 1u, len, f) != len)
        return 0;
    if (fwrite(crc_be, 1u, 4u, f) != 4u)
        return 0;
    return 1;
}

static int write_png_rgb(const char *path, int width, int height, const uint8_t *rgba, int stride) {
    size_t row_bytes = (size_t)width * 3u;
    size_t raw_len = (size_t)height * (row_bytes + 1u);
    uint8_t *raw = (uint8_t *)malloc(raw_len ? raw_len : 1u);
    uint8_t *z;
    size_t max_blocks;
    size_t zlen;
    size_t zp = 0u;
    size_t off = 0u;
    uint32_t adler;
    FILE *f;
    static const uint8_t sig[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    uint8_t ihdr[13];
    int ok;
    int y;
    if (!raw)
        return 0;
    for (y = 0; y < height; y++) {
        uint8_t *dst = raw + (size_t)y * (row_bytes + 1u);
        const uint8_t *src = rgba + (size_t)y * (size_t)stride;
        int x;
        dst[0] = 0u;
        for (x = 0; x < width; x++) {
            dst[1 + (size_t)x * 3u + 0u] = src[(size_t)x * 4u + 0u];
            dst[1 + (size_t)x * 3u + 1u] = src[(size_t)x * 4u + 1u];
            dst[1 + (size_t)x * 3u + 2u] = src[(size_t)x * 4u + 2u];
        }
    }
    max_blocks = (raw_len + 65534u) / 65535u;
    zlen = 2u + max_blocks * 5u + raw_len + 4u;
    z = (uint8_t *)malloc(zlen ? zlen : 1u);
    if (!z) {
        free(raw);
        return 0;
    }
    z[zp++] = 0x78u;
    z[zp++] = 0x01u;
    while (off < raw_len) {
        size_t chunk = raw_len - off;
        uint16_t nlen;
        int last;
        if (chunk > 65535u)
            chunk = 65535u;
        last = (off + chunk >= raw_len) ? 1 : 0;
        z[zp++] = (uint8_t)(last ? 1u : 0u);
        z[zp++] = (uint8_t)(chunk & 0xFFu);
        z[zp++] = (uint8_t)((chunk >> 8) & 0xFFu);
        nlen = (uint16_t)(~(uint16_t)chunk);
        z[zp++] = (uint8_t)(nlen & 0xFFu);
        z[zp++] = (uint8_t)((nlen >> 8) & 0xFFu);
        memcpy(z + zp, raw + off, chunk);
        zp += chunk;
        off += chunk;
    }
    adler = png_adler32_update(1u, raw, raw_len);
    z[zp++] = (uint8_t)((adler >> 24) & 0xFFu);
    z[zp++] = (uint8_t)((adler >> 16) & 0xFFu);
    z[zp++] = (uint8_t)((adler >> 8) & 0xFFu);
    z[zp++] = (uint8_t)(adler & 0xFFu);
    free(raw);
    f = fopen(path, "wb");
    if (!f) {
        free(z);
        return 0;
    }
    png_put_be32(ihdr + 0, (uint32_t)width);
    png_put_be32(ihdr + 4, (uint32_t)height);
    ihdr[8] = 8u;
    ihdr[9] = 2u;
    ihdr[10] = 0u;
    ihdr[11] = 0u;
    ihdr[12] = 0u;
    ok = fwrite(sig, 1u, 8u, f) == 8u;
    ok = ok && png_fwrite_chunk(f, "IHDR", ihdr, sizeof(ihdr));
    ok = ok && png_fwrite_chunk(f, "IDAT", z, zp);
    ok = ok && png_fwrite_chunk(f, "IEND", NULL, 0u);
    if (fclose(f) != 0)
        ok = 0;
    free(z);
    return ok;
}

/* ----------------------------------------------------------- sim/scene */

static void sim_step_tick(app_ctx *ctx, uint16_t throttle_us) {
    app_sim *s = &ctx->sim;
    cp_esc_input in;
    fc_sensors fs;
    mt_sim_fc_fill_rc_bf(s->fc_tick, throttle_us, &s->rc);
    fc_set_rc(s->fc, &s->rc);
    memset(&in, 0, sizeof(in));
    if (s->have_out) {
        int k;
        for (k = 0; k < 4; k++)
            in.dshot[k] = s->fcout.dshot[k];
        in.dshot_valid = 0x0Fu;
    }
    cp_step(s->world, &in, &s->st);
    mt_sim_fc_fill_sensors(&s->st, s->fc_tick, &fs);
    fc_step(s->fc, &fs, &s->fcout);
    s->have_out = 1;
    s->fc_tick++;
    s->tick_count++;
    if (s->st.nan_count > 0)
        s->nan_count = (uint32_t)s->st.nan_count;
}

static int cp_state_finite(const cp_state *st) {
    int i;
    if (!vec3_finite(st->pose.pos) || !quat_finite(st->pose.rot) || !vec3_finite(st->pose.vel) ||
        !vec3_finite(st->pose.ang_vel) || !vec3_finite(st->accel_body) ||
        !vec3_finite(st->gyro_body)) {
        return 0;
    }
    if (!f32_finite(st->vbat_v) || !f32_finite(st->ibat_a) || !f32_finite(st->soc) ||
        !f32_finite(st->airspeed_m_s) || !f32_finite(st->g_load) || !f32_finite(st->height_agl_m)) {
        return 0;
    }
    for (i = 0; i < 4; i++) {
        if (!f32_finite(st->rpm[i]) || !f32_finite(st->erpm[i]) ||
            !f32_finite(st->motor_cmd_applied[i])) {
            return 0;
        }
    }
    return 1;
}

static int rr_camera_finite(const rr_camera *c) {
    int i;
    for (i = 0; i < 16; i++) {
        if (!f32_finite(c->view[i]) || !f32_finite(c->proj[i]))
            return 0;
    }
    if (!f32_finite(c->fov_deg) || !f32_finite(c->cam_tilt_deg) || !f32_finite(c->lens_k1) ||
        !f32_finite(c->lens_k2) || !vec3_finite(c->pos) || !vec3_finite(c->forward) ||
        !f32_finite(c->near_m) || !f32_finite(c->far_m) || !f32_finite(c->aspect)) {
        return 0;
    }
    return 1;
}

static int analog_finite(const mt_analog_params *a) {
    size_t n = offsetof(mt_analog_params, flags) / sizeof(float);
    size_t i;
    if (n > sizeof(mt_analog_params) / sizeof(float))
        return 0;
    for (i = 0; i < n; i++) {
        float v;
        memcpy(&v, (const char *)a + i * sizeof(float), sizeof(v));
        if (!f32_finite(v))
            return 0;
    }
    return 1;
}

static void build_rr_camera(rr_camera *cam, const mt_cam_view *v, const mt_lens_desc *lens,
                            const mt_cam_rig *rig, int width, int height) {
    float aspect = (width > 0 && height > 0) ? (float)width / (float)height : 1.0f;
    float near_m = (v->near_m > 0.0f) ? v->near_m : MT_CAM_NEAR_M;
    float far_m = (v->far_m > near_m) ? v->far_m : MT_CAM_FAR_M;
    float fov =
        (v->hfov_deg > 1.0f && v->hfov_deg < 179.0f) ? v->hfov_deg : MT_CAM_HFOV_DEFAULT_DEG;
    float fovx = fov * (APP_PI / 180.0f);
    float fy = 1.0f / tanf(fovx * 0.5f);
    mt_vec3 fwd_local;
    mt_vec3 fwd;
    memset(cam, 0, sizeof(*cam));
    memcpy(cam->view, v->view, sizeof(cam->view));
    cam->proj[0] = fy / aspect;
    cam->proj[5] = fy;
    cam->proj[10] = -(far_m + near_m) / (far_m - near_m);
    cam->proj[11] = -1.0f;
    cam->proj[14] = -2.0f * far_m * near_m / (far_m - near_m);
    cam->fov_deg = fov;
    cam->cam_tilt_deg = rig ? rig->tilt_deg : 0.0f;
    cam->lens_k1 = lens ? lens->k1 : 0.0f;
    cam->lens_k2 = lens ? lens->k2 : 0.0f;
    cam->pos = v->pos;
    fwd_local.x = 0.0f;
    fwd_local.y = 0.0f;
    fwd_local.z = -1.0f;
    mt_quat_rotate_vec3(&fwd, v->rot, fwd_local);
    cam->forward = fwd;
    cam->near_m = near_m;
    cam->far_m = far_m;
    cam->aspect = aspect;
}

/* Контракт T-078: font_rev из fc_osd_get/out.osd -> rr_osd_set_font. */
static const fc_osd_frame *osd_sync(app_ctx *ctx, int gl_ready, int *ok) {
    const fc_osd_frame *ofr;
    const uint8_t *fnt;
    size_t fsz = 0u;
    *ok = 1;
    ofr = fc_osd_get(ctx->sim.fc);
    if (!ofr) {
        ctx->font_loaded = 0;
        return NULL;
    }
    fnt = fc_osd_font(ctx->sim.fc, &fsz);
    if (!fnt || fsz != (size_t)FC_OSD_FONT_BYTES) {
        ctx->font_loaded = 0;
        return NULL;
    }
    if (!ctx->font_loaded || ofr->font_rev != ctx->last_font_rev) {
        if (gl_ready) {
            mt_status st = rr_osd_set_font(fnt, fsz);
            if (st != MT_OK) {
                err_msg("MT-E-RENDER", "rr_osd_set_font failed: %s (%s)",
                        rr_status_string((rr_status)st), rr_last_error());
                *ok = 0;
                return NULL;
            }
        }
        ctx->last_font_rev = ofr->font_rev;
        ctx->font_loaded = 1;
        ctx->font_loads++;
    }
    if (gl_ready) {
        (void)rr_osd_upload(ofr);
        rr_osd_set_invert((uint8_t)((ofr->flags & FC_OSD_FLAG_INVERT) ? 1u : 0u));
    }
    return ofr;
}

static int build_frame(app_ctx *ctx, int width, int height, float dt_s, int gl_ready, int capture,
                       rr_frame_desc *fd) {
    app_sim *s = &ctx->sim;
    app_scene *sc = &ctx->scene;
    mt_cam_vib_in vin;
    mt_cam_view camv;
    const fc_osd_frame *ofr;
    float sim_time_s;
    int osd_ok = 1;
    int i;

    if (width <= 0 || height <= 0)
        return 0;
    sim_time_s = (float)((double)s->tick_count / (double)MT_TICK_HZ);

    memset(&vin, 0, sizeof(vin));
    for (i = 0; i < 4; i++) {
        vin.rpm[i] = s->st.rpm[i];
        vin.motor_cmd[i] = s->st.motor_cmd_applied[i];
    }
    vin.blades = 3;
    vin.contact_flags = s->st.contact_flags;
    vin.armed = (s->fcout.status_flags & FC_STATUS_ARMED) ? 1u : 0u;
    mt_cam_vib_step(&sc->vib, &vin, dt_s);
    mt_cam_build_view(&camv, &sc->lens, &sc->rig, &s->st.pose, &s->st.pose.ang_vel, &sc->vib, 60.0f,
                      width, height);

    memset(&ctx->vl_frame, 0, sizeof(ctx->vl_frame));
    {
        mt_status vst = mt_vl_update(&sc->vl_state, &sc->vl_cfg, &sc->home, &s->st, sc->level,
                                     sim_time_s, dt_s, &ctx->vl_frame);
        if (vst != MT_OK && vst != MT_ERR_CONFIG) {
            err_msg("MT-E-RENDER", "mt_vl_update failed (%d)", (int)vst);
            return 0;
        }
        ctx->last_snr_db = ctx->vl_frame.link.snr_db;
    }

    ofr = osd_sync(ctx, gl_ready, &osd_ok);
    if (!osd_ok)
        return 0;
    if (ofr)
        ctx->osd_frames++;

    memset(fd, 0, sizeof(*fd));
    fd->struct_size = (uint32_t)sizeof(*fd);
    fd->states = &s->st;
    fd->states_prev = NULL;
    fd->state_count = 1;
    fd->alpha = 0.0f;
    fd->osd = (ofr && ctx->font_loaded) ? ofr : NULL;
    build_rr_camera(&fd->cam, &camv, &sc->lens, &sc->rig, width, height);
    fd->level_id = sc->level_id;
    fd->time_of_day = 12.0f;
    fd->time_s = sim_time_s;
    fd->flags = 0u;
    if (fd->osd)
        fd->flags |= RR_FLAG_OSD;
    if (gl_ready && ctx->opt.vsync)
        fd->flags |= RR_FLAG_VSYNC;
    if (fd->osd && ctx->opt.osd_readable)
        fd->flags |= RR_FLAG_OSD_READABLE;
    if (capture)
        fd->flags |= RR_FLAG_CAPTURE;
    fd->viewport[0] = 0u;
    fd->viewport[1] = 0u;
    fd->viewport[2] = 0u;
    fd->viewport[3] = 0u;
    fd->analog = &ctx->vl_frame.analog;
    fd->motion_x = camv.motion_x;
    fd->motion_y = camv.motion_y;
    fd->roll_shear = camv.roll_shear;
    fd->roll_shift_y = camv.roll_shift_y;

    if (!cp_state_finite(&s->st) || !rr_camera_finite(&fd->cam) || !analog_finite(fd->analog) ||
        !f32_finite(camv.motion_x) || !f32_finite(camv.motion_y) || !f32_finite(camv.roll_shear) ||
        !f32_finite(camv.roll_shift_y)) {
        err_msg("MT-E-SIM", "non-finite frame data (nan_count=%d)", (int)s->st.nan_count);
        return 0;
    }
    ctx->last_fc_tick = (uint32_t)s->fc_tick;
    return 1;
}

/* ----------------------------------------------------------- screenshot */

static int save_screenshot(const char *path, int force, int width, int height) {
    int stride = width * 4;
    uint8_t *pixels;
    rr_image img;
    char tmp_path[4096];
    mt_status st;
    pixels = (uint8_t *)malloc((size_t)stride * (size_t)height);
    if (!pixels) {
        err_msg("MT-E-INTERNAL", "out of memory for screenshot %dx%d", width, height);
        return 0;
    }
    memset(&img, 0, sizeof(img));
    img.struct_size = (uint32_t)sizeof(img);
    img.width = width;
    img.height = height;
    img.stride = stride;
    img.format = 0u;
    img.data = pixels;
    img.capacity = (size_t)stride * (size_t)height;
    st = rr_capture(&img);
    if (st != MT_OK) {
        err_msg("MT-E-RENDER", "rr_capture failed: %s (%s)", rr_status_string((rr_status)st),
                rr_last_error());
        free(pixels);
        return 0;
    }
    if (strlen(path) + 5u >= sizeof(tmp_path)) {
        err_msg("MT-E-ARG", "screenshot path too long");
        free(pixels);
        return 0;
    }
    snprintf(tmp_path, sizeof(tmp_path), "%s.tmp", path);
    if (!write_png_rgb(tmp_path, width, height, pixels, stride)) {
        remove(tmp_path);
        err_msg("MT-E-IO-WRITE", "cannot write screenshot %s", path);
        free(pixels);
        return 0;
    }
    if (force)
        remove(path);
    if (rename(tmp_path, path) != 0) {
        remove(tmp_path);
        err_msg("MT-E-IO-WRITE", "cannot replace screenshot %s", path);
        free(pixels);
        return 0;
    }
    free(pixels);
    return 1;
}

/* -------------------------------------------------------------- CLI/help */

static void usage(FILE *out) {
    fprintf(out, "usage: mt_app [--level <file.mtlvl>] [--preset <file|3|5|7>]\n"
                 "              [--width W] [--height H]\n"
                 "              [--frames N] [--headless | --smoke]\n"
                 "              [--screenshot <out.png> [--force]] [--vsync 0|1]\n"
                 "              [--osd-readable] [--throttle-us N] [--help]\n"
                 "  --headless/--smoke: без окна и GL (smoke-проверка сборки "
                 "кадра)\n"
                 "  --frames 0 (по умолчанию в окне): до закрытия окна/Esc\n");
}

static int resolve_preset_path(app_options *o) {
    if (o->preset_path && (strcmp(o->preset_path, "3") == 0 || strcmp(o->preset_path, "5") == 0 ||
                           strcmp(o->preset_path, "7") == 0)) {
        const char *name = NULL;
        if (strcmp(o->preset_path, "3") == 0)
            name = "drone_3_cinewhoop.json";
        if (strcmp(o->preset_path, "5") == 0)
            name = "drone_5_freestyle.json";
        if (strcmp(o->preset_path, "7") == 0)
            name = "drone_7_longrange.json";
        if (snprintf(o->preset_buf, sizeof(o->preset_buf), "%s/%s", MT_PRESETS_DIR, name) >=
            (int)sizeof(o->preset_buf)) {
            return 0;
        }
        o->preset_path = o->preset_buf;
    }
    return 1;
}

/* --------------------------------------------------------------- setup */

static int setup_scene(app_ctx *ctx) {
    const app_options *o = &ctx->opt;
    cp_desc desc;
    char err[256];
    char perr[256];
    mt_status st;
    mt_preset_video_link pvl;
    mt_vl_home home;
    rr_status rst;
    cp_desc desc_sp;
    int have_spawn = 0;

    ctx->level_bytes = slurp_file(o->level_path, &ctx->level_size);
    if (!ctx->level_bytes) {
        err_msg("MT-E-IO-NOTFOUND", "cannot read level %s", o->level_path);
        return 3;
    }
    rst = (rr_status)rr_level_load(ctx->level_bytes, ctx->level_size, &ctx->level);
    if (rst != RR_OK) {
        err_msg("MT-E-FORMAT", "cannot load level %s: %s (%s)", o->level_path,
                rr_status_string(rst), rr_last_error());
        return (rst == RR_ERR_NOMEM) ? 4 : 1;
    }
    if (!file_exists(o->preset_path)) {
        err_msg("MT-E-IO-NOTFOUND", "cannot read preset %s", o->preset_path);
        return 3;
    }
    st = mt_preset_load_file(o->preset_path, &desc, err, sizeof(err));
    if (st != MT_OK) {
        err_msg("MT-E-CONFIG", "cannot load preset %s: %s", o->preset_path, err);
        return 1;
    }
    mt_preset_video_link_default(&pvl);
    st = mt_preset_load_video_link_file(o->preset_path, &pvl, perr, sizeof(perr));
    if (st != MT_OK) {
        err_msg("MT-E-CONFIG", "cannot load video_link from %s: %s", o->preset_path, perr);
        return 1;
    }

    /* Дом пилота = точка спавна уровня (OQ-1); дрон спавнится там же. */
    memset(&home, 0, sizeof(home));
    if (mt_vl_home_from_mtlvl(ctx->level_bytes, ctx->level_size, MT_VL_SPAWN_ANY, &home) == MT_OK) {
        have_spawn = 1;
    }
    if (have_spawn) {
        desc_sp = desc;
        desc_sp.spawn_pos = home.pos;
        desc_sp.spawn_rot = home.rot;
        if (cp_validate(&desc_sp, err, sizeof(err)) == MT_OK) {
            desc = desc_sp;
        } else {
            have_spawn = 0;
        }
    }
    if (!have_spawn) {
        if (mt_vl_home_from_cp_desc(&desc, &home) != MT_OK) {
            err_msg("MT-E-CONFIG", "cannot determine pilot home/spawn");
            return 1;
        }
    }

    ctx->desc = desc;
    ctx->scene.pvl = pvl;
    ctx->scene.home = home;
    ctx->sim.world = cp_create(&ctx->desc, NULL);
    if (!ctx->sim.world) {
        err_msg("MT-E-CONFIG", "cp_create failed (preset/level config)");
        return 1;
    }
    cp_reset(ctx->sim.world, &ctx->desc, ctx->desc.master_seed);
    return 0;
}

int main(int argc, char **argv) {
    app_ctx ctx;
    app_options *o;
    int rc = 1;
    int i;
    int platform_up = 0;
    int win_up = 0;
    int gl_up = 0;
    int rr_up = 0;
    int bind_up = 0;
    mt_app_window *win = NULL;
    mt_app_gl *gl = NULL;
    rr_gl_api api;
    rr_status rst;
    rr_config cfg;
    mt_status st;
    fc_config fcfg;
    char ferr[256];
    int vsync_eff = 0;

    memset(&ctx, 0, sizeof(ctx));
    o = &ctx.opt;
    o->level_path = MT_DEFAULT_LEVEL;
    o->preset_path = MT_DEFAULT_PRESET;
    o->frames = 0;
    o->frames_set = 0;
    o->width = 1280;
    o->height = 720;
    o->vsync = 1;
    o->osd_readable = 0;
    o->throttle_us = MT_APP_DEFAULT_THROTTLE_US;

    for (i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (strcmp(a, "--help") == 0 || strcmp(a, "-h") == 0) {
            usage(stdout);
            return 0;
        } else if (strcmp(a, "--headless") == 0) {
            o->headless = 1;
        } else if (strcmp(a, "--smoke") == 0) {
            o->smoke = 1;
            o->headless = 1;
        } else if (strcmp(a, "--level") == 0 && i + 1 < argc) {
            o->level_path = argv[++i];
        } else if (strcmp(a, "--preset") == 0 && i + 1 < argc) {
            o->preset_path = argv[++i];
        } else if (strcmp(a, "--width") == 0 && i + 1 < argc) {
            if (!parse_int_arg(argv[++i], 1, APP_MAX_DIM, &o->width)) {
                err_msg("MT-E-ARG", "--width expects 1..%d", APP_MAX_DIM);
                return 1;
            }
        } else if (strcmp(a, "--height") == 0 && i + 1 < argc) {
            if (!parse_int_arg(argv[++i], 1, APP_MAX_DIM, &o->height)) {
                err_msg("MT-E-ARG", "--height expects 1..%d", APP_MAX_DIM);
                return 1;
            }
        } else if (strcmp(a, "--frames") == 0 && i + 1 < argc) {
            if (!parse_int_arg(argv[++i], 0, 10000000, &o->frames)) {
                err_msg("MT-E-ARG", "--frames expects 0..10000000");
                return 1;
            }
            o->frames_set = 1;
        } else if (strcmp(a, "--screenshot") == 0 && i + 1 < argc) {
            o->screenshot_path = argv[++i];
        } else if (strcmp(a, "--force") == 0) {
            o->force = 1;
        } else if (strcmp(a, "--vsync") == 0 && i + 1 < argc) {
            if (!parse_int_arg(argv[++i], 0, 1, &o->vsync)) {
                err_msg("MT-E-ARG", "--vsync expects 0 or 1");
                return 1;
            }
        } else if (strcmp(a, "--osd-readable") == 0) {
            o->osd_readable = 1;
        } else if (strcmp(a, "--throttle-us") == 0 && i + 1 < argc) {
            if (!parse_int_arg(argv[++i], 1000, 2000, &o->throttle_us)) {
                err_msg("MT-E-ARG", "--throttle-us expects 1000..2000");
                return 1;
            }
        } else {
            err_msg("MT-E-ARG", "unknown or incomplete argument: %s", a);
            return 1;
        }
    }
    if (!resolve_preset_path(o)) {
        err_msg("MT-E-ARG", "preset path too long");
        return 1;
    }
    if ((uint64_t)(uint32_t)o->width * (uint64_t)(uint32_t)o->height > (uint64_t)APP_MAX_PIXELS) {
        err_msg("MT-E-ARG", "image %dx%d exceeds limit (%u pixels)", o->width, o->height,
                (unsigned)APP_MAX_PIXELS);
        return 1;
    }
    if (o->headless && !o->frames_set)
        o->frames = 60;
    if (o->headless && o->frames <= 0) {
        err_msg("MT-E-ARG", "--headless requires --frames >= 1");
        return 1;
    }
    if (o->screenshot_path) {
        if (o->headless) {
            err_msg("MT-E-ARG", "--screenshot requires a window/GL run");
            return 1;
        }
        if (!o->frames_set || o->frames <= 0) {
            err_msg("MT-E-ARG", "--screenshot requires --frames N (N > 0)");
            return 1;
        }
        if (!o->force && file_exists(o->screenshot_path)) {
            err_msg("MT-E-IO-EXISTS", "%s exists (use --force)", o->screenshot_path);
            return 3;
        }
    }

    mt_fp_env_init();
    rc = setup_scene(&ctx);
    if (rc != 0)
        goto done;

    {
        fc_ctx *fcx;
        mt_sim_fc_default_config(&ctx.desc, ctx.desc.master_seed, &fcfg);
        fcfg.osd.mode = (uint8_t)FC_OSD_MODE_MAX7456;
        fcfg.osd.cols = (uint8_t)FC_OSD_COLS;
        fcfg.osd.rows = (uint8_t)FC_OSD_ROWS;
        fcfg.osd.video_system = (uint8_t)FC_VIDEO_PAL;
        fcfg.osd.framerate_hz = 12u;
        fcfg.osd.invert = 0u;
        fcfg.osd.los = 0u;
        if (fc_validate_config(&fcfg, ferr, sizeof(ferr)) < 0) {
            err_msg("MT-E-CONFIG", "fc_validate_config failed: %s", ferr);
            rc = 1;
            goto done;
        }
        fcx = fc_create(&fcfg, NULL);
        if (!fcx) {
            err_msg("MT-E-INTERNAL", "fc_create failed");
            rc = 4;
            goto done;
        }
        ctx.sim.fc = fcx;
        cp_get_state(ctx.sim.world, &ctx.sim.st);
        memset(&ctx.sim.fcout, 0, sizeof(ctx.sim.fcout));
        ctx.sim.have_out = 0;
        ctx.sim.fc_tick = 0u;
        ctx.sim.tick_count = 0u;
        ctx.sim.nan_count = 0u;
    }

    mt_lens_default(&ctx.scene.lens);
    {
        char lerr[128];
        (void)mt_lens_solve(&ctx.scene.lens, lerr, sizeof(lerr));
    }
    memset(&ctx.scene.rig, 0, sizeof(ctx.scene.rig));
    ctx.scene.rig.tilt_deg = MT_CAM_TILT_DEFAULT_DEG;
    ctx.scene.rig.shutter_s = 1.0f / 120.0f;
    ctx.scene.rig.readout_s = 1.0f / 90.0f;
    ctx.scene.rig.vib_gain = 0.5f;
    mt_cam_vib_init(&ctx.scene.vib);
    mt_vl_config_default(&ctx.scene.vl_cfg);
    mt_vl_config_apply_preset(&ctx.scene.vl_cfg, &ctx.scene.pvl);
    ctx.scene.vl_cfg.feature_mask = mt_post_feature_mask(MT_POST_MEDIUM);
    mt_vl_state_init(&ctx.scene.vl_state);
    ctx.scene.level = ctx.level;
    ctx.scene.level_id = 0u;
    ctx.last_font_rev = 0xFFFFFFFFu;
    ctx.font_loaded = 0;

    /* Один тик до первого кадра: инициализирует выход FC/OSD-кадр. */
    sim_step_tick(&ctx, (uint16_t)o->throttle_us);

    if (o->headless) {
        int target = o->frames;
        uint64_t acc = 0u;
        int f;
        for (f = 0; f < target; f++) {
            uint64_t steps;
            uint64_t k;
            rr_frame_desc fd;
            acc += APP_FRAME_NS_DEFAULT;
            steps = acc / APP_TICK_NS;
            acc %= APP_TICK_NS;
            if (steps > APP_MAX_STEPS_PER_FRAME)
                steps = APP_MAX_STEPS_PER_FRAME;
            for (k = 0; k < steps; k++) {
                sim_step_tick(&ctx, (uint16_t)o->throttle_us);
            }
            if (!build_frame(&ctx, o->width, o->height, 1.0f / 60.0f, 0, 0, &fd)) {
                rc = 1;
                goto done;
            }
        }
        printf("mt_app: OK mode=headless level=%s preset=%s width=%d height=%d "
               "frames=%d ticks=%llu sim_time_s=%.3f cp_hash=0x%016llx "
               "fc_hash=0x%016llx snr_db=%.2f osd_font_rev=%u osd_font_loads=%u "
               "osd=%d nan=%u\n",
               o->level_path, o->preset_path, o->width, o->height, target,
               (unsigned long long)ctx.sim.tick_count,
               (double)ctx.sim.tick_count / (double)MT_TICK_HZ,
               (unsigned long long)cp_state_hash(ctx.sim.world),
               (unsigned long long)fc_state_hash(ctx.sim.fc), (double)ctx.last_snr_db,
               (unsigned)ctx.last_font_rev, (unsigned)ctx.font_loads, ctx.font_loaded ? 1 : 0,
               (unsigned)ctx.sim.nan_count);
        rc = 0;
        goto done;
    }

    /* ---------------------------------------------------- window/GL path */
    if (!mt_app_sdl_available()) {
        const char *werr = mt_app_window_error();
        err_msg("MT-E-GL-UNAVAILABLE", "%s",
                (werr && werr[0]) ? werr : "SDL3 is not built (use --headless)");
        rc = 2;
        goto done;
    }
    st = mt_app_sdl_init();
    if (st != MT_OK) {
        err_msg("MT-E-GL-UNAVAILABLE", "SDL init failed: %s", mt_app_window_error());
        rc = 2;
        goto done;
    }
    platform_up = 1;
    st = mt_app_window_create("FuckPV", o->width, o->height, &win);
    if (st != MT_OK) {
        err_msg("MT-E-GL-UNAVAILABLE", "window create failed: %s", mt_app_window_error());
        rc = 2;
        goto done;
    }
    win_up = 1;
    {
        int dw = 0;
        int dh = 0;
        mt_app_window_drawable_size(win, &dw, &dh);
        if (dw <= 0 || dh <= 0) {
            err_msg("MT-E-GL-UNAVAILABLE", "window drawable size is %dx%d", dw, dh);
            rc = 2;
            goto done;
        }
        o->width = dw;
        o->height = dh;
    }
    st = mt_app_gl_create(win, 2, 1, o->vsync, &gl);
    if (st != MT_OK) {
        err_msg("MT-E-GL-UNAVAILABLE", "GL context failed: %s", mt_app_window_error());
        rc = 2;
        goto done;
    }
    gl_up = 1;
    vsync_eff = mt_app_gl_vsync(gl);
    if (o->vsync && !vsync_eff) {
        fprintf(stderr, "warning: VSync requested but SDL_GL_SetSwapInterval failed "
                        "(continuing without VSync)\n");
    }
    rst = rr_gl_api_load(&api);
    if (rst != RR_OK) {
        err_msg("MT-E-GL-UNAVAILABLE", "GL API load failed: %s (%s)", rr_status_string(rst),
                rr_last_error());
        rc = (rst == RR_ERR_UNSUPPORTED || rst == RR_ERR_GL) ? 2 : 4;
        goto done;
    }
    printf("GL_VENDOR=%s\n",
           api.get_string(RR_GL_VENDOR) ? api.get_string(RR_GL_VENDOR) : "(null)");
    printf("GL_RENDERER=%s\n",
           api.get_string(RR_GL_RENDERER) ? api.get_string(RR_GL_RENDERER) : "(null)");
    printf("GL_VERSION=%s\n",
           api.get_string(RR_GL_VERSION) ? api.get_string(RR_GL_VERSION) : "(null)");
    printf("GLSL=%s\n", api.get_string(RR_GL_SHADING_LANGUAGE_VERSION)
                            ? api.get_string(RR_GL_SHADING_LANGUAGE_VERSION)
                            : "(null)");
    rst = rr__core_bind_gl(&api);
    if (rst != RR_OK) {
        err_msg("MT-E-INTERNAL", "rr__core_bind_gl failed: %s (%s)", rr_status_string(rst),
                rr_last_error());
        rc = 4;
        goto done;
    }
    bind_up = 1;
    memset(&cfg, 0, sizeof(cfg));
    cfg.struct_size = (uint32_t)sizeof(cfg);
    cfg.window = NULL;
    cfg.gl = NULL;
    cfg.dialect = RR_SHADER_GLSL120;
    cfg.quality = RR_QUALITY_MEDIUM;
    cfg.flags = 0u;
    cfg.width = o->width;
    cfg.height = o->height;
    cfg.internal_scale_pct = 100;
    cfg.alloc = NULL;
    st = rr_init(&cfg);
    if (st != MT_OK) {
        err_msg("MT-E-RENDER", "rr_init failed: %s (%s)", rr_status_string((rr_status)st),
                rr_last_error());
        rc = 1;
        goto done;
    }
    rr_up = 1;
    st = rr_upload_level(ctx.level);
    if (st != MT_OK) {
        err_msg("MT-E-RENDER", "rr_upload_level failed: %s (%s)", rr_status_string((rr_status)st),
                rr_last_error());
        rc = 1;
        goto done;
    }
    ctx.scene.level_id = rr_level_id();
    if (ctx.scene.level_id == 0u) {
        err_msg("MT-E-RENDER", "rr_level_id returned 0 after upload");
        rc = 1;
        goto done;
    }
    st = rr_osd_set_mode(RR_OSD_SD);
    if (st != MT_OK) {
        err_msg("MT-E-RENDER", "rr_osd_set_mode failed: %s (%s)", rr_status_string((rr_status)st),
                rr_last_error());
        rc = 1;
        goto done;
    }
    rr_osd_set_layout(0.0f, 0.0f, (float)MT_FPV_RASTER_W / (float)FC_OSD_COLS,
                      (float)MT_FPV_RASTER_H / (float)FC_OSD_ROWS);
    rr_osd_set_palette(0xFFFAF5F2u, 0xE6140E0Bu, 0xB3BDA79Au);
    rr_osd_set_enabled(1u);

    {
        int target = o->frames;
        int target_set = o->frames_set;
        uint32_t rendered = 0u;
        uint64_t acc_ns = 0u;
        uint64_t last_ns = mt_app_now_ns();
        uint64_t first_ns = 0u;
        uint64_t last_frame_ns = 0u;
        int paused_focus = 0;
        int minimized = 0;
        int width = o->width;
        int height = o->height;
        int need_capture = 0;

        for (;;) {
            mt_app_events ev;
            uint64_t now;
            uint64_t dt_ns;
            uint64_t steps;
            uint64_t k;
            rr_frame_desc fd;
            float dt_s;
            int is_capture;

            mt_app_window_poll(win, &ev);
            if (ev.quit || ev.key_escape)
                break;
            if (ev.focus_lost)
                paused_focus = 1;
            if (ev.focus_gained) {
                paused_focus = 0;
                acc_ns = 0u;
                last_ns = mt_app_now_ns();
            }
            if (ev.minimized)
                minimized = 1;
            if (ev.restored)
                minimized = 0;
            if (ev.resize) {
                int dw = 0;
                int dh = 0;
                mt_app_window_drawable_size(win, &dw, &dh);
                if (dw > 0 && dh > 0 && (dw != width || dh != height)) {
                    st = rr_resize(dw, dh);
                    if (st != MT_OK) {
                        err_msg("MT-E-RENDER", "rr_resize %dx%d failed: %s (%s)", dw, dh,
                                rr_status_string((rr_status)st), rr_last_error());
                        rc = 1;
                        goto done;
                    }
                    width = dw;
                    height = dh;
                }
            }
            now = mt_app_now_ns();
            dt_ns = (now > last_ns) ? (now - last_ns) : 0u;
            last_ns = now;
            if (dt_ns > 250000000ull)
                dt_ns = 250000000ull;
            if (paused_focus) {
                dt_ns = 0u;
                acc_ns = 0u;
            }
            if (minimized) {
                mt_app_sleep_ms(10u);
                continue;
            }
            acc_ns += dt_ns;
            steps = acc_ns / APP_TICK_NS;
            if (steps > APP_MAX_STEPS_PER_FRAME) {
                steps = APP_MAX_STEPS_PER_FRAME;
                acc_ns = 0u;
            } else {
                acc_ns -= steps * APP_TICK_NS;
            }
            for (k = 0; k < steps; k++) {
                sim_step_tick(&ctx, (uint16_t)o->throttle_us);
            }
            dt_s = (float)((double)dt_ns / 1000000000.0);
            is_capture = (o->screenshot_path && target_set && target > 0 &&
                          rendered + 1u == (uint32_t)target);
            if (!build_frame(&ctx, width, height, dt_s, 1, is_capture, &fd)) {
                rc = 1;
                goto done;
            }
            st = rr_render_frame(&fd);
            if (st != MT_OK) {
                err_msg("MT-E-RENDER", "rr_render_frame failed: %s (%s)",
                        rr_status_string((rr_status)st), rr_last_error());
                rc = 1;
                goto done;
            }
            if (is_capture)
                need_capture = 1;
            if (need_capture && o->screenshot_path) {
                if (!save_screenshot(o->screenshot_path, o->force, width, height)) {
                    rc = 1;
                    goto done;
                }
                need_capture = 0;
                printf("mt_app: SCREENSHOT path=%s width=%d height=%d\n", o->screenshot_path, width,
                       height);
            }
            mt_app_gl_swap(gl);
            rendered++;
            if (rendered == 1u)
                first_ns = now;
            last_frame_ns = mt_app_now_ns();
            if (target_set && target > 0 && rendered >= (uint32_t)target) {
                break;
            }
        }
        memset(&ctx.stats, 0, sizeof(ctx.stats));
        ctx.stats.struct_size = (uint32_t)sizeof(ctx.stats);
        rr_get_stats(&ctx.stats);
        {
            double elapsed_s = (last_frame_ns > first_ns && rendered > 1u)
                                   ? (double)(last_frame_ns - first_ns) / 1e9
                                   : 0.0;
            double fps = (elapsed_s > 0.0) ? (double)(rendered - 1u) / elapsed_s : 0.0;
            double ms = (rendered > 1u && elapsed_s > 0.0)
                            ? elapsed_s * 1000.0 / (double)(rendered - 1u)
                            : 0.0;
            printf("mt_app: OK mode=window level=%s preset=%s width=%d "
                   "height=%d frames=%u ticks=%llu sim_time_s=%.3f "
                   "cp_hash=0x%016llx fc_hash=0x%016llx snr_db=%.2f "
                   "osd_font_rev=%u osd_font_loads=%u osd=%d nan=%u "
                   "vsync=%d draw_calls=%u triangles=%u vram_kb=%u fps=%.2f "
                   "frame_ms=%.3f\n",
                   o->level_path, o->preset_path, width, height, (unsigned)rendered,
                   (unsigned long long)ctx.sim.tick_count,
                   (double)ctx.sim.tick_count / (double)MT_TICK_HZ,
                   (unsigned long long)cp_state_hash(ctx.sim.world),
                   (unsigned long long)fc_state_hash(ctx.sim.fc), (double)ctx.last_snr_db,
                   (unsigned)ctx.last_font_rev, (unsigned)ctx.font_loads, ctx.font_loaded ? 1 : 0,
                   (unsigned)ctx.sim.nan_count, vsync_eff, (unsigned)ctx.stats.draw_calls,
                   (unsigned)ctx.stats.triangles, (unsigned)ctx.stats.vram_estimate_kb, fps, ms);
        }
    }
    rc = 0;

done:
    if (rr_up)
        rr_shutdown();
    if (bind_up)
        rr__core_unbind_gl();
    if (gl_up)
        mt_app_gl_destroy(gl);
    if (win_up)
        mt_app_window_destroy(win);
    if (platform_up)
        mt_app_sdl_shutdown();
    if (ctx.sim.fc)
        fc_destroy(ctx.sim.fc);
    if (ctx.sim.world)
        cp_destroy(ctx.sim.world);
    if (ctx.level)
        rr_level_free(ctx.level);
    free(ctx.level_bytes);
    return rc;
}
