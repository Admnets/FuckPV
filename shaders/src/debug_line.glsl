// shaders/src/debug_line.glsl
// rr_debug_line - collider boxes, gate corridors and other debug lines.
//
// No variants; colour comes from the vertex stream and a per-draw tint in u_color.
// Uniform budget: VS 4 vec4, FS 1 vec4, no samplers. Varyings: 1.

attribute vec3 a_pos;
attribute vec4 a_color;

uniform mat4 u_view_proj;

varying vec4 v_color;

void main() {
    gl_Position = u_view_proj * vec4(a_pos, 1.0);
    v_color = a_color;
}

//#stage fragment
// ---------------------------------------------------------------------------

uniform vec4 u_color;

varying vec4 v_color;

void main() {
    gl_FragColor = v_color * u_color;
}
