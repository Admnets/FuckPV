/* mt_api/camera.h — FPV camera optics, lens model, video link and analog channel.
 *
 * Module owner: Agent 06 (camera_ui).  Consumers: render_retro (frame desc), ui_layer
 * (OSD geometry), mt_app (link evaluation, per-frame uniform upload).
 *
 * Design notes (see report.md §5, camera_shaders.md):
 *   - The lens projection is evaluated PER VERTEX in the scene vertex shader; the
 *     scene is therefore never re-sampled by a fullscreen warp (no cubemap, no MRT).
 *   - Residual Brown-Conrady distortion is applied in the same vertex shader, so the
 *     raster stored in the scene FBO is already the final geometry.  The OSD is
 *     composited afterwards and is therefore NOT distorted by the lens (physically
 *     correct: OSD is inserted into the video signal, not through the lens).
 *   - Everything here is presentation-only.  No function in this header may be called
 *     from core_physics / core_powertrain / fc_sitl tick paths.
 *
 * Units: metres, radians internally, degrees at the API boundary only.  Millimetres
 * are used for sensor/focal length, matching lens datasheets.
 *
 * Threading: all functions are pure except mt_cam_vib_step() and mt_link_agc_step(),
 * which mutate caller-owned state.  Call them from the render thread only.
 */
#ifndef MT_API_CAMERA_H
#define MT_API_CAMERA_H

#include <stddef.h>
#include <stdint.h>

#include "mt_api/mt_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ------------------------------------------------------------------ constants */

#define MT_CAM_HFOV_MIN_DEG      120.0f
#define MT_CAM_HFOV_MAX_DEG      160.0f
#define MT_CAM_HFOV_DEFAULT_DEG  131.0f   /* 2.1 mm equidistant on 1/3" = 131.4 deg */
#define MT_CAM_TILT_DEFAULT_DEG   30.0f
#define MT_CAM_TILT_MAX_DEG       60.0f

#define MT_CAM_SENSOR_W_MM         4.8f    /* 1/3" 4:3 active area */
#define MT_CAM_SENSOR_H_MM         3.6f
#define MT_CAM_DIAG_MM             6.0f

#define MT_CAM_NEAR_M              0.05f
#define MT_CAM_FAR_M             800.0f

#define MT_FPV_RASTER_W          720       /* PAL composite active raster */
#define MT_FPV_RASTER_H          576
#define MT_OSD_COLS               30
#define MT_OSD_ROWS               16
#define MT_OSD_GLYPH_W            12
#define MT_OSD_GLYPH_H            18
#define MT_OSD_ATLAS_W           256
#define MT_OSD_ATLAS_H           512
#define MT_OSD_CELL_W             16       /* atlas cell, px */
#define MT_OSD_CELL_H             32
#define MT_OSD_GLYPH_OX             2       /* glyph origin inside the cell */
#define MT_OSD_GLYPH_OY             7
#define MT_OSD_BLINK_HZ            2.0f
#define MT_OSD_UPDATE_HZ          12.0f

#define MT_LINK_FREQ_DEFAULT_MHZ 5800.0f
#define MT_LINK_SNR_FLOOR_DB       0.0f
#define MT_LINK_SNR_USABLE_DB      6.0f
#define MT_LINK_SNR_CLEAN_DB      38.0f

/* ------------------------------------------------------------------- enums */

/* Lens mapping r(theta).  theta = angle from the optical axis, r = image radius. */
typedef enum {
    MT_LENS_RECTILINEAR  = 0,  /* r = f tan(theta)      — < 110 deg only      */
    MT_LENS_EQUIDISTANT  = 1,  /* r = f theta           — FPV default         */
    MT_LENS_EQUISOLID    = 2,  /* r = 2f sin(theta/2)   — equal-area fisheye  */
    MT_LENS_STEREOGRAPHIC= 3,  /* r = 2f tan(theta/2)   — conformal fisheye   */
    MT_LENS_MODEL_COUNT  = 4
} mt_lens_model;

/* How the 4:3 sensor image is presented inside a 16:9 viewport. */
typedef enum {
    MT_ASPECT_STRETCH   = 0,   /* historic default: full frame, stretched 4:3 -> 16:9 */
    MT_ASPECT_LETTERBOX = 1,   /* 4:3 pillarboxed, black bars left/right              */
    MT_ASPECT_CROP      = 2    /* central 16:9 crop of the sensor                     */
} mt_aspect_mode;

/* Render_retro profile.  Feature bits gate the analog shader variants. */
typedef enum {
    MT_POST_LOW    = 0,
    MT_POST_MEDIUM = 1,
    MT_POST_HIGH   = 2
} mt_post_profile;

enum {
    MT_POSTF_CHROMA        = 1u << 0,
    MT_POSTF_RINGING       = 1u << 1,
    MT_POSTF_GHOST         = 1u << 2,
    MT_POSTF_CA            = 1u << 3,
    MT_POSTF_NOISE         = 1u << 4,
    MT_POSTF_SNOW          = 1u << 5,
    MT_POSTF_SYNC          = 1u << 6,
    MT_POSTF_VIGNETTE      = 1u << 7,
    MT_POSTF_DIRT          = 1u << 8,
    MT_POSTF_SCANLINES     = 1u << 9,
    MT_POSTF_INTERLACE     = 1u << 10,
    MT_POSTF_MOTION_BLUR   = 1u << 11,
    MT_POSTF_ROLLING_SHUT  = 1u << 12,
    MT_POSTF_FREEZE        = 1u << 13,
    MT_POSTF_AGC           = 1u << 14
};

enum {
    MT_CAMF_RESET_VIBRATION   = 1u << 0,
    MT_CAMF_DISABLE_VIBRATION = 1u << 1,
    MT_CAMF_DISABLE_ROLLSHUT  = 1u << 2,
    MT_CAMF_DEBUG_GIZMO       = 1u << 3
};

enum {
    MT_LINKF_LOS             = 1u << 0,
    MT_LINKF_FRESNEL_BLOCKED = 1u << 1,
    MT_LINKF_POL_MISMATCH    = 1u << 2,
    MT_LINKF_MULTIPATH       = 1u << 3,
    MT_LINKF_OVER_RANGE      = 1u << 4,
    MT_LINKF_NO_ANTENNA      = 1u << 5
};

/* ------------------------------------------------------------------- lens */

typedef struct {
    mt_lens_model model;
    float hfov_deg;        /* visible horizontal FOV at the sensor edge, 120..160 */
    float sensor_w_mm;     /* 4.8 for 1/3" */
    float sensor_h_mm;     /* 3.6 */
    float zoom;            /* 1.0 = nominal; >1 narrows the FOV (digital zoom)   */
    float k1, k2;          /* radial residual, r normalised to half-diagonal     */
    float p1, p2;          /* tangential residual (Brown-Conrady)                */
    int   aspect_mode;     /* mt_aspect_mode                                     */

    /* --- derived by mt_lens_solve(), read-only for everyone else --- */
    float focal_mm;
    float half_w_mm, half_h_mm, half_diag_mm;
    float hfov_eff_deg, vfov_eff_deg, dfov_eff_deg;
    float crop_factor;     /* 43.27 / sensor diagonal, 7.21 for 1/3" */
    float equiv35_mm;      /* rectilinear 35 mm equivalent focal length */
    float ndc_per_mm_x;    /* sensor mm -> NDC, depends on aspect_mode   */
    float ndc_per_mm_y;
    uint32_t valid;
} mt_lens_desc;

/* Physical mounting of the camera on the frame (all visual, never physics). */
typedef struct {
    float tilt_deg;          /* camera pitched UP from body forward, 0..60      */
    float roll_offset_deg;   /* mounting skew, usually 0                        */
    float mount_x_m;         /* FRD body offset (forward, right, down)          */
    float mount_y_m;
    float mount_z_m;
    float shutter_s;         /* exposure time, e.g. 1/120                       */
    float readout_s;         /* full-frame rolling-shutter readout, e.g. 1/60  */
    float vib_gain;          /* 0 = rigid mount, 1 = soft-mount                  */
    uint32_t flags;          /* MT_CAMF_*                                       */
} mt_cam_rig;

/* Motor vibration input.  Visual only: never fed back into physics. */
typedef struct {
    float rpm[4];            /* from cp_state.rpm[]                             */
    float motor_cmd[4];      /* 0..1                                            */
    int   blades;            /* prop blades, 3 for a typical 5" tri-blade       */
    uint32_t contact_flags;  /* impacts add an impulse                          */
    uint8_t armed;
} mt_cam_vib_in;

typedef struct {
    float phase[4];          /* rotor phase, rad, wrapped to [0, 2pi)           */
    float amp;               /* current vibration amplitude, 0..1               */
    float sway_x, sway_y;    /* camera pod sway, NDC-ish metres*small           */
    float sway_vx, sway_vy;
} mt_cam_vib_state;

/* Everything the vertex shader needs.  POD, uploaded as uniforms. */
typedef struct {
    mt_vec3  pos;            /* world, m                                        */
    mt_quat  rot;            /* camera -> world, GL convention (-Z fwd, +Y up)  */
    float    view[16];       /* world -> camera, column-major                   */
    float    depth_a, depth_b; /* clip.z = depth_a * z_view + depth_b           */

    float    focal_mm, half_w_mm, half_h_mm, half_diag_mm;
    float    ndc_per_mm_x, ndc_per_mm_y;
    float    k1, k2, p1, p2;
    int      lens_model;
    int      aspect_mode;

    float    hfov_deg, vfov_deg, dfov_deg;
    float    near_m, far_m;

    /* Rolling shutter, folded into the vertex shader as a shear.  Computed from
     * the body angular rate over the readout window; zero when disabled. */
    float    roll_shear;     /* ndc.x += roll_shear * ndc.y                      */
    float    roll_shift_y;   /* ndc.y += roll_shift_y                            */

    /* Pinhole-equivalent intrinsics used by CPU helpers (ray picking, HUD math). */
    float    f_px, cx, cy;

    float    motion_x, motion_y;  /* NDC motion vector over one exposure        */
    float    exposure_frac;       /* shutter_s * fps, clamped 0..1              */
    uint32_t flags;
} mt_cam_view;

/* --------------------------------------------------------------- functions */

/* Fills a 2.1 mm equidistant 1/3" lens (131.4 deg HFOV, FPV default).
 * // thread: any   // owns: caller  // deterministic: yes */
void mt_lens_default(mt_lens_desc* d);

/* Solves focal length, derived FOVs, crop factor and NDC scales.  Accepts
 * hfov outside 120..160 but reports MT_ERR_CONFIG and clamps.
 * // thread: any   // owns: d   // deterministic: yes (mt_atan only) */
mt_status mt_lens_solve(mt_lens_desc* d, char* err, size_t err_cap);

/* Model inversion, exposed for tests and for the CPU ray helpers. */
float mt_lens_focal_from_hfov(mt_lens_model m, float hfov_deg, float sensor_w_mm);
float mt_lens_hfov_from_focal(mt_lens_model m, float focal_mm, float sensor_w_mm);

/* Sensor pixel/mm coordinates <-> NDC for the selected aspect mode.
 * Handles stretch, letterbox and crop; returns 0 when the point falls outside
 * the visible raster (letterbox bars). */
void mt_lens_mm_to_ndc(const mt_lens_desc* d, float x_mm, float y_mm,
                       float* ndc_x, float* ndc_y);
int  mt_lens_ndc_to_mm(const mt_lens_desc* d, float ndc_x, float ndc_y,
                       float* x_mm, float* y_mm);

/* Direction (camera space, +Z forward) <-> NDC.  mt_lens_ndc_to_dir() is the
 * exact inverse of the shader projection and is used for picking and for the
 * OSD "safe area" test.  Returns 0 if the NDC point is outside the raster. */
void mt_lens_dir_to_ndc(const mt_lens_desc* d, mt_vec3 dir_cam,
                        float* ndc_x, float* ndc_y);
int  mt_lens_ndc_to_dir(const mt_lens_desc* d, float ndc_x, float ndc_y,
                        mt_vec3* dir_cam);

/* Camera pose for the frame.  Applies mount offset, tilt, motor vibration and
 * rolling-shutter terms.  `ang_vel_frd` is body angular rate (rad/s), used for
 * shear and motion blur only.  `fps` converts shutter_s into exposure_frac.
 * // thread: render only  // owns: out  // deterministic: yes given same inputs */
void mt_cam_build_view(mt_cam_view* out,
                       const mt_lens_desc* lens,
                       const mt_cam_rig* rig,
                       const mt_pose* pose,
                       const mt_vec3* ang_vel_frd,
                       const mt_cam_vib_state* vib,
                       float fps,
                       int width, int height);

/* Vibration state machine.  Called once per rendered frame with the frame dt.
 * Amplitude follows RPM^2 and motor command; impacts inject a decaying sway.
 * // thread: render only  // owns: v  // deterministic: yes (fixed dt) */
void mt_cam_vib_init(mt_cam_vib_state* v);
void mt_cam_vib_step(mt_cam_vib_state* v, const mt_cam_vib_in* in, float dt_s);

/* World -> camera matrix in the GL convention (-Z forward).  Column-major.
 * Exposed so render_retro can frustum-cull with the CPU-side cone. */
void mt_cam_make_view_matrix(float out[16], mt_vec3 pos, mt_quat rot_cam_to_world);

/* ------------------------------------------------------------------- link */

typedef struct {
    float freq_mhz;
    float tx_power_dbm;         /* 14 dBm = 25 mW, 27 = 500 mW, 30 = 1 W        */
    float tx_gain_dbi;
    float rx_gain_dbi;
    float cable_loss_db;
    float rx_noise_figure_db;   /* 4 dB typical analog VRX                       */
    float rx_bandwidth_mhz;     /* 8 MHz (20 MHz channel, FM)                    */
    float snr_usable_db;        /* 6 dB: picture still readable                  */
    float pol_loss_linear_db;   /* extra loss for linear/circular mismatch       */
    float multipath_gain;       /* 0..1, gameplay scale                          */
    float range_scale;          /* 1.0 = physical; <1 shortens the link          */
    int   fresnel_samples;      /* 0, 1 or 4 extra rays for the first zone       */
} mt_link_desc;

/* Occlusion callback supplied by the level/render side (BSP ray).  Returns
 * 0.0 = clear line of sight, 1.0 = fully blocked.  Called at most
 * `1 + fresnel_samples` times per evaluation.  Must not allocate. */
typedef float (*mt_link_occlusion_fn)(void* ctx, mt_vec3 from, mt_vec3 to);

typedef struct {
    float distance_m;
    float rx_power_dbm;
    float noise_dbm;
    float snr_db;
    float obstruction;        /* centre ray, 0..1                            */
    float fresnel_clearance;  /* 0..1, 1 = first zone fully clear            */
    float pol_cos;            /* |cos| between linear polarisation axes      */
    float pol_loss_db;
    float fade_db;            /* <= 0, multipath + shadowing                 */
    uint32_t flags;           /* MT_LINKF_*                                  */
} mt_video_link;

/* Friis + Fresnel + polarisation + multipath.  `drone_rot` orients the drone
 * antenna (body +Z is the typical whip axis); `pilot_rot` is the ground
 * station antenna.  Pure unless `occ` touches external state.
 * // thread: render/sim-side reader  // owns: out  // allocs: 0 */
mt_status mt_link_eval(mt_video_link* out,
                       const mt_link_desc* d,
                       mt_vec3 drone_pos, const mt_quat* drone_rot,
                       mt_vec3 home_pos, const mt_quat* pilot_rot,
                       mt_link_occlusion_fn occ, void* occ_ctx,
                       float sim_time_s);

/* SNR (dB) -> analog shader parameters.  `agc_state` and `freeze_state` are
 * caller-owned and persist between frames (AGC attack/release, freeze timer).
 * // thread: render only  // owns: out, agc_state, freeze_state */
typedef struct {
    float noise_floor;      /* SNR below which grain saturates, default 30 dB */
    float snow_start_db;    /* default 15 dB                                  */
    float sync_start_db;    /* default 22 dB                                  */
    float freeze_start_db;  /* default 18 dB                                  */
    float chroma_loss_db;   /* default 26 dB                                  */
    float agc_attack_s;     /* default 0.25                                   */
    float agc_release_s;    /* default 1.20                                   */
    float max_freeze_s;     /* default 0.30                                   */
} mt_analog_tuning;

typedef struct {
    float noise;            /* 0..1 luma grain amplitude                      */
    float snow;             /* 0..1 white-noise replacement                   */
    float chroma_bleed;     /* 0..1 luma/chroma separation loss               */
    float ringing;          /* 0..1 edge overshoot                            */
    float ghost;            /* 0..1 echo amplitude                            */
    float ghost_offset_px;  /* echo displacement                              */
    float sync_jitter;      /* 0..1 per-line horizontal displacement          */
    float tear;             /* 0..1 probability of a torn line per frame      */
    float roll_lines_s;     /* vertical hold slip, lines/s                    */
    float saturation;       /* 0..1                                           */
    float vignette;         /* 0..1                                           */
    float chroma_shift_px;  /* lateral CA at the frame edge                   */
    float dirt;             /* 0..1 dirty-lens layer                          */
    float agc_gain;         /* 0.70..1.40                                     */
    float interlace;        /* 0..1 field flicker                             */
    float noise_seed;       /* per-frame hash in [0,1)                        */
    uint32_t flags;         /* MT_POSTF_* subset actually enabled             */
} mt_analog_params;

void mt_analog_defaults(mt_analog_tuning* t);
void mt_analog_clean(mt_analog_params* p);           /* menu / replay viewer    */
void mt_analog_from_link(mt_analog_params* out,
                         const mt_video_link* link,
                         const mt_analog_tuning* t,
                         float dt_s,
                         float* agc_state,
                         float* freeze_state);

/* Profile -> feature mask.  render_retro selects the shader variant from this. */
uint32_t mt_post_feature_mask(mt_post_profile p);

/* ---------------------------------------------------------------- helpers */

/* Rectilinear-equivalent 35 mm focal length, for the garage "FOV" readout. */
float mt_cam_equiv35_mm(float focal_mm, float sensor_diag_mm);

/* Human-readable FOV string ("131° H / 106° V"), UTF-8, for ui_layer. */
void mt_cam_fov_string(const mt_lens_desc* d, char* buf, size_t cap, int lang_ru);

#ifdef __cplusplus
}
#endif

#endif /* MT_API_CAMERA_H */
