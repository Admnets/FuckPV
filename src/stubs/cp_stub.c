/* cp_stub.c — детерминированная заглушка core_physics (Stage 0).
 * Физика = свободное падение: v += g*dt, p += v*dt (полунеявный Эйлер),
 * хеш = xxHash64 канонической 60-байтовой записи позы (совместимо с trajectories.json).
 * Заменяется реальным core_physics на Stage 1 без изменения контракта.
 */
#include "mt_api/core_physics.h"
#include "mt_xxh64.h"
#include <stdlib.h>
#include <string.h>

struct cp_world {
    cp_desc desc;
    cp_state st;
    uint64_t tick;
    uint64_t seed;
    uint32_t nan_count;
};

static void st_zero(cp_state* s) {
    memset(s, 0, sizeof(*s));
    s->pose.rot.w = 1.0f;
    s->soc = 1.0f;
}

cp_world* cp_create(const cp_desc* desc, const mt_alloc* alloc) {
    cp_world* w;
    if (alloc && alloc->alloc) w = (cp_world*)alloc->alloc(alloc->ctx, sizeof(cp_world), 8);
    else w = (cp_world*)malloc(sizeof(cp_world));
    if (!w) return NULL;
    memset(w, 0, sizeof(*w));
    if (desc) w->desc = *desc;
    st_zero(&w->st);
    return w;
}
void cp_destroy(cp_world* w) {
    if (!w) return;
    free(w);
}
void cp_reset(cp_world* w, const cp_desc* desc, uint64_t seed) {
    if (!w) return;
    if (desc) w->desc = *desc;
    memset(&w->st, 0, sizeof(w->st));
    st_zero(&w->st);
    w->tick = 0;
    w->seed = seed;
    w->nan_count = 0;
    w->st.tick = 0;
}
void cp_set_env(cp_world* w, const cp_env_state* env) {
    if (!w || !env) return;
    w->st.wind_world.x = env->wind[0];
    w->st.wind_world.y = env->wind[1];
    w->st.wind_world.z = env->wind[2];
}
void cp_get_desc(const cp_world* w, cp_desc* out) {
    if (!w || !out) return;
    *out = w->desc;
}

static void hash_pose_60(const cp_state* s, uint8_t out[60]) {
    mt_put_f32le(out + 0, s->pose.pos.x);
    mt_put_f32le(out + 4, s->pose.pos.y);
    mt_put_f32le(out + 8, s->pose.pos.z);
    mt_put_f32le(out + 12, s->pose.rot.w);
    mt_put_f32le(out + 16, s->pose.rot.x);
    mt_put_f32le(out + 20, s->pose.rot.y);
    mt_put_f32le(out + 24, s->pose.rot.z);
    mt_put_f32le(out + 28, s->pose.vel.x);
    mt_put_f32le(out + 32, s->pose.vel.y);
    mt_put_f32le(out + 36, s->pose.vel.z);
    mt_put_f32le(out + 40, s->pose.ang_vel.x);
    mt_put_f32le(out + 44, s->pose.ang_vel.y);
    mt_put_f32le(out + 48, s->pose.ang_vel.z);
    mt_put_u64le(out + 52, s->tick);
}

void cp_step(cp_world* w, const cp_esc_input* in, cp_state* out) {
    (void)in;
    if (!w) return;
    w->tick++;
    const float dt = MT_DT_S;
    const float g_dt = -9.80665f * dt;
    w->st.pose.vel.y = w->st.pose.vel.y + g_dt;
    w->st.pose.pos.x = w->st.pose.pos.x + w->st.pose.vel.x * dt;
    w->st.pose.pos.y = w->st.pose.pos.y + w->st.pose.vel.y * dt;
    w->st.pose.pos.z = w->st.pose.pos.z + w->st.pose.vel.z * dt;
    w->st.tick = w->tick;
    w->st.accel_body.x = 0.0f; w->st.accel_body.y = 0.0f; w->st.accel_body.z = 0.0f;
    if (out) *out = w->st;
}
void cp_get_state(const cp_world* w, cp_state* out) {
    if (!w || !out) return;
    *out = w->st;
}
uint64_t cp_state_hash(const cp_world* w) {
    if (!w) return 0;
    uint8_t buf[60];
    hash_pose_60(&w->st, buf);
    return mt_xxh64(buf, 60, 0);
}
mt_status cp_validate(const cp_desc* desc, char* err, size_t err_cap) {
    (void)desc;
    if (err && err_cap) err[0] = '\0';
    return MT_OK;
}
