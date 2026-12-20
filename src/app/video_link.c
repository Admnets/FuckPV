/* video_link.c — прикладной радиотракт/VTX Stage 4 (T-082).
 *
 * Только float32, детерминированные mt_* из core_math, без libm/аллокаций/
 * wall-clock. Физика и fc_state_hash не затрагиваются (визуальный слой).
 */
#include "video_link.h"

#include "mt_api/core_math.h"

#include <string.h>

/* ------------------------------------------------------------- helpers */

static mt_quat vl_canon_quat(void) {
    mt_quat q;
    q.x = 0.5f;
    q.y = 0.5f;
    q.z = -0.5f;
    q.w = 0.5f;
    return q;
}

static mt_quat vl_identity_quat(void) {
    mt_quat q;
    q.x = 0.0f;
    q.y = 0.0f;
    q.z = 0.0f;
    q.w = 1.0f;
    return q;
}

static int vl_vec3_finite(mt_vec3 v) {
    return mt_is_finite(v.x) && mt_is_finite(v.y) && mt_is_finite(v.z);
}

static int vl_quat_finite(mt_quat q) {
    return mt_is_finite(q.x) && mt_is_finite(q.y) && mt_is_finite(q.z) &&
           mt_is_finite(q.w);
}

static int vl_quat_is_zero(mt_quat q) {
    return q.x == 0.0f && q.y == 0.0f && q.z == 0.0f && q.w == 0.0f;
}

static mt_quat vl_quat_unit(mt_quat q, int* changed) {
    if (vl_quat_is_zero(q)) return vl_canon_quat();
    float n2 = q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w;
    if (!(n2 > 1.0e-12f) || !mt_is_finite(n2)) {
        if (changed != NULL) *changed = 1;
        return vl_canon_quat();
    }
    float inv = 1.0f / mt_sqrt(n2);
    q.x *= inv;
    q.y *= inv;
    q.z *= inv;
    q.w *= inv;
    return q;
}

static uint32_t vl_rd_u32(const uint8_t* p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

static uint64_t vl_rd_u64(const uint8_t* p) {
    uint64_t lo = (uint64_t)vl_rd_u32(p);
    uint64_t hi = (uint64_t)vl_rd_u32(p + 4);
    return lo | (hi << 32);
}

static float vl_rd_f32(const uint8_t* p) {
    return mt_bits_f32(vl_rd_u32(p));
}

static uint32_t vl_hash_mix(uint32_t h, uint32_t v) {
    h ^= v + 0x9E3779B9u + (h << 6) + (h >> 2);
    return h;
}

static float vl_seed_with_frame(float base_seed, uint32_t frame) {
    uint32_t h = mt_f32_bits(base_seed);
    h = vl_hash_mix(h, frame);
    h ^= h >> 16;
    h *= 0x7FEB352Du;
    h ^= h >> 15;
    h *= 0x846CA68Bu;
    h ^= h >> 16;
    float s = (float)(h >> 8) * (1.0f / 16777216.0f);
    if (!(s >= 0.0f && s < 1.0f)) s = 0.0f;
    return s;
}

static float vl_sane_f32(float v, float def, float lo, float hi, int* changed) {
    if (!mt_is_finite(v)) {
        *changed = 1;
        return def;
    }
    if (v < lo) {
        *changed = 1;
        return lo;
    }
    if (v > hi) {
        *changed = 1;
        return hi;
    }
    return v;
}

/* --------------------------------------------------------- configuration */

void mt_vl_config_default(mt_vl_config* cfg) {
    if (cfg == NULL) return;
    memset(cfg, 0, sizeof(*cfg));
    cfg->link.freq_mhz = MT_LINK_FREQ_DEFAULT_MHZ;
    cfg->link.tx_power_dbm = 27.0f;
    cfg->link.tx_gain_dbi = 2.0f;
    cfg->link.rx_gain_dbi = 2.0f;
    cfg->link.cable_loss_db = 0.5f;
    cfg->link.rx_noise_figure_db = 4.0f;
    cfg->link.rx_bandwidth_mhz = 8.0f;
    cfg->link.snr_usable_db = MT_LINK_SNR_USABLE_DB;
    cfg->link.pol_loss_linear_db = 3.0f;
    cfg->link.multipath_gain = 0.35f;
    cfg->link.range_scale = 0.35f;
    cfg->link.fresnel_samples = 4;
    mt_analog_defaults(&cfg->tuning);
    cfg->feature_mask = 0u;
    /* T-096 (HR-002-2c, Q3): вариант C — постоянный SNR по умолчанию. */
    cfg->snr_fixed = 1;
    cfg->snr_fixed_db = MT_VL_SNR_FIXED_DEFAULT_DB;
}

static float vl_fixed_snr_clamp(float v) {
    if (!mt_is_finite(v))
        return MT_VL_SNR_FIXED_DEFAULT_DB;
    if (v < MT_VL_SNR_FIXED_MIN_DB)
        v = MT_VL_SNR_FIXED_MIN_DB;
    if (v > MT_VL_SNR_FIXED_MAX_DB)
        v = MT_VL_SNR_FIXED_MAX_DB;
    return v;
}

void mt_vl_set_fixed_snr(mt_vl_config *cfg, float snr_db) {
    if (cfg == NULL)
        return;
    cfg->snr_fixed = 1;
    cfg->snr_fixed_db = vl_fixed_snr_clamp(snr_db);
}

void mt_vl_adjust_fixed_snr(mt_vl_config *cfg, float delta_db) {
    if (cfg == NULL)
        return;
    if (!mt_is_finite(delta_db))
        return;
    float cur = vl_fixed_snr_clamp(cfg->snr_fixed_db);
    float next = cur + delta_db;
    if (!mt_is_finite(next))
        next = (delta_db > 0.0f) ? MT_VL_SNR_FIXED_MAX_DB : MT_VL_SNR_FIXED_MIN_DB;
    mt_vl_set_fixed_snr(cfg, next);
}

void mt_vl_config_apply_preset(mt_vl_config* cfg, const mt_preset_video_link* preset) {
    if (cfg == NULL || preset == NULL) return;
    cfg->link.freq_mhz = preset->freq_mhz;
    cfg->link.tx_power_dbm = preset->tx_power_dbm;
    cfg->link.tx_gain_dbi = preset->tx_gain_dbi;
    cfg->link.rx_gain_dbi = preset->rx_gain_dbi;
    cfg->link.cable_loss_db = preset->cable_loss_db;
    cfg->link.rx_noise_figure_db = preset->rx_noise_figure_db;
    cfg->link.rx_bandwidth_mhz = preset->rx_bandwidth_mhz;
    cfg->link.snr_usable_db = preset->snr_usable_db;
    cfg->link.pol_loss_linear_db = preset->pol_loss_linear_db;
    cfg->link.multipath_gain = preset->multipath_gain;
    cfg->link.range_scale = preset->range_scale;
    cfg->link.fresnel_samples = preset->fresnel_samples;
}

void mt_vl_state_init(mt_vl_state* st) {
    if (st == NULL) return;
    st->agc_state = 1.0f;
    st->freeze_state = 0.0f;
    st->frame_index = 0u;
    st->reserved = 0u;
}

static int vl_sanitize_config(const mt_vl_config* in, mt_vl_config* out) {
    int ch = 0;
    memset(out, 0, sizeof(*out));
    out->link.freq_mhz = vl_sane_f32(in->link.freq_mhz, MT_LINK_FREQ_DEFAULT_MHZ,
                                     1.0f, 100000.0f, &ch);
    out->link.tx_power_dbm =
        vl_sane_f32(in->link.tx_power_dbm, 27.0f, -30.0f, 70.0f, &ch);
    out->link.tx_gain_dbi = vl_sane_f32(in->link.tx_gain_dbi, 2.0f, 0.0f, 40.0f, &ch);
    out->link.rx_gain_dbi = vl_sane_f32(in->link.rx_gain_dbi, 2.0f, 0.0f, 40.0f, &ch);
    out->link.cable_loss_db = vl_sane_f32(in->link.cable_loss_db, 0.5f, 0.0f, 40.0f, &ch);
    out->link.rx_noise_figure_db =
        vl_sane_f32(in->link.rx_noise_figure_db, 4.0f, 0.0f, 30.0f, &ch);
    out->link.rx_bandwidth_mhz =
        vl_sane_f32(in->link.rx_bandwidth_mhz, 8.0f, 0.1f, 100.0f, &ch);
    out->link.snr_usable_db =
        vl_sane_f32(in->link.snr_usable_db, MT_LINK_SNR_USABLE_DB, -20.0f, 50.0f, &ch);
    out->link.pol_loss_linear_db =
        vl_sane_f32(in->link.pol_loss_linear_db, 3.0f, 0.0f, 60.0f, &ch);
    out->link.multipath_gain =
        vl_sane_f32(in->link.multipath_gain, 0.0f, 0.0f, 1.0f, &ch);
    float rs = in->link.range_scale;
    if (!mt_is_finite(rs) || !(rs > 0.0f)) {
        rs = 1.0f;
        ch = 1;
    } else if (rs < 0.01f) {
        rs = 0.01f;
        ch = 1;
    } else if (rs > 10.0f) {
        rs = 10.0f;
        ch = 1;
    }
    out->link.range_scale = rs;
    int fs = in->link.fresnel_samples;
    if (fs < 0) {
        fs = 0;
        ch = 1;
    } else if (fs > 4) {
        fs = 4;
        ch = 1;
    }
    out->link.fresnel_samples = fs;

    mt_analog_tuning dt;
    mt_analog_defaults(&dt);
    out->tuning.noise_floor = vl_sane_f32(in->tuning.noise_floor, dt.noise_floor,
                                          -20.0f, 80.0f, &ch);
    out->tuning.snow_start_db = vl_sane_f32(in->tuning.snow_start_db, dt.snow_start_db,
                                            -40.0f, 80.0f, &ch);
    out->tuning.sync_start_db = vl_sane_f32(in->tuning.sync_start_db, dt.sync_start_db,
                                            -40.0f, 80.0f, &ch);
    out->tuning.freeze_start_db = vl_sane_f32(in->tuning.freeze_start_db,
                                              dt.freeze_start_db, -40.0f, 80.0f, &ch);
    out->tuning.chroma_loss_db = vl_sane_f32(in->tuning.chroma_loss_db,
                                             dt.chroma_loss_db, -40.0f, 80.0f, &ch);
    out->tuning.agc_attack_s =
        vl_sane_f32(in->tuning.agc_attack_s, dt.agc_attack_s, 0.001f, 10.0f, &ch);
    out->tuning.agc_release_s =
        vl_sane_f32(in->tuning.agc_release_s, dt.agc_release_s, 0.001f, 10.0f, &ch);
    out->tuning.max_freeze_s =
        vl_sane_f32(in->tuning.max_freeze_s, dt.max_freeze_s, 0.0f, 5.0f, &ch);
    out->feature_mask = in->feature_mask;
    if (in->snr_fixed == 0) {
        out->snr_fixed = 0;
    } else {
        out->snr_fixed = 1;
        if (in->snr_fixed != 1)
            ch = 1;
    }
    out->snr_fixed_db = vl_sane_f32(in->snr_fixed_db, MT_VL_SNR_FIXED_DEFAULT_DB,
                                    MT_VL_SNR_FIXED_MIN_DB, MT_VL_SNR_FIXED_MAX_DB, &ch);
    return ch;
}

/* -------------------------------------------------------- pilot home (OQ-1) */

void mt_vl_home_default(mt_vl_home* home) {
    if (home == NULL) return;
    home->pos.x = 0.0f;
    home->pos.y = 0.0f;
    home->pos.z = 0.0f;
    home->rot = vl_canon_quat();
    home->kind = MT_VL_SPAWN_ANY;
    home->source = MT_VL_HOME_SRC_NONE;
}

int mt_vl_home_set_pose(mt_vl_home* home, mt_vec3 pos, const mt_quat* rot_frd_to_world) {
    if (home == NULL) return 0;
    if (!vl_vec3_finite(pos)) {
        mt_vl_home_default(home);
        return 0;
    }
    mt_quat q = vl_canon_quat();
    if (rot_frd_to_world != NULL) {
        if (!vl_quat_finite(*rot_frd_to_world)) {
            mt_vl_home_default(home);
            return 0;
        }
        q = vl_quat_unit(*rot_frd_to_world, NULL);
    }
    home->pos = pos;
    home->rot = q;
    home->kind = MT_VL_SPAWN_ANY;
    home->source = MT_VL_HOME_SRC_POSE;
    return 1;
}

static int vl_sanitize_home(const mt_vl_home* in, mt_vl_home* out) {
    int ch = 0;
    *out = *in;
    if (!vl_vec3_finite(out->pos)) {
        out->pos.x = 0.0f;
        out->pos.y = 0.0f;
        out->pos.z = 0.0f;
        ch = 1;
    }
    if (!vl_quat_finite(out->rot)) {
        out->rot = vl_canon_quat();
        ch = 1;
    } else {
        int qch = 0;
        out->rot = vl_quat_unit(out->rot, &qch);
        if (qch) ch = 1;
    }
    return ch;
}

mt_status mt_vl_home_from_cp_desc(const cp_desc* desc, mt_vl_home* out) {
    if (desc == NULL || out == NULL) return MT_ERR_INVALID;
    mt_vl_home h;
    h.pos = desc->spawn_pos;
    h.rot = desc->spawn_rot;
    h.kind = MT_VL_SPAWN_ANY;
    h.source = MT_VL_HOME_SRC_CP_DESC;
    int ch = 0;
    mt_vl_home s;
    ch = vl_sanitize_home(&h, &s);
    *out = s;
    return ch ? MT_ERR_CONFIG : MT_OK;
}

mt_status mt_vl_home_from_mtlvl(const void* mtlvl, size_t size, uint32_t prefer_kind,
                                mt_vl_home* out) {
    if (out != NULL) mt_vl_home_default(out);
    if (mtlvl == NULL || out == NULL) return MT_ERR_INVALID;
    if (prefer_kind != MT_VL_SPAWN_ANY && prefer_kind > MT_VL_SPAWN_RESPAWN)
        return MT_ERR_INVALID;
    if (size < 136u) return MT_ERR_INVALID;
    const uint8_t* b = (const uint8_t*)mtlvl;
    if (memcmp(b, "MTLVL\0\0\0", 8u) != 0) return MT_ERR_INVALID;
    if (vl_rd_u32(b + 8) != 1u) return MT_ERR_INVALID;
    if (vl_rd_u32(b + 12) != 128u) return MT_ERR_INVALID;
    uint32_t nsec = vl_rd_u32(b + 20);
    if (nsec < 1u || nsec > 32u) return MT_ERR_INVALID;
    size_t limit = size - 8u;
    size_t table_end = 128u + 32u * (size_t)nsec;
    if (table_end > limit) return MT_ERR_INVALID;

    int found = 0;
    int best_rank = 100;
    mt_vec3 best_pos;
    mt_quat best_spawn_rot;
    uint32_t best_kind = MT_VL_SPAWN_ANY;
    best_pos.x = 0.0f;
    best_pos.y = 0.0f;
    best_pos.z = 0.0f;
    best_spawn_rot = vl_identity_quat();
    mt_quat canon = vl_canon_quat();

    for (uint32_t i = 0; i < nsec; ++i) {
        const uint8_t* e = b + 128u + 32u * (size_t)i;
        if (memcmp(e, "SPWN", 4u) != 0) continue;
        uint64_t off = vl_rd_u64(e + 8);
        uint64_t sz = vl_rd_u64(e + 16);
        uint32_t cnt = vl_rd_u32(e + 24);
        uint32_t esz = vl_rd_u32(e + 28);
        if (esz != 64u || cnt == 0u) return MT_ERR_INVALID;
        if ((uint64_t)cnt > (uint64_t)(limit / 64u)) return MT_ERR_INVALID;
        if (off > (uint64_t)limit || sz > (uint64_t)limit - off) return MT_ERR_INVALID;
        if (sz < (uint64_t)cnt * 64ull) return MT_ERR_INVALID;
        for (uint32_t k = 0; k < cnt; ++k) {
            const uint8_t* p = b + (size_t)(off + 64ull * (uint64_t)k);
            uint32_t kind = vl_rd_u32(p + 4);
            mt_vec3 pos;
            pos.x = vl_rd_f32(p + 8);
            pos.y = vl_rd_f32(p + 12);
            pos.z = vl_rd_f32(p + 16);
            mt_quat qr;
            qr.x = vl_rd_f32(p + 20);
            qr.y = vl_rd_f32(p + 24);
            qr.z = vl_rd_f32(p + 28);
            qr.w = vl_rd_f32(p + 32);
            if (!vl_vec3_finite(pos)) continue;
            if (!vl_quat_finite(qr)) continue;
            if (vl_quat_is_zero(qr)) qr = vl_identity_quat();
            int rank;
            if (prefer_kind != MT_VL_SPAWN_ANY) {
                if (kind != prefer_kind) continue;
                rank = 0;
            } else if (kind == MT_VL_SPAWN_FREESTYLE) {
                rank = 0;
            } else if (kind == MT_VL_SPAWN_RESPAWN) {
                rank = 1;
            } else {
                rank = 2;
            }
            if (!found || rank < best_rank) {
                found = 1;
                best_rank = rank;
                best_pos = pos;
                best_spawn_rot = vl_quat_unit(qr, NULL);
                best_kind = kind;
            }
        }
        break;
    }
    if (!found) return MT_ERR_INVALID;
    /* transform.rotation уровня — ориентация GL-локальной системы (-Z вперёд,
     * +Y вверх); FRD->world = q_spawn (x) q_canon. */
    mt_quat q_world;
    mt_quat_mul(&q_world, best_spawn_rot, canon);
    q_world = vl_quat_unit(q_world, NULL);
    out->pos = best_pos;
    out->rot = q_world;
    out->kind = best_kind;
    out->source = MT_VL_HOME_SRC_MTLVL;
    return MT_OK;
}

/* ------------------------------------------------------------- occlusion */

typedef struct {
    const rr_level_gpu* level;
    uint32_t calls;
} vl_occ_ctx;

static float vl_occ_cb(void* ctx, mt_vec3 from, mt_vec3 to) {
    vl_occ_ctx* o = (vl_occ_ctx*)ctx;
    if (o == NULL) return 0.0f;
    o->calls++;
    if (o->level == NULL) return 0.0f;
    float dx = to.x - from.x;
    float dy = to.y - from.y;
    float dz = to.z - from.z;
    float len2 = dx * dx + dy * dy + dz * dz;
    if (!(len2 > 1.0e-8f) || !mt_is_finite(len2)) return 0.0f;
    float len = mt_sqrt(len2);
    const float eps = 0.02f;
    if (len <= 2.0f * eps) return 0.0f;
    float inv = 1.0f / len;
    float dir[3];
    dir[0] = dx * inv;
    dir[1] = dy * inv;
    dir[2] = dz * inv;
    float org[3];
    org[0] = from.x + dir[0] * eps;
    org[1] = from.y + dir[1] * eps;
    org[2] = from.z + dir[2] * eps;
    float max_t = len - 2.0f * eps;
    rr_ray_hit hit;
    memset(&hit, 0, sizeof(hit));
    hit.struct_size = (uint32_t)sizeof(hit);
    mt_status st = rr_level_raycast(o->level, org, dir, max_t, &hit);
    return (st == MT_OK) ? 1.0f : 0.0f;
}

/* ------------------------------------------------------------------ eval */

static int vl_sanitize_pose(const mt_pose* in, mt_vec3 fallback_pos, mt_pose* out) {
    int ch = 0;
    memset(out, 0, sizeof(*out));
    if (!vl_vec3_finite(in->pos)) {
        out->pos = fallback_pos;
        ch = 1;
    } else {
        out->pos = in->pos;
    }
    if (!vl_quat_finite(in->rot)) {
        out->rot = vl_canon_quat();
        ch = 1;
    } else {
        int qch = 0;
        out->rot = vl_quat_unit(in->rot, &qch);
        if (qch) ch = 1;
    }
    out->vel.x = 0.0f;
    out->vel.y = 0.0f;
    out->vel.z = 0.0f;
    out->ang_vel.x = 0.0f;
    out->ang_vel.y = 0.0f;
    out->ang_vel.z = 0.0f;
    return ch;
}

static int vl_link_finite(const mt_video_link* l) {
    return mt_is_finite(l->distance_m) && mt_is_finite(l->rx_power_dbm) &&
           mt_is_finite(l->noise_dbm) && mt_is_finite(l->snr_db) &&
           mt_is_finite(l->obstruction) && mt_is_finite(l->fresnel_clearance) &&
           mt_is_finite(l->pol_cos) && mt_is_finite(l->pol_loss_db) &&
           mt_is_finite(l->fade_db);
}

static void vl_link_sanitize(mt_video_link* l) {
    if (!mt_is_finite(l->distance_m) || l->distance_m < 0.0f) l->distance_m = 0.0f;
    if (!mt_is_finite(l->rx_power_dbm)) l->rx_power_dbm = -200.0f;
    if (!mt_is_finite(l->noise_dbm)) l->noise_dbm = -100.9691f;
    if (!mt_is_finite(l->snr_db)) l->snr_db = -100.0f;
    if (!mt_is_finite(l->obstruction)) l->obstruction = 0.0f;
    if (!mt_is_finite(l->fresnel_clearance)) l->fresnel_clearance = 1.0f;
    if (!mt_is_finite(l->pol_cos)) l->pol_cos = 1.0f;
    if (!mt_is_finite(l->pol_loss_db)) l->pol_loss_db = 0.0f;
    if (!mt_is_finite(l->fade_db)) l->fade_db = 0.0f;
    l->obstruction = mt_saturate(l->obstruction);
    l->fresnel_clearance = mt_saturate(l->fresnel_clearance);
    l->pol_cos = mt_saturate(l->pol_cos);
    if (l->pol_loss_db < 0.0f) l->pol_loss_db = 0.0f;
    if (l->fade_db > 0.0f) l->fade_db = 0.0f;
}

static int vl_analog_finite(const mt_analog_params* p) {
    return mt_is_finite(p->noise) && mt_is_finite(p->snow) &&
           mt_is_finite(p->chroma_bleed) && mt_is_finite(p->ringing) &&
           mt_is_finite(p->ghost) && mt_is_finite(p->ghost_offset_px) &&
           mt_is_finite(p->sync_jitter) && mt_is_finite(p->tear) &&
           mt_is_finite(p->roll_lines_s) && mt_is_finite(p->saturation) &&
           mt_is_finite(p->vignette) && mt_is_finite(p->chroma_shift_px) &&
           mt_is_finite(p->dirt) && mt_is_finite(p->agc_gain) &&
           mt_is_finite(p->interlace) && mt_is_finite(p->noise_seed);
}

static mt_status vl_eval_link_core(mt_video_link *out, const mt_vl_config *scfg,
                                   const mt_vl_home *shome, const mt_pose *spose,
                                   const rr_level_gpu *level, float sim_time_s,
                                   uint32_t *out_ray_calls) {
    vl_occ_ctx octx;
    octx.level = level;
    octx.calls = 0u;
    int fixed = scfg->snr_fixed ? 1 : 0;
    /* T-096 (вариант C): при постоянном SNR окклюзия/Френель не считаются
     * (лучи не трассируются), чтобы стены бетонного здания не роняли сигнал. */
    mt_link_occlusion_fn occ = (level != NULL && !fixed) ? vl_occ_cb : NULL;
    void *occ_ctx = (level != NULL && !fixed) ? (void *)&octx : NULL;
    mt_status st = mt_link_eval(out, &scfg->link, spose->pos, &spose->rot, shome->pos, &shome->rot,
                                occ, occ_ctx, sim_time_s);
    if (out_ray_calls != NULL)
        *out_ray_calls = octx.calls;
    if (fixed) {
        float snr = scfg->snr_fixed_db;
        out->snr_db = snr;
        out->rx_power_dbm = out->noise_dbm + snr;
        out->obstruction = 0.0f;
        out->fresnel_clearance = 1.0f;
        out->pol_cos = 1.0f;
        out->pol_loss_db = 0.0f;
        out->fade_db = 0.0f;
        out->flags = MT_LINKF_LOS;
        if (snr < scfg->link.snr_usable_db)
            out->flags |= MT_LINKF_OVER_RANGE;
    }
    if (!vl_link_finite(out)) {
        vl_link_sanitize(out);
        if (st == MT_OK)
            st = MT_ERR_CONFIG;
    }
    return st;
}

mt_status mt_vl_eval_link(mt_video_link* out, const mt_vl_config* cfg,
                          const mt_vl_home* home, const mt_pose* drone_pose,
                          const rr_level_gpu* level, float sim_time_s,
                          uint32_t* out_ray_calls) {
    if (out == NULL || cfg == NULL || home == NULL || drone_pose == NULL) {
        if (out != NULL) memset(out, 0, sizeof(*out));
        if (out_ray_calls != NULL) *out_ray_calls = 0u;
        return MT_ERR_INVALID;
    }
    memset(out, 0, sizeof(*out));
    mt_vl_config scfg;
    int ch = vl_sanitize_config(cfg, &scfg);
    mt_vl_home shome;
    ch |= vl_sanitize_home(home, &shome);
    mt_pose spose;
    ch |= vl_sanitize_pose(drone_pose, shome.pos, &spose);
    float t = sim_time_s;
    if (!mt_is_finite(t) || t < 0.0f) {
        t = 0.0f;
        ch = 1;
    }
    mt_status st = vl_eval_link_core(out, &scfg, &shome, &spose, level, t, out_ray_calls);
    if (st == MT_ERR_INVALID) return MT_ERR_INVALID;
    if (ch != 0 || st != MT_OK) return MT_ERR_CONFIG;
    return MT_OK;
}

mt_status mt_vl_update(mt_vl_state* st, const mt_vl_config* cfg,
                       const mt_vl_home* home, const cp_state* state,
                       const rr_level_gpu* level, float sim_time_s, float dt_s,
                       mt_vl_frame* out) {
    if (out == NULL) return MT_ERR_INVALID;
    memset(out, 0, sizeof(*out));
    if (st == NULL || cfg == NULL || home == NULL || state == NULL)
        return MT_ERR_INVALID;

    int ch = 0;
    mt_vl_config scfg;
    ch |= vl_sanitize_config(cfg, &scfg);
    mt_vl_home shome;
    ch |= vl_sanitize_home(home, &shome);
    mt_pose spose;
    ch |= vl_sanitize_pose(&state->pose, shome.pos, &spose);
    float t = sim_time_s;
    if (!mt_is_finite(t) || t < 0.0f) {
        t = 0.0f;
        ch = 1;
    }
    float dt = dt_s;
    if (!mt_is_finite(dt) || dt < 0.0f) {
        dt = 0.0f;
        ch = 1;
    } else if (dt > 10.0f) {
        dt = 10.0f;
        ch = 1;
    }
    if (!mt_is_finite(st->agc_state) || !mt_is_finite(st->freeze_state)) ch = 1;

    uint32_t rays = 0u;
    mt_status lst = vl_eval_link_core(&out->link, &scfg, &shome, &spose, level, t, &rays);
    if (lst == MT_ERR_INVALID) return MT_ERR_INVALID;

    mt_analog_from_link(&out->analog, &out->link, &scfg.tuning, dt, &st->agc_state,
                        &st->freeze_state);
    out->analog.noise_seed = vl_seed_with_frame(out->analog.noise_seed, st->frame_index);
    if (scfg.feature_mask != 0u) out->analog.flags &= scfg.feature_mask;
    if (!vl_analog_finite(&out->analog)) {
        mt_analog_clean(&out->analog);
        out->analog.noise_seed = vl_seed_with_frame(0.0f, st->frame_index);
        if (scfg.feature_mask != 0u) out->analog.flags &= scfg.feature_mask;
        ch = 1;
    }
    if (!mt_is_finite(st->agc_state) || !mt_is_finite(st->freeze_state)) {
        st->agc_state = 1.0f;
        st->freeze_state = 0.0f;
        ch = 1;
    }
    out->frame_index = st->frame_index;
    out->ray_calls = rays;
    out->dt_s = dt;
    st->frame_index += 1u;
    if (lst != MT_OK) ch = 1;
    return ch ? MT_ERR_CONFIG : MT_OK;
}
