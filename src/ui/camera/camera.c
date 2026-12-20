/* camera.c — реализация контракта include/mt_api/camera.h (T-069).
 *
 * Детерминированная презентационная математика: только float32, только
 * детерминированные mt_* из core_math (без libm), без аллокаций и без
 * глобального мутабельного состояния. Все функции, кроме явно мутирующих
 * caller-owned состояние, — чистые.
 */
#include "mt_api/camera.h"

#include "mt_api/core_math.h"

#include <stddef.h>
#include <stdint.h>

#define CAM_PI_F MT_PI_F
#define CAM_TWO_PI_F MT_TWO_PI
#define CAM_DEG2RAD MT_DEG_TO_RAD
#define CAM_RAD2DEG MT_RAD_TO_DEG
#define CAM_LOG10_2 0.3010299956639812f /* log10(2) */

/* ------------------------------------------------------------------ helpers */

static void cam_err_set(char* err, size_t cap, const char* msg) {
    if (err == NULL || cap == 0 || msg == NULL) return;
    size_t i = 0;
    while (msg[i] != '\0' && i + 1 < cap) {
        err[i] = msg[i];
        ++i;
    }
    err[i] = '\0';
}

static int cam_lens_model_ok(mt_lens_model m) {
    int v = (int)m;
    return v >= (int)MT_LENS_RECTILINEAR && v < (int)MT_LENS_MODEL_COUNT;
}

static float cam_log10(float x) {
    return mt_log2(x) * CAM_LOG10_2;
}

/* r = f * g(theta) по модели линзы (theta >= 0, радианы). */
static float lens_model_radius(mt_lens_model m, float f, float theta) {
    switch (m) {
    case MT_LENS_RECTILINEAR: {
        float t = theta;
        if (t > 1.55334303f) t = 1.55334303f;
        if (t < -1.55334303f) t = -1.55334303f;
        return f * mt_tan(t);
    }
    case MT_LENS_EQUIDISTANT:
        return f * theta;
    case MT_LENS_EQUISOLID:
        return 2.0f * f * mt_sin(0.5f * theta);
    case MT_LENS_STEREOGRAPHIC:
        return 2.0f * f * mt_tan(0.5f * theta);
    default:
        return f * theta;
    }
}

/* theta(r/f) — обратная к model_radius. r >= 0, f > 0. */
static float lens_model_theta(mt_lens_model m, float r, float f) {
    if (!(f > 0.0f) || !mt_is_finite(f)) return 0.0f;
    float rr = mt_fabsf(r);
    switch (m) {
    case MT_LENS_RECTILINEAR:
        return mt_atan2(rr, f);
    case MT_LENS_EQUIDISTANT:
        return rr / f;
    case MT_LENS_EQUISOLID: {
        float x = rr / (2.0f * f);
        if (x >= 1.0f) return CAM_PI_F;
        float s2 = 1.0f - x * x;
        if (s2 < 0.0f) s2 = 0.0f;
        return 2.0f * mt_atan2(x, mt_sqrt(s2));
    }
    case MT_LENS_STEREOGRAPHIC:
        return 2.0f * mt_atan2(rr, 2.0f * f);
    default:
        return rr / f;
    }
}

/* Sensor mm (после идеальной проекции) -> NDC с учётом Brown-Conrady и аспекта. */
static void lens_apply_distortion(const mt_lens_desc* d, float sx_mm, float sy_mm,
                                  float* ndc_x, float* ndc_y) {
    float hd = d->half_diag_mm;
    if (!(hd > 0.0f)) {
        *ndc_x = 0.0f;
        *ndc_y = 0.0f;
        return;
    }
    float nx = sx_mm / hd;
    float ny = sy_mm / hd;
    float r2 = nx * nx + ny * ny;
    float rad = 1.0f + d->k1 * r2 + d->k2 * r2 * r2;
    float tx = 2.0f * d->p1 * nx * ny + d->p2 * (r2 + 2.0f * nx * nx);
    float ty = d->p1 * (r2 + 2.0f * ny * ny) + 2.0f * d->p2 * nx * ny;
    float nxp = nx * rad + tx;
    float nyp = ny * rad + ty;
    *ndc_x = nxp * hd * d->ndc_per_mm_x;
    *ndc_y = nyp * hd * d->ndc_per_mm_y;
}

/* Инверсия Brown-Conrady (n' -> n) методом Ньютона (<= 8 итераций). */
static void lens_invert_distortion(const mt_lens_desc* d, float nxp, float nyp,
                                   float* nx, float* ny) {
    float u = nxp;
    float v = nyp;
    for (int iter = 0; iter < 8; ++iter) {
        float r2 = u * u + v * v;
        float rad = 1.0f + d->k1 * r2 + d->k2 * r2 * r2;
        float drad = d->k1 + 2.0f * d->k2 * r2;
        float tx = 2.0f * d->p1 * u * v + d->p2 * (r2 + 2.0f * u * u);
        float ty = d->p1 * (r2 + 2.0f * v * v) + 2.0f * d->p2 * u * v;
        float fx = u * rad + tx - nxp;
        float fy = v * rad + ty - nyp;
        if (mt_fabsf(fx) < 1.0e-7f && mt_fabsf(fy) < 1.0e-7f) break;
        float j11 = rad + 2.0f * u * u * drad + 2.0f * d->p1 * v + 6.0f * d->p2 * u;
        float j12 = 2.0f * u * v * drad + 2.0f * d->p1 * u + 2.0f * d->p2 * v;
        float j22 = rad + 2.0f * v * v * drad + 6.0f * d->p1 * v + 2.0f * d->p2 * u;
        float det = j11 * j22 - j12 * j12;
        if (mt_fabsf(det) < 1.0e-12f) break;
        float du = (j22 * fx - j12 * fy) / det;
        float dv = (-j12 * fx + j11 * fy) / det;
        u -= du;
        v -= dv;
        u = mt_clampf(u, -4.0f, 4.0f);
        v = mt_clampf(v, -4.0f, 4.0f);
    }
    *nx = u;
    *ny = v;
}

static int lens_ndc_visible(const mt_lens_desc* d, float nx, float ny) {
    float max_nx = 1.0f;
    if ((int)d->aspect_mode == (int)MT_ASPECT_LETTERBOX) max_nx = 0.75f;
    const float eps = 1.0e-5f;
    if (mt_fabsf(nx) > max_nx + eps) return 0;
    if (mt_fabsf(ny) > 1.0f + eps) return 0;
    return 1;
}

/* ------------------------------------------------------------------- lens */

mt_status mt_lens_solve(mt_lens_desc* d, char* err, size_t err_cap) {
    if (err != NULL && err_cap > 0) err[0] = '\0';
    if (d == NULL) {
        cam_err_set(err, err_cap, "lens descriptor is NULL");
        return MT_ERR_INVALID;
    }
    int cfg = 0;
    const char* cfg_msg = NULL;

    if (!cam_lens_model_ok(d->model)) {
        d->model = MT_LENS_EQUIDISTANT;
        cfg = 1;
        cfg_msg = "lens model invalid, using equidistant";
    }
    if (!mt_is_finite(d->hfov_deg)) {
        d->hfov_deg = MT_CAM_HFOV_DEFAULT_DEG;
        cfg = 1;
        if (cfg_msg == NULL) cfg_msg = "hfov not finite, using default";
    }
    if (d->hfov_deg < MT_CAM_HFOV_MIN_DEG) {
        d->hfov_deg = MT_CAM_HFOV_MIN_DEG;
        cfg = 1;
        if (cfg_msg == NULL) cfg_msg = "hfov clamped to 120..160 deg";
    } else if (d->hfov_deg > MT_CAM_HFOV_MAX_DEG) {
        d->hfov_deg = MT_CAM_HFOV_MAX_DEG;
        cfg = 1;
        if (cfg_msg == NULL) cfg_msg = "hfov clamped to 120..160 deg";
    }
    if (!mt_is_finite(d->sensor_w_mm) || !(d->sensor_w_mm > 0.0f)) {
        d->sensor_w_mm = MT_CAM_SENSOR_W_MM;
        cfg = 1;
        if (cfg_msg == NULL) cfg_msg = "sensor_w_mm invalid, using 4.8";
    }
    if (!mt_is_finite(d->sensor_h_mm) || !(d->sensor_h_mm > 0.0f)) {
        d->sensor_h_mm = MT_CAM_SENSOR_H_MM;
        cfg = 1;
        if (cfg_msg == NULL) cfg_msg = "sensor_h_mm invalid, using 3.6";
    }
    if (!mt_is_finite(d->zoom) || !(d->zoom > 0.0f)) {
        d->zoom = 1.0f;
        cfg = 1;
        if (cfg_msg == NULL) cfg_msg = "zoom invalid, using 1.0";
    } else if (d->zoom < 0.25f) {
        d->zoom = 0.25f;
        cfg = 1;
        if (cfg_msg == NULL) cfg_msg = "zoom clamped to 0.25..8";
    } else if (d->zoom > 8.0f) {
        d->zoom = 8.0f;
        cfg = 1;
        if (cfg_msg == NULL) cfg_msg = "zoom clamped to 0.25..8";
    }
    if ((int)d->aspect_mode < (int)MT_ASPECT_STRETCH ||
        (int)d->aspect_mode > (int)MT_ASPECT_CROP) {
        d->aspect_mode = (int)MT_ASPECT_STRETCH;
        cfg = 1;
        if (cfg_msg == NULL) cfg_msg = "aspect_mode invalid, using STRETCH";
    }
    if (!mt_is_finite(d->k1)) { d->k1 = 0.0f; cfg = 1; if (cfg_msg == NULL) cfg_msg = "distortion not finite"; }
    if (!mt_is_finite(d->k2)) { d->k2 = 0.0f; cfg = 1; if (cfg_msg == NULL) cfg_msg = "distortion not finite"; }
    if (!mt_is_finite(d->p1)) { d->p1 = 0.0f; cfg = 1; if (cfg_msg == NULL) cfg_msg = "distortion not finite"; }
    if (!mt_is_finite(d->p2)) { d->p2 = 0.0f; cfg = 1; if (cfg_msg == NULL) cfg_msg = "distortion not finite"; }

    float half_w = 0.5f * d->sensor_w_mm;
    float half_h = 0.5f * d->sensor_h_mm;
    float half_diag = mt_sqrt(half_w * half_w + half_h * half_h);

    float eff_hfov_deg = d->hfov_deg / d->zoom;
    if (eff_hfov_deg >= 179.0f) eff_hfov_deg = 179.0f;
    if (eff_hfov_deg <= 1.0f) eff_hfov_deg = 1.0f;

    float focal = mt_lens_focal_from_hfov(d->model, eff_hfov_deg, d->sensor_w_mm);
    if (!(focal > 0.0f) || !mt_is_finite(focal)) {
        d->model = MT_LENS_EQUIDISTANT;
        d->zoom = 1.0f;
        d->hfov_deg = MT_CAM_HFOV_DEFAULT_DEG;
        eff_hfov_deg = d->hfov_deg;
        half_w = 0.5f * d->sensor_w_mm;
        half_h = 0.5f * d->sensor_h_mm;
        half_diag = mt_sqrt(half_w * half_w + half_h * half_h);
        focal = mt_lens_focal_from_hfov(d->model, eff_hfov_deg, d->sensor_w_mm);
        cfg = 1;
        if (cfg_msg == NULL) cfg_msg = "focal solve failed, using equidistant default";
    }

    float eff_half_h = half_h;
    float eff_half_diag = half_diag;
    float ndc_x = 1.0f / half_w;
    float ndc_y = 1.0f / half_h;
    if ((int)d->aspect_mode == (int)MT_ASPECT_LETTERBOX) {
        ndc_x = 0.75f / half_w;
    } else if ((int)d->aspect_mode == (int)MT_ASPECT_CROP) {
        float crop_half_h = half_w * 0.5625f; /* 9/16 */
        if (crop_half_h > half_h) crop_half_h = half_h;
        eff_half_h = crop_half_h;
        eff_half_diag = mt_sqrt(half_w * half_w + eff_half_h * eff_half_h);
        ndc_y = 1.0f / eff_half_h;
    }

    float hfov_eff = 2.0f * lens_model_theta(d->model, half_w, focal) * CAM_RAD2DEG;
    float vfov_eff = 2.0f * lens_model_theta(d->model, eff_half_h, focal) * CAM_RAD2DEG;
    float corner_theta = lens_model_theta(d->model, eff_half_diag, focal);
    float dfov_eff;
    if (corner_theta > 0.5f * CAM_PI_F) {
        dfov_eff = (CAM_TWO_PI_F - 2.0f * corner_theta) * CAM_RAD2DEG;
    } else {
        dfov_eff = 2.0f * corner_theta * CAM_RAD2DEG;
    }

    float sensor_diag = 2.0f * half_diag;
    float crop_factor = 43.27f / sensor_diag;
    float equiv35 = focal * crop_factor;

    d->half_w_mm = half_w;
    d->half_h_mm = half_h;
    d->half_diag_mm = half_diag;
    d->focal_mm = focal;
    d->hfov_eff_deg = hfov_eff;
    d->vfov_eff_deg = vfov_eff;
    d->dfov_eff_deg = dfov_eff;
    d->crop_factor = crop_factor;
    d->equiv35_mm = equiv35;
    d->ndc_per_mm_x = ndc_x;
    d->ndc_per_mm_y = ndc_y;
    d->valid = 1u;

    if (cfg) {
        cam_err_set(err, err_cap, cfg_msg != NULL ? cfg_msg : "lens config clamped");
        return MT_ERR_CONFIG;
    }
    return MT_OK;
}

void mt_lens_default(mt_lens_desc* d) {
    if (d == NULL) return;
    d->model = MT_LENS_EQUIDISTANT;
    d->hfov_deg = MT_CAM_HFOV_DEFAULT_DEG;
    d->sensor_w_mm = MT_CAM_SENSOR_W_MM;
    d->sensor_h_mm = MT_CAM_SENSOR_H_MM;
    d->zoom = 1.0f;
    d->k1 = -0.015f;
    d->k2 = 0.004f;
    d->p1 = 0.0f;
    d->p2 = 0.0f;
    d->aspect_mode = (int)MT_ASPECT_STRETCH;
    d->focal_mm = 0.0f;
    d->half_w_mm = 0.0f;
    d->half_h_mm = 0.0f;
    d->half_diag_mm = 0.0f;
    d->hfov_eff_deg = 0.0f;
    d->vfov_eff_deg = 0.0f;
    d->dfov_eff_deg = 0.0f;
    d->crop_factor = 0.0f;
    d->equiv35_mm = 0.0f;
    d->ndc_per_mm_x = 0.0f;
    d->ndc_per_mm_y = 0.0f;
    d->valid = 0u;
    (void)mt_lens_solve(d, NULL, 0);
}

float mt_lens_focal_from_hfov(mt_lens_model m, float hfov_deg, float sensor_w_mm) {
    if (!cam_lens_model_ok(m) || !mt_is_finite(hfov_deg) || !mt_is_finite(sensor_w_mm)) {
        return 0.0f;
    }
    if (!(hfov_deg > 0.0f) || !(sensor_w_mm > 0.0f)) return 0.0f;
    if ((int)m == (int)MT_LENS_RECTILINEAR && hfov_deg >= 179.0f) return 0.0f;
    float theta = 0.5f * hfov_deg * CAM_DEG2RAD;
    float half_w = 0.5f * sensor_w_mm;
    float f;
    switch (m) {
    case MT_LENS_RECTILINEAR:
        if (theta > 1.55334303f) theta = 1.55334303f;
        f = half_w / mt_tan(theta);
        break;
    case MT_LENS_EQUIDISTANT:
        if (!(theta > 0.0f)) return 0.0f;
        f = half_w / theta;
        break;
    case MT_LENS_EQUISOLID: {
        float den = 2.0f * mt_sin(0.5f * theta);
        if (!(den > 1.0e-9f)) return 0.0f;
        f = half_w / den;
        break;
    }
    case MT_LENS_STEREOGRAPHIC: {
        float den = 2.0f * mt_tan(0.5f * theta);
        if (!(den > 1.0e-9f)) return 0.0f;
        f = half_w / den;
        break;
    }
    default:
        return 0.0f;
    }
    return (f > 0.0f && mt_is_finite(f)) ? f : 0.0f;
}

float mt_lens_hfov_from_focal(mt_lens_model m, float focal_mm, float sensor_w_mm) {
    if (!cam_lens_model_ok(m) || !mt_is_finite(focal_mm) || !mt_is_finite(sensor_w_mm)) {
        return 0.0f;
    }
    if (!(focal_mm > 0.0f) || !(sensor_w_mm > 0.0f)) return 0.0f;
    float half_w = 0.5f * sensor_w_mm;
    float theta = lens_model_theta(m, half_w, focal_mm);
    return 2.0f * theta * CAM_RAD2DEG;
}

void mt_lens_mm_to_ndc(const mt_lens_desc* d, float x_mm, float y_mm,
                       float* ndc_x, float* ndc_y) {
    if (ndc_x != NULL) *ndc_x = 0.0f;
    if (ndc_y != NULL) *ndc_y = 0.0f;
    if (d == NULL) return;
    if (ndc_x != NULL) *ndc_x = x_mm * d->ndc_per_mm_x;
    if (ndc_y != NULL) *ndc_y = y_mm * d->ndc_per_mm_y;
}

int mt_lens_ndc_to_mm(const mt_lens_desc* d, float ndc_x, float ndc_y,
                      float* x_mm, float* y_mm) {
    if (x_mm != NULL) *x_mm = 0.0f;
    if (y_mm != NULL) *y_mm = 0.0f;
    if (d == NULL) return 0;
    if (!mt_is_finite(ndc_x) || !mt_is_finite(ndc_y)) return 0;
    if (!lens_ndc_visible(d, ndc_x, ndc_y)) return 0;
    if (!(d->ndc_per_mm_x > 0.0f) || !(d->ndc_per_mm_y > 0.0f)) return 0;
    if (x_mm != NULL) *x_mm = ndc_x / d->ndc_per_mm_x;
    if (y_mm != NULL) *y_mm = ndc_y / d->ndc_per_mm_y;
    return 1;
}

void mt_lens_dir_to_ndc(const mt_lens_desc* d, mt_vec3 dir_cam,
                        float* ndc_x, float* ndc_y) {
    if (ndc_x != NULL) *ndc_x = 0.0f;
    if (ndc_y != NULL) *ndc_y = 0.0f;
    if (d == NULL) return;
    float px = dir_cam.x;
    float py = dir_cam.y;
    float pz = dir_cam.z;
    if (!mt_is_finite(px) || !mt_is_finite(py) || !mt_is_finite(pz)) return;
    float rxy = mt_sqrt(px * px + py * py);
    float zclamp = pz > 1.0e-4f ? pz : 1.0e-4f;
    float theta = mt_atan2(rxy, zclamp);
    float rs = lens_model_radius(d->model, d->focal_mm, theta);
    if (pz < 0.0f) rs = d->focal_mm * 1.9f;
    float dx = 0.0f;
    float dy = 0.0f;
    if (rxy > 1.0e-5f) {
        dx = px / rxy;
        dy = py / rxy;
    }
    float sx = dx * rs;
    float sy = dy * rs;
    float ox;
    float oy;
    lens_apply_distortion(d, sx, sy, &ox, &oy);
    if (ndc_x != NULL) *ndc_x = ox;
    if (ndc_y != NULL) *ndc_y = oy;
}

int mt_lens_ndc_to_dir(const mt_lens_desc* d, float ndc_x, float ndc_y,
                       mt_vec3* dir_cam) {
    if (dir_cam != NULL) {
        dir_cam->x = 0.0f;
        dir_cam->y = 0.0f;
        dir_cam->z = 1.0f;
    }
    if (d == NULL || dir_cam == NULL) return 0;
    if (!mt_is_finite(ndc_x) || !mt_is_finite(ndc_y)) return 0;
    if (!lens_ndc_visible(d, ndc_x, ndc_y)) return 0;
    if (!(d->ndc_per_mm_x > 0.0f) || !(d->ndc_per_mm_y > 0.0f)) return 0;
    if (!(d->half_diag_mm > 0.0f) || !(d->focal_mm > 0.0f)) return 0;

    float sx_pre = ndc_x / d->ndc_per_mm_x;
    float sy_pre = ndc_y / d->ndc_per_mm_y;
    float nxp = sx_pre / d->half_diag_mm;
    float nyp = sy_pre / d->half_diag_mm;
    float nx;
    float ny;
    lens_invert_distortion(d, nxp, nyp, &nx, &ny);
    float sx = nx * d->half_diag_mm;
    float sy = ny * d->half_diag_mm;
    float r = mt_sqrt(sx * sx + sy * sy);
    if (r < 1.0e-7f) {
        dir_cam->x = 0.0f;
        dir_cam->y = 0.0f;
        dir_cam->z = 1.0f;
        return 1;
    }
    float theta = lens_model_theta(d->model, r, d->focal_mm);
    float c = 0.0f;
    float s = mt_sincos(theta, &c);
    float k = s / r;
    dir_cam->x = sx * k;
    dir_cam->y = sy * k;
    dir_cam->z = c;
    return 1;
}

/* ------------------------------------------------------------------ helpers */

float mt_cam_equiv35_mm(float focal_mm, float sensor_diag_mm) {
    if (!mt_is_finite(focal_mm) || !mt_is_finite(sensor_diag_mm)) return 0.0f;
    if (!(focal_mm > 0.0f) || !(sensor_diag_mm > 0.0f)) return 0.0f;
    return focal_mm * (43.27f / sensor_diag_mm);
}

/* Мини-писатель строк без libc: всегда NUL-терминирует при cap > 0. */
typedef struct {
    char* buf;
    size_t cap;
    size_t len;
} cam_strwriter;

static void sw_putc(cam_strwriter* w, char c) {
    if (w->buf != NULL && w->cap > 0 && w->len + 1 < w->cap) {
        w->buf[w->len] = c;
    }
    ++w->len;
}

static void sw_puts(cam_strwriter* w, const char* s) {
    if (s == NULL) return;
    while (*s != '\0') {
        sw_putc(w, *s);
        ++s;
    }
}

static void sw_putint(cam_strwriter* w, int32_t v) {
    char tmp[12];
    int n = 0;
    uint32_t u;
    if (v < 0) {
        sw_putc(w, '-');
        u = (uint32_t)(-(v + 1)) + 1u;
    } else {
        u = (uint32_t)v;
    }
    if (u == 0u) {
        sw_putc(w, '0');
        return;
    }
    while (u > 0u && n < (int)sizeof(tmp)) {
        tmp[n++] = (char)('0' + (int)(u % 10u));
        u /= 10u;
    }
    while (n > 0) sw_putc(w, tmp[--n]);
}

static void sw_finish(cam_strwriter* w) {
    if (w->buf != NULL && w->cap > 0) {
        size_t pos = w->len < w->cap - 1 ? w->len : w->cap - 1;
        w->buf[pos] = '\0';
    }
}

void mt_cam_fov_string(const mt_lens_desc* d, char* buf, size_t cap, int lang_ru) {
    if (buf != NULL && cap > 0) buf[0] = '\0';
    if (buf == NULL || cap == 0 || d == NULL) return;
    int32_t h = mt_rinti(mt_clampf(d->hfov_eff_deg, 0.0f, 999.0f));
    int32_t v = mt_rinti(mt_clampf(d->vfov_eff_deg, 0.0f, 999.0f));
    cam_strwriter w = { buf, cap, 0 };
    sw_putint(&w, h);
    sw_puts(&w, "\xC2\xB0 ");
    if (lang_ru) {
        sw_puts(&w, "\xD0\xB3\xD0\xBE\xD1\x80.");
    } else {
        sw_puts(&w, "H");
    }
    sw_puts(&w, " / ");
    sw_putint(&w, v);
    sw_puts(&w, "\xC2\xB0 ");
    if (lang_ru) {
        sw_puts(&w, "\xD0\xB2\xD0\xB5\xD1\x80\xD1\x82.");
    } else {
        sw_puts(&w, "V");
    }
    sw_finish(&w);
}

/* ----------------------------------------------------------------- camera */

static mt_quat cam_identity_quat(void) {
    mt_quat q;
    q.x = 0.0f;
    q.y = 0.0f;
    q.z = 0.0f;
    q.w = 1.0f;
    return q;
}

static mt_quat cam_quat_normalized(mt_quat q) {
    float n2 = q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w;
    if (!(n2 > 1.0e-12f) || !mt_is_finite(n2)) return cam_identity_quat();
    mt_quat_normalize(&q);
    return q;
}

void mt_cam_make_view_matrix(float out[16], mt_vec3 pos, mt_quat rot_cam_to_world) {
    if (out == NULL) return;
    mt_quat q = cam_quat_normalized(rot_cam_to_world);
    float m[9];
    mt_mat3_from_quat(m, q);
    /* R (row-major): v_world = M * v_cam.  View rows = columns of M. */
    float r0x = m[0], r0y = m[3], r0z = m[6];
    float r1x = m[1], r1y = m[4], r1z = m[7];
    float r2x = m[2], r2y = m[5], r2z = m[8];
    float t0 = -(r0x * pos.x + r0y * pos.y + r0z * pos.z);
    float t1 = -(r1x * pos.x + r1y * pos.y + r1z * pos.z);
    float t2 = -(r2x * pos.x + r2y * pos.y + r2z * pos.z);
    /* column-major */
    out[0] = r0x; out[1] = r1x; out[2] = r2x; out[3] = 0.0f;
    out[4] = r0y; out[5] = r1y; out[6] = r2y; out[7] = 0.0f;
    out[8] = r0z; out[9] = r1z; out[10] = r2z; out[11] = 0.0f;
    out[12] = t0; out[13] = t1; out[14] = t2; out[15] = 1.0f;
}

void mt_cam_vib_init(mt_cam_vib_state* v) {
    if (v == NULL) return;
    v->phase[0] = 0.0f;
    v->phase[1] = 0.0f;
    v->phase[2] = 0.0f;
    v->phase[3] = 0.0f;
    v->amp = 0.0f;
    v->sway_x = 0.0f;
    v->sway_y = 0.0f;
    v->sway_vx = 0.0f;
    v->sway_vy = 0.0f;
}

void mt_cam_vib_step(mt_cam_vib_state* v, const mt_cam_vib_in* in, float dt_s) {
    if (v == NULL) return;
    float dt = mt_is_finite(dt_s) ? mt_clampf(dt_s, 0.0f, 0.1f) : 0.0f;

    /* Фазы роторов: blade-pass угол, свёрнутый в [0, 2pi). */
    if (in != NULL) {
        int blades = in->blades;
        if (blades < 1) blades = 1;
        if (blades > 12) blades = 12;
        for (int i = 0; i < 4; ++i) {
            float rpm = mt_is_finite(in->rpm[i]) ? mt_clampf(in->rpm[i], 0.0f, 100000.0f) : 0.0f;
            float p = v->phase[i] + (rpm / 60.0f) * (float)blades * CAM_TWO_PI_F * dt;
            if (mt_is_finite(p) && p >= 0.0f) {
                p -= CAM_TWO_PI_F * mt_floorf(p / CAM_TWO_PI_F);
                if (p >= CAM_TWO_PI_F) p = 0.0f;
                v->phase[i] = p;
            } else {
                v->phase[i] = 0.0f;
            }
        }
    }

    /* Амплитуда: RPM^2 * motor_cmd (среднее 4 моторов), только armed. */
    float target = 0.0f;
    if (in != NULL && in->armed) {
        float sum = 0.0f;
        for (int i = 0; i < 4; ++i) {
            float rpm = mt_is_finite(in->rpm[i]) ? mt_clampf(in->rpm[i], 0.0f, 100000.0f) : 0.0f;
            float cmd = mt_is_finite(in->motor_cmd[i]) ? mt_clampf(in->motor_cmd[i], 0.0f, 1.0f) : 0.0f;
            float n = mt_clampf(rpm / 30000.0f, 0.0f, 2.0f);
            sum += n * n * cmd;
        }
        target = mt_clampf(0.25f * sum, 0.0f, 1.0f);
    }
    float amp = mt_is_finite(v->amp) ? mt_clampf(v->amp, 0.0f, 1.0f) : 0.0f;
    if (dt > 0.0f) {
        float tau = (target > amp) ? 0.08f : 0.20f;
        float alpha = 1.0f - mt_exp(-dt / tau);
        amp += (target - amp) * alpha;
        amp = mt_clampf(amp, 0.0f, 1.0f);
    }
    v->amp = amp;

    /* Импульсы от контактов (каждый установленный бит — толчок). */
    if (in != NULL && in->contact_flags != 0u) {
        uint32_t cf = in->contact_flags;
        float kx = 0.0f;
        float ky = 0.0f;
        for (int b = 0; b < 32; ++b) {
            if (cf & (1u << b)) {
                kx += ((b & 1) != 0) ? -0.9f : 0.9f;
                ky += (((b >> 1) & 1) != 0) ? -0.7f : 0.7f;
            }
        }
        v->sway_vx += kx;
        v->sway_vy += ky;
        v->sway_vx = mt_clampf(v->sway_vx, -3.0f, 3.0f);
        v->sway_vy = mt_clampf(v->sway_vy, -3.0f, 3.0f);
    }

    /* Подвес камеры: пружина-демпфер (substep <= 0.02 c, детерминированно). */
    float sx = mt_is_finite(v->sway_x) ? v->sway_x : 0.0f;
    float sy = mt_is_finite(v->sway_y) ? v->sway_y : 0.0f;
    float vx = mt_is_finite(v->sway_vx) ? v->sway_vx : 0.0f;
    float vy = mt_is_finite(v->sway_vy) ? v->sway_vy : 0.0f;
    if (dt > 0.0f) {
        const float k = 7737.86533f;     /* (2*pi*14 Hz)^2 */
        const float c = 21.1115026f;     /* 2*0.12*omega */
        int steps = 1;
        if (dt > 0.02f) {
            float n = dt / 0.02f;
            steps = (int)n + 1;
            if (steps < 1) steps = 1;
            if (steps > 8) steps = 8;
        }
        float h = dt / (float)steps;
        for (int s = 0; s < steps; ++s) {
            float ax = -k * sx - c * vx;
            float ay = -k * sy - c * vy;
            vx += ax * h;
            vy += ay * h;
            sx += vx * h;
            sy += vy * h;
        }
        sx = mt_clampf(sx, -0.10f, 0.10f);
        sy = mt_clampf(sy, -0.10f, 0.10f);
        vx = mt_clampf(vx, -3.0f, 3.0f);
        vy = mt_clampf(vy, -3.0f, 3.0f);
    }
    v->sway_x = sx;
    v->sway_y = sy;
    v->sway_vx = vx;
    v->sway_vy = vy;
}

void mt_cam_build_view(mt_cam_view* out,
                       const mt_lens_desc* lens,
                       const mt_cam_rig* rig,
                       const mt_pose* pose,
                       const mt_vec3* ang_vel_frd,
                       const mt_cam_vib_state* vib,
                       float fps,
                       int width, int height) {
    if (out == NULL) return;

    mt_lens_desc default_lens;
    if (lens == NULL) {
        mt_lens_default(&default_lens);
        lens = &default_lens;
    }

    mt_cam_rig default_rig;
    if (rig == NULL) {
        default_rig.tilt_deg = MT_CAM_TILT_DEFAULT_DEG;
        default_rig.roll_offset_deg = 0.0f;
        default_rig.mount_x_m = 0.0f;
        default_rig.mount_y_m = 0.0f;
        default_rig.mount_z_m = 0.0f;
        default_rig.shutter_s = 1.0f / 120.0f;
        default_rig.readout_s = 1.0f / 90.0f;
        default_rig.vib_gain = 0.5f;
        default_rig.flags = 0u;
        rig = &default_rig;
    }

    mt_pose default_pose;
    if (pose == NULL) {
        default_pose.pos.x = 0.0f;
        default_pose.pos.y = 0.0f;
        default_pose.pos.z = 0.0f;
        default_pose.rot = cam_identity_quat();
        default_pose.vel.x = 0.0f;
        default_pose.vel.y = 0.0f;
        default_pose.vel.z = 0.0f;
        default_pose.ang_vel.x = 0.0f;
        default_pose.ang_vel.y = 0.0f;
        default_pose.ang_vel.z = 0.0f;
        pose = &default_pose;
    }

    mt_quat q_body = cam_quat_normalized(pose->rot);

    /* Камера -> корпус FRD: базис GL (-Z fwd, +Y up, +X right) в FRD,
     * затем наклон (pitch up около +Y_FRD) и roll_offset вокруг оптической оси. */
    mt_quat q_base;
    q_base.x = -0.5f;
    q_base.y = -0.5f;
    q_base.z = 0.5f;
    q_base.w = 0.5f;

    float tilt_rad = mt_is_finite(rig->tilt_deg)
                         ? mt_clampf(rig->tilt_deg, 0.0f, MT_CAM_TILT_MAX_DEG) * CAM_DEG2RAD
                         : 0.0f;
    float roll_rad = mt_is_finite(rig->roll_offset_deg) ? rig->roll_offset_deg * CAM_DEG2RAD : 0.0f;

    mt_vec3 axis_right = { 0.0f, 1.0f, 0.0f };
    mt_vec3 axis_fwd_local = { 0.0f, 0.0f, -1.0f };
    mt_quat q_pitch;
    mt_quat q_roll;
    mt_quat_from_axis_angle(&q_pitch, axis_right, tilt_rad);
    mt_quat_from_axis_angle(&q_roll, axis_fwd_local, roll_rad);
    mt_quat q_tmp;
    mt_quat_mul(&q_tmp, q_pitch, q_base);
    mt_quat q_cam_body;
    mt_quat_mul(&q_cam_body, q_tmp, q_roll);
    q_cam_body = cam_quat_normalized(q_cam_body);

    /* Вибрация: угловой джиттер от фазы роторов + сдвиг подвеса sway. */
    int vib_on = (vib != NULL) &&
                 ((rig->flags & (MT_CAMF_DISABLE_VIBRATION | MT_CAMF_RESET_VIBRATION)) == 0u);
    float vib_gain = mt_is_finite(rig->vib_gain) ? mt_clampf(rig->vib_gain, 0.0f, 1.0f) : 0.0f;
    float sway_x = 0.0f;
    float sway_y = 0.0f;
    if (vib_on && vib_gain > 0.0f) {
        float amp = mt_is_finite(vib->amp) ? mt_clampf(vib->amp, 0.0f, 1.0f) : 0.0f;
        float p_avg = 0.25f * (vib->phase[0] + vib->phase[1] + vib->phase[2] + vib->phase[3]);
        float cph = 0.0f;
        float sph = mt_sincos(2.0f * p_avg, &cph);
        float yaw_off = amp * 0.0025f * sph * vib_gain;
        float pitch_off = amp * 0.0025f * cph * vib_gain;
        mt_vec3 axis_up = { 0.0f, 1.0f, 0.0f };
        mt_vec3 axis_rt = { 1.0f, 0.0f, 0.0f };
        mt_quat q_vy;
        mt_quat q_vx;
        mt_quat_from_axis_angle(&q_vy, axis_up, yaw_off);
        mt_quat_from_axis_angle(&q_vx, axis_rt, pitch_off);
        mt_quat q_vib;
        mt_quat_mul(&q_vib, q_vy, q_vx);
        mt_quat_mul(&q_cam_body, q_cam_body, q_vib);
        q_cam_body = cam_quat_normalized(q_cam_body);
        sway_x = (mt_is_finite(vib->sway_x) ? vib->sway_x : 0.0f) * vib_gain;
        sway_y = (mt_is_finite(vib->sway_y) ? vib->sway_y : 0.0f) * vib_gain;
    }

    mt_quat q_world;
    mt_quat_mul(&q_world, q_body, q_cam_body);
    q_world = cam_quat_normalized(q_world);

    mt_vec3 mount_frd = { rig->mount_x_m, rig->mount_y_m, rig->mount_z_m };
    mt_vec3 mount_w = mt_frd_to_world(q_body, mount_frd);
    mt_vec3 cam_pos;
    cam_pos.x = pose->pos.x + mount_w.x;
    cam_pos.y = pose->pos.y + mount_w.y;
    cam_pos.z = pose->pos.z + mount_w.z;
    if (sway_x != 0.0f || sway_y != 0.0f) {
        mt_vec3 sway_local = { sway_x, sway_y, 0.0f };
        mt_vec3 sway_w;
        mt_quat_rotate_vec3(&sway_w, q_world, sway_local);
        cam_pos.x += sway_w.x;
        cam_pos.y += sway_w.y;
        cam_pos.z += sway_w.z;
    }

    mt_cam_view o;
    o.pos = cam_pos;
    o.rot = q_world;
    mt_cam_make_view_matrix(o.view, cam_pos, q_world);

    const float near_m = MT_CAM_NEAR_M;
    const float far_m = MT_CAM_FAR_M;
    float denom = far_m - near_m;
    o.depth_a = -(far_m + near_m) / denom;
    o.depth_b = -(2.0f * far_m * near_m) / denom;
    o.near_m = near_m;
    o.far_m = far_m;

    o.focal_mm = lens->focal_mm;
    o.half_w_mm = lens->half_w_mm;
    o.half_h_mm = lens->half_h_mm;
    o.half_diag_mm = lens->half_diag_mm;
    o.ndc_per_mm_x = lens->ndc_per_mm_x;
    o.ndc_per_mm_y = lens->ndc_per_mm_y;
    o.k1 = lens->k1;
    o.k2 = lens->k2;
    o.p1 = lens->p1;
    o.p2 = lens->p2;
    o.lens_model = (int)lens->model;
    o.aspect_mode = lens->aspect_mode;
    o.hfov_deg = lens->hfov_eff_deg > 0.0f ? lens->hfov_eff_deg : lens->hfov_deg;
    o.vfov_deg = lens->vfov_eff_deg;
    o.dfov_deg = lens->dfov_eff_deg;

    float hfov_half = o.hfov_deg * 0.5f * CAM_DEG2RAD;
    float vfov_half = o.vfov_deg * 0.5f * CAM_DEG2RAD;

    mt_vec3 w_frd = { 0.0f, 0.0f, 0.0f };
    if (ang_vel_frd != NULL && mt_is_finite(ang_vel_frd->x) &&
        mt_is_finite(ang_vel_frd->y) && mt_is_finite(ang_vel_frd->z)) {
        w_frd = *ang_vel_frd;
    }

    /* Rolling shutter: shear/сдвиг по угловой скорости тела за readout. */
    if ((rig->flags & MT_CAMF_DISABLE_ROLLSHUT) == 0u &&
        mt_is_finite(rig->readout_s) && rig->readout_s > 0.0f &&
        hfov_half > 1.0e-4f && vfov_half > 1.0e-4f) {
        o.roll_shear = w_frd.z * rig->readout_s * 0.5f / hfov_half;
        o.roll_shift_y = w_frd.y * rig->readout_s * 0.5f / vfov_half;
    } else {
        o.roll_shear = 0.0f;
        o.roll_shift_y = 0.0f;
    }

    /* Motion vector за одну экспозицию (в локальных осях камеры GL). */
    /* T-095 / HR-002-2d: canon threshold |omega_perp| > 0.15 rad/s - below it
     * the view is treated as static, so residual hover wobble does not switch
     * the motion-blur variant on; the smear scales with real angular rate. */
    float shutter = mt_is_finite(rig->shutter_s) ? rig->shutter_s : 0.0f;
    if (shutter < 0.0f) shutter = 0.0f;
    if (shutter > 0.0f && hfov_half > 1.0e-4f && vfov_half > 1.0e-4f) {
        mt_vec3 w_cam;
        mt_quat_unrotate_vec3(&w_cam, q_cam_body, w_frd);
        float wx = mt_is_finite(w_cam.x) ? w_cam.x : 0.0f;
        float wy = mt_is_finite(w_cam.y) ? w_cam.y : 0.0f;
        if (wx * wx + wy * wy > 0.15f * 0.15f) {
            o.motion_x = wy * shutter / hfov_half;
            o.motion_y = -wx * shutter / vfov_half;
        } else {
            o.motion_x = 0.0f;
            o.motion_y = 0.0f;
        }
    } else {
        o.motion_x = 0.0f;
        o.motion_y = 0.0f;
    }
    if (mt_is_finite(fps) && fps > 0.0f) {
        o.exposure_frac = mt_clampf(shutter * fps, 0.0f, 1.0f);
    } else {
        o.exposure_frac = 0.0f;
    }

    o.f_px = 0.0f;
    o.cx = 0.0f;
    o.cy = 0.0f;
    if (width > 0 && height > 0) {
        o.cx = 0.5f * (float)width;
        o.cy = 0.5f * (float)height;
        if (hfov_half > 1.0e-4f && hfov_half < 1.55f) {
            float t = mt_tan(hfov_half);
            if (t > 1.0e-4f) o.f_px = o.cx / t;
        }
    }
    o.flags = rig->flags;
    *out = o;
}

/* ------------------------------------------------------------------- link */

mt_status mt_link_eval(mt_video_link* out,
                       const mt_link_desc* d,
                       mt_vec3 drone_pos, const mt_quat* drone_rot,
                       mt_vec3 home_pos, const mt_quat* pilot_rot,
                       mt_link_occlusion_fn occ, void* occ_ctx,
                       float sim_time_s) {
    if (out == NULL || d == NULL) return MT_ERR_INVALID;
    int cfg = 0;

    float freq = d->freq_mhz;
    if (!mt_is_finite(freq) || !(freq > 0.0f)) {
        freq = MT_LINK_FREQ_DEFAULT_MHZ;
        cfg = 1;
    }
    float bw = d->rx_bandwidth_mhz;
    if (!mt_is_finite(bw) || !(bw > 0.0f)) {
        bw = 8.0f;
        cfg = 1;
    }
    float range_scale = d->range_scale;
    if (!mt_is_finite(range_scale) || !(range_scale > 0.0f)) {
        range_scale = 1.0f;
        cfg = 1;
    }
    float tx_power = mt_is_finite(d->tx_power_dbm) ? d->tx_power_dbm : 27.0f;
    float tx_gain = mt_is_finite(d->tx_gain_dbi) ? d->tx_gain_dbi : 0.0f;
    float rx_gain = mt_is_finite(d->rx_gain_dbi) ? d->rx_gain_dbi : 0.0f;
    float cable = mt_is_finite(d->cable_loss_db) ? d->cable_loss_db : 0.0f;
    float nf = mt_is_finite(d->rx_noise_figure_db) ? d->rx_noise_figure_db : 4.0f;
    float usable = mt_is_finite(d->snr_usable_db) ? d->snr_usable_db : MT_LINK_SNR_USABLE_DB;
    float pol_lin = mt_is_finite(d->pol_loss_linear_db) ? d->pol_loss_linear_db : 0.0f;
    float mp_gain = mt_is_finite(d->multipath_gain) ? mt_clampf(d->multipath_gain, 0.0f, 1.0f) : 0.0f;
    int fsamples = d->fresnel_samples;
    if (fsamples < 0) fsamples = 0;
    if (fsamples > 4) fsamples = 4;

    float dist_m = mt_vec3_dist(drone_pos, home_pos);
    if (!mt_is_finite(dist_m)) dist_m = 0.0f;
    float d_phys = dist_m > 0.001f ? dist_m : 0.001f;
    float d_eff = d_phys / range_scale;
    float d_km = d_eff * 1.0e-3f;

    /* FSPL = 32.44 + 20 log10(d_km) + 20 log10(f_MHz). */
    float fspl = 32.44f + 20.0f * cam_log10(d_km) + 20.0f * cam_log10(freq);
    float noise_dbm = -174.0f + 10.0f * cam_log10(bw * 1.0e6f) + nf;

    /* Окклюзия: 1 центральный луч + fresnel_samples лучей зоны Френеля. */
    float obstruction = 0.0f;
    float fresnel_clearance = 1.0f;
    if (occ != NULL) {
        float o0 = occ(occ_ctx, drone_pos, home_pos);
        obstruction = mt_is_finite(o0) ? mt_clampf(o0, 0.0f, 1.0f) : 0.0f;

        /* Перпендикулярный базис к LOS. */
        mt_vec3 los;
        los.x = home_pos.x - drone_pos.x;
        los.y = home_pos.y - drone_pos.y;
        los.z = home_pos.z - drone_pos.z;
        mt_vec3 los_n = los;
        float llen = mt_vec3_normalize(&los_n);
        if (!(llen > 1.0e-6f)) {
            los_n.x = 0.0f;
            los_n.y = 0.0f;
            los_n.z = -1.0f;
        }
        mt_vec3 up_ref = { 0.0f, 1.0f, 0.0f };
        if (mt_fabsf(los_n.y) > 0.9f) {
            up_ref.x = 1.0f;
            up_ref.y = 0.0f;
            up_ref.z = 0.0f;
        }
        mt_vec3 u;
        mt_vec3_cross(&u, los_n, up_ref);
        if (!(mt_vec3_normalize(&u) > 1.0e-6f)) {
            u.x = 1.0f;
            u.y = 0.0f;
            u.z = 0.0f;
        }
        mt_vec3 v;
        mt_vec3_cross(&v, los_n, u);
        (void)mt_vec3_normalize(&v);

        float f_ghz = freq / 1000.0f;
        float f1 = 17.32f * mt_sqrt(d_km / (4.0f * f_ghz));
        float off = 0.6f * f1;

        if (fsamples > 0) {
            float clear_sum = 0.0f;
            for (int s = 0; s < fsamples; ++s) {
                mt_vec3 dir;
                dir.x = 0.0f;
                dir.y = 0.0f;
                dir.z = 0.0f;
                if (fsamples == 1) {
                    dir = u;
                } else if (fsamples == 2) {
                    dir.x = (s == 0) ? u.x : -u.x;
                    dir.y = (s == 0) ? u.y : -u.y;
                    dir.z = (s == 0) ? u.z : -u.z;
                } else if (fsamples == 3) {
                    if (s == 0) dir = u;
                    else if (s == 1) { dir.x = -u.x; dir.y = -u.y; dir.z = -u.z; }
                    else dir = v;
                } else {
                    if (s == 0) dir = u;
                    else if (s == 1) { dir.x = -u.x; dir.y = -u.y; dir.z = -u.z; }
                    else if (s == 2) dir = v;
                    else { dir.x = -v.x; dir.y = -v.y; dir.z = -v.z; }
                }
                mt_vec3 from = { drone_pos.x + dir.x * off, drone_pos.y + dir.y * off,
                                 drone_pos.z + dir.z * off };
                mt_vec3 to = { home_pos.x + dir.x * off, home_pos.y + dir.y * off,
                               home_pos.z + dir.z * off };
                float oi = occ(occ_ctx, from, to);
                if (mt_is_finite(oi)) clear_sum += 1.0f - mt_clampf(oi, 0.0f, 1.0f);
            }
            fresnel_clearance = mt_saturate((clear_sum / (float)fsamples) *
                                            (1.0f - obstruction));
        } else {
            fresnel_clearance = mt_saturate(1.0f - obstruction);
        }
    }

    /* Ножевая дифракция ITU-R P.526: c = h/F1 = 0.6 * clearance. */
    float c_clear = 0.6f * fresnel_clearance;
    float vv = -1.41421353816986083984f * c_clear;
    float vv_m = vv - 0.1f;
    float arg = mt_sqrt(vv_m * vv_m + 1.0f) + vv_m;
    float lf = 0.0f;
    if (arg > 1.0e-6f) {
        lf = 6.9f + 20.0f * cam_log10(arg);
        if (lf < 0.0f) lf = 0.0f;
    }
    float l_obstr = 28.0f * mt_pow(obstruction, 1.3f) + lf;

    /* Поляризация. */
    mt_quat qd = drone_rot != NULL ? cam_quat_normalized(*drone_rot) : cam_identity_quat();
    mt_quat qp = pilot_rot != NULL ? cam_quat_normalized(*pilot_rot) : cam_identity_quat();
    mt_vec3 ax_local = { 0.0f, 0.0f, 1.0f };
    mt_vec3 ax_d;
    mt_vec3 ax_p;
    mt_quat_rotate_vec3(&ax_d, qd, ax_local);
    mt_quat_rotate_vec3(&ax_p, qp, ax_local);
    if (!(mt_vec3_normalize(&ax_d) > 1.0e-6f)) { ax_d.x = 0.0f; ax_d.y = 0.0f; ax_d.z = 1.0f; }
    if (!(mt_vec3_normalize(&ax_p) > 1.0e-6f)) { ax_p.x = 0.0f; ax_p.y = 0.0f; ax_p.z = 1.0f; }
    float pol_cos = mt_fabsf(mt_vec3_dot(ax_d, ax_p));
    if (pol_cos > 1.0f) pol_cos = 1.0f;
    float pol_arg = pol_cos > 0.05f ? pol_cos : 0.05f;
    float pol_loss = -20.0f * cam_log10(pol_arg);
    int pol_mismatch = pol_cos < 0.70710678f;
    if (pol_mismatch) pol_loss += pol_lin;
    if (pol_loss < 0.0f) pol_loss = 0.0f;

    /* Многолучёвость (двухлучевая модель). */
    float lam = 299.792458f / freq; /* м */
    float h_tx = drone_pos.y > 0.0f ? drone_pos.y : 0.0f;
    float h_rx = home_pos.y > 0.0f ? home_pos.y : 0.0f;
    float delta_d = 2.0f * h_tx * h_rx / d_eff;
    /* T-095 / HR-002-2d: phase follows the geometric path difference only
     * (canon: phi = 2*pi*delta_d/lambda).  The old +2*sim_time_s term made
     * ghost/fade oscillate every ~pi s while hovering, which read as a
     * periodic motion blur unrelated to drone motion. */
    (void)sim_time_s;
    float phi = CAM_TWO_PI_F * delta_d / lam;
    float cphi = mt_cos(phi);
    float fade_db = -mp_gain * 9.0f * (0.5f - 0.5f * cphi);
    if (fade_db > 0.0f) fade_db = 0.0f;
    float ghost = mt_saturate(mp_gain * (0.5f + 0.5f * cphi));

    float rx_power = tx_power + tx_gain + rx_gain - cable - fspl - pol_loss - l_obstr + fade_db;
    float snr = rx_power - noise_dbm;

    uint32_t flags = 0u;
    if (obstruction <= 0.001f) flags |= MT_LINKF_LOS;
    if (fresnel_clearance < 0.999f) flags |= MT_LINKF_FRESNEL_BLOCKED;
    if (pol_mismatch) flags |= MT_LINKF_POL_MISMATCH;
    if (fade_db < -3.0f || ghost > 0.15f) flags |= MT_LINKF_MULTIPATH;
    if (snr < usable) flags |= MT_LINKF_OVER_RANGE;
    if (tx_gain <= 0.0f && rx_gain <= 0.0f) flags |= MT_LINKF_NO_ANTENNA;

    out->distance_m = dist_m;
    out->rx_power_dbm = rx_power;
    out->noise_dbm = noise_dbm;
    out->snr_db = snr;
    out->obstruction = obstruction;
    out->fresnel_clearance = fresnel_clearance;
    out->pol_cos = pol_cos;
    out->pol_loss_db = pol_loss;
    out->fade_db = fade_db;
    out->flags = flags;
    return cfg ? MT_ERR_CONFIG : MT_OK;
}

/* ----------------------------------------------------------------- analog */

void mt_analog_defaults(mt_analog_tuning* t) {
    if (t == NULL) return;
    t->noise_floor = 30.0f;
    t->snow_start_db = 15.0f;
    t->sync_start_db = 22.0f;
    t->freeze_start_db = 18.0f;
    t->chroma_loss_db = 26.0f;
    t->agc_attack_s = 0.25f;
    t->agc_release_s = 1.20f;
    t->max_freeze_s = 0.30f;
}

void mt_analog_clean(mt_analog_params* p) {
    if (p == NULL) return;
    p->noise = 0.0f;
    p->snow = 0.0f;
    p->chroma_bleed = 0.0f;
    p->ringing = 0.0f;
    p->ghost = 0.0f;
    p->ghost_offset_px = 0.0f;
    p->sync_jitter = 0.0f;
    p->tear = 0.0f;
    p->roll_lines_s = 0.0f;
    p->saturation = 1.0f;
    p->vignette = 0.0f;
    p->chroma_shift_px = 0.0f;
    p->dirt = 0.0f;
    p->agc_gain = 1.0f;
    p->interlace = 0.0f;
    p->noise_seed = 0.0f;
    p->flags = 0u;
}

static uint32_t cam_hash_mix(uint32_t h, uint32_t v) {
    h ^= v + 0x9E3779B9u + (h << 6) + (h >> 2);
    return h;
}

void mt_analog_from_link(mt_analog_params* out,
                         const mt_video_link* link,
                         const mt_analog_tuning* t,
                         float dt_s,
                         float* agc_state,
                         float* freeze_state) {
    if (out == NULL) return;
    if (link == NULL) {
        mt_analog_clean(out);
        return;
    }
    mt_analog_tuning def_t;
    if (t == NULL) {
        mt_analog_defaults(&def_t);
        t = &def_t;
    }

    float snr = mt_is_finite(link->snr_db) ? link->snr_db : -20.0f;
    float noise_floor = mt_is_finite(t->noise_floor) ? t->noise_floor : 30.0f;
    float snow_start = mt_is_finite(t->snow_start_db) ? t->snow_start_db : 15.0f;
    float sync_start = mt_is_finite(t->sync_start_db) ? t->sync_start_db : 22.0f;
    float freeze_start = mt_is_finite(t->freeze_start_db) ? t->freeze_start_db : 18.0f;
    float chroma_loss = mt_is_finite(t->chroma_loss_db) ? t->chroma_loss_db : 26.0f;
    float agc_attack = mt_is_finite(t->agc_attack_s) ? t->agc_attack_s : 0.25f;
    float agc_release = mt_is_finite(t->agc_release_s) ? t->agc_release_s : 1.20f;
    float max_freeze = mt_is_finite(t->max_freeze_s) ? t->max_freeze_s : 0.30f;
    if (max_freeze < 0.0f) max_freeze = 0.0f;

    float den_noise = noise_floor - snow_start;
    if (!(den_noise > 1.0e-3f)) den_noise = 15.0f;
    float noise = mt_saturate((noise_floor - snr) / den_noise);

    float den_chroma = chroma_loss - freeze_start;
    if (!(den_chroma > 1.0e-3f)) den_chroma = 8.0f;
    float chroma_bleed = mt_saturate((chroma_loss - snr) / den_chroma);
    float sat_arg = mt_saturate((chroma_loss - snr) / 8.0f);
    float saturation = 1.0f - 0.85f * sat_arg;
    float ringing = 0.55f * noise + 0.35f * chroma_bleed;
    float sync_jitter = mt_saturate((sync_start - snr) / 7.0f);
    float tear = 0.03f * sync_jitter * sync_jitter;
    float roll_lines_s = 40.0f * sync_jitter * sync_jitter;
    float freeze_strength = mt_saturate((freeze_start - snr) / 4.0f);
    float snow = mt_saturate((snow_start - snr) / 11.0f);
    float vignette = mt_saturate(0.35f + 0.25f * snow);

    float fade = mt_is_finite(link->fade_db) ? link->fade_db : 0.0f;
    if (fade > 0.0f) fade = 0.0f;
    float fade_mag = mt_saturate(-fade / 9.0f);
    float ghost = 0.0f;
    /* Canon echo delay: tau_echo = delta_d/c + 0.25 us for the cable/echo
     * path; at FPV geometry delta_d/c is sub-ns, so 0.25 us * 13.85 px/us
     * ~= 3.46 px.  The old up-to-24 px displacement produced a strong double
     * image (T-095 / HR-002-2d). */
    float ghost_px = mt_clampf(0.25f * 13.85f, 2.0f, 24.0f);
    if ((link->flags & MT_LINKF_MULTIPATH) != 0u) {
        ghost = mt_saturate(0.25f + 0.5f * fade_mag);
    } else {
        ghost = mt_saturate(0.5f * fade_mag);
    }
    float chroma_shift_px = 0.8f;
    float dirt = 0.2f;
    float interlace = mt_saturate(0.25f + 0.5f * sync_jitter);

    float dt = mt_is_finite(dt_s) ? mt_clampf(dt_s, 0.0f, 10.0f) : 0.0f;

    /* AGC: target растёт со снегом до 1.40, атака/отпускание по mt_exp. */
    float g = agc_state != NULL ? *agc_state : 1.0f;
    if (!mt_is_finite(g) || g < 0.70f || g > 1.40f) g = 1.0f;
    float target = mt_clampf(1.0f + 0.4f * snow, 0.70f, 1.40f);
    float tau = (target > g) ? agc_attack : agc_release;
    if (!mt_is_finite(tau) || !(tau > 1.0e-4f)) tau = (target > g) ? 0.25f : 1.20f;
    if (dt > 0.0f) {
        float alpha = 1.0f - mt_exp(-dt / tau);
        g += (target - g) * alpha;
        g = mt_clampf(g, 0.70f, 1.40f);
    }
    if (agc_state != NULL) *agc_state = g;

    /* Freeze: удержание кадра <= max_freeze_s, сброс при восстановлении SNR. */
    float fs = freeze_state != NULL ? *freeze_state : 0.0f;
    if (!mt_is_finite(fs) || fs < 0.0f) fs = 0.0f;
    if (fs > max_freeze) fs = max_freeze;
    int freeze_active = 0;
    if (freeze_strength > 0.0f) {
        float hold = max_freeze * freeze_strength;
        if (fs < hold) {
            freeze_active = 1;
            fs += dt;
            if (fs > max_freeze) fs = max_freeze;
        }
    } else {
        fs = 0.0f;
    }
    if (freeze_state != NULL) *freeze_state = fs;

    /* noise_seed: детерминированный хеш входов кадра в [0,1). */
    uint32_t h = 0x811C9DC5u;
    h = cam_hash_mix(h, mt_f32_bits(snr));
    h = cam_hash_mix(h, mt_f32_bits(link->distance_m));
    h = cam_hash_mix(h, mt_f32_bits(fade));
    h = cam_hash_mix(h, mt_f32_bits(g));
    h = cam_hash_mix(h, mt_f32_bits(fs));
    h = cam_hash_mix(h, mt_f32_bits(dt));
    h = cam_hash_mix(h, link->flags);
    h ^= h >> 16;
    h *= 0x7FEB352Du;
    h ^= h >> 15;
    h *= 0x846CA68Bu;
    h ^= h >> 16;
    float noise_seed = (float)(h >> 8) * (1.0f / 16777216.0f);
    if (!(noise_seed >= 0.0f && noise_seed < 1.0f)) noise_seed = 0.0f;

    uint32_t flags = 0u;
    if (noise > 0.0f) flags |= MT_POSTF_NOISE;
    if (snow > 0.0f) flags |= MT_POSTF_SNOW;
    if (chroma_bleed > 0.0f) flags |= MT_POSTF_CHROMA;
    if (ringing > 0.0f) flags |= MT_POSTF_RINGING;
    if (ghost > 0.0f) flags |= MT_POSTF_GHOST;
    if (sync_jitter > 0.0f) flags |= MT_POSTF_SYNC;
    if (freeze_active) flags |= MT_POSTF_FREEZE;
    flags |= MT_POSTF_AGC;
    flags |= MT_POSTF_VIGNETTE;
    if (chroma_shift_px > 0.0f) flags |= MT_POSTF_CA;
    if (dirt > 0.0f) flags |= MT_POSTF_DIRT;
    if (interlace > 0.0f) flags |= MT_POSTF_INTERLACE;

    out->noise = noise;
    out->snow = snow;
    out->chroma_bleed = chroma_bleed;
    out->ringing = ringing;
    out->ghost = ghost;
    out->ghost_offset_px = ghost_px;
    out->sync_jitter = sync_jitter;
    out->tear = tear;
    out->roll_lines_s = roll_lines_s;
    out->saturation = saturation;
    out->vignette = vignette;
    out->chroma_shift_px = chroma_shift_px;
    out->dirt = dirt;
    out->agc_gain = g;
    out->interlace = interlace;
    out->noise_seed = noise_seed;
    out->flags = flags;
}

uint32_t mt_post_feature_mask(mt_post_profile p) {
    const uint32_t low = (uint32_t)MT_POSTF_NOISE | (uint32_t)MT_POSTF_SNOW |
                         (uint32_t)MT_POSTF_VIGNETTE | (uint32_t)MT_POSTF_SCANLINES;
    const uint32_t med = low | (uint32_t)MT_POSTF_CHROMA | (uint32_t)MT_POSTF_RINGING |
                         (uint32_t)MT_POSTF_GHOST | (uint32_t)MT_POSTF_AGC |
                         (uint32_t)MT_POSTF_INTERLACE | (uint32_t)MT_POSTF_SYNC;
    const uint32_t high = med | (uint32_t)MT_POSTF_CA | (uint32_t)MT_POSTF_DIRT |
                          (uint32_t)MT_POSTF_MOTION_BLUR |
                          (uint32_t)MT_POSTF_ROLLING_SHUT | (uint32_t)MT_POSTF_FREEZE;
    switch (p) {
    case MT_POST_LOW:
        return low;
    case MT_POST_MEDIUM:
        return med;
    case MT_POST_HIGH:
        return high;
    default:
        return low;
    }
}
