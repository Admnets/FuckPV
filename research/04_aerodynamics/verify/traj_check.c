#include "detmath_core.h"
#include <string.h>
#include <stdio.h>
#include <math.h>

/* NOTE: detmath_core.h defines static helpers with the same names; re-declare what we need */
static float qmul_w(float aw, float ax, float ay, float az, float bw, float bx, float by, float bz) {
    float w0 = aw*bw, w1 = ax*bx, w2 = ay*by, w3 = az*bz;
    return (w0 - w1) - (w2 + w3);
}
static void quat_mul(float* o, const float* a, const float* b) {
    float w0 = a[3]*b[3], w1 = a[0]*b[0], w2 = a[1]*b[1], w3 = a[2]*b[2];
    float x0 = a[3]*b[0], x1 = a[0]*b[3], x2 = a[1]*b[2], x3 = a[2]*b[1];
    float y0 = a[3]*b[1], y1 = a[0]*b[2], y2 = a[1]*b[3], y3 = a[2]*b[0];
    float z0 = a[3]*b[2], z1 = a[0]*b[1], z2 = a[1]*b[0], z3 = a[2]*b[3];
    o[3] = (w0 - w1) - (w2 + w3);
    o[0] = ((x0 + x1) + x2) - x3;
    o[1] = ((y0 - y1) + y2) + y3;
    o[2] = ((z0 + z1) - z2) + z3;
}
static void quat_norm(float* q) {
    float a = q[3]*q[3], b = q[0]*q[0], c = q[1]*q[1], d = q[2]*q[2];
    float s = (a + b) + (c + d);
    float n = sqrtf(s);
    float inv = 1.0f / n;
    q[0] *= inv; q[1] *= inv; q[2] *= inv; q[3] *= inv;
}
static void quat_exp(float* dq, const float* w, float dt) {
    float wx = w[0]*dt, wy = w[1]*dt, wz = w[2]*dt;
    float ang2 = (wx*wx + wy*wy) + wz*wz;
    float ang = sqrtf(ang2);
    float c, s;
    if (ang < 1e-3f) {
        c = 1.0f - ang2*0.125f;
        s = 0.5f - (ang2*ang2)*0.020833334f;
    } else {
        float half = ang*0.5f;
        c = mt_cos(half);
        s = mt_sin(half)/ang;
    }
    dq[0] = s*wx; dq[1] = s*wy; dq[2] = s*wz; dq[3] = c;
}
typedef struct { float pos[3], q[4], vel[3], w[3]; uint64_t tick; } rec_t;  /* q = x,y,z,w */
static uint64_t hash_rec(const float* pos, const float* q, const float* vel, const float* w, uint64_t tick) {
    uint8_t buf[60];
    uint32_t t;
    int o = 0;
    for (int i = 0; i < 3; i++) { t = fbits(pos[i]); memcpy(buf+o, &t, 4); o += 4; }
    t = fbits(q[3]); memcpy(buf+o, &t, 4); o += 4; for (int i = 0; i < 3; i++) { t = fbits(q[i]); memcpy(buf+o, &t, 4); o += 4; }
    for (int i = 0; i < 3; i++) { t = fbits(vel[i]); memcpy(buf+o, &t, 4); o += 4; }
    for (int i = 0; i < 3; i++) { t = fbits(w[i]); memcpy(buf+o, &t, 4); o += 4; }
    memcpy(buf+o, &tick, 8);
    return xxh64(buf, 60, 0);
}
static uint64_t free_fall(float dt, int ticks) {
    float pos[3] = {0,0,0}, vel[3] = {0,0,0}, q[4] = {0,0,0,1}, w[3] = {0,0,0};
    float g_dt = -9.80665f * dt;
    for (int t = 1; t <= ticks; t++) {
        vel[1] = vel[1] + g_dt;
        pos[0] = pos[0] + vel[0]*dt;
        pos[1] = pos[1] + vel[1]*dt;
        pos[2] = pos[2] + vel[2]*dt;
    }
    return hash_rec(pos, q, vel, w, (uint64_t)ticks);
}
static uint64_t vertical_drag(float dt, int ticks) {
    const float rho = 1.225f, cda = 0.0200f, mass = 0.600f;
    float inv_m = 1.0f / mass, qd = 0.5f * rho, g_down = 9.80665f;
    float pos[3] = {0,0,0}, vel[3] = {0,0,0}, q[4] = {0,0,0,1}, w[3] = {0,0,0};
    for (int t = 1; t <= ticks; t++) {
        float vz = vel[2];
        float speed = sqrtf(vz*vz);
        float k = qd * speed;
        float fd = -(k * cda) * vz;
        float a = (fd * inv_m) + g_down;
        vel[2] = vz + a * dt;
        pos[2] = pos[2] + vel[2] * dt;
    }
    return hash_rec(pos, q, vel, w, (uint64_t)ticks);
}
static uint64_t quat_spin(float wx, float wy, float wz, float dt, int ticks) {
    float pos[3] = {0,0,0}, vel[3] = {0,0,0}, w[3] = {wx,wy,wz}, q[4] = {0,0,0,1}, dq[4], t[4];
    for (int k = 1; k <= ticks; k++) {
        quat_exp(dq, w, dt);
        quat_mul(t, q, dq);
        memcpy(q, t, sizeof q);
        if ((k & 63) == 0) quat_norm(q);
    }
    return hash_rec(pos, q, vel, w, (uint64_t)ticks);
}
int main(void) {
    float dt = 1.0f / 8000.0f, dt2 = 1.0f / 4000.0f;
    struct { const char* n; uint64_t got, want; } c[] = {
        {"free_fall_dt125us", free_fall(dt, 8000), 0xA7722B724A049FFCULL},
        {"free_fall_dt250us", free_fall(dt2, 8000), 0xBA893F477E7CBEABULL},
        {"vertical_drag_dt125us", vertical_drag(dt, 8000), 0x3D57563C0866EA46ULL},
        {"quat_spin_slow", quat_spin(1.0f, -2.0f, 0.5f, dt, 8000), 0xF2DFE9B103C31DE8ULL},
        {"quat_spin_fast", quat_spin(30.0f, -8.0f, 12.0f, dt, 8000), 0xF076FF02B0B3B9B0ULL},
    };
    int fails = 0;
    for (unsigned i = 0; i < sizeof(c)/sizeof(c[0]); i++) {
        int ok = c[i].got == c[i].want;
        printf("%-24s %s got %016llX want %016llX\n", c[i].n, ok ? "ok" : "FAIL",
               (unsigned long long)c[i].got, (unsigned long long)c[i].want);
        fails += !ok;
    }
    printf("%s\n", fails ? "RESULT: FAIL" : "RESULT: ALL OK");
    return fails;
}
