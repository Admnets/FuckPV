// shaders/src/osd_glyph.glsl
// rr_osd_glyph — MAX7456 30x16 / MSP DP 53x20 glyph quads from the R8 atlas.
//
// The atlas is 256x512 R8 / GL_ALPHA: 16x16 cells of 16x32 px, glyph 12x18
// inset at (2,7), 2-bit code stored as code * 85 (0, 85, 170, 255).
// Decoder canon (MAX7456 / Betaflight, ADR-033): 0 = background/black,
// 2 = white/foreground, 1 and 3 = transparent (discard).
// Attribute: a_pos vec2 (pixel space, ortho MVP), a_uv vec2, a_col vec4.
// Uniform budget: VS 1 vec4, FS 4 vec4 + 1 sampler. Varyings: 3.

attribute vec2 a_pos;
attribute vec2 a_uv;
attribute vec4 a_col;    // rgb: tint (usually white), a: per-glyph alpha

uniform vec4 u_ortho;    // xy: 2/w, 2/h ; zw: -1, 1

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
uniform vec4 u_fg;       // rgb: foreground, a: foreground alpha
uniform vec4 u_bg;       // rgb: background/black, a: background alpha
uniform vec4 u_opts;     // x: invert (0..1), y: font (0 base, 1 bold, 2/3 inverse), zw unused

varying vec2  v_uv;
varying vec4  v_col;

void main() {
    float t = texture2D(u_atlas, v_uv).a;

    // 2-bit code (0..3) decoded with three thresholds; no integer math.
    float k = step(0.1667, t) + step(0.5, t) + step(0.8333, t);

    // Font variant 1 (bold): 1-texel horizontal dilation of the glyph mask.
    if (u_opts.y > 0.5 && u_opts.y < 1.5) {
        float tb = texture2D(u_atlas, v_uv + vec2(1.0 / 256.0, 0.0)).a;
        float kb = step(0.1667, tb) + step(0.5, tb) + step(0.8333, tb);
        float shifted_fg = step(1.5, kb) - step(2.5, kb);
        if (shifted_fg > 0.5) {
            k = 2.0;
        }
    }

    // Canon MAX7456: code 0 -> background, code 2 -> foreground, 1/3 -> transparent.
    float is_bg = 1.0 - step(0.5, k);
    float is_fg = step(1.5, k) - step(2.5, k);
    if (is_bg + is_fg < 0.5) {
        discard;
    }

    // Invert swaps the palette (0 <-> 2), transparent/skipped codes stay skipped.
    vec3 fg = mix(u_fg.rgb, u_bg.rgb, u_opts.x);
    vec3 bg = mix(u_bg.rgb, u_fg.rgb, u_opts.x);
    float a_fg = mix(u_fg.a, u_bg.a, u_opts.x);
    float a_bg = mix(u_bg.a, u_fg.a, u_opts.x);

    vec3 col = mix(bg, fg, is_fg);
    float a = mix(a_bg, a_fg, is_fg) * v_col.a;
    gl_FragColor = vec4(col * v_col.rgb, a);
}
