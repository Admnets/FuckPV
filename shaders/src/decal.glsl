// shaders/src/decal.glsl
// rr_decal - blob shadow under the drone and projected gate shadows.
//
// Variants: RR_CUTOUT (alpha predicate from the mask, no soft edge).
// Drawn after opaque with polygon offset and blend SRC_ALPHA / ONE_MINUS_SRC_ALPHA.
// Uniform budget: VS 6 vec4, FS 2 vec4 + 1 sampler. Varyings: 3.

attribute vec3 a_pos;
attribute vec2 a_uv0;

uniform mat4 u_mvp;
uniform vec4 u_decal;     // x: strength, y: fade start_m, z: fade end_m, w unused
uniform vec4 u_roll;      // xy: rolling-shutter shear/shift (T-083; 0 = off)

varying vec2  v_uv;
varying float v_strength;
varying float v_fade;

void main() {
    vec4 clip = u_mvp * vec4(a_pos, 1.0);
    clip.x += u_roll.x * clip.y;
    clip.y += u_roll.y * clip.w;
    gl_Position = clip;
    float dist = gl_Position.w;
    v_uv = a_uv0;
    v_strength = u_decal.x;
    v_fade = 1.0 - clamp((dist - u_decal.y) / max(u_decal.z - u_decal.y, 0.001), 0.0, 1.0);
}

//#stage fragment
// ---------------------------------------------------------------------------

uniform sampler2D u_mask;
uniform vec4 u_color;     // rgb: decal colour, a: opacity
uniform vec4 u_params;    // x: cutout threshold, y: alpha scale, z,w unused

varying vec2  v_uv;
varying float v_strength;
varying float v_fade;

void main() {
    float m = texture2D(u_mask, v_uv).r;
    float a;
#ifdef RR_CUTOUT
    if (m < u_params.x) {
        discard;
    }
    a = u_color.a * v_strength * v_fade;
#else
    a = m * u_color.a * v_strength * v_fade;
#endif
    a *= u_params.y;
    gl_FragColor = vec4(u_color.rgb, a);
}
