/* mt_ref_render.c — CLI wrapper around the CPU rr_ref rasteriser.
 *
 * Usage:
 *   mt_ref_render --level <file.mtlvl> [--camera <spec>] [--width W] [--height H]
 *                 --out <out.png> [--force]
 *
 * Camera specs: start | preview | x,y,z,yaw,pitch[,fov] | <camera.json> | {json}
 *   yaw/pitch/fov are degrees (yaw 0 looks along -Z, positive yaw turns to +X,
 *   positive pitch looks up; fov is horizontal, default 120).
 *
 * PNG: own stdlib encoder (zlib stored blocks + CRC32/Adler32), 8-bit RGB,
 * filter 0, only IHDR/IDAT/IEND (no tIME/text chunks), deterministic.
 *
 * Exit codes: 0 ok, 1 bad arguments/format/camera, 3 IO, 4 internal.
 */
#include "mt_api/render_retro.h"
#include "rr_level_internal.h"

#include <math.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MT_REF_MAX_PIXELS 3686400u
#define MT_REF_MAX_DIM    4096
#define MT_REF_PI         3.14159265358979323846f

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
        v[0] *= inv; v[1] *= inv; v[2] *= inv;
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

static uint32_t adler32_update(uint32_t adler, const uint8_t* data, size_t len) {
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

static int fwrite_chunk(FILE* f, const char* tag, const uint8_t* data, size_t len) {
    uint8_t len_be[4];
    put_be32(len_be, (uint32_t)len);
    uint32_t crc = crc32_update(0u, (const uint8_t*)tag, 4u);
    if (data && len > 0u) crc = crc32_update(crc, data, len);
    uint8_t crc_be[4];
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
    if (!raw) return 0;
    for (int y = 0; y < height; y++) {
        uint8_t* dst = raw + (size_t)y * (row_bytes + 1u);
        dst[0] = 0u;
        const uint8_t* src = rgba + (size_t)y * (size_t)stride;
        for (int x = 0; x < width; x++) {
            dst[1 + (size_t)x * 3u + 0u] = src[(size_t)x * 4u + 0u];
            dst[1 + (size_t)x * 3u + 1u] = src[(size_t)x * 4u + 1u];
            dst[1 + (size_t)x * 3u + 2u] = src[(size_t)x * 4u + 2u];
        }
    }
    size_t max_blocks = (raw_len + 65534u) / 65535u;
    size_t zlen = 2u + max_blocks * 5u + raw_len + 4u;
    uint8_t* z = (uint8_t*)malloc(zlen ? zlen : 1u);
    if (!z) {
        free(raw);
        return 0;
    }
    size_t zp = 0;
    z[zp++] = 0x78u;
    z[zp++] = 0x01u;
    size_t off = 0;
    while (off < raw_len) {
        size_t chunk = raw_len - off;
        if (chunk > 65535u) chunk = 65535u;
        int last = (off + chunk >= raw_len) ? 1 : 0;
        z[zp++] = (uint8_t)(last ? 1u : 0u);
        z[zp++] = (uint8_t)(chunk & 0xFFu);
        z[zp++] = (uint8_t)((chunk >> 8) & 0xFFu);
        uint16_t nlen = (uint16_t)(~(uint16_t)chunk);
        z[zp++] = (uint8_t)(nlen & 0xFFu);
        z[zp++] = (uint8_t)((nlen >> 8) & 0xFFu);
        memcpy(z + zp, raw + off, chunk);
        zp += chunk;
        off += chunk;
    }
    uint32_t adler = adler32_update(1u, raw, raw_len);
    z[zp++] = (uint8_t)((adler >> 24) & 0xFFu);
    z[zp++] = (uint8_t)((adler >> 16) & 0xFFu);
    z[zp++] = (uint8_t)((adler >> 8) & 0xFFu);
    z[zp++] = (uint8_t)(adler & 0xFFu);
    free(raw);

    FILE* f = fopen(path, "wb");
    if (!f) {
        free(z);
        return 0;
    }
    static const uint8_t sig[8] = { 0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A };
    uint8_t ihdr[13];
    put_be32(ihdr + 0, (uint32_t)width);
    put_be32(ihdr + 4, (uint32_t)height);
    ihdr[8] = 8u;  /* bit depth */
    ihdr[9] = 2u;  /* colour type RGB */
    ihdr[10] = 0u; ihdr[11] = 0u; ihdr[12] = 0u;
    int ok = fwrite(sig, 1u, 8u, f) == 8u;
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

static int build_rr_camera(const cam_spec* cs, int width, int height, rr_camera* cam) {
    float f[3] = { cs->forward[0], cs->forward[1], cs->forward[2] };
    vec3_norm(f);
    if (f[0] == 0.0f && f[1] == 0.0f && f[2] == 0.0f) return 0;
    float up[3] = { 0.0f, 1.0f, 0.0f };
    float s[3] = { f[1] * up[2] - f[2] * up[1],
                   f[2] * up[0] - f[0] * up[2],
                   f[0] * up[1] - f[1] * up[0] };
    float slen2 = s[0] * s[0] + s[1] * s[1] + s[2] * s[2];
    if (slen2 < 1e-12f) {
        up[0] = 0.0f; up[1] = 0.0f; up[2] = 1.0f;
        s[0] = f[1] * up[2] - f[2] * up[1];
        s[1] = f[2] * up[0] - f[0] * up[2];
        s[2] = f[0] * up[1] - f[1] * up[0];
    }
    vec3_norm(s);
    float u[3] = { s[1] * f[2] - s[2] * f[1],
                   s[2] * f[0] - s[0] * f[2],
                   s[0] * f[1] - s[1] * f[0] };
    memset(cam, 0, sizeof(*cam));
    cam->view[0] = s[0]; cam->view[4] = s[1]; cam->view[8] = s[2];
    cam->view[12] = -(s[0] * cs->pos[0] + s[1] * cs->pos[1] + s[2] * cs->pos[2]);
    cam->view[1] = u[0]; cam->view[5] = u[1]; cam->view[9] = u[2];
    cam->view[13] = -(u[0] * cs->pos[0] + u[1] * cs->pos[1] + u[2] * cs->pos[2]);
    cam->view[2] = -f[0]; cam->view[6] = -f[1]; cam->view[10] = -f[2];
    cam->view[14] = f[0] * cs->pos[0] + f[1] * cs->pos[1] + f[2] * cs->pos[2];
    cam->view[15] = 1.0f;
    float aspect = (height > 0) ? (float)width / (float)height : 1.0f;
    float fovx = cs->fov_deg * (MT_REF_PI / 180.0f);
    float fy = 1.0f / tanf(fovx * 0.5f);
    float near_m = 0.05f, far_m = 400.0f;
    cam->proj[0] = fy / aspect;
    cam->proj[5] = fy;
    cam->proj[10] = -(far_m + near_m) / (far_m - near_m);
    cam->proj[11] = -1.0f;
    cam->proj[14] = -2.0f * far_m * near_m / (far_m - near_m);
    cam->fov_deg = cs->fov_deg;
    cam->cam_tilt_deg = 0.0f;
    cam->lens_k1 = 0.0f; cam->lens_k2 = 0.0f;
    cam->pos.x = cs->pos[0]; cam->pos.y = cs->pos[1]; cam->pos.z = cs->pos[2];
    cam->forward.x = f[0]; cam->forward.y = f[1]; cam->forward.z = f[2];
    cam->near_m = near_m; cam->far_m = far_m;
    cam->aspect = aspect;
    return 1;
}

static int parse_float_token(const char** pp, float* out) {
    const char* p = *pp;
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
    char* end = NULL;
    float v = strtof(p, &end);
    if (end == p || !f32_finite(v)) return 0;
    *out = v;
    *pp = end;
    return 1;
}

static int parse_numeric_camera(const char* s, cam_spec* cs) {
    float vals[6];
    int n = 0;
    const char* p = s;
    while (n < 6) {
        if (!parse_float_token(&p, &vals[n])) return 0;
        n++;
        while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
        if (*p == ',') { p++; continue; }
        break;
    }
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
    if (*p != '\0') return 0;
    if (n != 5 && n != 6) return 0;
    float yaw = vals[3] * (MT_REF_PI / 180.0f);
    float pitch = vals[4] * (MT_REF_PI / 180.0f);
    float fov = (n == 6) ? vals[5] : 120.0f;
    if (!(fov > 1.0f && fov < 179.0f)) return 0;
    float cp = cosf(pitch);
    cs->pos[0] = vals[0]; cs->pos[1] = vals[1]; cs->pos[2] = vals[2];
    cs->forward[0] = sinf(yaw) * cp;
    cs->forward[1] = sinf(pitch);
    cs->forward[2] = -cosf(yaw) * cp;
    cs->fov_deg = fov;
    return vec3_finite(cs->pos) && vec3_finite(cs->forward);
}

static const char* find_json_key(const char* json, const char* key) {
    char pat[64];
    size_t kl = strlen(key);
    if (kl + 3 > sizeof(pat)) return NULL;
    pat[0] = '"';
    memcpy(pat + 1, key, kl);
    pat[1 + kl] = '"';
    pat[2 + kl] = '\0';
    const char* p = json;
    while ((p = strstr(p, pat)) != NULL) {
        const char* q = p + kl + 2;
        while (*q == ' ' || *q == '\t' || *q == '\r' || *q == '\n') q++;
        if (*q == ':') return q + 1;
        p += kl + 2;
    }
    return NULL;
}

static int json_number(const char* json, const char* key, float* out) {
    const char* p = find_json_key(json, key);
    if (!p) return 0;
    return parse_float_token(&p, out);
}

static int json_vec3(const char* json, const char* key, float out[3]) {
    const char* p = find_json_key(json, key);
    if (!p) return 0;
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
    if (*p != '[') return 0;
    p++;
    for (int i = 0; i < 3; i++) {
        if (!parse_float_token(&p, &out[i])) return 0;
        while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
        if (i < 2) {
            if (*p != ',') return 0;
            p++;
        }
    }
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
    return *p == ']';
}

static int parse_json_camera(const char* json, cam_spec* cs) {
    memset(cs, 0, sizeof(*cs));
    cs->fov_deg = 120.0f;
    int has_pos = json_vec3(json, "position", cs->pos);
    if (!has_pos) has_pos = json_vec3(json, "pos", cs->pos);
    if (!has_pos) {
        float x, y, z;
        if (json_number(json, "x", &x) && json_number(json, "y", &y) &&
            json_number(json, "z", &z)) {
            cs->pos[0] = x; cs->pos[1] = y; cs->pos[2] = z;
            has_pos = 1;
        }
    }
    if (!has_pos) return 0;
    float fov = 120.0f;
    if (json_number(json, "fov", &fov) || json_number(json, "fov_deg", &fov)) {
        cs->fov_deg = fov;
    }
    if (!(cs->fov_deg > 1.0f && cs->fov_deg < 179.0f)) return 0;
    float yaw, pitch;
    int has_yaw = json_number(json, "yaw", &yaw);
    int has_pitch = json_number(json, "pitch", &pitch);
    if (has_yaw && has_pitch) {
        float yr = yaw * (MT_REF_PI / 180.0f);
        float pr = pitch * (MT_REF_PI / 180.0f);
        float cp = cosf(pr);
        cs->forward[0] = sinf(yr) * cp;
        cs->forward[1] = sinf(pr);
        cs->forward[2] = -cosf(yr) * cp;
    } else {
        float fwd[3];
        if (json_vec3(json, "forward", fwd)) {
            cs->forward[0] = fwd[0]; cs->forward[1] = fwd[1]; cs->forward[2] = fwd[2];
        } else if (json_vec3(json, "dir", fwd)) {
            cs->forward[0] = fwd[0]; cs->forward[1] = fwd[1]; cs->forward[2] = fwd[2];
        } else {
            float target[3];
            if (!json_vec3(json, "look_at", target) && !json_vec3(json, "target", target)) {
                return 0;
            }
            cs->forward[0] = target[0] - cs->pos[0];
            cs->forward[1] = target[1] - cs->pos[1];
            cs->forward[2] = target[2] - cs->pos[2];
        }
    }
    vec3_norm(cs->forward);
    if (cs->forward[0] == 0.0f && cs->forward[1] == 0.0f && cs->forward[2] == 0.0f) return 0;
    return vec3_finite(cs->pos) && vec3_finite(cs->forward);
}

static int spawn_camera(const rr_level_gpu* lvl, int want_race, cam_spec* cs) {
    const rr_sec* spwn = rr__find_section(lvl, "SPWN");
    if (!spwn || spwn->count == 0u) return 0;
    const uint8_t* img = lvl->image;
    uint32_t chosen = 0;
    int found = 0;
    (void)want_race;
    for (uint32_t i = 0; i < spwn->count; i++) {
        const uint8_t* p = img + (size_t)(spwn->offset + 64ull * (uint64_t)i);
        uint32_t kind = rr__rd_u32(p + 4);
        if (kind == 0u) {
            chosen = i;
            found = 1;
            break;
        }
    }
    if (!found) chosen = 0u;
    const uint8_t* p = img + (size_t)(spwn->offset + 64ull * (uint64_t)chosen);
    float pos[3] = { rr__rd_f32(p + 8), rr__rd_f32(p + 12), rr__rd_f32(p + 16) };
    float q[4] = { rr__rd_f32(p + 20), rr__rd_f32(p + 24),
                   rr__rd_f32(p + 28), rr__rd_f32(p + 32) };
    float len2 = q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3];
    float fwd[3] = { 0.0f, 0.0f, -1.0f };
    if (len2 > 1e-12f) {
        quat_rot(q[0], q[1], q[2], q[3], 0.0f, 0.0f, -1.0f, &fwd[0], &fwd[1], &fwd[2]);
    }
    cs->pos[0] = pos[0]; cs->pos[1] = pos[1]; cs->pos[2] = pos[2];
    cs->forward[0] = fwd[0]; cs->forward[1] = fwd[1]; cs->forward[2] = fwd[2];
    vec3_norm(cs->forward);
    cs->fov_deg = 120.0f;
    return vec3_finite(cs->pos) && vec3_finite(cs->forward);
}

static void fallback_camera(const rr_level_gpu* lvl, cam_spec* cs) {
    rr_level_info info;
    memset(&info, 0, sizeof(info));
    info.struct_size = (uint32_t)sizeof(info);
    if (rr_level_info_get(lvl, &info) != (mt_status)RR_OK) {
        memset(&info, 0, sizeof(info));
    }
    float cx = (info.bounds_min[0] + info.bounds_max[0]) * 0.5f;
    float cy = (info.bounds_min[1] + info.bounds_max[1]) * 0.5f;
    float cz = info.bounds_max[2] + 5.0f;
    if (!f32_finite(cx) || !f32_finite(cy) || !f32_finite(cz)) {
        cx = 0.0f; cy = 0.0f; cz = 5.0f;
    }
    cs->pos[0] = cx; cs->pos[1] = cy; cs->pos[2] = cz;
    cs->forward[0] = 0.0f; cs->forward[1] = 0.0f; cs->forward[2] = -1.0f;
    cs->fov_deg = 120.0f;
}

static uint8_t* slurp_file(const char* path, size_t* out_len) {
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
    buf[sz] = 0u;
    if (out_len) *out_len = (size_t)sz;
    return buf;
}

static int parse_u32_arg(const char* s, int* out) {
    if (!s || !*s) return 0;
    char* end = NULL;
    long v = strtol(s, &end, 10);
    if (end == s || *end != '\0') return 0;
    if (v <= 0 || v > 1000000) return 0;
    *out = (int)v;
    return 1;
}

static void usage(FILE* out) {
    fprintf(out,
            "usage: mt_ref_render --level <file.mtlvl> --out <out.png>\n"
            "       [--camera start|preview|x,y,z,yaw,pitch[,fov]|cam.json|{json}]\n"
            "       [--width W] [--height H] [--force]\n");
}

int main(int argc, char** argv) {
    const char* level_path = NULL;
    const char* out_path = NULL;
    const char* camera_spec = "preview";
    int width = 640, height = 360;
    int force = 0;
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
    if (width > MT_REF_MAX_DIM || height > MT_REF_MAX_DIM ||
        (uint64_t)(uint32_t)width * (uint64_t)(uint32_t)height > (uint64_t)MT_REF_MAX_PIXELS) {
        err_msg("MT-E-ARG", "image %dx%d exceeds rr_ref limit (%u pixels)",
                width, height, (unsigned)MT_REF_MAX_PIXELS);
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
    size_t lvl_size = 0;
    uint8_t* lvl_bytes = slurp_file(level_path, &lvl_size);
    if (!lvl_bytes) {
        err_msg("MT-E-IO-NOTFOUND", "cannot read level %s", level_path);
        return 3;
    }
    rr_level_gpu* lvl = NULL;
    rr_status st = (rr_status)rr_level_load(lvl_bytes, lvl_size, &lvl);
    free(lvl_bytes);
    if (st != RR_OK) {
        err_msg("MT-E-FORMAT", "cannot load level %s: %s (%s)", level_path,
                rr_status_string(st), rr_last_error());
        return (st == RR_ERR_NOMEM) ? 4 : 1;
    }

    cam_spec cs;
    memset(&cs, 0, sizeof(cs));
    int cam_ok = 0;
    if (strcmp(camera_spec, "start") == 0) {
        cam_ok = spawn_camera(lvl, 0, &cs);
        if (!cam_ok) fallback_camera(lvl, &cs);
        cam_ok = 1;
    } else if (strcmp(camera_spec, "preview") == 0) {
        cam_ok = spawn_camera(lvl, 1, &cs);
        if (!cam_ok) fallback_camera(lvl, &cs);
        cam_ok = 1;
    } else if (camera_spec[0] == '{') {
        cam_ok = parse_json_camera(camera_spec, &cs);
    } else {
        size_t sl = strlen(camera_spec);
        int looks_json_file = (sl > 5 && strcmp(camera_spec + sl - 5, ".json") == 0);
        FILE* jf = fopen(camera_spec, "rb");
        if (jf) {
            fclose(jf);
            looks_json_file = 1;
        }
        if (looks_json_file) {
            size_t jl = 0;
            uint8_t* jb = slurp_file(camera_spec, &jl);
            if (!jb) {
                err_msg("MT-E-IO-NOTFOUND", "cannot read camera %s", camera_spec);
                rr_level_free(lvl);
                return 3;
            }
            cam_ok = parse_json_camera((const char*)jb, &cs);
            free(jb);
        } else {
            cam_ok = parse_numeric_camera(camera_spec, &cs);
        }
    }
    if (!cam_ok) {
        err_msg("MT-E-ARG", "invalid camera spec '%s'", camera_spec);
        rr_level_free(lvl);
        return 1;
    }

    rr_camera cam;
    if (!build_rr_camera(&cs, width, height, &cam)) {
        err_msg("MT-E-ARG", "cannot build camera matrices");
        rr_level_free(lvl);
        return 1;
    }
    rr_ref* ref = NULL;
    st = (rr_status)rr_ref_create(lvl, &ref);
    if (st != RR_OK) {
        err_msg("MT-E-INTERNAL", "rr_ref_create failed: %s (%s)",
                rr_status_string(st), rr_last_error());
        rr_level_free(lvl);
        return 4;
    }
    int stride = width * 4;
    uint8_t* pixels = (uint8_t*)malloc((size_t)stride * (size_t)height);
    if (!pixels) {
        err_msg("MT-E-INTERNAL", "out of memory for %dx%d image", width, height);
        rr_ref_destroy(ref);
        rr_level_free(lvl);
        return 4;
    }
    rr_frame_desc fd;
    memset(&fd, 0, sizeof(fd));
    fd.struct_size = (uint32_t)sizeof(fd);
    fd.cam = cam;
    fd.time_of_day = 12.0f;
    fd.flags = RR_FLAG_NO_POST;
    rr_image img;
    memset(&img, 0, sizeof(img));
    img.struct_size = (uint32_t)sizeof(img);
    img.width = width;
    img.height = height;
    img.stride = stride;
    img.format = 0u;
    img.data = pixels;
    img.capacity = (size_t)stride * (size_t)height;
    st = (rr_status)rr_ref_render(ref, &fd, &img);
    if (st != RR_OK) {
        err_msg("MT-E-INTERNAL", "rr_ref_render failed: %s (%s)",
                rr_status_string(st), rr_last_error());
        free(pixels);
        rr_ref_destroy(ref);
        rr_level_free(lvl);
        return 4;
    }
    uint64_t hash = rr_ref_hash(&img);

    char tmp_path[4096];
    if (strlen(out_path) + 5u >= sizeof(tmp_path)) {
        err_msg("MT-E-ARG", "output path too long");
        free(pixels); rr_ref_destroy(ref); rr_level_free(lvl);
        return 1;
    }
    snprintf(tmp_path, sizeof(tmp_path), "%s.tmp", out_path);
    if (!write_png_rgb(tmp_path, width, height, pixels, stride)) {
        remove(tmp_path);
        err_msg("MT-E-IO-WRITE", "cannot write PNG %s", out_path);
        free(pixels); rr_ref_destroy(ref); rr_level_free(lvl);
        return 3;
    }
    if (force) remove(out_path);
    if (rename(tmp_path, out_path) != 0) {
        remove(tmp_path);
        err_msg("MT-E-IO-WRITE", "cannot replace %s", out_path);
        free(pixels); rr_ref_destroy(ref); rr_level_free(lvl);
        return 3;
    }
    FILE* pf = fopen(out_path, "rb");
    long png_size = 0;
    if (pf) {
        fseek(pf, 0, SEEK_END);
        png_size = ftell(pf);
        fclose(pf);
    }
    printf("mt_ref_render: OK level=%s width=%d height=%d hash=0x%016llx out=%s bytes=%ld\n",
           level_path, width, height, (unsigned long long)hash, out_path, png_size);
    free(pixels);
    rr_ref_destroy(ref);
    rr_level_free(lvl);
    return 0;
}
