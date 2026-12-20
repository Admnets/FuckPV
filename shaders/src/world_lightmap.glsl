// shaders/src/world_lightmap.glsl
// rr_world_lightmap — opaque world surfaces: diffuse * (baked lightmap + ambient) * corner AO.
//
// Build: tools/shader_gen injects "#version 120" or "#version 100" + precision block.
// Variants (see variants.json): RR_DETAIL, RR_FOG_EXP2, RR_TWOSIDED.
//
// Attributes (fixed indices, bound by the renderer before link):
//   0 a_pos  vec3   12 B
//   1 a_nrm  vec3    4 B  (normalized signed bytes)
//   2 a_uv0  vec2    8 B  (diffuse, tiled; may exceed 1.0)
//   3 a_uv1  vec2    8 B  (lightmap atlas, 0..1, already page-normalised)
//   4 a_ca   float   1 B  (baked corner occlusion, 0..1 -> normalized byte)
// Uniform budget: VS 10 vec4, FS 3 vec4 + 3 samplers. Varyings: 4.
// T-120: the lightmap rect and the overbright scale are applied per vertex
// (v_uv1 already maps to the atlas rect, v_light.a carries ca*overbright);
// the fragment does no lightmap UV remap and no runtime branching. Keeping
// 4 varyings avoids the extra interpolator cost on the 9600 GT.

#ifdef MT_WEBGL
#ifdef GL_FRAGMENT_PRECISION_HIGH
precision highp float;
#else
precision mediump float;
#endif
#endif

attribute vec3 a_pos;
attribute vec3 a_nrm;
attribute vec2 a_uv0;
attribute vec2 a_uv1;
attribute float a_ca;

uniform mat4 u_mvp;
uniform vec4 u_fog;      // x: start_m, y: end_m, z: density, w: mode 0=none 1=linear 2=exp2
uniform vec4 u_ambient;  // rgb: global ambient (linear), a: ambient intensity
uniform vec4 u_uv;       // xy: uv scale, zw: uv offset
uniform vec4 u_roll;     // xy: rolling-shutter shear/shift (T-083; 0 = off)
uniform vec4 u_lm;       // x: overbright scale, y: detail tiling (T-120)
uniform vec4 u_lm_rect;  // xy: rect min uv, zw: rect max uv (T-120: moved to VS)

varying vec2  v_uv0;
varying vec2  v_uv1;
varying float v_fog;
varying vec4  v_light;   // rgb: ambient*ca, a: ca*overbright

void main() {
    vec4 clip = u_mvp * vec4(a_pos, 1.0);
    clip.x += u_roll.x * clip.y;
    clip.y += u_roll.y * clip.w;
    gl_Position = clip;

    // For a standard GL perspective matrix clip.w == -z_view, so this is the
    // view-space distance without a second matrix multiply.
    float dist = gl_Position.w;

#ifdef RR_FOG_EXP2
    float d = u_fog.z * dist;
    float f = 1.0 - exp(-d * d);
#else
    float f = 0.0;
    if (u_fog.w > 0.5) {
        if (u_fog.w < 1.5) {
            f = (dist - u_fog.x) / max(u_fog.y - u_fog.x, 0.001);
        } else {
            float d = u_fog.z * dist;
            f = 1.0 - exp(-d * d);
        }
    }
#endif
    v_fog = clamp(f, 0.0, 1.0);

    // Lightmap carries the sun + one bounce; ambient is the only runtime term,
    // which lets time-of-day tint the level without re-baking. T-120: the
    // lightmap overbright factor rides in v_light.a instead of a fragment mul.
    v_light = vec4(u_ambient.rgb * u_ambient.a * a_ca, a_ca * u_lm.x);

    v_uv0 = a_uv0 * u_uv.xy + u_uv.zw;
    v_uv1 = u_lm_rect.xy + a_uv1 * (u_lm_rect.zw - u_lm_rect.xy);
}

//#stage fragment
// ---------------------------------------------------------------------------

#ifdef MT_WEBGL
#ifdef GL_FRAGMENT_PRECISION_HIGH
precision highp float;
#else
precision mediump float;
#endif
#endif

uniform sampler2D u_diffuse;
uniform sampler2D u_lightmap;
#ifdef RR_DETAIL
uniform sampler2D u_detail;
#endif
uniform vec4 u_lm;         // x is carried in v_light.a; y: detail tiling
uniform vec4 u_fog_color;  // rgb: fog colour
uniform vec4 u_tint;       // rgb: material tint

varying vec2  v_uv0;
varying vec2  v_uv1;
varying float v_fog;
varying vec4  v_light;

void main() {
    vec3 albedo = texture2D(u_diffuse, v_uv0).rgb * u_tint.rgb;

#ifdef RR_DETAIL
    // Two-tap detail: the classic 2002-2005 trick to hide 256px tiling.
    vec3 det = texture2D(u_detail, v_uv0 * u_lm.y).rgb;
    albedo *= det * 2.0;
#endif

    // RGB565 lightmap stores radiance / overbright_scale; v_light.a carries
    // ca * overbright and v_uv1 is already mapped to the atlas rect (T-120).
    vec3 lm = texture2D(u_lightmap, v_uv1).rgb;
    vec3 c = albedo * (lm * v_light.a + v_light.rgb);

    c = mix(c, u_fog_color.rgb, v_fog);
    gl_FragColor = vec4(c, 1.0);
}
