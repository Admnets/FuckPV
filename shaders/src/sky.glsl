// shaders/src/sky.glsl
// rr_sky - fullscreen sky quad: gradient, sun disc, procedural clouds from a noise texture.
//
// Variants: RR_NO_CLOUDS (skip the two noise fetches).
// The quad is drawn last in the opaque phase at z = w (depthFunc LEQUAL, depth write off).
// Uniform budget: VS 0 vec4, FS 9 vec4 + 1 sampler. Varyings: 1.

attribute vec2 a_pos;

varying vec2 v_ndc;

void main() {
    gl_Position = vec4(a_pos, 1.0, 1.0);
    v_ndc = a_pos;
}

//#stage fragment
// ---------------------------------------------------------------------------

uniform mat4 u_inv_vp;    // inverse view-projection (4 vec4)
uniform vec4 u_cam_pos;   // xyz: camera position, w: time_s
uniform vec4 u_sun;       // xyz: direction to sun, w: intensity
uniform vec4 u_sun_color; // rgb: sun colour, a: cloud cover 0..1
uniform vec4 u_zenith;    // rgb: zenith colour (INFO.sky.zenith_color)
uniform vec4 u_horizon;   // rgb: horizon colour (INFO.sky.horizon_color)
#ifndef RR_NO_CLOUDS
uniform sampler2D u_noise;
#endif

varying vec2 v_ndc;

void main() {
    vec4 far = u_inv_vp * vec4(v_ndc, 1.0, 1.0);
    vec3 dir = normalize(far.xyz / far.w - u_cam_pos.xyz);

    float h = clamp(dir.y * 0.5 + 0.5, 0.0, 1.0);
    vec3 horizon = u_horizon.rgb;
    vec3 col = mix(horizon, u_zenith.rgb, pow(h, 0.55));
    if (dir.y < 0.0) {
        col = mix(horizon, horizon * 0.55, clamp(-dir.y * 2.5, 0.0, 1.0));
    }

    float sd = max(dot(dir, u_sun.xyz), 0.0);
    col += u_sun_color.rgb * (pow(sd, 256.0) * 1.5 + pow(sd, 8.0) * 0.18) * u_sun.w;

#ifndef RR_NO_CLOUDS
    float cover = u_sun_color.a;
    if (cover > 0.001) {
        vec2 cuv = dir.xz / (abs(dir.y) + 0.25) * 0.25
                 + vec2(u_cam_pos.w * 0.004, 0.0);
        float n1 = texture2D(u_noise, cuv).r;
        float n2 = texture2D(u_noise, cuv * 2.13 + vec2(0.37, 0.11)).r;
        float cloud = smoothstep(0.55, 0.85, n1 * 0.65 + n2 * 0.35) * cover;
        cloud *= smoothstep(0.02, 0.18, dir.y);
        col = mix(col, vec3(0.92, 0.94, 0.96) * (0.7 + 0.3 * u_sun.w), cloud);
    }
#endif

    gl_FragColor = vec4(clamp(col, 0.0, 1.0), 1.0);
}
