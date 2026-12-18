// shaders/src/particle.glsl
// rr_particle - confetti, dust and spray; particles are CPU-simulated (4 vertices each).
//
// Variants: RR_ADDITIVE (additive blend with gain in u_params.x).
// Vertex format: RR_VF_PROP (32 B) with a_color carrying particle tint and life alpha.
// Uniform budget: VS 5 vec4, FS 3 vec4 + 1 sampler. Varyings: 2.

attribute vec3 a_pos;
attribute vec2 a_uv0;
attribute vec4 a_color;   // rgb: tint, a: life alpha

uniform mat4 u_mvp;
uniform vec4 u_roll;      // xy: rolling-shutter shear/shift (T-083; 0 = off)

varying vec2 v_uv;
varying vec4 v_color;

void main() {
    vec4 clip = u_mvp * vec4(a_pos, 1.0);
    clip.x += u_roll.x * clip.y;
    clip.y += u_roll.y * clip.w;
    gl_Position = clip;
    v_uv = a_uv0;
    v_color = a_color;
}

//#stage fragment
// ---------------------------------------------------------------------------

uniform sampler2D u_particle;
uniform vec4 u_tint;      // rgb: global tint, a: global alpha
uniform vec4 u_params;    // x: additive gain, y: alpha cutoff, z,w unused

varying vec2 v_uv;
varying vec4 v_color;

void main() {
    vec4 t = texture2D(u_particle, v_uv);
    float a = t.a * v_color.a * u_tint.a;
    if (a < u_params.y) {
        discard;
    }
    vec3 c = t.rgb * v_color.rgb * u_tint.rgb;
#ifdef RR_ADDITIVE
    c *= u_params.x;
#endif
    gl_FragColor = vec4(c, a);
}
