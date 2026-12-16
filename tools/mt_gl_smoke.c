/* mt_gl_smoke.c — real-headless GL 2.1 smoke/bench CLI for render_retro
 * (T-032, T-035).
 *
 * Usage:
 *   mt_gl_smoke --level <file.mtlvl> --out <out.png>
 *               [--width W] [--height H]
 *               [--camera start|preview|x,y,z,yaw,pitch[,fov]]
 *               [--bench N] [--force]
 *
 * Brings up the minimal mt_platform hidden window + GL context, loads the
 * real rr_gl_api table, binds it via rr__core_bind_gl, initializes rr_init
 * (GLSL 120), uploads the level, renders one RR_FLAG_CAPTURE|RR_FLAG_NO_POST
 * frame, reads the frame back with rr_capture (RGBA8, top row first), prints
 * GL_VENDOR/GL_RENDERER/GL_VERSION and stats, and writes a deterministic
 * 8-bit RGB PNG using its own stdlib encoder.
 *
 * With --bench N: after upload, renders 3 warmup frames and N timed frames
 * (RR_FLAG_NO_POST; the last one also sets RR_FLAG_CAPTURE), synchronizes the
 * GPU with glFinish, measures wall-clock total time, prints a BENCH line with
 * ms/frame, FPS and stats, then captures and writes the final frame once
 * (capture/PNG are excluded from the timing). Without --bench the output and
 * behaviour are unchanged.
 *
 * Exit codes: 0 ok; 1 arguments/format/render errors; 2 no GL context or
 * GL < 2.1 (smoke skip); 3 IO/output exists; 4 internal.
 */
#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif
#include "mt_api/mt_platform.h"
#include "mt_api/render_retro.h"
#include "rr_core.h"
#include "rr_gl_loader.h"
#include "rr_level_internal.h"

#include <math.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <time.h>
#endif

/* Private hooks implemented by mt_platform (src/platform/mt_platform.c). */
const char* mt__platform_gl_error(void);
void* mt__platform_gl_proc(const char* name);

/* ------------------------------------------------------------- wall clock */

static uint64_t bench_now_ns(void) {
#if defined(_WIN32)
    static LARGE_INTEGER freq;
    LARGE_INTEGER c;
    uint64_t q;
    uint64_t r;
    if (freq.QuadPart == 0) {
        if (!QueryPerformanceFrequency(&freq) || freq.QuadPart <= 0) {
            return 0u;
        }
    }
    if (!QueryPerformanceCounter(&c) || c.QuadPart < 0) return 0u;
    q = (uint64_t)c.QuadPart / (uint64_t)freq.QuadPart;
    r = (uint64_t)c.QuadPart % (uint64_t)freq.QuadPart;
    return q * 1000000000ull + (r * 1000000000ull) / (uint64_t)freq.QuadPart;
#else
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) return 0u;
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
#endif
}

typedef void (*gl_finish_fn)(void);

static gl_finish_fn load_gl_finish(void) {
    gl_finish_fn fn = NULL;
    void* p = mt__platform_gl_proc("glFinish");
    if (p) {
        memset(&fn, 0, sizeof(fn));
        memcpy(&fn, &p, sizeof(fn) < sizeof(p) ? sizeof(fn) : sizeof(p));
    }
    return fn;
}

#define MT_SMOKE_MAX_PIXELS 3686400u
#define MT_SMOKE_MAX_DIM    4096
#define MT_SMOKE_PI         3.14159265358979323846f

static void err_msg(const char* tag, const char* fmt, ...) {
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

static int vec3_finite(const float v[3]) {
    return f32_finite(v[0]) && f32_finite(v[1]) && f32_finite(v[2]);
}

static void vec3_norm(float v[3]) {
    float len2 = v[0] * v[0] + v[1] * v[1] + v[2] * v[2];
    if (len2 > 1e-20f) {
        float inv = 1.0f / sqrtf(len2);
        v[0] *= inv;
        v[1] *= inv;
        v[2] *= inv;
    }
}

static void quat_rot(float qx, float qy, float qz, float qw,
                     float vx, float vy, float vz,
                     float* ox, float* oy, float* oz) {
    float tx = 2.0f * (qy * vz - qz * vy);
    float ty = 2.0f * (qz * vx - qx * vz);
    float tz = 2.0f * (qx * vy - qy * vx);
    *ox = vx + qw * tx + (qy * tz - qz * ty);
    *oy = vy + qw * ty + (qz * tx - qx * tz);
    *oz = vz + qw * tz + (qx * ty - qy * tx);
}

/* --------------------------------------------------------------- PNG writer */

static uint32_t crc32_update(uint32_t crc, const uint8_t* data, size_t len) {
    crc = ~crc;
    for (size_t i = 0; i < len; i++) {
        crc ^= (uint32_t)data[i];
        for (int k = 0; k < 8; k++) {
            uint32_t mask = (uint32_t)(-(int32_t)(crc & 1u));
            crc = (crc >> 1) ^ (0xEDB88320u & mask);
        }
    }
    return ~crc;
}

static uint32_t adler32_update(uint32_t adler, const uint8_t* data,
                               size_t len) {
    uint32_t a = adler & 0xFFFFu;
    uint32_t b = (adler >> 16) & 0xFFFFu;
    for (size_t i = 0; i < len; i++) {
        a += data[i];
        if (a >= 65521u) a -= 65521u;
        b += a;
        if (b >= 65521u) b -= 65521u;
    }
    return (b << 16) | a;
}

static void put_be32(uint8_t* p, uint32_t v) {
    p[0] = (uint8_t)((v >> 24) & 0xFFu);
    p[1] = (uint8_t)((v >> 16) & 0xFFu);
    p[2] = (uint8_t)((v >> 8) & 0xFFu);
    p[3] = (uint8_t)(v & 0xFFu);
}

static int fwrite_chunk(FILE* f, const char* tag, const uint8_t* data,
                        size_t len) {
    uint8_t len_be[4];
    uint8_t crc_be[4];
    uint32_t crc;
    put_be32(len_be, (uint32_t)len);
    crc = crc32_update(0u, (const uint8_t*)tag, 4u);
    if (data && len > 0u) crc = crc32_update(crc, data, len);
    put_be32(crc_be, crc);
    if (fwrite(len_be, 1u, 4u, f) != 4u) return 0;
    if (fwrite(tag, 1u, 4u, f) != 4u) return 0;
    if (len > 0u && data && fwrite(data, 1u, len, f) != len) return 0;
    if (fwrite(crc_be, 1u, 4u, f) != 4u) return 0;
    return 1;
}

static int write_png_rgb(const char* path, int width, int height,
                         const uint8_t* rgba, int stride) {
    size_t row_bytes = (size_t)width * 3u;
    size_t raw_len = (size_t)height * (row_bytes + 1u);
    uint8_t* raw = (uint8_t*)malloc(raw_len ? raw_len : 1u);
    uint8_t* z;
    size_t max_blocks;
    size_t zlen;
    size_t zp = 0;
    size_t off = 0;
    uint32_t adler;
    FILE* f;
    static const uint8_t sig[8] = { 0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A,
                                    0x0A };
    uint8_t ihdr[13];
    int ok;
    if (!raw) return 0;
    for (int y = 0; y < height; y++) {
        uint8_t* dst = raw + (size_t)y * (row_bytes + 1u);
        const uint8_t* src = rgba + (size_t)y * (size_t)stride;
        dst[0] = 0u;
        for (int x = 0; x < width; x++) {
            dst[1 + (size_t)x * 3u + 0u] = src[(size_t)x * 4u + 0u];
            dst[1 + (size_t)x * 3u + 1u] = src[(size_t)x * 4u + 1u];
            dst[1 + (size_t)x * 3u + 2u] = src[(size_t)x * 4u + 2u];
        }
    }
    max_blocks = (raw_len + 65534u) / 65535u;
    zlen = 2u + max_blocks * 5u + raw_len + 4u;
    z = (uint8_t*)malloc(zlen ? zlen : 1u);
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
        if (chunk > 65535u) chunk = 65535u;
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
    adler = adler32_update(1u, raw, raw_len);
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
    put_be32(ihdr + 0, (uint32_t)width);
    put_be32(ihdr + 4, (uint32_t)height);
    ihdr[8] = 8u;
    ihdr[9] = 2u;
    ihdr[10] = 0u;
    ihdr[11] = 0u;
    ihdr[12] = 0u;
    ok = fwrite(sig, 1u, 8u, f) == 8u;
    ok = ok && fwrite_chunk(f, "IHDR", ihdr, sizeof(ihdr));
    ok = ok && fwrite_chunk(f, "IDAT", z, zp);
    ok = ok && fwrite_chunk(f, "IEND", NULL, 0u);
    if (fclose(f) != 0) ok = 0;
    free(z);
    return ok;
}

/* ------------------------------------------------------------- camera parse */

typedef struct {
    float pos[3];
    float forward[3];
    float fov_deg;
} cam_spec;

static int build_rr_camera(const cam_spec* cs, int width, int height,
                           rr_camera* cam) {
    float f[3] = { cs->forward[0], cs->forward[1], cs->forward[2] };
    float up[3] = { 0.0f, 1.0f, 0.0f };
    float s[3];
    float slen2;
    float u[3];
    float aspect;
    float fovx;
    float fy;
    const float near_m = 0.05f;
    const float far_m = 400.0f;
    vec3_norm(f);
    if (f[0] == 0.0f && f[1] == 0.0f && f[2] == 0.0f) return 0;
    s[0] = f[1] * up[2] - f[2] * up[1];
    s[1] = f[2] * up[0] - f[0] * up[2];
    s[2] = f[0] * up[1] - f[1] * up[0];
    slen2 = s[0] * s[0] + s[1] * s[1] + s[2] * s[2];
    if (slen2 < 1e-12f) {
        up[0] = 0.0f;
        up[1] = 0.0f;
        up[2] = 1.0f;
        s[0] = f[1] * up[2] - f[2] * up[1];
        s[1] = f[2] * up[0] - f[0] * up[2];
        s[2] = f[0] * up[1] - f[1] * up[0];
    }
    vec3_norm(s);
    u[0] = s[1] * f[2] - s[2] * f[1];
    u[1] = s[2] * f[0] - s[0] * f[2];
    u[2] = s[0] * f[1] - s[1] * f[0];
    memset(cam, 0, sizeof(*cam));
    cam->view[0] = s[0];
    cam->view[4] = s[1];
    cam->view[8] = s[2];
    cam->view[12] = -(s[0] * cs->pos[0] + s[1] * cs->pos[1] +
                      s[2] * cs->pos[2]);
    cam->view[1] = u[0];
    cam->view[5] = u[1];
    cam->view[9] = u[2];
    cam->view[13] = -(u[0] * cs->pos[0] + u[1] * cs->pos[1] +
                      u[2] * cs->pos[2]);
    cam->view[2] = -f[0];
    cam->view[6] = -f[1];
    cam->view[10] = -f[2];
    cam->view[14] = f[0] * cs->pos[0] + f[1] * cs->pos[1] +
                    f[2] * cs->pos[2];
    cam->view[15] = 1.0f;
    aspect = (height > 0) ? (float)width / (float)height : 1.0f;
    fovx = cs->fov_deg * (MT_SMOKE_PI / 180.0f);
    fy = 1.0f / tanf(fovx * 0.5f);
    cam->proj[0] = fy / aspect;
    cam->proj[5] = fy;
    cam->proj[10] = -(far_m + near_m) / (far_m - near_m);
    cam->proj[11] = -1.0f;
    cam->proj[14] = -2.0f * far_m * near_m / (far_m - near_m);
    cam->fov_deg = cs->fov_deg;
    cam->cam_tilt_deg = 0.0f;
    cam->lens_k1 = 0.0f;
    cam->lens_k2 = 0.0f;
    cam->pos.x = cs->pos[0];
    cam->pos.y = cs->pos[1];
    cam->pos.z = cs->pos[2];
    cam->forward.x = f[0];
    cam->forward.y = f[1];
    cam->forward.z = f[2];
    cam->near_m = near_m;
    cam->far_m = far_m;
    cam->aspect = aspect;
    return 1;
}

static int parse_float_token(const char** pp, float* out) {
    const char* p = *pp;
    char* end = NULL;
    float v;
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
    v = strtof(p, &end);
    if (end == p || !f32_finite(v)) return 0;
    *out = v;
    *pp = end;
    return 1;
}

static int parse_numeric_camera(const char* s, cam_spec* cs) {
    float vals[6];
    int n = 0;
    const char* p = s;
    float yaw;
    float pitch;
    float fov;
    float cp;
    while (n < 6) {
        if (!parse_float_token(&p, &vals[n])) return 0;
        n++;
        while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
        if (*p == ',') {
            p++;
            continue;
        }
        break;
    }
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
    if (*p != '\0') return 0;
    if (n != 5 && n != 6) return 0;
    yaw = vals[3] * (MT_SMOKE_PI / 180.0f);
    pitch = vals[4] * (MT_SMOKE_PI / 180.0f);
    fov = (n == 6) ? vals[5] : 120.0f;
    if (!(fov > 1.0f && fov < 179.0f)) return 0;
    cp = cosf(pitch);
    cs->pos[0] = vals[0];
    cs->pos[1] = vals[1];
    cs->pos[2] = vals[2];
    cs->forward[0] = sinf(yaw) * cp;
    cs->forward[1] = sinf(pitch);
    cs->forward[2] = -cosf(yaw) * cp;
    cs->fov_deg = fov;
    return vec3_finite(cs->pos) && vec3_finite(cs->forward);
}

static int spawn_camera(const rr_level_gpu* lvl, cam_spec* cs) {
    const rr_sec* spwn = rr__find_section(lvl, "SPWN");
    const uint8_t* img = lvl->image;
    uint32_t chosen = 0;
    int found = 0;
    const uint8_t* p;
    float pos[3];
    float q[4];
    float len2;
    float fwd[3] = { 0.0f, 0.0f, -1.0f };
    if (!spwn || spwn->count == 0u) return 0;
    for (uint32_t i = 0; i < spwn->count; i++) {
        const uint8_t* e = img + (size_t)(spwn->offset + 64ull * (uint64_t)i);
        uint32_t kind = rr__rd_u32(e + 4);
        if (kind == 0u) {
            chosen = i;
            found = 1;
            break;
        }
    }
    if (!found) chosen = 0u;
    p = img + (size_t)(spwn->offset + 64ull * (uint64_t)chosen);
    pos[0] = rr__rd_f32(p + 8);
    pos[1] = rr__rd_f32(p + 12);
    pos[2] = rr__rd_f32(p + 16);
    q[0] = rr__rd_f32(p + 20);
    q[1] = rr__rd_f32(p + 24);
    q[2] = rr__rd_f32(p + 28);
    q[3] = rr__rd_f32(p + 32);
    len2 = q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3];
    if (len2 > 1e-12f) {
        quat_rot(q[0], q[1], q[2], q[3], 0.0f, 0.0f, -1.0f,
                 &fwd[0], &fwd[1], &fwd[2]);
    }
    cs->pos[0] = pos[0];
    cs->pos[1] = pos[1];
    cs->pos[2] = pos[2];
    cs->forward[0] = fwd[0];
    cs->forward[1] = fwd[1];
    cs->forward[2] = fwd[2];
    vec3_norm(cs->forward);
    cs->fov_deg = 120.0f;
    return vec3_finite(cs->pos) && vec3_finite(cs->forward);
}

static void fallback_camera(const rr_level_gpu* lvl, cam_spec* cs) {
    rr_level_info info;
    float cx;
    float cy;
    float cz;
    memset(&info, 0, sizeof(info));
    info.struct_size = (uint32_t)sizeof(info);
    if (rr_level_info_get(lvl, &info) != (mt_status)RR_OK) {
        memset(&info, 0, sizeof(info));
    }
    cx = (info.bounds_min[0] + info.bounds_max[0]) * 0.5f;
    cy = (info.bounds_min[1] + info.bounds_max[1]) * 0.5f;
    cz = info.bounds_max[2] + 5.0f;
    if (!f32_finite(cx) || !f32_finite(cy) || !f32_finite(cz)) {
        cx = 0.0f;
        cy = 0.0f;
        cz = 5.0f;
    }
    cs->pos[0] = cx;
    cs->pos[1] = cy;
    cs->pos[2] = cz;
    cs->forward[0] = 0.0f;
    cs->forward[1] = 0.0f;
    cs->forward[2] = -1.0f;
    cs->fov_deg = 120.0f;
}

static uint8_t* slurp_file(const char* path, size_t* out_len) {
    FILE* f = fopen(path, "rb");
    long sz;
    uint8_t* buf;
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
    buf = (uint8_t*)malloc((size_t)sz + 1u);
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

static int parse_u32_arg(const char* s, int* out) {
    char* end = NULL;
    long v;
    if (!s || !*s) return 0;
    v = strtol(s, &end, 10);
    if (end == s || *end != '\0') return 0;
    if (v <= 0 || v > 1000000) return 0;
    *out = (int)v;
    return 1;
}

static void usage(FILE* out) {
    fprintf(out,
            "usage: mt_gl_smoke --level <file.mtlvl> --out <out.png>\n"
            "       [--width W] [--height H]\n"
            "       [--camera start|preview|x,y,z,yaw,pitch[,fov]]\n"
            "       [--bench N] [--force]\n");
}

int main(int argc, char** argv) {
    const char* level_path = NULL;
    const char* out_path = NULL;
    const char* camera_spec = "preview";
    int width = 640;
    int height = 360;
    int force = 0;
    int bench_frames = 0;
    int rc = 1;
    size_t lvl_size = 0;
    uint8_t* lvl_bytes = NULL;
    rr_level_gpu* lvl = NULL;
    cam_spec cs;
    int cam_ok = 0;
    rr_camera cam;
    int platform_up = 0;
    mt_window* win = NULL;
    int win_up = 0;
    mt_gl_context* glctx = NULL;
    int gl_up = 0;
    rr_gl_api api;
    rr_status rst;
    int bind_up = 0;
    int rr_up = 0;
    rr_config cfg;
    mt_status st;
    cp_state st0;
    rr_frame_desc fd;
    rr_stats stats;
    rr_image img;
    int stride;
    uint8_t* pixels = NULL;
    uint64_t hash;
    char tmp_path[4096];
    long png_size = 0;
    gl_finish_fn gl_finish = NULL;
    uint64_t bench_t0 = 0u;
    uint64_t bench_t1 = 0u;
    uint64_t bench_elapsed_ns = 0u;
    double bench_ms_per_frame = 0.0;
    double bench_fps = 0.0;
    const int bench_warmup = 3;

    for (int i = 1; i < argc; i++) {
        const char* a = argv[i];
        if (strcmp(a, "--help") == 0 || strcmp(a, "-h") == 0) {
            usage(stdout);
            return 0;
        } else if (strcmp(a, "--level") == 0 && i + 1 < argc) {
            level_path = argv[++i];
        } else if (strcmp(a, "--out") == 0 && i + 1 < argc) {
            out_path = argv[++i];
        } else if (strcmp(a, "--camera") == 0 && i + 1 < argc) {
            camera_spec = argv[++i];
        } else if (strcmp(a, "--width") == 0 && i + 1 < argc) {
            if (!parse_u32_arg(argv[++i], &width)) {
                err_msg("MT-E-ARG", "--width expects a positive integer");
                return 1;
            }
        } else if (strcmp(a, "--height") == 0 && i + 1 < argc) {
            if (!parse_u32_arg(argv[++i], &height)) {
                err_msg("MT-E-ARG", "--height expects a positive integer");
                return 1;
            }
        } else if (strcmp(a, "--bench") == 0 && i + 1 < argc) {
            if (!parse_u32_arg(argv[++i], &bench_frames)) {
                err_msg("MT-E-ARG",
                        "--bench expects a positive integer (1..1000000)");
                return 1;
            }
        } else if (strcmp(a, "--force") == 0) {
            force = 1;
        } else {
            err_msg("MT-E-ARG", "unknown or incomplete argument: %s", a);
            return 1;
        }
    }
    if (!level_path || !out_path) {
        err_msg("MT-E-ARG", "--level and --out are required");
        return 1;
    }
    if (width > MT_SMOKE_MAX_DIM || height > MT_SMOKE_MAX_DIM ||
        (uint64_t)(uint32_t)width * (uint64_t)(uint32_t)height >
            (uint64_t)MT_SMOKE_MAX_PIXELS) {
        err_msg("MT-E-ARG", "image %dx%d exceeds smoke limit (%u pixels)",
                width, height, (unsigned)MT_SMOKE_MAX_PIXELS);
        return 1;
    }
    if (!force) {
        FILE* chk = fopen(out_path, "rb");
        if (chk) {
            fclose(chk);
            err_msg("MT-E-IO-EXISTS", "%s exists (use --force)", out_path);
            return 3;
        }
    }
    if (strlen(out_path) + 5u >= sizeof(tmp_path)) {
        err_msg("MT-E-ARG", "output path too long");
        return 1;
    }
    lvl_bytes = slurp_file(level_path, &lvl_size);
    if (!lvl_bytes) {
        err_msg("MT-E-IO-NOTFOUND", "cannot read level %s", level_path);
        rc = 3;
        goto done;
    }
    rst = (rr_status)rr_level_load(lvl_bytes, lvl_size, &lvl);
    free(lvl_bytes);
    lvl_bytes = NULL;
    if (rst != RR_OK) {
        err_msg("MT-E-FORMAT", "cannot load level %s: %s (%s)", level_path,
                rr_status_string(rst), rr_last_error());
        rc = (rst == RR_ERR_NOMEM) ? 4 : 1;
        goto done;
    }

    memset(&cs, 0, sizeof(cs));
    if (strcmp(camera_spec, "start") == 0 ||
        strcmp(camera_spec, "preview") == 0) {
        cam_ok = spawn_camera(lvl, &cs);
        if (!cam_ok) fallback_camera(lvl, &cs);
        cam_ok = 1;
    } else {
        cam_ok = parse_numeric_camera(camera_spec, &cs);
    }
    if (!cam_ok) {
        err_msg("MT-E-ARG", "invalid camera spec '%s'", camera_spec);
        rc = 1;
        goto done;
    }
    if (!build_rr_camera(&cs, width, height, &cam)) {
        err_msg("MT-E-ARG", "cannot build camera matrices");
        rc = 1;
        goto done;
    }

    if (mt_platform_init() != 0) {
        err_msg("MT-E-GL-UNAVAILABLE", "mt_platform_init failed");
        rc = 2;
        goto done;
    }
    platform_up = 1;
    {
        mt_window_desc wd;
        memset(&wd, 0, sizeof(wd));
        wd.title = "mt_gl_smoke";
        wd.width = width;
        wd.height = height;
        wd.flags = 0u;
        st = mt_window_create(&wd, &win);
        if (st != MT_OK) {
            err_msg("MT-E-GL-UNAVAILABLE",
                    "mt_window_create failed (%s)",
                    mt__platform_gl_error()[0] ? mt__platform_gl_error()
                                               : "no window");
            rc = 2;
            goto done;
        }
        win_up = 1;
    }
    {
        mt_gl_desc gd;
        memset(&gd, 0, sizeof(gd));
        gd.struct_size = (uint32_t)sizeof(gd);
        gd.opengl_major = 2;
        gd.opengl_minor = 1;
        gd.samples = 0;
        gd.webgl = 0u;
        st = mt_gl_create(win, &gd, &glctx);
        if (st != MT_OK) {
            err_msg("MT-E-GL-UNAVAILABLE", "mt_gl_create failed (%s)",
                    mt__platform_gl_error()[0] ? mt__platform_gl_error()
                                               : "no GL context");
            rc = 2;
            goto done;
        }
        gl_up = 1;
    }
    rst = rr_gl_api_load(&api);
    if (rst != RR_OK) {
        err_msg("MT-E-GL-UNAVAILABLE", "GL API load failed: %s (%s)",
                rr_status_string(rst), rr_last_error());
        rc = (rst == RR_ERR_UNSUPPORTED || rst == RR_ERR_GL) ? 2 : 4;
        goto done;
    }
    printf("GL_VENDOR=%s\n",
           api.get_string(RR_GL_VENDOR) ? api.get_string(RR_GL_VENDOR)
                                        : "(null)");
    printf("GL_RENDERER=%s\n",
           api.get_string(RR_GL_RENDERER) ? api.get_string(RR_GL_RENDERER)
                                          : "(null)");
    printf("GL_VERSION=%s\n",
           api.get_string(RR_GL_VERSION) ? api.get_string(RR_GL_VERSION)
                                         : "(null)");
    printf("GLSL=%s\n",
           api.get_string(RR_GL_SHADING_LANGUAGE_VERSION)
               ? api.get_string(RR_GL_SHADING_LANGUAGE_VERSION)
               : "(null)");

    rst = rr__core_bind_gl(&api);
    if (rst != RR_OK) {
        err_msg("MT-E-INTERNAL", "rr__core_bind_gl failed: %s (%s)",
                rr_status_string(rst), rr_last_error());
        rc = 4;
        goto done;
    }
    bind_up = 1;
    memset(&cfg, 0, sizeof(cfg));
    cfg.struct_size = (uint32_t)sizeof(cfg);
    cfg.window = win;
    cfg.gl = glctx;
    cfg.dialect = RR_SHADER_GLSL120;
    cfg.quality = RR_QUALITY_MEDIUM;
    cfg.flags = 0u;
    cfg.width = width;
    cfg.height = height;
    cfg.internal_scale_pct = 100;
    cfg.alloc = NULL;
    st = rr_init(&cfg);
    if (st != MT_OK) {
        err_msg("MT-E-RENDER", "rr_init failed: %s (%s)",
                rr_status_string((rr_status)st), rr_last_error());
        rc = 1;
        goto done;
    }
    rr_up = 1;
    st = rr_upload_level(lvl);
    if (st != MT_OK) {
        err_msg("MT-E-RENDER", "rr_upload_level failed: %s (%s)",
                rr_status_string((rr_status)st), rr_last_error());
        rc = 1;
        goto done;
    }

    memset(&st0, 0, sizeof(st0));
    memset(&fd, 0, sizeof(fd));
    fd.struct_size = (uint32_t)sizeof(fd);
    fd.states = &st0;
    fd.states_prev = NULL;
    fd.state_count = 1;
    fd.alpha = 0.0f;
    fd.osd = NULL;
    fd.cam = cam;
    fd.level_id = rr_level_id();
    fd.time_of_day = 12.0f;
    fd.time_s = 0.0f;
    fd.flags = RR_FLAG_CAPTURE | RR_FLAG_NO_POST;
    fd.viewport[0] = 0u;
    fd.viewport[1] = 0u;
    fd.viewport[2] = 0u;
    fd.viewport[3] = 0u;
    if (bench_frames > 0) {
        gl_finish = load_gl_finish();
        if (!gl_finish) {
            err_msg("MT-E-GL-UNAVAILABLE", "glFinish unavailable for --bench");
            rc = 4;
            goto done;
        }
        fd.flags = RR_FLAG_NO_POST;
        for (int i = 0; i < bench_warmup; i++) {
            st = rr_render_frame(&fd);
            if (st != MT_OK) {
                err_msg("MT-E-RENDER", "rr_render_frame failed: %s (%s)",
                        rr_status_string((rr_status)st), rr_last_error());
                rc = 1;
                goto done;
            }
        }
        gl_finish();
        bench_t0 = bench_now_ns();
        for (int i = 0; i < bench_frames; i++) {
            fd.flags = (i == bench_frames - 1)
                           ? (RR_FLAG_CAPTURE | RR_FLAG_NO_POST)
                           : RR_FLAG_NO_POST;
            st = rr_render_frame(&fd);
            if (st != MT_OK) {
                err_msg("MT-E-RENDER", "rr_render_frame failed: %s (%s)",
                        rr_status_string((rr_status)st), rr_last_error());
                rc = 1;
                goto done;
            }
        }
        gl_finish();
        bench_t1 = bench_now_ns();
        fd.flags = RR_FLAG_CAPTURE | RR_FLAG_NO_POST;
        if (bench_t1 > bench_t0) {
            bench_elapsed_ns = bench_t1 - bench_t0;
            bench_ms_per_frame =
                (double)bench_elapsed_ns / 1e6 / (double)bench_frames;
            bench_fps =
                (double)bench_frames * 1e9 / (double)bench_elapsed_ns;
        }
    } else {
        st = rr_render_frame(&fd);
        if (st != MT_OK) {
            err_msg("MT-E-RENDER", "rr_render_frame failed: %s (%s)",
                    rr_status_string((rr_status)st), rr_last_error());
            rc = 1;
            goto done;
        }
    }
    memset(&stats, 0, sizeof(stats));
    stats.struct_size = (uint32_t)sizeof(stats);
    rr_get_stats(&stats);

    stride = width * 4;
    pixels = (uint8_t*)malloc((size_t)stride * (size_t)height);
    if (!pixels) {
        err_msg("MT-E-INTERNAL", "out of memory for %dx%d image", width,
                height);
        rc = 4;
        goto done;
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
        err_msg("MT-E-RENDER", "rr_capture failed: %s (%s)",
                rr_status_string((rr_status)st), rr_last_error());
        rc = 1;
        goto done;
    }
    hash = rr_ref_hash(&img);
    mt_gl_swap(glctx);

    snprintf(tmp_path, sizeof(tmp_path), "%s.tmp", out_path);
    if (!write_png_rgb(tmp_path, width, height, pixels, stride)) {
        remove(tmp_path);
        err_msg("MT-E-IO-WRITE", "cannot write PNG %s", out_path);
        rc = 3;
        goto done;
    }
    if (force) remove(out_path);
    if (rename(tmp_path, out_path) != 0) {
        remove(tmp_path);
        err_msg("MT-E-IO-WRITE", "cannot replace %s", out_path);
        rc = 3;
        goto done;
    }
    {
        FILE* pf = fopen(out_path, "rb");
        if (pf) {
            fseek(pf, 0, SEEK_END);
            png_size = ftell(pf);
            fclose(pf);
        }
    }
    if (bench_frames > 0) {
        printf("mt_gl_smoke: BENCH frames=%d warmup=%d width=%d height=%d "
               "total_ms=%.3f ms_per_frame=%.4f fps=%.2f "
               "draw_calls=%u triangles=%u batches=%u state_changes=%u "
               "pvs_leafs=%u visible_leafs=%u objects_culled=%u "
               "objects_drawn=%u overflow_cmds=%u texture_bytes=%u "
               "buffer_bytes=%u vram_estimate_kb=%u hash=0x%016llx "
               "out=%s bytes=%ld\n",
               bench_frames, bench_warmup, width, height,
               (double)bench_elapsed_ns / 1e6, bench_ms_per_frame, bench_fps,
               (unsigned)stats.draw_calls, (unsigned)stats.triangles,
               (unsigned)stats.batches, (unsigned)stats.state_changes,
               (unsigned)stats.pvs_leafs, (unsigned)stats.visible_leafs,
               (unsigned)stats.objects_culled, (unsigned)stats.objects_drawn,
               (unsigned)stats.overflow_cmds,
               (unsigned)stats.texture_bytes, (unsigned)stats.buffer_bytes,
               (unsigned)stats.vram_estimate_kb,
               (unsigned long long)hash, out_path, png_size);
    } else {
        printf("mt_gl_smoke: OK level=%s width=%d height=%d draw_calls=%u "
               "triangles=%u batches=%u state_changes=%u pvs_leafs=%u "
               "visible_leafs=%u objects_culled=%u objects_drawn=%u "
               "overflow_cmds=%u hash=0x%016llx out=%s bytes=%ld\n",
               level_path, width, height, (unsigned)stats.draw_calls,
               (unsigned)stats.triangles, (unsigned)stats.batches,
               (unsigned)stats.state_changes, (unsigned)stats.pvs_leafs,
               (unsigned)stats.visible_leafs, (unsigned)stats.objects_culled,
               (unsigned)stats.objects_drawn, (unsigned)stats.overflow_cmds,
               (unsigned long long)hash, out_path, png_size);
    }
    rc = 0;

done:
    free(lvl_bytes);
    free(pixels);
    if (rr_up) rr_shutdown();
    if (bind_up) rr__core_unbind_gl();
    if (gl_up) mt_gl_destroy(glctx);
    if (win_up) mt_window_destroy(win);
    if (platform_up) mt_platform_shutdown();
    if (lvl) rr_level_free(lvl);
    return rc;
}
