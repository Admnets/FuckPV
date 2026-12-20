// shaders/src/post_grade.glsl
// rr_post_grade - fullscreen pass B of 2: lift/gamma/gain, saturation, OSD composite,
// scanlines and 16-bit ordered dither.
//
// Variants: RR_NO_SCANLINES (skip the scanline modulation); T-115:
// RR_GRADE_IDENTITY (lift=0/gamma=1/gain=1/contrast=1/sat=1: drop pow and
// saturation, keep OSD composite, scanlines and dither) and RR_NO_DITHER
// (skip the ordered-dither texture tap). T-118: RR_GRADE_NO_OSD removes the
// runtime OSD composite branch (the core always passes u_osd_params.x = 0;
// burn-in OSD is composited before post_vtx, readable OSD after the post
// chain). base stays the fallback for any non-identity grade parameters.
// Geometry: one quad, 2 triangles, attribute a_pos vec2 in [-1,1].
// Uniform budget: VS 0 vec4, FS 7 vec4 + 3 samplers. Varyings: 1.

attribute vec2 a_pos;

varying vec2 v_uv;

void main() {
    gl_Position = vec4(a_pos, 0.0, 1.0);
    v_uv = a_pos * 0.5 + 0.5;
}

//#stage fragment
// ---------------------------------------------------------------------------

uniform sampler2D u_scene;
uniform sampler2D u_osd;
uniform sampler2D u_dither;
uniform vec4 u_lift;           // rgb: lift, a: saturation
uniform vec4 u_gamma;          // rgb: gamma, a: contrast
uniform vec4 u_gain;           // rgb: gain, a: exposure
uniform vec4 u_scan;           // x: intensity, y: period px, z: scroll speed, w: time_s
uniform vec4 u_osd_params;     // x: enable, y: alpha scale, z: invert, w unused
uniform vec4 u_dither_params;  // x: strength (1/255), y,z,w unused

varying vec2 v_uv;

void main() {
    vec3 c = texture2D(u_scene, v_uv).rgb;

#ifndef RR_GRADE_NO_OSD
    if (u_osd_params.x > 0.5) {
        vec4 o = texture2D(u_osd, v_uv);
        vec3 oc = mix(o.rgb, vec3(1.0) - o.rgb, u_osd_params.z);
        float oa = clamp(o.a * u_osd_params.y, 0.0, 1.0);
        c = mix(c, oc, oa);
    }
#endif

#ifndef RR_GRADE_IDENTITY
    c *= u_gain.a;
    vec3 g = max(u_gamma.rgb, vec3(0.01));
    c = pow(max(c * u_gain.rgb + u_lift.rgb, vec3(0.0)), vec3(1.0) / g);
    c = (c - 0.5) * u_gamma.a + 0.5;

    float luma = dot(c, vec3(0.299, 0.587, 0.114));
    c = mix(vec3(luma), c, u_lift.a);
#endif

#ifndef RR_NO_SCANLINES
    float sl = 0.5 + 0.5 * sin(gl_FragCoord.y * 6.2831853 / max(u_scan.y, 1.0)
                               + u_scan.w * u_scan.z);
    c *= 1.0 - u_scan.x * sl;
#endif

#ifndef RR_NO_DITHER
#ifdef RR_GRADE_NO_OSD
    /* T-118: dither phase from the presented viewport instead of
     * gl_FragCoord (u_dither_params.yz = viewport/8, u_osd_params.yz =
     * viewport origin/8; identical texel selection). */
    float dth = texture2D(u_dither,
                          v_uv * u_dither_params.yz + u_osd_params.yz).r -
                0.5;
#else
    float dth = texture2D(u_dither, gl_FragCoord.xy * 0.125).r - 0.5;
#endif
    c += vec3(dth * u_dither_params.x);
#endif

#ifdef RR_GRADE_NO_OSD
    /* T-118: fixed-point framebuffer conversion clamps to [0,1]. */
    gl_FragColor = vec4(c, 1.0);
#else
    gl_FragColor = vec4(clamp(c, 0.0, 1.0), 1.0);
#endif
}
