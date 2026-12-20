// shaders/src/post_final.glsl
// rr_post_final — T-118 fused final composite for a clean VTX channel
// (post_vtx/clean + identity post_grade in one 1080p pass). Reads the pre-VTX
// source (postA with the realistic OSD burned in, or the scene RT when optics
// is off), applies the compile-time scanline (HIGH) and ordered 8x8 Bayer
// dither options, and writes the default framebuffer at the presented
// viewport. No runtime branches: only the defines selected by the CPU are
// linked in. When scanlines and dither are both off the core can instead use
// the hardware glBlitFramebuffer upscale fast path.
//
// T-118 measurement on GeForce 9600 GT: specialized VTX effects (vignette/
// interlace/AGC) evaluated at 1080p cost +3..+7 ms versus the internal-RT
// post_vtx pass, so the fused pass intentionally covers only the clean VTX
// case; effect variants keep the post_vtx -> postB -> post_grade chain.
// Dither reuses the 8x8 Bayer texture; coordinates come from v_uv scaled to
// the presented viewport (+ offset in u_osd_params.yz) instead of
// gl_FragCoord, which measured faster on the 9600 GT driver with identical
// texel selection.
// Geometry: one quad, 2 triangles, attribute a_pos vec2 in [-1,1].
// Uniform budget: VS 0 vec4, FS 6 vec4 + 2 samplers. Varyings: 1.

attribute vec2 a_pos;

varying vec2 v_uv;

void main() {
    gl_Position = vec4(a_pos, 0.0, 1.0);
    v_uv = a_pos * 0.5 + 0.5;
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

uniform sampler2D u_scene;
#ifndef RR_NO_DITHER
uniform sampler2D u_dither;
uniform vec4 u_dither_params; // x: strength (1/255), yz: viewport/8, w unused
uniform vec4 u_osd_params;    // yz: viewport origin/8 for dither phase
#endif
#ifndef RR_NO_SCANLINES
uniform vec4 u_scan;          // x: intensity, y: period px, z: scroll speed, w: time_s
#endif

varying vec2 v_uv;

void main() {
    vec3 c = texture2D(u_scene, v_uv).rgb;

#ifndef RR_NO_SCANLINES
    float sl = 0.5 + 0.5 * sin(gl_FragCoord.y * 6.2831853 / max(u_scan.y, 1.0)
                               + u_scan.w * u_scan.z);
    c *= 1.0 - u_scan.x * sl;
#endif
#ifndef RR_NO_DITHER
    float dth = texture2D(u_dither,
                          v_uv * u_dither_params.yz + u_osd_params.yz).r -
                0.5;
    c += vec3(dth * u_dither_params.x);
#endif

    /* Fixed-point framebuffer conversion clamps to [0,1]; an explicit clamp
     * is redundant and costs three min/max ops per pixel on the 9600 GT. */
    gl_FragColor = vec4(c, 1.0);
}
