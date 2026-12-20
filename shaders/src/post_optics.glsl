// shaders/src/post_optics.glsl
// rr_post_optics — fullscreen pass 1 of 3 (T-081 / ADR-035): sensor optics.
// FPV lens (Brown-Conrady through the 256x1 R8 LUT), chromatic aberration,
// lens vignette and border falloff. No analog/VTX effects live here.
//
// Reads the scene RT (RGBA8) and writes the "optics" RT (FBO postA); the
// realistic OSD is composited into postA after this pass and before post_vtx.
//
// The radial mapping is inverted through a 256x1 R8 LUT built once at rr_init
// (Newton on r_d = r_u(1 + k1 r_u^2 + k2 r_u^4)). Doing the forward map in the
// shader would produce pincushion instead of barrel — a classic mistake.
//
// T-083 / ADR-036: variant RR_MOTION adds 4 scene taps along the NDC motion
// vector (u_motion) before OSD burn-in; base/no_ca stay identical to T-081.
// T-116 / RESEARCH-09 §13: compile-time visibility prep (RR_VIS_CONTRAST,
// RR_VIS_PRESHARP) runs on the internal RT before OSD burn-in and the
// bilinear upscale; no runtime branches in the selected variants.
// Geometry: one quad, 2 triangles, attribute a_pos vec2 in [-1,1].
// Uniform budget: VS 0 vec4, FS 4 vec4 (motion/visibility) + 2 samplers. Varyings: 1.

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
uniform sampler2D u_lens_lut;  // r_distorted -> r_undistorted, normalised 0..1
uniform vec4 u_lens;    // x: chromatic offset, y: vignette, z: rmax, w: unused
uniform vec4 u_aspect;  // x: aspect (w/h), y: unused, z: border softness, w: unused
#ifdef RR_MOTION
uniform vec4 u_motion;  // xy: NDC motion vector over one exposure (T-083)
#endif
#if defined(RR_VIS_CONTRAST) || defined(RR_VIS_PRESHARP)
uniform vec4 u_vis;     // x: contrast strength, y: presharp strength, zw: 1/RT size (T-116)
#endif

varying vec2 v_uv;

void main() {
    // Aspect-corrected, radius normalised so the screen corner is at r = 1.
    vec2 p = (v_uv - 0.5) * vec2(u_aspect.x, 1.0);
    float rmax = u_lens.z;
    vec2 n = p / rmax;
    float rd = length(n);

    float ru = texture2D(u_lens_lut, vec2(rd, 0.5)).r;
    vec2 dir = n / max(rd, 0.0001);
    vec2 uv = 0.5 + (dir * ru) * rmax / vec2(u_aspect.x, 1.0);

    // Radial chromatic aberration: R outward, B inward.
#ifdef RR_NO_CA
    vec3 c0 = texture2D(u_scene, uv).rgb;
#else
    vec2 d = (uv - 0.5) * u_lens.x;
    vec3 c0 = vec3(texture2D(u_scene, uv + d).r,
                   texture2D(u_scene, uv).g,
                   texture2D(u_scene, uv - d).b);
#endif

#ifdef RR_MOTION
    // 4-tap motion blur along the NDC exposure vector (T-083 / ADR-036).
    // NDC [-1,1] -> UV [0,1] is *0.5; +Y NDC maps to +V in the scene FBO.
    {
        vec2 muv = u_motion.xy * 0.5;
        vec3 acc = vec3(0.0);
        for (int i = 0; i < 4; i++) {
            float t = float(i) / 3.0 - 0.5;
            acc += texture2D(u_scene, uv + muv * t).rgb;
        }
        c0 = mix(c0, acc * 0.25, clamp(length(u_motion.xy) * 80.0, 0.0, 0.7));
    }
#endif

#if defined(RR_VIS_CONTRAST) || defined(RR_VIS_PRESHARP)
    // T-116 visibility prep at internal RT resolution, before OSD burn-in
    // and before the bilinear upscale in post_grade. 5-tap unsharp uses the
    // center + four source-texel neighbours; contrast is around mid-grey.
#ifdef RR_VIS_PRESHARP
    {
        vec2 tx = u_vis.zw;
        vec3 nb = texture2D(u_scene, uv + vec2(tx.x, 0.0)).rgb
                + texture2D(u_scene, uv - vec2(tx.x, 0.0)).rgb
                + texture2D(u_scene, uv + vec2(0.0, tx.y)).rgb
                + texture2D(u_scene, uv - vec2(0.0, tx.y)).rgb;
        c0 = c0 + (c0 - nb * 0.25) * (0.5 * u_vis.y);
    }
#endif
#ifdef RR_VIS_CONTRAST
    c0 = (c0 - 0.5) * (1.0 + 0.08 * u_vis.x) + 0.5;
#endif
#endif

    // Vignette + hard border falloff for pixels pushed outside the source.
    vec2 e = abs(v_uv - 0.5) * 2.0;
    float border = 1.0 - smoothstep(0.985, 1.0, max(e.x, e.y));
    float v = (1.0 - u_lens.y * rd * rd) * border;

    gl_FragColor = vec4(clamp(c0, 0.0, 1.0) * v, 1.0);
}
