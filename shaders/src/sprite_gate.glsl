// shaders/src/sprite_gate.glsl
// rr_sprite_gate - transparent billboards: gate numbers, checkpoint markers, prop discs.
//
// Variants: RR_ADDITIVE (boosted colour for additive blending).
// Vertex format: RR_VF_SPRITE (20 B: pos f32x3, uv f32x2), corners expanded on the CPU.
// Uniform budget: VS 7 vec4, FS 4 vec4 + 1 sampler. Varyings: 3.

attribute vec3 a_pos;
attribute vec2 a_uv0;

uniform mat4 u_mvp;
uniform vec4 u_color;     // rgb: tint, a: per-sprite alpha
uniform vec4 u_fade;      // x: fade start_m, y: fade end_m, z,w unused
uniform vec4 u_roll;      // xy: rolling-shutter shear/shift (T-083; 0 = off)

varying vec2  v_uv;
varying vec4  v_color;
varying float v_fade;

void main() {
    vec4 clip = u_mvp * vec4(a_pos, 1.0);
    clip.x += u_roll.x * clip.y;
    clip.y += u_roll.y * clip.w;
    gl_Position = clip;
    float dist = gl_Position.w;
    v_fade = 1.0 - clamp((dist - u_fade.x) / max(u_fade.y - u_fade.x, 0.001), 0.0, 1.0);
    v_uv = a_uv0;
    v_color = u_color;
}

//#stage fragment
// ---------------------------------------------------------------------------

uniform sampler2D u_atlas;
uniform vec4 u_tint;      // rgb: global tint, a: global alpha
uniform vec4 u_params;    // x: additive gain, y: alpha cutoff, z,w unused

varying vec2  v_uv;
varying vec4  v_color;
varying float v_fade;

void main() {
    vec4 t = texture2D(u_atlas, v_uv);
    float a = t.a * v_color.a * u_tint.a * v_fade;
    if (a < u_params.y) {
        discard;
    }
    vec3 c = t.rgb * v_color.rgb * u_tint.rgb;
#ifdef RR_ADDITIVE
    c *= u_params.x;
#endif
    gl_FragColor = vec4(c, a);
}
