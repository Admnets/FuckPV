/* mt_test_frames.c — deterministic test-frame PNG generator for render_retro
 * (T-072): real GL post path (analog channel + OSD + lens + grade).
 *
 * Usage:
 *   mt_test_frames --out <dir> [options]
 *       [--level <race_ring|bando|all>]       (default: all)
 *       [--camera <name|all>]                 (default: all)
 *       [--level-dir <dir>]                   (repo root with levels/, default: .)
 *       [--width W] [--height H]              (default 640x360; <= 1920x1080)
 *       [--profile <clean|low|medium|high>]   (default: clean)
 *       [--analog]                            (enable analog: profile medium, snr 28)
 *       [--snr <dB>]                          (-150..100; implies --analog)
 *       [--noise-seed <0..1>]                 (override deterministic seed)
 *       [--frame-index <N>]                   (default 0; seed input)
 *       [--osd | --no-osd]                    (default: --osd)
 *       [--osd-readable]                      (OSD after pass 3; clean overlay)
 *       [--camera-profile <P1..P5|P3_169|P4_169|none>] (default: P1)
 *       [--motion-x <N>] [--motion-y <N>]     (-1..1 NDC; MT_POSTF_MOTION_BLUR)
 *       [--roll-shear <N>] [--roll-shift-y <N>] (-1..1; MT_POSTF_ROLLING_SHUT)
 *       [--report <file.json>]                (optional deterministic manifest)
 *       [--list-cameras] [--help] [--force]
 *
 * Built-in camera table = tests/fixtures/rr_ref/level_render_cameras.json
 * (7 race_ring + 7 bando cameras, spec "x,y,z,yaw,pitch[,fov]"). The .mtlvl
 * levels are resolved as <level-dir>/levels/<level>/<level>.mtlvl.
 *
 * Real GL path only: mt_platform hidden window (+80 px client chrome margin so
 * the default framebuffer is >= W x H for capture-after-post), rr_gl_api_load,
 * rr__core_bind_gl, rr_init (GLSL 120, MEDIUM, 100 % scale), rr_level_load,
 * rr_upload_level, rr_render_frame (RR_FLAG_CAPTURE [+ RR_FLAG_OSD
 * [+ RR_FLAG_OSD_READABLE]]; 3 post passes optics/VTX/grade always on),
 * rr_capture. The CPU rr_ref reference renderer has no post/OSD path
 * (T-070/T-071) and is not used here.
 *
 * Analog parameters are built deterministically from SNR through camera.h:
 * mt_link_eval at the level spawn point (OQ-1: pilot position = spawn; the
 * SNR itself is set explicitly by --snr), then mt_analog_from_link with fixed
 * caller-owned agc_state/freeze_state (1.0 / 0.0) and dt = 1/60 s, limited by
 * the --profile feature mask (mt_post_feature_mask). clean = mt_analog_clean.
 * noise_seed is a deterministic hash of (level, camera, snr, frame-index,
 * profile) unless --noise-seed overrides it. time_s is fixed at 1.0.
 *
 * OSD: fc_osd_frame 30x16 with AIR / 22.2V / 00:23 / RSSI 99, the camera name
 * and "T-072 <LEVEL> SNR <n>" in the 80 % safe area; attributes use the bold
 * font bank (1) and blink bit on AIR (blink_phase=0 -> visible). The built-in
 * MAX7456 font (src/fc_sitl/fonts/fc_osd_font_data.c, 13 824 B) is loaded with
 * rr_osd_set_font + rr_osd_upload; --no-osd loads/draws nothing.
 *
 * PNG: own stdlib encoder (zlib stored blocks + CRC32/Adler32), 8-bit RGB,
 * filter 0, only IHDR/IDAT/IEND (no tIME/text chunks), deterministic.
 *
 * Exit codes: 0 ok; 1 arguments/format/render errors; 2 no GL context or
 * GL < 2.1 (smoke skip); 3 IO/output exists; 4 internal.
 */
#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif
#include "mt_api/camera.h"
#include "mt_api/fc_sitl.h"
#include "mt_api/mt_platform.h"
#include "mt_api/render_retro.h"
#include "camera_profiles.h"
#include "fc_osd_font_data.h"
#include "rr_core.h"
#include "rr_gl_loader.h"
#include "rr_level_internal.h"

#include <ctype.h>
#include <math.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if defined(_WIN32)
#include <direct.h>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif
#include <sys/stat.h>

/* Private hooks implemented by mt_platform (src/platform/mt_platform.c). */
const char* mt__platform_gl_error(void);
void* mt__platform_gl_proc(const char* name);

#define TF_MAX_PIXELS 3686400u
#define TF_MAX_DIM    4096
#define TF_PI         3.14159265358979323846f
#define TF_MAX_FRAMES 32
#define TF_OUTER_PAD  80

/* ------------------------------------------------------------ platform fs */

#if defined(_WIN32)
#define TF_MKDIR(p) _mkdir(p)
typedef struct _stat tf_stat_t;
#define TF_STAT(p, st) _stat((p), (st))
#define TF_ISDIR(m) (((m) & _S_IFMT) == _S_IFDIR)
#else
#include <sys/types.h>
#define TF_MKDIR(p) mkdir((p), 0777)
typedef struct stat tf_stat_t;
#define TF_STAT(p, st) stat((p), (st))
#define TF_ISDIR(m) S_ISDIR(m)
#endif

/* --------------------------------------------------------------- errors */

static void err_msg(const char* tag, const char* fmt, ...) {
    va_list ap;
    fprintf(stderr, "error: %s: ", tag);
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
}

/* ----------------------------------------------------------- float/parse */

static int f32_finite(float v) {
    uint32_t u;
    memcpy(&u, &v, sizeof(u));
    return (u & 0x7F800000u) != 0x7F800000u;
}

static int ci_eq(const char* a, const char* b) {
    if (!a || !b) return 0;
    while (*a && *b) {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b))
            return 0;
        a++;
        b++;
    }
    return *a == '\0' && *b == '\0';
}

static int parse_int_range(const char* s, int min_v, int max_v, int* out) {
    char* end = NULL;
    long v;
    if (!s || !*s) return 0;
    v = strtol(s, &end, 10);
    if (end == s || *end != '\0') return 0;
    if (v < (long)min_v || v > (long)max_v) return 0;
    *out = (int)v;
    return 1;
}

static int parse_float_range(const char* s, float min_v, float max_v,
                             float* out) {
    char* end = NULL;
    float v;
    if (!s || !*s) return 0;
    v = strtof(s, &end);
    if (end == s || *end != '\0') return 0;
    if (!f32_finite(v)) return 0;
    if (v < min_v || v > max_v) return 0;
    *out = v;
    return 1;
}

/* ------------------------------------------------------------ level table */

typedef struct {
    const char* name;
    const char* spec;
} tf_camera;

typedef struct {
    const char* name;
    const char* rel_path;
    const tf_camera* cameras;
    int camera_count;
} tf_level;

/* Same 14 cameras as tests/fixtures/rr_ref/level_render_cameras.json. */
static const tf_camera k_race_ring_cams[] = {
    { "start_spawn", "10.331,1.2,54.105,59.420,0.000,120" },
    { "start_gate", "0,4.0,62,0.000,-4.000,110" },
    { "arena_overview", "0,28,20,0.000,-55.000,110" },
    { "gate_01_west", "-22,4,30,-70.000,-4.400,110" },
    { "warehouse_corner", "14,6,16,-41.200,-8.000,100" },
    { "tower_gate_03", "20,10,-18,-47.000,-7.900,110" },
    { "east_ring", "60,30,0,-90.000,-35.000,110" },
};

static const tf_camera k_bando_cams[] = {
    { "start_spawn", "14,1.6,34,0.000,0.000,120" },
    { "site_overview", "20,20,30,30.000,-30.000,110" },
    { "hangar_a", "0,8,-5,-64.600,-3.900,110" },
    { "container_maze", "-10,5,26,-25.500,-4.900,110" },
    { "silo_pipe", "5,8,0,-14.000,5.000,110" },
    { "frame_crane", "20,12,30,68.200,-8.800,110" },
    { "arch_view", "-25,4,18,77.000,-2.000,100" },
};

static const tf_level k_levels[] = {
    { "race_ring", "levels/race_ring/race_ring.mtlvl", k_race_ring_cams,
      (int)(sizeof(k_race_ring_cams) / sizeof(k_race_ring_cams[0])) },
    { "bando", "levels/bando/bando.mtlvl", k_bando_cams,
      (int)(sizeof(k_bando_cams) / sizeof(k_bando_cams[0])) },
};
#define TF_LEVEL_COUNT ((int)(sizeof(k_levels) / sizeof(k_levels[0])))

/* ------------------------------------------------------------ options */

typedef enum {
    TF_PROF_CLEAN = 0,
    TF_PROF_LOW = 1,
    TF_PROF_MEDIUM = 2,
    TF_PROF_HIGH = 3
} tf_profile;

typedef struct {
    const char* level_name;
    const char* camera_name;
    const char* out_dir;
    const char* level_dir;
    const char* report_path;
    int width;
    int height;
    tf_profile profile;
    int profile_set;
    int analog_flag;
    int snr_set;
    float snr_db;
    int noise_seed_set;
    float noise_seed;
    int frame_index;
    int osd;
    int osd_readable;
    int cam_profile_id; /* -1 = none */
    float motion_x;
    float motion_y;
    float roll_shear;
    float roll_shift_y;
    int motion_set;
    int roll_set;
    int force;
    int list_cameras;
    int help;
} tf_opts;

static const char* profile_name(tf_profile p) {
    switch (p) {
    case TF_PROF_CLEAN: return "clean";
    case TF_PROF_LOW: return "low";
    case TF_PROF_MEDIUM: return "medium";
    case TF_PROF_HIGH: return "high";
    default: return "clean";
    }
}

static const char* cam_profile_code(int id) {
    switch (id) {
    case MT_CAM_PROFILE_P1_RATEL2: return "P1";
    case MT_CAM_PROFILE_P2_PREDATOR5_M8: return "P2";
    case MT_CAM_PROFILE_P3_PHOENIX2_SP_V3_43: return "P3";
    case MT_CAM_PROFILE_P3_PHOENIX2_SP_V3_169: return "P3_169";
    case MT_CAM_PROFILE_P4_TOOTHLESS2_43: return "P4";
    case MT_CAM_PROFILE_P4_TOOTHLESS2_169: return "P4_169";
    case MT_CAM_PROFILE_P5_ANT: return "P5";
    default: return "none";
    }
}

static int parse_cam_profile(const char* s, int* out_id) {
    if (ci_eq(s, "P1") || ci_eq(s, "caddx_ratel2")) {
        *out_id = (int)MT_CAM_PROFILE_P1_RATEL2;
        return 1;
    }
    if (ci_eq(s, "P2") || ci_eq(s, "foxeer_predator5_m8")) {
        *out_id = (int)MT_CAM_PROFILE_P2_PREDATOR5_M8;
        return 1;
    }
    if (ci_eq(s, "P3") || ci_eq(s, "runcam_phoenix2_sp_v3")) {
        *out_id = (int)MT_CAM_PROFILE_P3_PHOENIX2_SP_V3_43;
        return 1;
    }
    if (ci_eq(s, "P3_169") || ci_eq(s, "P3-169") ||
        ci_eq(s, "runcam_phoenix2_sp_v3_169")) {
        *out_id = (int)MT_CAM_PROFILE_P3_PHOENIX2_SP_V3_169;
        return 1;
    }
    if (ci_eq(s, "P4") || ci_eq(s, "foxeer_toothless2_wide")) {
        *out_id = (int)MT_CAM_PROFILE_P4_TOOTHLESS2_43;
        return 1;
    }
    if (ci_eq(s, "P4_169") || ci_eq(s, "P4-169")) {
        *out_id = (int)MT_CAM_PROFILE_P4_TOOTHLESS2_169;
        return 1;
    }
    if (ci_eq(s, "P5") || ci_eq(s, "caddx_ant")) {
        *out_id = (int)MT_CAM_PROFILE_P5_ANT;
        return 1;
    }
    if (ci_eq(s, "none") || ci_eq(s, "neutral")) {
        *out_id = -1;
        return 1;
    }
    return 0;
}

static void usage(FILE* out) {
    fprintf(out,
        "usage: mt_test_frames --out <dir> [options]\n"
        "  --level <race_ring|bando|all>        level(s) to render (default: all)\n"
        "  --camera <name|all>                  camera name or all (default: all)\n"
        "  --level-dir <dir>                    repo root containing levels/ (default: .)\n"
        "  --width W --height H                 output size (default 640x360,\n"
        "                                       max 4096 per side / 3686400 pixels;\n"
        "                                       1920x1080 supported)\n"
        "  --profile <clean|low|medium|high>    analog effect profile (default: clean);\n"
        "                                       mask = mt_post_feature_mask(LOW/MEDIUM/HIGH)\n"
        "  --analog                             enable analog channel (= --profile medium,\n"
        "                                       default snr 28 dB; ignored if --profile set)\n"
        "  --snr <dB>                           link SNR in dB, -150..100 (negative values\n"
        "                                       allowed; -130 = full snow). Implies --analog\n"
        "                                       unless an explicit --profile was given\n"
        "  --noise-seed <0..1>                  override deterministic noise_seed\n"
        "                                       (default: hash of level/camera/snr/frame/profile)\n"
        "  --frame-index <N>                    frame index for the seed (default 0)\n"
        "  --osd                                draw OSD (default)\n"
        "  --no-osd                             do not load/upload/draw OSD\n"
        "  --osd-readable                       OSD after grade pass 3 (clean; default\n"
        "                                       realistic burn-in after optics before VTX)\n"
        "  --camera-profile <id>                P1|P2|P3|P3_169|P4|P4_169|P5|none\n"
        "                                       lens k1/k2 residual (default: P1); camera\n"
        "                                       spec FOV is always kept from the fixture\n"
        "  --motion-x <N> --motion-y <N>        NDC motion vector over one exposure,\n"
        "                                       finite -1..1 (MT_POSTF_MOTION_BLUR;\n"
        "                                       added to analog.flags when non-zero)\n"
        "  --roll-shear <N> --roll-shift-y <N>  rolling-shutter shear/shift, finite -1..1\n"
        "                                       (MT_POSTF_ROLLING_SHUT; added to analog.flags\n"
        "                                       when non-zero)\n"
        "  --report <file.json>                 write deterministic manifest JSON\n"
        "  --list-cameras                       print built-in camera table and exit\n"
        "  --force                              overwrite existing outputs\n"
        "  --help, -h                           show this help\n"
        "Output files: <out>/<level>__<camera>__<camprof>_<profile>[_snrN]"
        "[_osd|_osd_readable|_noosd].png\n"
        "Exit codes: 0 ok; 1 args/format/render; 2 no GL 2.1 context;\n"
        "            3 IO/exists; 4 internal.\n");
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

static int fnv1a64_file(const char* path, uint64_t* out_hash,
                        long* out_size) {
    FILE* f = fopen(path, "rb");
    uint8_t buf[4096];
    size_t n;
    uint64_t h = 0xcbf29ce484222325ull;
    long total = 0;
    if (!f) return 0;
    while ((n = fread(buf, 1u, sizeof(buf), f)) > 0u) {
        for (size_t i = 0u; i < n; i++) {
            h ^= (uint64_t)buf[i];
            h *= 0x100000001b3ull;
        }
        total += (long)n;
    }
    fclose(f);
    if (out_hash) *out_hash = h;
    if (out_size) *out_size = total;
    return 1;
}

/* --------------------------------------------------------------- fs helpers */

static int path_is_dir(const char* path) {
    tf_stat_t st;
    if (!path || !*path) return 0;
    if (TF_STAT(path, &st) != 0) return 0;
    return TF_ISDIR(st.st_mode) ? 1 : 0;
}

static int ensure_dir(const char* path) {
    char buf[4096];
    size_t len;
    size_t start = 0u;
    if (!path || !*path) return 0;
    len = strlen(path);
    if (len + 1u >= sizeof(buf)) return 0;
    memcpy(buf, path, len + 1u);
#if defined(_WIN32)
    if (len >= 2u && buf[1] == ':') start = 2u;
#endif
    while (len > start && (buf[len - 1u] == '/' || buf[len - 1u] == '\\'))
        buf[--len] = '\0';
    if (len == 0u) return 0;
    for (size_t i = start + 1u; i < len; i++) {
        if (buf[i] == '/' || buf[i] == '\\') {
            char save = buf[i];
            buf[i] = '\0';
            if (buf[0] != '\0' && !path_is_dir(buf)) {
                if (TF_MKDIR(buf) != 0 && !path_is_dir(buf)) {
                    buf[i] = save;
                    return 0;
                }
            }
            buf[i] = save;
        }
    }
    if (!path_is_dir(buf)) {
        if (TF_MKDIR(buf) != 0 && !path_is_dir(buf)) return 0;
    }
    return 1;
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

/* ------------------------------------------------------------ subcommands */

static void print_cameras(void) {
    int total = 0;
    for (int i = 0; i < TF_LEVEL_COUNT; i++)
        total += k_levels[i].camera_count;
    printf("mt_test_frames: CAMERAS total=%d\n", total);
    for (int i = 0; i < TF_LEVEL_COUNT; i++) {
        printf("LEVEL %s PATH %s CAMERAS %d\n", k_levels[i].name,
               k_levels[i].rel_path, k_levels[i].camera_count);
        for (int j = 0; j < k_levels[i].camera_count; j++) {
            printf("CAMERA %s %s %s\n", k_levels[i].name,
                   k_levels[i].cameras[j].name,
                   k_levels[i].cameras[j].spec);
        }
    }
}

/* ------------------------------------------------------------- camera build */

static void vec3_norm(float v[3]) {
    float len2 = v[0] * v[0] + v[1] * v[1] + v[2] * v[2];
    if (len2 > 1e-20f) {
        float inv = 1.0f / sqrtf(len2);
        v[0] *= inv;
        v[1] *= inv;
        v[2] *= inv;
    }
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

static int parse_camera_spec(const char* s, float pos[3], float fwd[3],
                             float* out_fov) {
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
    yaw = vals[3] * (TF_PI / 180.0f);
    pitch = vals[4] * (TF_PI / 180.0f);
    fov = (n == 6) ? vals[5] : 120.0f;
    if (!(fov > 1.0f && fov < 179.0f)) return 0;
    cp = cosf(pitch);
    pos[0] = vals[0];
    pos[1] = vals[1];
    pos[2] = vals[2];
    fwd[0] = sinf(yaw) * cp;
    fwd[1] = sinf(pitch);
    fwd[2] = -cosf(yaw) * cp;
    *out_fov = fov;
    return f32_finite(pos[0]) && f32_finite(pos[1]) && f32_finite(pos[2]) &&
           f32_finite(fwd[0]) && f32_finite(fwd[1]) && f32_finite(fwd[2]);
}

static int build_rr_camera(const char* spec, float lens_k1, float lens_k2,
                           int width, int height, rr_camera* cam) {
    float pos[3];
    float f[3];
    float fov_deg;
    float up[3] = { 0.0f, 1.0f, 0.0f };
    float s[3];
    float slen2;
    float u[3];
    float aspect;
    float fovx;
    float fy;
    const float near_m = 0.05f;
    const float far_m = 400.0f;
    if (!parse_camera_spec(spec, pos, f, &fov_deg)) return 0;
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
    cam->view[12] = -(s[0] * pos[0] + s[1] * pos[1] + s[2] * pos[2]);
    cam->view[1] = u[0];
    cam->view[5] = u[1];
    cam->view[9] = u[2];
    cam->view[13] = -(u[0] * pos[0] + u[1] * pos[1] + u[2] * pos[2]);
    cam->view[2] = -f[0];
    cam->view[6] = -f[1];
    cam->view[10] = -f[2];
    cam->view[14] = f[0] * pos[0] + f[1] * pos[1] + f[2] * pos[2];
    cam->view[15] = 1.0f;
    aspect = (height > 0) ? (float)width / (float)height : 1.0f;
    fovx = fov_deg * (TF_PI / 180.0f);
    fy = 1.0f / tanf(fovx * 0.5f);
    cam->proj[0] = fy / aspect;
    cam->proj[5] = fy;
    cam->proj[10] = -(far_m + near_m) / (far_m - near_m);
    cam->proj[11] = -1.0f;
    cam->proj[14] = -2.0f * far_m * near_m / (far_m - near_m);
    cam->fov_deg = fov_deg;
    cam->cam_tilt_deg = 0.0f;
    cam->lens_k1 = lens_k1;
    cam->lens_k2 = lens_k2;
    cam->pos.x = pos[0];
    cam->pos.y = pos[1];
    cam->pos.z = pos[2];
    cam->forward.x = f[0];
    cam->forward.y = f[1];
    cam->forward.z = f[2];
    cam->near_m = near_m;
    cam->far_m = far_m;
    cam->aspect = aspect;
    return 1;
}

static int level_spawn_pos(const rr_level_gpu* lvl, float out[3]) {
    const rr_sec* spwn = rr__find_section(lvl, "SPWN");
    const uint8_t* img = lvl->image;
    uint32_t chosen = 0u;
    int found = 0;
    if (spwn && spwn->count > 0u) {
        for (uint32_t i = 0u; i < spwn->count; i++) {
            const uint8_t* e =
                img + (size_t)(spwn->offset + 64ull * (uint64_t)i);
            if (rr__rd_u32(e + 4) == 0u) {
                chosen = i;
                found = 1;
                break;
            }
        }
        if (!found) chosen = 0u;
        {
            const uint8_t* p =
                img + (size_t)(spwn->offset + 64ull * (uint64_t)chosen);
            out[0] = rr__rd_f32(p + 8);
            out[1] = rr__rd_f32(p + 12);
            out[2] = rr__rd_f32(p + 16);
            if (f32_finite(out[0]) && f32_finite(out[1]) &&
                f32_finite(out[2]))
                return 1;
        }
    }
    {
        rr_level_info info;
        memset(&info, 0, sizeof(info));
        info.struct_size = (uint32_t)sizeof(info);
        if (rr_level_info_get(lvl, &info) != (mt_status)RR_OK) {
            memset(&info, 0, sizeof(info));
        }
        out[0] = (info.bounds_min[0] + info.bounds_max[0]) * 0.5f;
        out[1] = (info.bounds_min[1] + info.bounds_max[1]) * 0.5f;
        out[2] = (info.bounds_min[2] + info.bounds_max[2]) * 0.5f;
        if (!f32_finite(out[0]) || !f32_finite(out[1]) ||
            !f32_finite(out[2])) {
            out[0] = 0.0f;
            out[1] = 0.0f;
            out[2] = 0.0f;
        }
    }
    return 1;
}

/* ------------------------------------------------------------ analog params */

static uint32_t hash_str32(uint32_t h, const char* s) {
    if (!s) s = "";
    while (*s) {
        h ^= (uint32_t)(unsigned char)*s++;
        h *= 0x01000193u;
    }
    h ^= 0xFFu;
    h *= 0x01000193u;
    return h;
}

static uint32_t hash_mix32(uint32_t h, uint32_t v) {
    h ^= v + 0x9E3779B9u + (h << 6) + (h >> 2);
    return h;
}

static float compute_noise_seed(const tf_opts* o, const char* level_name,
                                const char* cam_name, int profile_idx) {
    uint32_t h;
    float snrf;
    uint32_t bits;
    if (o->noise_seed_set) {
        float s = o->noise_seed;
        if (s < 0.0f) s = 0.0f;
        if (s >= 1.0f) s = 0.99999994f;
        return s;
    }
    h = 0x811C9DC5u;
    h = hash_str32(h, "T-072");
    h = hash_str32(h, level_name);
    h = hash_str32(h, cam_name);
    snrf = o->snr_db;
    memcpy(&bits, &snrf, sizeof(bits));
    h = hash_mix32(h, bits);
    h = hash_mix32(h, (uint32_t)o->frame_index);
    h = hash_mix32(h, (uint32_t)profile_idx);
    h ^= h >> 16;
    h *= 0x7FEB352Du;
    h ^= h >> 15;
    h *= 0x846CA68Bu;
    h ^= h >> 16;
    {
        float seed = (float)(h >> 8) * (1.0f / 16777216.0f);
        if (!(seed >= 0.0f && seed < 1.0f)) seed = 0.0f;
        return seed;
    }
}

static int build_analog_params(const tf_opts* o, const char* level_name,
                               const char* cam_name, const float spawn[3],
                               mt_analog_params* out) {
    float seed = compute_noise_seed(o, level_name, cam_name,
                                    (int)o->profile);
    if (o->profile == TF_PROF_CLEAN) {
        mt_analog_clean(out);
        out->noise_seed = seed;
        if (o->motion_x != 0.0f || o->motion_y != 0.0f)
            out->flags |= MT_POSTF_MOTION_BLUR;
        if (o->roll_shear != 0.0f || o->roll_shift_y != 0.0f)
            out->flags |= MT_POSTF_ROLLING_SHUT;
        return 1;
    }
    {
        mt_link_desc ld;
        mt_video_link link;
        mt_analog_tuning tuning;
        mt_quat ident = { 0.0f, 0.0f, 0.0f, 1.0f };
        mt_vec3 pos;
        mt_status st;
        float agc_state = 1.0f;
        float freeze_state = 0.0f;
        uint32_t mask;
        const float dt_s = 1.0f / 60.0f;
        memset(&ld, 0, sizeof(ld));
        ld.freq_mhz = 5800.0f;
        ld.tx_power_dbm = 27.0f;
        ld.tx_gain_dbi = 2.0f;
        ld.rx_gain_dbi = 2.0f;
        ld.cable_loss_db = 0.5f;
        ld.rx_noise_figure_db = 4.0f;
        ld.rx_bandwidth_mhz = 8.0f;
        ld.snr_usable_db = 6.0f;
        ld.pol_loss_linear_db = 0.0f;
        ld.multipath_gain = 0.0f;
        ld.range_scale = 1.0f;
        ld.fresnel_samples = 0;
        pos.x = spawn[0];
        pos.y = spawn[1];
        pos.z = spawn[2];
        memset(&link, 0, sizeof(link));
        st = mt_link_eval(&link, &ld, pos, &ident, pos, &ident, NULL, NULL,
                          0.0f);
        if (st != MT_OK) return 0;
        /* OQ-1: pilot position = spawn point; SNR is set explicitly here. */
        link.snr_db = o->snr_db;
        if (link.snr_db < ld.snr_usable_db)
            link.flags |= MT_LINKF_OVER_RANGE;
        else
            link.flags &= ~(uint32_t)MT_LINKF_OVER_RANGE;
        mt_analog_defaults(&tuning);
        mt_analog_from_link(out, &link, &tuning, dt_s, &agc_state,
                            &freeze_state);
        if (!f32_finite(out->noise) || !f32_finite(out->snow) ||
            !f32_finite(out->chroma_bleed) || !f32_finite(out->ringing) ||
            !f32_finite(out->ghost) || !f32_finite(out->sync_jitter) ||
            !f32_finite(out->tear) || !f32_finite(out->roll_lines_s) ||
            !f32_finite(out->saturation) || !f32_finite(out->vignette) ||
            !f32_finite(out->chroma_shift_px) || !f32_finite(out->dirt) ||
            !f32_finite(out->agc_gain) || !f32_finite(out->interlace))
            return 0;
        mask = mt_post_feature_mask(o->profile == TF_PROF_LOW
                                        ? MT_POST_LOW
                                        : (o->profile == TF_PROF_MEDIUM
                                               ? MT_POST_MEDIUM
                                               : MT_POST_HIGH));
        out->flags &= mask;
        /* T-083: explicit CLI motion/roll parameters enable their flags even
         * when the selected profile mask (LOW/MEDIUM) omits them. */
        if (o->motion_x != 0.0f || o->motion_y != 0.0f)
            out->flags |= MT_POSTF_MOTION_BLUR;
        if (o->roll_shear != 0.0f || o->roll_shift_y != 0.0f)
            out->flags |= MT_POSTF_ROLLING_SHUT;
        out->noise_seed = seed;
        return 1;
    }
}

/* -------------------------------------------------------------------- OSD */

static void osd_fill_row(fc_osd_frame* fr, int row, int col, const char* s,
                         uint8_t attr) {
    if (row < 0 || row >= FC_OSD_ROWS) return;
    for (int i = 0; s[i] != '\0' && col + i < FC_OSD_COLS; i++) {
        if (col + i < 0) continue;
        fr->ch[row][col + i] = (uint8_t)(unsigned char)s[i];
        fr->attr[row][col + i] = attr;
    }
}

static void osd_upper(const char* in, char* out, size_t cap) {
    size_t i = 0;
    if (cap == 0) return;
    for (; in && in[i] != '\0' && i + 1u < cap; i++)
        out[i] = (char)toupper((unsigned char)in[i]);
    out[i] = '\0';
}

static void fmt_num(double v, char* out, size_t cap) {
    char tmp[64];
    size_t n;
    if (v == 0.0) v = 0.0; /* normalize -0 */
    snprintf(tmp, sizeof(tmp), "%.3f", v);
    n = strlen(tmp);
    while (n > 0u && tmp[n - 1u] == '0') tmp[--n] = '\0';
    if (n > 0u && tmp[n - 1u] == '.') tmp[--n] = '\0';
    if (n == 0u) {
        snprintf(tmp, sizeof(tmp), "0");
        n = 1u;
    }
    snprintf(out, cap, "%s", tmp);
}

static void build_osd_frame(fc_osd_frame* fr, uint32_t seq,
                            const char* level_name, const char* cam_name,
                            float snr_db) {
    char cam_up[64];
    char lvl_up[64];
    char snr_s[32];
    char line[160];
    memset(fr, 0, sizeof(*fr));
    fr->mode = (uint8_t)FC_OSD_MODE_MAX7456;
    fr->cols = (uint8_t)FC_OSD_COLS;
    fr->rows = (uint8_t)FC_OSD_ROWS;
    fr->seq = seq;
    fr->blink_phase = 0u;
    fr->flags = 0u;
    fr->font_rev = 0u;
    osd_fill_row(fr, 2, 3, "AIR", (uint8_t)(FC_OSD_ATTR_BLINK | 1u));
    osd_fill_row(fr, 2, 18, "22.2V", 0u);
    osd_fill_row(fr, 3, 3, "00:23", 0u);
    osd_fill_row(fr, 3, 18, "RSSI 99", 0u);
    osd_upper(cam_name, cam_up, sizeof(cam_up));
    osd_fill_row(fr, 12, 3, cam_up, 0u);
    osd_upper(level_name, lvl_up, sizeof(lvl_up));
    fmt_num((double)snr_db, snr_s, sizeof(snr_s));
    snprintf(line, sizeof(line), "T-072 %.24s SNR %.16s", lvl_up, snr_s);
    if (strlen(line) > 24u) line[24] = '\0';
    osd_fill_row(fr, 13, 3, line, 0u);
}

/* -------------------------------------------------------------- frame plan */

typedef struct {
    int level_idx;
    int cam_idx;
    char filename[192];
} tf_plan_item;

typedef struct {
    const char* level_name;
    const char* cam_name;
    const char* spec;
    char filename[192];
    long bytes;
    uint64_t rr_hash;
    uint64_t png_fnv;
    mt_analog_params analog;
} tf_result;

static void fmt_part_num(double v, char* out, size_t cap) {
    size_t i;
    fmt_num(v, out, cap);
    for (i = 0; out[i] != '\0'; i++) {
        if (out[i] == '.') out[i] = 'p';
    }
}

static int build_filename(char* out, size_t cap, const tf_opts* o,
                          const tf_level* lvl, const tf_camera* cam) {
    char snr_s[32];
    char snr_part[48];
    char frame_part[32];
    char seed_part[48];
    char motion_part[96];
    char roll_part[96];
    const char* osd_part;
    snr_part[0] = '\0';
    frame_part[0] = '\0';
    seed_part[0] = '\0';
    motion_part[0] = '\0';
    roll_part[0] = '\0';
    if (o->profile != TF_PROF_CLEAN) {
        fmt_num((double)o->snr_db, snr_s, sizeof(snr_s));
        snprintf(snr_part, sizeof(snr_part), "_snr%s", snr_s);
    }
    if (!o->osd)
        osd_part = "_noosd";
    else if (o->osd_readable)
        osd_part = "_osd_readable";
    else
        osd_part = "_osd";
    if (o->frame_index != 0)
        snprintf(frame_part, sizeof(frame_part), "_f%d", o->frame_index);
    if (o->noise_seed_set) {
        char seed_s[32];
        snprintf(seed_s, sizeof(seed_s), "%.3f", (double)o->noise_seed);
        for (char* p = seed_s; *p; p++) {
            if (*p == '.') *p = 'p';
        }
        snprintf(seed_part, sizeof(seed_part), "_ns%s", seed_s);
    }
    if (o->motion_set || o->motion_x != 0.0f || o->motion_y != 0.0f) {
        char xs[32];
        char ys[32];
        fmt_part_num((double)o->motion_x, xs, sizeof(xs));
        fmt_part_num((double)o->motion_y, ys, sizeof(ys));
        snprintf(motion_part, sizeof(motion_part), "_mx%s_my%s", xs, ys);
    }
    if (o->roll_set || o->roll_shear != 0.0f || o->roll_shift_y != 0.0f) {
        char ss[32];
        char ys[32];
        fmt_part_num((double)o->roll_shear, ss, sizeof(ss));
        fmt_part_num((double)o->roll_shift_y, ys, sizeof(ys));
        snprintf(roll_part, sizeof(roll_part), "_rs%s_ry%s", ss, ys);
    }
    {
        int n = snprintf(out, cap, "%s__%s__%s_%s%s%s%s%s%s%s.png",
                         lvl->name, cam->name, cam_profile_code(o->cam_profile_id),
                         profile_name(o->profile), snr_part, osd_part,
                         frame_part, seed_part, motion_part, roll_part);
        if (n <= 0 || (size_t)n >= cap) return 0;
    }
    return 1;
}

/* ------------------------------------------------------------ report write */

static int write_report(const char* path, const tf_opts* o,
                        const tf_result* results, int n_results) {
    char tmp[4096];
    FILE* f;
    int ok = 1;
    if (strlen(path) + 5u >= sizeof(tmp)) return 0;
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    f = fopen(tmp, "wb");
    if (!f) return 0;
    fprintf(f, "{\n");
    fprintf(f, "  \"format_version\": 1,\n");
    fprintf(f, "  \"tool\": \"mt_test_frames\",\n");
    fprintf(f, "  \"width\": %d,\n", o->width);
    fprintf(f, "  \"height\": %d,\n", o->height);
    fprintf(f, "  \"profile\": \"%s\",\n", profile_name(o->profile));
    fprintf(f, "  \"snr_db\": %.6f,\n", (double)o->snr_db);
    fprintf(f, "  \"osd\": %s,\n", o->osd ? "true" : "false");
    fprintf(f, "  \"osd_readable\": %s,\n",
            o->osd_readable ? "true" : "false");
    fprintf(f, "  \"camera_profile\": \"%s\",\n",
            cam_profile_code(o->cam_profile_id));
    fprintf(f, "  \"camera_profiles\": \"lens k1/k2 only; FOV from camera spec\",\n");
    fprintf(f, "  \"frame_index\": %d,\n", o->frame_index);
    fprintf(f, "  \"time_s\": %.6f,\n", 1.0);
    fprintf(f, "  \"motion_x\": %.6f,\n", (double)o->motion_x);
    fprintf(f, "  \"motion_y\": %.6f,\n", (double)o->motion_y);
    fprintf(f, "  \"roll_shear\": %.6f,\n", (double)o->roll_shear);
    fprintf(f, "  \"roll_shift_y\": %.6f,\n", (double)o->roll_shift_y);
    fprintf(f, "  \"analog_source\": \"%s\",\n",
            o->profile == TF_PROF_CLEAN
                ? "mt_analog_clean"
                : "mt_link_eval(spawn)+mt_analog_from_link+mt_post_feature_mask");
    fprintf(f, "  \"frames\": [\n");
    for (int i = 0; i < n_results; i++) {
        const tf_result* r = &results[i];
        const mt_analog_params* a = &r->analog;
        fprintf(f, "    {\n");
        fprintf(f, "      \"level\": \"%s\",\n", r->level_name);
        fprintf(f, "      \"camera\": \"%s\",\n", r->cam_name);
        fprintf(f, "      \"spec\": \"%s\",\n", r->spec);
        fprintf(f, "      \"file\": \"%s\",\n", r->filename);
        fprintf(f, "      \"width\": %d,\n", o->width);
        fprintf(f, "      \"height\": %d,\n", o->height);
        fprintf(f, "      \"bytes\": %ld,\n", r->bytes);
        fprintf(f, "      \"rr_ref_hash\": \"0x%016llx\",\n",
                (unsigned long long)r->rr_hash);
        fprintf(f, "      \"png_fnv1a64\": \"0x%016llx\",\n",
                (unsigned long long)r->png_fnv);
        fprintf(f, "      \"noise_seed\": %.6f,\n", (double)a->noise_seed);
        fprintf(f, "      \"analog\": {\n");
        fprintf(f, "        \"noise\": %.6f,\n", (double)a->noise);
        fprintf(f, "        \"snow\": %.6f,\n", (double)a->snow);
        fprintf(f, "        \"chroma_bleed\": %.6f,\n",
                (double)a->chroma_bleed);
        fprintf(f, "        \"ringing\": %.6f,\n", (double)a->ringing);
        fprintf(f, "        \"ghost\": %.6f,\n", (double)a->ghost);
        fprintf(f, "        \"ghost_offset_px\": %.6f,\n",
                (double)a->ghost_offset_px);
        fprintf(f, "        \"sync_jitter\": %.6f,\n",
                (double)a->sync_jitter);
        fprintf(f, "        \"tear\": %.6f,\n", (double)a->tear);
        fprintf(f, "        \"roll_lines_s\": %.6f,\n",
                (double)a->roll_lines_s);
        fprintf(f, "        \"saturation\": %.6f,\n", (double)a->saturation);
        fprintf(f, "        \"vignette\": %.6f,\n", (double)a->vignette);
        fprintf(f, "        \"chroma_shift_px\": %.6f,\n",
                (double)a->chroma_shift_px);
        fprintf(f, "        \"dirt\": %.6f,\n", (double)a->dirt);
        fprintf(f, "        \"agc_gain\": %.6f,\n", (double)a->agc_gain);
        fprintf(f, "        \"interlace\": %.6f,\n", (double)a->interlace);
        fprintf(f, "        \"flags\": %u\n", (unsigned)a->flags);
        fprintf(f, "      }\n");
        fprintf(f, "    }%s\n", (i + 1 < n_results) ? "," : "");
    }
    fprintf(f, "  ]\n");
    fprintf(f, "}\n");
    if (ferror(f)) ok = 0;
    if (fclose(f) != 0) ok = 0;
    if (!ok) {
        remove(tmp);
        return 0;
    }
    if (o->force) remove(path);
    if (rename(tmp, path) != 0) {
        remove(tmp);
        return 0;
    }
    return 1;
}

/* ---------------------------------------------------------------- main */

int main(int argc, char** argv) {
    tf_opts o;
    tf_plan_item plan[TF_MAX_FRAMES];
    tf_result results[TF_MAX_FRAMES];
    int n_plan = 0;
    int n_results = 0;
    const tf_level* sel_levels[TF_LEVEL_COUNT];
    int n_sel = 0;
    int rc = 1;
    float lens_k1 = 0.0f;
    float lens_k2 = 0.0f;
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
    uint8_t* pixels = NULL;
    int stride;
    uint8_t* lvl_bytes = NULL;
    uint32_t osd_seq = 0u;
    int out_dir_ready = 0;

    memset(&o, 0, sizeof(o));
    o.level_name = "all";
    o.camera_name = "all";
    o.level_dir = ".";
    o.width = 640;
    o.height = 360;
    o.profile = TF_PROF_CLEAN;
    o.snr_db = 28.0f;
    o.osd = 1;
    o.cam_profile_id = (int)MT_CAM_PROFILE_P1_RATEL2;

    for (int i = 1; i < argc; i++) {
        const char* a = argv[i];
        if (strcmp(a, "--help") == 0 || strcmp(a, "-h") == 0) {
            o.help = 1;
        } else if (strcmp(a, "--list-cameras") == 0) {
            o.list_cameras = 1;
        } else if (strcmp(a, "--force") == 0) {
            o.force = 1;
        } else if (strcmp(a, "--analog") == 0) {
            o.analog_flag = 1;
        } else if (strcmp(a, "--osd") == 0) {
            o.osd = 1;
        } else if (strcmp(a, "--no-osd") == 0) {
            o.osd = 0;
        } else if (strcmp(a, "--osd-readable") == 0) {
            o.osd_readable = 1;
        } else if (strcmp(a, "--level") == 0 && i + 1 < argc) {
            o.level_name = argv[++i];
        } else if (strcmp(a, "--camera") == 0 && i + 1 < argc) {
            o.camera_name = argv[++i];
        } else if (strcmp(a, "--out") == 0 && i + 1 < argc) {
            o.out_dir = argv[++i];
        } else if (strcmp(a, "--level-dir") == 0 && i + 1 < argc) {
            o.level_dir = argv[++i];
        } else if (strcmp(a, "--report") == 0 && i + 1 < argc) {
            o.report_path = argv[++i];
        } else if (strcmp(a, "--width") == 0 && i + 1 < argc) {
            if (!parse_int_range(argv[++i], 1, TF_MAX_DIM, &o.width)) {
                err_msg("MT-E-ARG", "--width expects an integer 1..%d",
                        TF_MAX_DIM);
                return 1;
            }
        } else if (strcmp(a, "--height") == 0 && i + 1 < argc) {
            if (!parse_int_range(argv[++i], 1, TF_MAX_DIM, &o.height)) {
                err_msg("MT-E-ARG", "--height expects an integer 1..%d",
                        TF_MAX_DIM);
                return 1;
            }
        } else if (strcmp(a, "--profile") == 0 && i + 1 < argc) {
            const char* v = argv[++i];
            if (ci_eq(v, "clean"))
                o.profile = TF_PROF_CLEAN;
            else if (ci_eq(v, "low"))
                o.profile = TF_PROF_LOW;
            else if (ci_eq(v, "medium"))
                o.profile = TF_PROF_MEDIUM;
            else if (ci_eq(v, "high"))
                o.profile = TF_PROF_HIGH;
            else {
                err_msg("MT-E-ARG",
                        "--profile expects clean|low|medium|high (got '%s')",
                        v);
                return 1;
            }
            o.profile_set = 1;
        } else if (strcmp(a, "--snr") == 0 && i + 1 < argc) {
            if (!parse_float_range(argv[++i], -150.0f, 100.0f, &o.snr_db)) {
                err_msg("MT-E-ARG",
                        "--snr expects a finite number -150..100 dB");
                return 1;
            }
            o.snr_set = 1;
        } else if (strcmp(a, "--noise-seed") == 0 && i + 1 < argc) {
            if (!parse_float_range(argv[++i], 0.0f, 1.0f, &o.noise_seed)) {
                err_msg("MT-E-ARG", "--noise-seed expects a number 0..1");
                return 1;
            }
            o.noise_seed_set = 1;
        } else if (strcmp(a, "--frame-index") == 0 && i + 1 < argc) {
            if (!parse_int_range(argv[++i], 0, 1000000, &o.frame_index)) {
                err_msg("MT-E-ARG",
                        "--frame-index expects an integer 0..1000000");
                return 1;
            }
        } else if (strcmp(a, "--camera-profile") == 0 && i + 1 < argc) {
            const char* v = argv[++i];
            if (!parse_cam_profile(v, &o.cam_profile_id)) {
                err_msg("MT-E-ARG",
                        "--camera-profile expects P1|P2|P3|P3_169|P4|P4_169|"
                        "P5|none (got '%s')",
                        v);
                return 1;
            }
        } else if (strcmp(a, "--motion-x") == 0 && i + 1 < argc) {
            if (!parse_float_range(argv[++i], -1.0f, 1.0f, &o.motion_x)) {
                err_msg("MT-E-ARG",
                        "--motion-x expects a finite number -1..1");
                return 1;
            }
            o.motion_set = 1;
        } else if (strcmp(a, "--motion-y") == 0 && i + 1 < argc) {
            if (!parse_float_range(argv[++i], -1.0f, 1.0f, &o.motion_y)) {
                err_msg("MT-E-ARG",
                        "--motion-y expects a finite number -1..1");
                return 1;
            }
            o.motion_set = 1;
        } else if (strcmp(a, "--roll-shear") == 0 && i + 1 < argc) {
            if (!parse_float_range(argv[++i], -1.0f, 1.0f, &o.roll_shear)) {
                err_msg("MT-E-ARG",
                        "--roll-shear expects a finite number -1..1");
                return 1;
            }
            o.roll_set = 1;
        } else if (strcmp(a, "--roll-shift-y") == 0 && i + 1 < argc) {
            if (!parse_float_range(argv[++i], -1.0f, 1.0f, &o.roll_shift_y)) {
                err_msg("MT-E-ARG",
                        "--roll-shift-y expects a finite number -1..1");
                return 1;
            }
            o.roll_set = 1;
        } else {
            err_msg("MT-E-ARG", "unknown or incomplete argument: %s", a);
            return 1;
        }
    }

    if (o.help) {
        usage(stdout);
        return 0;
    }
    if (o.list_cameras) {
        print_cameras();
        return 0;
    }
    if (!o.out_dir) {
        err_msg("MT-E-ARG", "--out <dir> is required");
        return 1;
    }
    if (o.osd_readable && !o.osd) {
        err_msg("MT-E-ARG", "--osd-readable cannot be combined with --no-osd");
        return 1;
    }
    if ((uint64_t)(uint32_t)o.width * (uint64_t)(uint32_t)o.height >
        (uint64_t)TF_MAX_PIXELS) {
        err_msg("MT-E-ARG", "image %dx%d exceeds limit (%u pixels)", o.width,
                o.height, (unsigned)TF_MAX_PIXELS);
        return 1;
    }
    if (o.analog_flag && !o.profile_set) o.profile = TF_PROF_MEDIUM;
    if (o.snr_set && !o.profile_set) o.profile = TF_PROF_MEDIUM;
    if (o.cam_profile_id >= 0) {
        const mt_cam_profile_info* info =
            mt_cam_profile_get_info((mt_cam_profile_id)o.cam_profile_id);
        if (!info) {
            err_msg("MT-E-INTERNAL", "camera profile metadata missing");
            return 4;
        }
        lens_k1 = info->k1;
        lens_k2 = info->k2;
    }

    /* select levels */
    for (int i = 0; i < TF_LEVEL_COUNT; i++) {
        if (ci_eq(o.level_name, "all") || ci_eq(o.level_name, k_levels[i].name))
            sel_levels[n_sel++] = &k_levels[i];
    }
    if (n_sel == 0) {
        err_msg("MT-E-ARG", "unknown level '%s' (race_ring|bando|all)",
                o.level_name);
        return 1;
    }

    /* select cameras and precompute file names */
    {
        int matched = 0;
        for (int li = 0; li < n_sel; li++) {
            const tf_level* lvl = sel_levels[li];
            for (int ci = 0; ci < lvl->camera_count; ci++) {
                const tf_camera* cam = &lvl->cameras[ci];
                if (!ci_eq(o.camera_name, "all") &&
                    !ci_eq(o.camera_name, cam->name))
                    continue;
                if (n_plan >= TF_MAX_FRAMES) {
                    err_msg("MT-E-INTERNAL", "frame plan overflow");
                    return 4;
                }
                plan[n_plan].level_idx = (int)(lvl - k_levels);
                plan[n_plan].cam_idx = ci;
                if (!build_filename(plan[n_plan].filename,
                                    sizeof(plan[n_plan].filename), &o, lvl,
                                    cam)) {
                    err_msg("MT-E-INTERNAL", "file name too long");
                    return 4;
                }
                n_plan++;
                matched++;
            }
        }
        if (matched == 0) {
            err_msg("MT-E-ARG", "unknown camera '%s'", o.camera_name);
            return 1;
        }
    }

    /* preflight: existing outputs */
    if (!o.force) {
        char path[4096];
        for (int i = 0; i < n_plan; i++) {
            FILE* chk;
            if (snprintf(path, sizeof(path), "%s/%s", o.out_dir,
                         plan[i].filename) <= 0 ||
                strlen(path) >= sizeof(path) - 2u) {
                err_msg("MT-E-ARG", "output path too long");
                return 1;
            }
            chk = fopen(path, "rb");
            if (chk) {
                fclose(chk);
                err_msg("MT-E-IO-EXISTS", "%s exists (use --force)", path);
                return 3;
            }
        }
        if (o.report_path) {
            FILE* chk = fopen(o.report_path, "rb");
            if (chk) {
                fclose(chk);
                err_msg("MT-E-IO-EXISTS", "%s exists (use --force)",
                        o.report_path);
                return 3;
            }
        }
    }

    /* preflight: level files exist */
    for (int li = 0; li < n_sel; li++) {
        char lpath[4096];
        FILE* chk;
        snprintf(lpath, sizeof(lpath), "%s/%s", o.level_dir,
                 sel_levels[li]->rel_path);
        if (strlen(lpath) >= sizeof(lpath) - 1u) {
            err_msg("MT-E-ARG", "level path too long");
            return 1;
        }
        chk = fopen(lpath, "rb");
        if (!chk) {
            err_msg("MT-E-IO-NOTFOUND", "cannot read level %s", lpath);
            return 3;
        }
        fclose(chk);
    }

    if (mt_platform_init() != 0) {
        err_msg("MT-E-GL-UNAVAILABLE", "mt_platform_init failed");
        return 2;
    }
    platform_up = 1;
    {
        mt_window_desc wd;
        memset(&wd, 0, sizeof(wd));
        wd.title = "mt_test_frames";
        /* Outer window size includes Win32 non-client chrome; keep the
         * default framebuffer >= W x H for capture-after-post. */
        wd.width = o.width + TF_OUTER_PAD;
        wd.height = o.height + TF_OUTER_PAD;
        wd.flags = 0u;
        st = mt_window_create(&wd, &win);
        if (st != MT_OK) {
            err_msg("MT-E-GL-UNAVAILABLE", "mt_window_create failed (%s)",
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
    cfg.width = o.width;
    cfg.height = o.height;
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

    if (o.osd) {
        st = rr_osd_set_font(fc_osd_font_builtin,
                             (size_t)FC_OSD_FONT_DATA_BYTES);
        if (st != MT_OK) {
            err_msg("MT-E-RENDER", "rr_osd_set_font failed: %s (%s)",
                    rr_status_string((rr_status)st), rr_last_error());
            rc = 1;
            goto done;
        }
        st = rr_osd_set_mode(RR_OSD_SD);
        if (st != MT_OK) {
            err_msg("MT-E-RENDER", "rr_osd_set_mode failed: %s (%s)",
                    rr_status_string((rr_status)st), rr_last_error());
            rc = 1;
            goto done;
        }
        rr_osd_set_layout(0.0f, 0.0f, (float)MT_FPV_RASTER_W / (float)FC_OSD_COLS,
                          (float)MT_FPV_RASTER_H / (float)FC_OSD_ROWS);
        rr_osd_set_palette(0xFFFAF5F2u, 0xE6140E0Bu, 0xB3BDA79Au);
        rr_osd_set_invert(0u);
        rr_osd_set_enabled(1u);
    }

    if (!ensure_dir(o.out_dir)) {
        err_msg("MT-E-IO-WRITE", "cannot create output directory %s",
                o.out_dir);
        rc = 3;
        goto done;
    }
    out_dir_ready = 1;

    stride = o.width * 4;
    pixels = (uint8_t*)malloc((size_t)stride * (size_t)o.height);
    if (!pixels) {
        err_msg("MT-E-INTERNAL", "out of memory for %dx%d image", o.width,
                o.height);
        rc = 4;
        goto done;
    }

    for (int li = 0; li < n_sel; li++) {
        const tf_level* lvl = sel_levels[li];
        rr_level_gpu* lvl_gpu = NULL;
        rr_camera cam;
        float spawn[3];
        char lpath[4096];
        size_t lvl_size = 0;
        uint32_t level_id;

        snprintf(lpath, sizeof(lpath), "%s/%s", o.level_dir, lvl->rel_path);
        lvl_bytes = slurp_file(lpath, &lvl_size);
        if (!lvl_bytes) {
            err_msg("MT-E-IO-NOTFOUND", "cannot read level %s", lpath);
            rc = 3;
            goto done;
        }
        rst = (rr_status)rr_level_load(lvl_bytes, lvl_size, &lvl_gpu);
        free(lvl_bytes);
        lvl_bytes = NULL;
        if (rst != RR_OK) {
            err_msg("MT-E-FORMAT", "cannot load level %s: %s (%s)", lpath,
                    rr_status_string(rst), rr_last_error());
            rc = (rst == RR_ERR_NOMEM) ? 4 : 1;
            goto done;
        }
        st = rr_upload_level(lvl_gpu);
        if (st != MT_OK) {
            err_msg("MT-E-RENDER", "rr_upload_level failed: %s (%s)",
                    rr_status_string((rr_status)st), rr_last_error());
            rr_level_free(lvl_gpu);
            rc = 1;
            goto done;
        }
        level_id = rr_level_id();
        if (level_id == 0u) {
            err_msg("MT-E-RENDER", "rr_level_id returned 0 after upload");
            rr_level_unload();
            rr_level_free(lvl_gpu);
            rc = 1;
            goto done;
        }
        (void)level_spawn_pos(lvl_gpu, spawn);

        for (int pi = 0; pi < n_plan; pi++) {
            const tf_level* plvl = &k_levels[plan[pi].level_idx];
            const tf_camera* pcam = &plvl->cameras[plan[pi].cam_idx];
            tf_result* res = &results[n_results];
            mt_analog_params analog;
            fc_osd_frame ofr;
            rr_frame_desc fd;
            rr_stats stats;
            rr_image img;
            uint64_t hash;
            char final_path[4096];
            char tmp_path[4096];
            uint64_t png_fnv = 0u;
            long png_size = 0;
            uint32_t consumed = 0u;
            uint32_t rflags = RR_FLAG_CAPTURE;

            if (plvl != lvl) continue;

            if (!build_rr_camera(pcam->spec, lens_k1, lens_k2, o.width,
                                 o.height, &cam)) {
                err_msg("MT-E-ARG", "cannot build camera for %s/%s",
                        plvl->name, pcam->name);
                rr_level_unload();
                rr_level_free(lvl_gpu);
                rc = 1;
                goto done;
            }
            if (!build_analog_params(&o, plvl->name, pcam->name, spawn,
                                     &analog)) {
                err_msg("MT-E-RENDER", "analog parameter build failed");
                rr_level_unload();
                rr_level_free(lvl_gpu);
                rc = 1;
                goto done;
            }

            memset(&fd, 0, sizeof(fd));
            fd.struct_size = (uint32_t)sizeof(fd);
            fd.states = NULL;
            fd.states_prev = NULL;
            fd.state_count = 0;
            fd.alpha = 0.0f;
            fd.osd = NULL;
            fd.cam = cam;
            fd.level_id = level_id;
            fd.time_of_day = 12.0f;
            fd.time_s = 1.0f;
            fd.viewport[0] = 0u;
            fd.viewport[1] = 0u;
            fd.viewport[2] = 0u;
            fd.viewport[3] = 0u;
            fd.analog = &analog;
            fd.motion_x = o.motion_x;
            fd.motion_y = o.motion_y;
            fd.roll_shear = o.roll_shear;
            fd.roll_shift_y = o.roll_shift_y;

            if (o.osd) {
                osd_seq++;
                build_osd_frame(&ofr, osd_seq, plvl->name, pcam->name,
                                o.snr_db);
                consumed = rr_osd_upload(&ofr);
                if (consumed != osd_seq) {
                    err_msg("MT-E-RENDER",
                            "rr_osd_upload returned %u (expected %u)",
                            (unsigned)consumed, (unsigned)osd_seq);
                    rr_level_unload();
                    rr_level_free(lvl_gpu);
                    rc = 1;
                    goto done;
                }
                fd.osd = &ofr;
                rflags |= RR_FLAG_OSD;
                if (o.osd_readable) rflags |= RR_FLAG_OSD_READABLE;
            }
            fd.flags = rflags;

            st = rr_render_frame(&fd);
            if (st != MT_OK) {
                err_msg("MT-E-RENDER", "rr_render_frame failed: %s (%s)",
                        rr_status_string((rr_status)st), rr_last_error());
                rr_level_unload();
                rr_level_free(lvl_gpu);
                rc = 1;
                goto done;
            }
            memset(&stats, 0, sizeof(stats));
            stats.struct_size = (uint32_t)sizeof(stats);
            rr_get_stats(&stats);

            memset(&img, 0, sizeof(img));
            img.struct_size = (uint32_t)sizeof(img);
            img.width = o.width;
            img.height = o.height;
            img.stride = stride;
            img.format = 0u;
            img.data = pixels;
            img.capacity = (size_t)stride * (size_t)o.height;
            st = rr_capture(&img);
            if (st != MT_OK) {
                err_msg("MT-E-RENDER", "rr_capture failed: %s (%s)",
                        rr_status_string((rr_status)st), rr_last_error());
                rr_level_unload();
                rr_level_free(lvl_gpu);
                rc = 1;
                goto done;
            }
            hash = rr_ref_hash(&img);

            if (snprintf(final_path, sizeof(final_path), "%s/%s", o.out_dir,
                         plan[pi].filename) <= 0 ||
                strlen(final_path) + 5u >= sizeof(final_path)) {
                err_msg("MT-E-INTERNAL", "output path too long");
                rr_level_unload();
                rr_level_free(lvl_gpu);
                rc = 4;
                goto done;
            }
            snprintf(tmp_path, sizeof(tmp_path), "%s.tmp", final_path);
            if (!write_png_rgb(tmp_path, o.width, o.height, pixels, stride)) {
                remove(tmp_path);
                err_msg("MT-E-IO-WRITE", "cannot write PNG %s", final_path);
                rr_level_unload();
                rr_level_free(lvl_gpu);
                rc = 3;
                goto done;
            }
            if (o.force) remove(final_path);
            if (rename(tmp_path, final_path) != 0) {
                remove(tmp_path);
                err_msg("MT-E-IO-WRITE", "cannot replace %s", final_path);
                rr_level_unload();
                rr_level_free(lvl_gpu);
                rc = 3;
                goto done;
            }
            if (!fnv1a64_file(final_path, &png_fnv, &png_size)) {
                err_msg("MT-E-IO-WRITE", "cannot read back %s", final_path);
                rr_level_unload();
                rr_level_free(lvl_gpu);
                rc = 3;
                goto done;
            }

            memset(res, 0, sizeof(*res));
            res->level_name = plvl->name;
            res->cam_name = pcam->name;
            res->spec = pcam->spec;
            snprintf(res->filename, sizeof(res->filename), "%s",
                     plan[pi].filename);
            res->bytes = png_size;
            res->rr_hash = hash;
            res->png_fnv = png_fnv;
            res->analog = analog;
            n_results++;

            printf("mt_test_frames: FRAME level=%s camera=%s file=%s "
                   "width=%d height=%d bytes=%ld draw_calls=%u triangles=%u "
                   "rr_hash=0x%016llx png_fnv=0x%016llx\n",
                   plvl->name, pcam->name, plan[pi].filename, o.width,
                   o.height, png_size, (unsigned)stats.draw_calls,
                   (unsigned)stats.triangles, (unsigned long long)hash,
                   (unsigned long long)png_fnv);
        }
        rr_level_unload();
        rr_level_free(lvl_gpu);
    }
    mt_gl_swap(glctx);

    if (o.report_path) {
        if (!write_report(o.report_path, &o, results, n_results)) {
            err_msg("MT-E-IO-WRITE", "cannot write report %s", o.report_path);
            rc = 3;
            goto done;
        }
    }

    printf("mt_test_frames: OK frames=%d width=%d height=%d profile=%s "
           "snr=%.2f osd=%d readable=%d camera_profile=%s out=%s%s%s\n",
           n_results, o.width, o.height, profile_name(o.profile),
           (double)o.snr_db, o.osd ? 1 : 0, o.osd_readable ? 1 : 0,
           cam_profile_code(o.cam_profile_id), o.out_dir,
           o.report_path ? " report=" : "",
           o.report_path ? o.report_path : "");
    rc = 0;

done:
    free(lvl_bytes);
    free(pixels);
    if (rr_up) rr_shutdown();
    if (bind_up) rr__core_unbind_gl();
    if (gl_up) mt_gl_destroy(glctx);
    if (win_up) mt_window_destroy(win);
    if (platform_up) mt_platform_shutdown();
    (void)out_dir_ready;
    return rc;
}
