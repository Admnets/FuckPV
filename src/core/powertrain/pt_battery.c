/* pt_battery.c — аккумулятор: Тевенин 2-RC, OCV-таблица, R(T,SoC), гистерезис,
 * Peukert, тепло и деградация (research/03_powertrain_battery/battery_model.md).
 */
#include "pt_internal.h"

/* ---------- OCV-таблицы (25 °C, покой), 21 точка, шаг 5 % ---------- */
static const float OCV_LIPO[PT_OCV_POINTS] = {
    3.000f, 3.320f, 3.450f, 3.550f, 3.620f, 3.660f, 3.700f,
    3.735f, 3.770f, 3.800f, 3.830f, 3.860f, 3.890f, 3.925f,
    3.960f, 3.995f, 4.030f, 4.065f, 4.100f, 4.150f, 4.200f
};
static const float OCV_LIHV[PT_OCV_POINTS] = {
    3.100f, 3.450f, 3.580f, 3.680f, 3.750f, 3.790f, 3.830f,
    3.870f, 3.900f, 3.940f, 3.970f, 4.000f, 4.030f, 4.070f,
    4.110f, 4.150f, 4.190f, 4.230f, 4.270f, 4.310f, 4.350f
};
static const float OCV_LIION[PT_OCV_POINTS] = {
    2.900f, 3.200f, 3.350f, 3.440f, 3.520f, 3.560f, 3.600f,
    3.640f, 3.680f, 3.720f, 3.760f, 3.800f, 3.840f, 3.880f,
    3.920f, 3.960f, 4.000f, 4.040f, 4.080f, 4.120f, 4.200f
};

void pt_battery_desc_default(pt_battery_desc* d, uint8_t chemistry,
                             uint8_t cells_series, uint8_t cells_parallel,
                             float cap_ah_cell) {
    if (!d) return;
    memset(d, 0, sizeof(*d));
    if (chemistry > PT_CHEM_LIION) chemistry = PT_CHEM_LIPO;
    if (cells_series < 1u) cells_series = 1u;
    if (cells_series > PT_MAX_CELLS_SERIES) cells_series = PT_MAX_CELLS_SERIES;
    if (cells_parallel < 1u) cells_parallel = 1u;
    if (cells_parallel > PT_MAX_CELLS_PARALLEL) cells_parallel = PT_MAX_CELLS_PARALLEL;

    d->chemistry = chemistry;
    d->cells_series = cells_series;
    d->cells_parallel = cells_parallel;
    d->flags = 0u;
    d->cap_ah_cell = cap_ah_cell > 0.0f ? cap_ah_cell : 1.3f;
    d->r_harness_ohm = 1.2e-3f;
    d->peukert_p = 1.03f;
    d->c_rate_max = 30.0f;
    d->c_rate_burst = 100.0f;
    d->temp_init_c = 25.0f;
    d->temp_max_c = 70.0f;
    d->deg_cycles = 0.0f;
    d->deg_rate = 0.05f;
    d->ocv_hyst_v = 0.004f;
    d->temp_coeff_r = 0.0f;
    d->e_act_r_j_per_mol = 20000.0f;
    d->cp_j_per_kgk = 1000.0f;

    if (chemistry == PT_CHEM_LIPO) {
        memcpy(d->ocv_v, OCV_LIPO, sizeof(OCV_LIPO));
        d->r0_ohm = 2.2e-3f;
        d->r1_ohm = 1.2e-3f;
        d->c1_f = 416.6667f;       /* tau1 = 0.5 s */
        d->r2_ohm = 1.4e-3f;
        d->c2_f = 14285.714f;      /* tau2 = 20 s */
        d->v_cutoff_cell = 3.0f;
        d->v_min_cell = 2.5f;
        d->mass_kg = (float)cells_series * (float)cells_parallel * 0.034f;
        d->r_th_cell_k_per_w = 1.2f;
    } else if (chemistry == PT_CHEM_LIHV) {
        memcpy(d->ocv_v, OCV_LIHV, sizeof(OCV_LIHV));
        d->r0_ohm = 2.4e-3f;
        d->r1_ohm = 1.3e-3f;
        d->c1_f = 461.5385f;       /* tau1 = 0.6 s */
        d->r2_ohm = 1.5e-3f;
        d->c2_f = 14666.667f;      /* tau2 = 22 s */
        d->c_rate_burst = 100.0f;
        d->v_cutoff_cell = 3.1f;
        d->v_min_cell = 2.5f;
        d->mass_kg = (float)cells_series * (float)cells_parallel * 0.034f;
        d->r_th_cell_k_per_w = 1.2f;
    } else {
        memcpy(d->ocv_v, OCV_LIION, sizeof(OCV_LIION));
        d->r0_ohm = 9.0e-3f;
        d->r1_ohm = 2.5e-3f;
        d->c1_f = 400.0f;          /* tau1 = 1.0 s */
        d->r2_ohm = 3.5e-3f;
        d->c2_f = 11428.571f;      /* tau2 = 40 s */
        d->r_harness_ohm = 1.5e-3f;
        d->peukert_p = 1.04f;
        d->c_rate_max = 10.0f;
        d->c_rate_burst = 15.0f;
        d->v_cutoff_cell = 2.5f;
        d->v_min_cell = 2.0f;
        d->mass_kg = (float)cells_series * (float)cells_parallel * 0.070f;
        d->r_th_cell_k_per_w = 1.0f;
    }
    d->ocv_hyst_v = 0.004f;
}

static float pack_ocv_cell(const pt_battery* b, float soc) {
    soc = mt_saturate(soc);
    float x = soc * (float)(PT_OCV_POINTS - 1u);
    int i = (int)x;
    if (i < 0) i = 0;
    if (i >= (int)(PT_OCV_POINTS - 1u)) return b->desc.ocv_v[PT_OCV_POINTS - 1u];
    float frac = x - (float)i;
    return mt_lerp(b->desc.ocv_v[i], b->desc.ocv_v[i + 1], frac);
}

/* Множитель R(T, SoC) без учёта r_scale (battery_model.md §3). */
static float r_ts_factor(const pt_battery_desc* d, float soc, float temp_c, float r_scale) {
    float t_k = temp_c + 273.15f;
    if (!(t_k > 1.0f)) t_k = 1.0f;
    float ea_over_r = d->e_act_r_j_per_mol / PT_R_GAS;
    float inv_t = 1.0f / t_k;
    float inv_ref = 1.0f / PT_T_REF_K;
    float arr = mt_exp(ea_over_r * (inv_t - inv_ref));
    float s = mt_saturate(soc);
    float om = 1.0f - s;
    float f_soc = 1.0f + 0.9f * om * om * om;
    float f = arr * f_soc * r_scale;
    if (!(f > 0.0f)) f = 1.0f;
    return f;
}

float pt_battery_r0_pack(const pt_battery* b, float soc, float temp_c) {
    if (!b) return 0.0f;
    const pt_battery_desc* d = &b->desc;
    float ns = (float)(d->cells_series > 0u ? d->cells_series : 1u);
    float np = (float)(d->cells_parallel > 0u ? d->cells_parallel : 1u);
    float f = r_ts_factor(d, soc, temp_c, b->r_scale);
    return (ns / np) * d->r0_ohm * f;
}

static float q_pack_eff(const pt_battery* b) {
    float q = b->desc.cap_ah_cell * (float)b->desc.cells_parallel;
    float qs = 1.0f - 0.0008f * b->desc.deg_cycles;
    if (qs < 0.1f) qs = 0.1f;
    return q * qs;
}

void pt_battery_init(pt_battery* b, const pt_battery_desc* d) {
    if (!b || !d) return;
    memset(b, 0, sizeof(*b));
    b->magic = PT_BATTERY_MAGIC;
    b->desc = *d;
    b->soc = 1.0f;
    b->temp_c = d->temp_init_c;
    float cyc = d->deg_cycles > 0.0f ? d->deg_cycles : 0.0f;
    b->r_scale = 1.0f + d->deg_rate * mt_sqrt(cyc);
    if (b->r_scale < 1.0f) b->r_scale = 1.0f;
    b->dt_cached = 0.0f;
    b->flags = PT_BAT_FLAG_NONE;
    b->step_count = 0u;
}

void pt_battery_reset(pt_battery* b, float soc0, float temp_c) {
    if (!b || b->magic != PT_BATTERY_MAGIC) return;
    b->soc = mt_saturate(soc0);
    b->v_rc1 = 0.0f;
    b->v_rc2 = 0.0f;
    b->ocv_hyst = 0.0f;
    b->charge_drawn_as = 0.0f;
    b->energy_used_wh = 0.0f;
    b->energy_out_wh = 0.0f;
    b->temp_c = temp_c > -50.0f ? temp_c : b->desc.temp_init_c;
    b->flags = PT_BAT_FLAG_NONE;
    b->step_count = 0u;
}

float pt_battery_ocv(const pt_battery* b, float soc) {
    if (!b) return 0.0f;
    float cell = pack_ocv_cell(b, soc) + b->ocv_hyst;
    return cell * (float)b->desc.cells_series;
}

float pt_battery_r_total(const pt_battery* b, float soc, float temp_c) {
    if (!b) return 0.0f;
    const pt_battery_desc* d = &b->desc;
    float f = r_ts_factor(d, soc, temp_c, b->r_scale);
    float r_cell = (d->r0_ohm + d->r1_ohm + d->r2_ohm) * f;
    float np = (float)(d->cells_parallel > 0u ? d->cells_parallel : 1u);
    float r_pack = ((float)d->cells_series / np) * r_cell + d->r_harness_ohm;
    /* перегрев поднимает R (мягкая деградация) */
    if (b->temp_c > d->temp_max_c) {
        r_pack *= 1.0f + 0.02f * (b->temp_c - d->temp_max_c);
    }
    return r_pack;
}

static void battery_recompute_rc(pt_battery* b, float dt) {
    const pt_battery_desc* d = &b->desc;
    float tau1 = d->r1_ohm * d->c1_f;
    float tau2 = d->r2_ohm * d->c2_f;
    if (!(tau1 > 1.0e-6f)) tau1 = 1.0e-6f;
    if (!(tau2 > 1.0e-6f)) tau2 = 1.0e-6f;
    float x1 = dt / tau1;
    float x2 = dt / tau2;
    float np = (float)(d->cells_parallel > 0u ? d->cells_parallel : 1u);
    float ns = (float)(d->cells_series > 0u ? d->cells_series : 1u);
    float r1p = (ns / np) * d->r1_ohm;
    float r2p = (ns / np) * d->r2_ohm;
    b->a1 = mt_exp(-x1);
    b->b1 = r1p * pt_1mexp(x1);
    b->a2 = mt_exp(-x2);
    b->b2 = r2p * pt_1mexp(x2);
    b->dt_cached = dt;
}

void pt_battery_step(pt_battery* b, float ibat_a, float dt, pt_battery_out* out) {
    if (!b || !out || b->magic != PT_BATTERY_MAGIC) {
        if (out) memset(out, 0, sizeof(*out));
        return;
    }
    const pt_battery_desc* d = &b->desc;
    pt_sanitize_f(&ibat_a);
    pt_sanitize_f(&dt);
    if (!(dt > 0.0f)) dt = PT_DT_S;
    if (dt != b->dt_cached) battery_recompute_rc(b, dt);

    float ns = (float)(d->cells_series > 0u ? d->cells_series : 1u);
    float np = (float)(d->cells_parallel > 0u ? d->cells_parallel : 1u);
    float q_eff = q_pack_eff(b);                 /* А·ч */
    float i_ref = q_eff > 1.0e-6f ? q_eff : 1.0f; /* 1C, А */

    float i = ibat_a;
    /* аварийное ограничение тока */
    float i_burst = d->c_rate_burst * q_eff;
    if (i_burst < 1.0e-3f) i_burst = 1.0e-3f;
    if (i > 1.5f * i_burst) i = 1.5f * i_burst;

    uint32_t flags = PT_BAT_FLAG_NONE;
    if (i > i_burst) flags |= PT_BAT_FLAG_OVERCURRENT;

    /* R0 сборки с T/SoC/деградацией */
    float f_ts = r_ts_factor(d, b->soc, b->temp_c, b->r_scale);
    float r0_pack = (ns / np) * d->r0_ohm * f_ts;
    float r_har = d->r_harness_ohm;

    float ocv_pack = pt_battery_ocv(b, b->soc);
    float v_rc = b->v_rc1 + b->v_rc2;
    float v_term = ocv_pack - i * (r0_pack + r_har) - v_rc;

    float cell_v = v_term / ns;
    float v_cut = d->v_cutoff_cell;
    float v_min = d->v_min_cell;

    /* отсечка: мягкий порог и жёсткий минимум */
    int cutoff = 0;
    if (cell_v < v_cut) {
        flags |= PT_BAT_FLAG_LOW_VOLTAGE | PT_BAT_FLAG_CUTOFF;
        cutoff = 1;
    }
    if (cell_v < v_min) {
        flags |= PT_BAT_FLAG_CUTOFF | PT_BAT_FLAG_LOW_VOLTAGE;
        cutoff = 1;
    }
    if (b->temp_c > d->temp_max_c) flags |= PT_BAT_FLAG_OVERTEMP;

    /* при отсечке ток прекращается */
    float i_eff = cutoff ? 0.0f : i;

    /* обновление RC-ветвей (точная ZOH) */
    float v1_new = b->a1 * b->v_rc1 + b->b1 * i_eff;
    float v2_new = b->a2 * b->v_rc2 + b->b2 * i_eff;

    /* Peukert */
    float id = i_eff > 0.0f ? i_eff : 0.0f;
    float ie = id;
    if (ie < 0.1f * i_ref) ie = 0.1f * i_ref;
    float ratio = ie / i_ref;
    float k_peuk = mt_pow(ratio, d->peukert_p - 1.0f);
    if (!(k_peuk >= 0.9f)) k_peuk = 0.9f;

    /* SoC */
    float dsoc = (id * dt) / (3600.0f * (q_eff > 1.0e-6f ? q_eff : 1.0e-6f)) * k_peuk;
    float soc_new = b->soc - dsoc;
    if (soc_new < 0.0f) soc_new = 0.0f;
    if (soc_new > 1.0f) soc_new = 1.0f;

    /* гистерезис OCV: подтягивается к -ocv_hyst_v под током (разряд) и к 0 в покое */
    float hyst_max = d->ocv_hyst_v;
    float hyst_target = (id > 0.05f * i_ref) ? -hyst_max : 0.0f;
    float tau_h = 60.0f;
    float hk = pt_1mexp(dt / tau_h);
    float hyst_new = b->ocv_hyst + (hyst_target - b->ocv_hyst) * hk;
    hyst_new = mt_clampf(hyst_new, -hyst_max, hyst_max);

    /* энергия и заряд */
    float p_term = v_term * i_eff;
    b->charge_drawn_as += (id > 0.0f ? id : -id) * dt;
    b->energy_used_wh += p_term * dt * (1.0f / 3600.0f);

    /* тепло: P_heat = I²R0 + V1²/R1 + V2²/R2 */
    float r1p = (ns / np) * d->r1_ohm;
    float r2p = (ns / np) * d->r2_ohm;
    float p_heat = id * id * r0_pack;
    if (r1p > 1.0e-9f) p_heat += (b->v_rc1 * b->v_rc1) / r1p;
    if (r2p > 1.0e-9f) p_heat += (b->v_rc2 * b->v_rc2) / r2p;
    float p_out = p_term - p_heat;
    b->energy_out_wh += p_out * dt * (1.0f / 3600.0f);

    float c_pack = b->desc.mass_kg * d->cp_j_per_kgk;
    if (!(c_pack > 0.0f)) c_pack = 1.0f;
    float r_th = d->r_th_cell_k_per_w > 0.0f ? d->r_th_cell_k_per_w : 1.0f;
    float cool = (b->temp_c - PT_AMB_C) / r_th;
    float dt_temp = (p_heat - cool) / c_pack * dt;
    float temp_new = b->temp_c + dt_temp;
    if (temp_new < -50.0f) temp_new = -50.0f;
    if (temp_new > 200.0f) temp_new = 200.0f;

    /* запись состояния */
    b->soc = soc_new;
    b->v_rc1 = pt_flush(v1_new);
    b->v_rc2 = pt_flush(v2_new);
    b->ocv_hyst = hyst_new;
    b->temp_c = temp_new;
    b->flags = flags;
    b->step_count++;

    out->v_terminal_v = v_term;
    out->v_ocv_v = ocv_pack;
    out->v_rc_v = v_rc;
    out->i_a = i_eff;
    out->p_w = p_term;
    out->r_total_ohm = pt_battery_r_total(b, b->soc, b->temp_c);
    out->soc = b->soc;
    out->temp_c = b->temp_c;
    out->cell_v_min = cell_v;
    out->energy_used_wh = b->energy_used_wh;
    out->energy_out_wh = b->energy_out_wh;
    out->flags = flags;
}
