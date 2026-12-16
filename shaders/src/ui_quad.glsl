// shaders/src/ui_quad.glsl
// rr_ui_quad - menu and garage panels/text drawn through the rr_draw_list command arena.
//
// Variants: RR_UNLIT (solid vertex colour, no atlas fetch), textured (default).
// Coordinates are pixels; u_ortho maps them to clip space in the vertex shader.
// Uniform budget: VS 1 vec4, FS 3 vec4 + 1 sampler. Varyings: 2.

attribute vec3 a_pos;
attribute vec2 a_uv0;
attribute vec4 a_color;

uniform vec4 u_ortho;     // xy: 2/w, -2/h ; zw: -1, 1

varying vec2 v_uv;
varying vec4 v_color;

void main() {
    gl_Position = vec4(a_pos.xy * u_ortho.xy + u_ortho.zw, 0.0, 1.0);
    v_uv = a_uv0;
    v_color = a_color;
}

//#stage fragment
// ---------------------------------------------------------------------------

#ifndef RR_UNLIT
uniform sampler2D u_tex;
#endif
uniform vec4 u_tint;      // rgba: global tint
uniform vec4 u_params;    // x: alpha scale, y,z,w unused

varying vec2 v_uv;
varying vec4 v_color;

void main() {
#ifdef RR_UNLIT
    vec4 c = v_color;
#else
    vec4 c = texture2D(u_tex, v_uv) * v_color;
#endif
    c *= u_tint;
    c.a *= u_params.x;
    gl_FragColor = c;
}
