// shaders/src/prop_vertexlit.glsl
// rr_prop_vertexlit - static and dynamic props: baked vertex light plus one directional sun.
//
// Variants: RR_EMISSIVE (unlit overbright), RR_FOG_EXP2 (exponential squared fog).
// Attributes: a_pos(0) a_nrm(1) a_uv0(2) a_color(4) -- 32-byte RR_VF_PROP stride.
// Uniform budget: VS 10 vec4, FS 5 vec4 + sampler. Varyings: 4.

attribute vec3 a_pos;
attribute vec3 a_nrm;
attribute vec2 a_uv0;
attribute vec4 a_color;   // rgb: baked vertex light, a: AO

uniform mat4 u_mvp;
uniform mat3 u_normal;
uniform vec4 u_fog;       // x: start, y: end, z: density, w: mode 0=none 1=linear 2=exp2
uniform vec4 u_roll;      // xy: rolling-shutter shear/shift (T-083; 0 = off)

varying vec2  v_uv;
varying vec3  v_nrm;
varying vec4  v_color;
varying float v_fog;

void main() {
    vec4 clip = u_mvp * vec4(a_pos, 1.0);
    clip.x += u_roll.x * clip.y;
    clip.y += u_roll.y * clip.w;
    gl_Position = clip;

    float dist = gl_Position.w;
    float f = 0.0;
#ifdef RR_FOG_EXP2
    float d = u_fog.z * dist;
    f = 1.0 - exp(-d * d);
#else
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

uniform sampler2D u_albedo;
uniform vec4 u_sun;       // xyz: direction to sun, w: intensity
uniform vec4 u_sun_color; // rgb: sun colour
uniform vec4 u_ambient;   // rgb: ambient colour, a: ambient intensity
#ifdef RR_EMISSIVE
uniform vec4 u_emissive;  // rgb: emissive tint, a: overbright scale
#endif
uniform vec4 u_fog_color; // rgb: fog colour
uniform vec4 u_tint;      // rgb: material tint
uniform vec4 u_static;    // x: 1 = static world vertexlit (ca in a_color.x), 0 = prop

varying vec2  v_uv;
varying vec3  v_nrm;
varying vec4  v_color;
varying float v_fog;

void main() {
    vec4 t = texture2D(u_albedo, v_uv);

#ifdef RR_EMISSIVE
    vec3 c = t.rgb * u_tint.rgb * u_emissive.rgb * u_emissive.a;
#else
    vec3 n = normalize(v_nrm);
    float ndl = max(dot(n, u_sun.xyz), 0.0) * u_sun.w;
    vec3 lit;
    if (u_static.x > 0.5) {
        float ca = v_color.x;
        lit = (u_sun_color.rgb * ndl + u_ambient.rgb * u_ambient.a) * ca;
    } else {
        lit = v_color.rgb + u_sun_color.rgb * ndl * 0.5
              + u_ambient.rgb * u_ambient.a * v_color.a;
    }
    vec3 c = t.rgb * u_tint.rgb * lit;
#endif

    c = mix(c, u_fog_color.rgb, v_fog);
    gl_FragColor = vec4(c, 1.0);
}
