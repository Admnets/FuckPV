// shaders/src/alpha_test.glsl
// rr_alpha_test — two-sided cut-out foliage and banners with cheap wind.
//
// Variants: RR_WIND (vertex sway), RR_TWOSIDED, RR_FOG_EXP2.
// Alpha test (not blend) keeps the surface in the opaque queue: no sorting,
// depth writes on, and G84 still gets early-Z for the majority of pixels.
//
// Attributes: a_pos(0) a_nrm(1) a_uv0(2) a_color(4)  — 32-byte RR_VF_PROP stride.
// Uniform budget: VS 9 vec4, FS 5 vec4 + 2 samplers. Varyings: 5.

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
attribute vec4 a_color;   // rgb: baked irradiance, a: AO

uniform mat4 u_mvp;
uniform mat3 u_normal;
uniform vec4 u_wind;      // xyz: direction (unit), w: amplitude at card tip
uniform vec4 u_time;      // x: seconds, y: frequency, z: alpharef, w: alpha test enable
uniform vec4 u_fog;       // x: start, y: end, z: density, w: mode
uniform vec4 u_sun;       // xyz: direction to sun, w: intensity
uniform vec4 u_sun_color; // rgb
uniform vec4 u_roll;      // xy: rolling-shutter shear/shift (T-083; 0 = off)

varying vec2  v_uv;
varying vec3  v_nrm;
varying vec4  v_color;
varying float v_fog;

void main() {
    vec3 p = a_pos;

#ifdef RR_WIND
    // Card-local sway: uv.y == 1 at the tip, 0 at the rooted base.
    float phase = u_time.x * u_time.y + a_pos.x * 0.61 + a_pos.z * 0.37;
    float s = sin(phase);
    p += u_wind.xyz * (s * 0.5 + 0.5) * u_wind.w * a_uv0.y;
#endif

    vec4 clip = u_mvp * vec4(p, 1.0);
    clip.x += u_roll.x * clip.y;
    clip.y += u_roll.y * clip.w;
    gl_Position = clip;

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

    v_uv = a_uv0;
    v_nrm = u_normal * a_nrm;
    v_color = a_color;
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

uniform sampler2D u_albedo;
uniform vec4 u_alpha;      // x: reference 0..1, y: 1 = enabled
uniform vec4 u_fog_color;
uniform vec4 u_ambient;    // rgb, a: intensity
uniform vec4 u_sun;        // xyz: direction to sun, w: intensity
uniform vec4 u_sun_color;  // rgb
uniform vec4 u_tint;       // rgb: material tint

varying vec2  v_uv;
varying vec3  v_nrm;
varying vec4  v_color;
varying float v_fog;

void main() {
    vec4 t = texture2D(u_albedo, v_uv);
    // T-120: branchless enable (u_alpha.y is 0/1); the discard itself stays.
    if (t.a < u_alpha.x * step(0.5, u_alpha.y)) {
        discard;
    }

    vec3 n = normalize(v_nrm);
#ifdef RR_TWOSIDED
    n *= gl_FrontFacing ? 1.0 : -1.0;
#endif

    float ndl = max(dot(n, u_sun.xyz), 0.0) * u_sun.w;
    // AO multiplies both terms; the baked vertex colour already contains bounce.
    vec3 c = t.rgb * u_tint.rgb * (v_color.rgb + u_sun_color.rgb * ndl * 0.35 + u_ambient.rgb * u_ambient.a * v_color.a);

    c = mix(c, u_fog_color.rgb, v_fog);
    gl_FragColor = vec4(c, 1.0);
}
