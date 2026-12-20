// shaders/src/post_vtx.glsl
// rr_post_vtx — fullscreen pass 2 of 3 (T-081 / ADR-035): analog VTX link.
// Takes the optics RT (with the realistic OSD already burned in, FBO postA)
// and writes the "video" RT (FBO postB). Applies only the analog channel from
// rr_frame_desc.analog / MT_POSTF_*: sync jitter / tear / roll, chroma bleed,
// ringing, deterministic noise, snow, ghost, analog vignette, dirt, saturation,
// AGC, interlace. No lens distortion, CA, lens vignette or grade here.
//
// Variants: RR_POST_VTX_CLEAN (neutral copy, analog == NULL or clean);
// T-115 compile-time specializations built from RR_POST_VTX_VIGNETTE,
// RR_POST_VTX_INTERLACE and RR_POST_VTX_AGC (no feature branches; base stays
// the fallback for every other combination).
// Geometry: one quad, 2 triangles, attribute a_pos vec2 in [-1,1].
// Uniform budget: VS 0 vec4, FS 8 vec4 + 1 sampler. Varyings: 1.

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
uniform vec4 u_sig;     // x: noise, y: snow, z: chroma_bleed, w: ringing
uniform vec4 u_ghost;   // x: ghost, y: ghost_offset_px, z: sync_jitter, w: tear
uniform vec4 u_look;    // x: saturation, y: vignette, z: ca_px, w: dirt
uniform vec4 u_disp;    // x: roll_lines_s, y: agc_gain, z: unused, w: interlace
uniform vec4 u_feat;    // x: CHROMA, y: RINGING, z: GHOST, w: CA
uniform vec4 u_feat2;   // x: NOISE, y: SNOW, z: SYNC, w: VIGNETTE
uniform vec4 u_feat3;   // x: DIRT, y: INTERLACE, z: AGC, w: unused
uniform vec4 u_anim;    // x: width, y: height, z: time_s, w: noise_seed

varying vec2 v_uv;

float rr_hash21(vec2 p) {
    return fract(sin(dot(p, vec2(12.9898, 78.233))) * 43758.5453);
}

vec3 rr_rgb2yuv(vec3 c) {
    return vec3(dot(c, vec3(0.299, 0.587, 0.114)),
                dot(c, vec3(-0.168736, -0.331264, 0.5)) + 0.5,
                dot(c, vec3(0.5, -0.418688, -0.081312)) + 0.5);
}

vec3 rr_yuv2rgb(vec3 y) {
    float yc_u = y.y - 0.5;
    float yc_v = y.z - 0.5;
    return vec3(y.x + 1.402 * yc_v,
                y.x - 0.344136 * yc_u - 0.714136 * yc_v,
                y.x + 1.772 * yc_u);
}

void main() {
#if defined(RR_POST_VTX_VIGNETTE) || defined(RR_POST_VTX_INTERLACE) || defined(RR_POST_VTX_AGC)
    /* T-115 compile-time specialized path: only the defined effects are linked
     * in, so there are no runtime feature branches (9600 GT: monolithic base
     * costs +12..18 ms regardless of inactive work). The math/order matches
     * base: vignette -> (dirt/saturation absent) -> AGC -> interlace. */
    vec3 rgbv = texture2D(u_scene, v_uv).rgb;
#ifdef RR_POST_VTX_VIGNETTE
    {
        vec2 vv = v_uv - 0.5;
        rgbv *= 1.0 - u_look.y * dot(vv, vv) * 3.2;
    }
#endif
#ifdef RR_POST_VTX_AGC
    {
        float gain = max(u_disp.y, 0.2);
        rgbv = clamp(rgbv * gain, 0.0, 0.999);
        rgbv = 1.0 - pow(1.0 - rgbv, vec3(1.0 / gain));
        rgbv = clamp(rgbv, 0.0, 1.0);
    }
#endif
#ifdef RR_POST_VTX_INTERLACE
    {
        float resy = max(u_anim.y, 1.0);
        float out_line = floor(v_uv.y * resy);
        float field = fract(floor(u_anim.z * 50.0) * 0.5);
        float par = fract(out_line * 0.5);
        rgbv *= 1.0 - 0.06 * u_disp.w * abs(field - par);
    }
#endif
    gl_FragColor = vec4(clamp(rgbv, 0.0, 1.0), 1.0);
#elif defined(RR_POST_VTX_CLEAN)
    gl_FragColor = vec4(texture2D(u_scene, v_uv).rgb, 1.0);
#else
    float resx = max(u_anim.x, 1.0);
    float resy = max(u_anim.y, 1.0);
    vec2 texel = vec2(1.0 / resx, 1.0 / resy);
    vec2 uv0 = v_uv;
    if (u_feat2.z > 0.5) {
        float hash_frame = u_anim.w * 97.0;
        float line = floor(v_uv.y * resy);
        float h1 = rr_hash21(vec2(line, 0.123));
        float h3 = rr_hash21(vec2(line + hash_frame, 3.333));
        uv0.x += u_ghost.z * (h1 - 0.5) * 0.015;
        float torn = step(h3, u_ghost.w);
        uv0.x += torn * (h1 - 0.5) * 0.08;
        float roll_ph = fract(u_disp.x * u_anim.z / resy);
        uv0.y = fract(uv0.y + roll_ph * (h1 - 0.5));
        uv0.x = fract(uv0.x);
    }
    float seam = step(0.985, uv0.y);

    vec3 c0 = texture2D(u_scene, uv0).rgb;

    vec3 rgbv = c0;
    if (u_feat.x > 0.5 || u_feat.y > 0.5 || u_feat2.x > 0.5 ||
        u_feat2.y > 0.5) {
        vec3 c_blur = c0;
        if (u_feat.x > 0.5 || u_feat.y > 0.5) {
            vec2 dx = vec2(max(1.0, u_look.z + 1.0), 0.0) * texel;
            vec3 cm = texture2D(u_scene, uv0 - dx).rgb;
            vec3 cp = texture2D(u_scene, uv0 + dx).rgb;
            c_blur = 0.25 * cm + 0.5 * c0 + 0.25 * cp;
        }
        vec3 yuv = rr_rgb2yuv(c0);
        vec3 yuvb = rr_rgb2yuv(c_blur);
        float bleed = u_sig.z * u_feat.x;
        vec3 yc = vec3(yuv.x,
                       mix(yuv.y, yuvb.y, bleed),
                       mix(yuv.z, yuvb.z, bleed));
        float ye = clamp(yuv.x + u_sig.w * u_feat.y * 1.5 *
                         (yuv.x - yuvb.x), 0.0, 1.15);
        vec2 px = floor(v_uv * vec2(resx, resy)) + vec2(0.5);
        float seed = u_anim.w;
        float tsec = u_anim.z;
        if (u_feat2.x > 0.5) {
            float n1 = rr_hash21(px + vec2(seed * 61.0 + tsec * 37.0, 0.0));
            float n2 = rr_hash21(px + vec2(seed * 29.0, tsec * 53.0));
            float ng = u_sig.x * (0.6 + 0.5 * n1);
            ye += (n1 - 0.5) * ng;
            yc.yz += (n2 - 0.5) * ng * 1.6;
        }
        rgbv = rr_yuv2rgb(vec3(ye, yc.yz));
        if (u_feat2.y > 0.5) {
            vec2 px2 = floor(v_uv * vec2(resx, resy)) + vec2(0.5);
            float sn = rr_hash21(px2 + vec2(u_anim.w * 17.0 +
                                            u_anim.z * 11.0, 3.0));
            rgbv = mix(rgbv, vec3(0.35 + 0.6 * sn), u_sig.y);
            rgbv = mix(rgbv, vec3(0.05), seam);
        }
    }

    if (u_feat.z > 0.5) {
        vec2 off = vec2(u_ghost.y / resx, 0.0);
        vec3 gcol = texture2D(u_scene, fract(uv0 + off)).rgb;
        rgbv = mix(rgbv, gcol, u_ghost.x * 0.6);
    }

    if (u_feat2.w > 0.5) {
        vec2 vv = uv0 - 0.5;
        rgbv *= 1.0 - u_look.y * dot(vv, vv) * 3.2;
    }

    if (u_feat3.x > 0.5) {
        vec2 dcell = floor(uv0 * vec2(resx, resy) / 24.0);
        float dn = rr_hash21(dcell + vec2(u_anim.w * 3.1, 1.7));
        float spot = smoothstep(0.93, 0.995, dn);
        rgbv = mix(rgbv, rgbv * 0.55 + vec3(0.06), spot * u_look.w * 0.7);
    }

    if (abs(u_look.x - 1.0) > 0.0001) {
        vec3 luma = vec3(dot(rgbv, vec3(0.299, 0.587, 0.114)));
        rgbv = clamp(mix(luma, rgbv, u_look.x), 0.0, 1.0);
    }
    if (u_feat3.z > 0.5) {
        float gain = max(u_disp.y, 0.2);
        rgbv = clamp(rgbv * gain, 0.0, 0.999);
        rgbv = 1.0 - pow(1.0 - rgbv, vec3(1.0 / gain));
        rgbv = clamp(rgbv, 0.0, 1.0);
    }
    if (u_feat3.y > 0.5) {
        float out_line = floor(v_uv.y * resy);
        float field = fract(floor(u_anim.z * 50.0) * 0.5);
        float par = fract(out_line * 0.5);
        rgbv *= 1.0 - 0.06 * u_disp.w * abs(field - par);
    }

    gl_FragColor = vec4(clamp(rgbv, 0.0, 1.0), 1.0);
#endif
}
