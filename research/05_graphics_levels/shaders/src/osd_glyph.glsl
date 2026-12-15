// shaders/src/osd_glyph.glsl
// rr_osd_glyph вЂ” MAX7456 30x16 / MSP DP 53x20 glyph quads from the R8 atlas.
//
// The atlas is 256x512 R8: 16x16 cells of 16x32 px, glyph 12x18 inset at (2,7).
// Decoded value: 0 = transparent, 64 = opaque black (00), 255 = opaque white (01).
// Attribute: a_pos vec2 (pixel space, ortho MVP), a_uv vec2, a_col vec4.
// Uniform budget: VS 1 vec4, FS 4 vec4 + 1 sampler. Varyings: 3.

attribute vec2 a_pos;
attribute vec2 a_uv;
attribute vec4 a_col;    // rgb: tint (usually white), a: per-glyph alpha (blink)

uniform vec4 u_ortho;    // xy: 2/w, 2/h ; zw: -1, -1

varying vec2  v_uv;
varying vec4  v_col;

void main() {
    gl_Position = vec4(a_pos * u_ortho.xy + u_ortho.zw, 0.0, 1.0);
    v_uv = a_uv;
    v_col = a_col;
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

uniform sampler2D u_atlas;
uniform vec4 u_fg;       // rgb: foreground, a: global alpha
uniform vec4 u_bg;       // rgb: background (opaque black in MAX7456), a: bg alpha
uniform vec4 u_opts;     // x: invert, y: scanline, z: outline, w: unused

varying vec2  v_uv;
varying vec4  v_col;

void main() {
    float t = texture2D(u_atlas, v_uv).r;

    // Two thresholds instead of branching on 2-bit codes: 0 -> discard,
    // 0.25 (black) -> background, 1.0 (white) -> foreground.
    if (t < 0.1) {
        discard;
    }

    vec3 col = mix(u_bg.rgb, u_fg.rgb, step(0.75, t));
    col = mix(col, vec3(1.0) - col, u_opts.x);

    float a = u_fg.a * v_col.a;
    gl_FragColor = vec4(col * v_col.rgb, a);
}
