/* pt_world.c — агрегатный контур pt_world: валидация пресета, шина, механика,
 * сборка pt_out, гироскопический момент, канонический хеш состояния.
 */
#include "pt_internal.h"

extern void* malloc(size_t size);
extern void free(void* ptr);
extern uint64_t mt_xxh64(const void* data, size_t len, uint64_t seed);

struct pt_world_s {
    uint32_t magic;
    pt_desc desc;
    pt_battery bat;
    pt_motor motor[PT_MAX_MOTORS];
    pt_esc esc[PT_MAX_MOTORS];
    pt_in in;
    pt_out out;
    float v_bus_v;
    float ibat_a;
    float dt_s;
    mt_tick_t tick;
    uint32_t err_count;
    uint64_t seed;
    mt_alloc alloc;
    int use_alloc;
};

/* ---------------- helpers ---------------- */
static void set_err(char* err, size_t cap, const char* msg) {
    if (!err || cap == 0u) return;
    size_t n = 0;
    while (msg[n] != '\0' && n + 1u < cap) {
        err[n] = msg[n];
        n++;
    }
    err[n] = '\0';
}

#define PT_VALIDATE_FAIL(msg)     \
    do {                          \
        set_err(err, err_cap, msg); \
        return MT_ERR_CONFIG;     \
    } while (0)

static int f_ok(float x) { return mt_is_finite(x); }

static float w_motor_kt(const pt_motor_desc* d) {
    if (d->kt > 0.0f) return d->kt;
    if (d->kv > 0.0f) return 60.0f / (PT_TWO_PI_F * d->kv);
    return 1.0e-3f;
}

static float w_motor_r_eq(const pt_motor_desc* d, float t_w) {
    return 2.0f * d->r_phase_ohm * (1.0f + d->copper_alpha_per_k * (t_w - 25.0f));
}

/* ---------------- validate ---------------- */
mt_status pt_validate(const pt_desc* desc, char* err, size_t err_cap) {
    if (err && err_cap > 0u) err[0] = '\0';
    if (!desc) PT_VALIDATE_FAIL("desc is null");
    if (desc->format_version != PT_API_VERSION)
        PT_VALIDATE_FAIL("format_version != PT_API_VERSION");
    if (desc->motor_count < 1u || desc->motor_count > PT_MAX_MOTORS)
        PT_VALIDATE_FAIL("motor_count out of range");
    if (desc->profile > 1u) PT_VALIDATE_FAIL("profile must be 0 or 1");

    /* --- battery --- */
    const pt_battery_desc* b = &desc->battery;
    if (b->chemistry > PT_CHEM_LIION) PT_VALIDATE_FAIL("battery chemistry invalid");
    if (b->cells_series < 1u || b->cells_series > PT_MAX_CELLS_SERIES)
        PT_VALIDATE_FAIL("battery cells_series out of range");
    if (b->cells_parallel < 1u || b->cells_parallel > PT_MAX_CELLS_PARALLEL)
        PT_VALIDATE_FAIL("battery cells_parallel out of range");
    if (!f_ok(b->cap_ah_cell) || !(b->cap_ah_cell > 0.0f))
        PT_VALIDATE_FAIL("battery cap_ah_cell invalid");
    if (!f_ok(b->r0_ohm) || !(b->r0_ohm > 0.0f)) PT_VALIDATE_FAIL("battery r0 invalid");
    if (!f_ok(b->r1_ohm) || !(b->r1_ohm > 0.0f)) PT_VALIDATE_FAIL("battery r1 invalid");
    if (!f_ok(b->c1_f) || !(b->c1_f > 0.0f)) PT_VALIDATE_FAIL("battery c1 invalid");
    if (!f_ok(b->r2_ohm) || !(b->r2_ohm > 0.0f)) PT_VALIDATE_FAIL("battery r2 invalid");
    if (!f_ok(b->c2_f) || !(b->c2_f > 0.0f)) PT_VALIDATE_FAIL("battery c2 invalid");
    if (!f_ok(b->r_harness_ohm) || b->r_harness_ohm < 0.0f)
        PT_VALIDATE_FAIL("battery r_harness invalid");
    if (!f_ok(b->peukert_p) || b->peukert_p < 1.0f || b->peukert_p > 1.1f)
        PT_VALIDATE_FAIL("battery peukert_p out of range");
    if (!f_ok(b->c_rate_max) || !(b->c_rate_max > 0.0f))
        PT_VALIDATE_FAIL("battery c_rate_max invalid");
    if (!f_ok(b->c_rate_burst) || !(b->c_rate_burst > 0.0f))
        PT_VALIDATE_FAIL("battery c_rate_burst invalid");
    if (!f_ok(b->v_cutoff_cell) || !(b->v_cutoff_cell > 0.0f))
        PT_VALIDATE_FAIL("battery v_cutoff invalid");
    if (!f_ok(b->v_min_cell) || !(b->v_min_cell > 0.0f))
        PT_VALIDATE_FAIL("battery v_min invalid");
    if (!f_ok(b->mass_kg) || !(b->mass_kg > 0.0f)) PT_VALIDATE_FAIL("battery mass invalid");
    if (!f_ok(b->cp_j_per_kgk) || b->cp_j_per_kgk < 500.0f)
        PT_VALIDATE_FAIL("battery cp_j_per_kgk invalid");
    if (!f_ok(b->r_th_cell_k_per_w) || !(b->r_th_cell_k_per_w > 0.0f))
        PT_VALIDATE_FAIL("battery r_th invalid");
    if (!f_ok(b->temp_init_c)) PT_VALIDATE_FAIL("battery temp_init invalid");
    if (!f_ok(b->temp_max_c) || !(b->temp_max_c > b->temp_init_c))
        PT_VALIDATE_FAIL("battery temp_max invalid");
    if (!f_ok(b->deg_cycles) || b->deg_cycles < 0.0f)
        PT_VALIDATE_FAIL("battery deg_cycles invalid");
    if (!f_ok(b->deg_rate) || b->deg_rate < 0.0f)
        PT_VALIDATE_FAIL("battery deg_rate invalid");
    if (!f_ok(b->ocv_hyst_v) || b->ocv_hyst_v < 0.0f)
        PT_VALIDATE_FAIL("battery ocv_hyst invalid");
    if (!f_ok(b->e_act_r_j_per_mol) || b->e_act_r_j_per_mol < 0.0f)
        PT_VALIDATE_FAIL("battery e_act invalid");
    for (uint32_t i = 0; i < PT_OCV_POINTS; i++) {
        float v = b->ocv_v[i];
        if (!f_ok(v) || v < 2.0f || v > 4.35f) PT_VALIDATE_FAIL("battery OCV point out of range");
        if (i > 0u && !(v > b->ocv_v[i - 1u])) PT_VALIDATE_FAIL("battery OCV not monotonic");
    }

    /* --- motors / esc / prop --- */
    for (uint32_t i = 0; i < desc->motor_count; i++) {
        const pt_motor_desc* m = &desc->motor[i];
        if (!f_ok(m->kv) || !(m->kv > 0.0f)) PT_VALIDATE_FAIL("motor kv invalid");
        if (m->pole_pairs < 1u || m->pole_pairs > 14u) PT_VALIDATE_FAIL("motor pole_pairs invalid");
        if (!f_ok(m->r_phase_ohm) || !(m->r_phase_ohm > 0.0f))
            PT_VALIDATE_FAIL("motor r_phase invalid");
        if (!f_ok(m->l_phase_h) || !(m->l_phase_h > 0.0f))
            PT_VALIDATE_FAIL("motor l_phase invalid");
        if (!f_ok(m->rotor_inertia_kgm2) || !(m->rotor_inertia_kgm2 > 0.0f))
            PT_VALIDATE_FAIL("motor rotor_inertia invalid");
        if (!f_ok(m->kt) || m->kt < 0.0f) PT_VALIDATE_FAIL("motor kt invalid");
        if (!f_ok(m->viscous_nm_s) || m->viscous_nm_s < 0.0f)
            PT_VALIDATE_FAIL("motor viscous invalid");
        if (!f_ok(m->friction_nm) || m->friction_nm < 0.0f)
            PT_VALIDATE_FAIL("motor friction invalid");
        if (!f_ok(m->cogging_nm) || m->cogging_nm < 0.0f)
            PT_VALIDATE_FAIL("motor cogging invalid");
        if (!f_ok(m->k_hyst_w_per_hz) || m->k_hyst_w_per_hz < 0.0f)
            PT_VALIDATE_FAIL("motor k_hyst invalid");
        if (!f_ok(m->k_eddy_w_per_hz2) || m->k_eddy_w_per_hz2 < 0.0f)
            PT_VALIDATE_FAIL("motor k_eddy invalid");
        if (!f_ok(m->k_arm) || m->k_arm < 0.0f) PT_VALIDATE_FAIL("motor k_arm invalid");
        if (!f_ok(m->c_winding_j_k) || !(m->c_winding_j_k > 0.0f))
            PT_VALIDATE_FAIL("motor c_winding invalid");
        if (!f_ok(m->c_bell_j_k) || !(m->c_bell_j_k > 0.0f))
            PT_VALIDATE_FAIL("motor c_bell invalid");
        if (!f_ok(m->r_winding_bell_k_w) || !(m->r_winding_bell_k_w > 0.0f))
            PT_VALIDATE_FAIL("motor r_winding_bell invalid");
        if (!f_ok(m->r_bell_amb_k_w) || !(m->r_bell_amb_k_w > 0.0f))
            PT_VALIDATE_FAIL("motor r_bell_amb invalid");
        if (!f_ok(m->r_bell_amb_static_k_w) || !(m->r_bell_amb_static_k_w > 0.0f))
            PT_VALIDATE_FAIL("motor r_bell_amb_static invalid");
        if (!f_ok(m->temp_max_c) || !(m->temp_max_c > 0.0f))
            PT_VALIDATE_FAIL("motor temp_max invalid");
        if (!f_ok(m->temp_init_c)) PT_VALIDATE_FAIL("motor temp_init invalid");
        if (!f_ok(m->magnet_derate_per_k) || m->magnet_derate_per_k < 0.0f)
            PT_VALIDATE_FAIL("motor magnet_derate invalid");
        if (!f_ok(m->copper_alpha_per_k) || m->copper_alpha_per_k < 0.0f)
            PT_VALIDATE_FAIL("motor copper_alpha invalid");

        const pt_esc_desc* e = &desc->esc[i];
        if (e->pwm_khz != 24u && e->pwm_khz != 48u && e->pwm_khz != 96u)
            PT_VALIDATE_FAIL("esc pwm_khz invalid");
        if (e->timing >= (uint8_t)PT_TIMING_COUNT) PT_VALIDATE_FAIL("esc timing invalid");
        if (e->demag > 2u) PT_VALIDATE_FAIL("esc demag invalid");
        if (e->direction > 3u) PT_VALIDATE_FAIL("esc direction invalid");
        if (e->edt_div < 1u) PT_VALIDATE_FAIL("esc edt_div invalid");
        if (!f_ok(e->startup_duty_min) || !(e->startup_duty_min > 0.0f) ||
            !f_ok(e->startup_duty_max) || !(e->startup_duty_max >= e->startup_duty_min) ||
            e->startup_duty_max > 0.6f)
            PT_VALIDATE_FAIL("esc startup_duty invalid");
        if (!f_ok(e->startup_ramp_s) || !(e->startup_ramp_s > 0.0f))
            PT_VALIDATE_FAIL("esc startup_ramp invalid");
        if (!f_ok(e->rpm_power_slope) || e->rpm_power_slope < 0.0f)
            PT_VALIDATE_FAIL("esc rpm_power_slope invalid");
        if (!f_ok(e->brake_strength) || e->brake_strength < 0.0f || e->brake_strength > 1.0f)
            PT_VALIDATE_FAIL("esc brake_strength invalid");
        if (!f_ok(e->temp_prot_c) || e->temp_prot_c < 0.0f)
            PT_VALIDATE_FAIL("esc temp_prot invalid");
        if (!f_ok(e->dshot_timeout_ms) || !(e->dshot_timeout_ms > 0.0f))
            PT_VALIDATE_FAIL("esc dshot_timeout invalid");
        if (!f_ok(e->arm_time_ms) || !(e->arm_time_ms > 0.0f))
            PT_VALIDATE_FAIL("esc arm_time invalid");
        if (!f_ok(e->idle_duty) || e->idle_duty < 0.0f || e->idle_duty > 1.0f)
            PT_VALIDATE_FAIL("esc idle_duty invalid");
        if (!f_ok(e->rds_on_ohm) || e->rds_on_ohm < 0.0f) PT_VALIDATE_FAIL("esc rds_on invalid");
        if (!f_ok(e->sw_loss_w_per_khz_a) || e->sw_loss_w_per_khz_a < 0.0f)
            PT_VALIDATE_FAIL("esc sw_loss invalid");
        if (!f_ok(e->max_erpm) || !(e->max_erpm > 0.0f)) PT_VALIDATE_FAIL("esc max_erpm invalid");
        if (!f_ok(e->thermal_c_j_per_k) || !(e->thermal_c_j_per_k > 0.0f))
            PT_VALIDATE_FAIL("esc thermal_c invalid");
        if (!f_ok(e->thermal_r_k_per_w) || !(e->thermal_r_k_per_w > 0.0f))
            PT_VALIDATE_FAIL("esc thermal_r invalid");
        if (!f_ok(e->thermal_r_static_k_per_w) || !(e->thermal_r_static_k_per_w > 0.0f))
            PT_VALIDATE_FAIL("esc thermal_r_static invalid");
        if (!f_ok(e->temp_init_c)) PT_VALIDATE_FAIL("esc temp_init invalid");
        if (!f_ok(e->v_brownout_v) || e->v_brownout_v < 0.0f)
            PT_VALIDATE_FAIL("esc v_brownout invalid");

        const pt_prop_desc* p = &desc->prop[i];
        if (!f_ok(p->diameter_m) || !(p->diameter_m > 0.0f))
            PT_VALIDATE_FAIL("prop diameter invalid");
        if (!f_ok(p->pitch_m) || p->pitch_m < 0.0f) PT_VALIDATE_FAIL("prop pitch invalid");
        if (p->blades < 2u || p->blades > 7u) PT_VALIDATE_FAIL("prop blades invalid");
        if (!f_ok(p->mass_kg) || !(p->mass_kg > 0.0f)) PT_VALIDATE_FAIL("prop mass invalid");
        if (!f_ok(p->inertia_kgm2) || !(p->inertia_kgm2 > 0.0f))
            PT_VALIDATE_FAIL("prop inertia invalid");
        if (!f_ok(p->gyro_inertia_kgm2) || p->gyro_inertia_kgm2 < 0.0f)
            PT_VALIDATE_FAIL("prop gyro_inertia invalid");
        int ct_nonzero = 0;
        for (uint32_t k = 0; k < PT_PROP_POLY_TERMS; k++) {
            if (!f_ok(p->ct[k]) || !f_ok(p->cp[k])) PT_VALIDATE_FAIL("prop poly NaN");
            if (p->ct[k] != 0.0f) ct_nonzero = 1;
        }
        if (!ct_nonzero) PT_VALIDATE_FAIL("prop ct all zero");
        if (!f_ok(p->ct_reverse_scale) || p->ct_reverse_scale <= 0.0f ||
            !f_ok(p->cp_reverse_scale) || p->cp_reverse_scale <= 0.0f)
            PT_VALIDATE_FAIL("prop reverse_scale invalid");
        if (!f_ok(p->j_min) || !f_ok(p->j_max) || !(p->j_min < p->j_max))
            PT_VALIDATE_FAIL("prop j range invalid");
        if (!f_ok(p->k_inplane) || p->k_inplane < 0.0f) PT_VALIDATE_FAIL("prop k_inplane invalid");
        if (!f_ok(p->k_incidence) || p->k_incidence < 0.0f)
            PT_VALIDATE_FAIL("prop k_incidence invalid");
        if (!f_ok(p->c_h) || p->c_h < 0.0f) PT_VALIDATE_FAIL("prop c_h invalid");

        float sd = desc->spin_dir[i];
        if (!f_ok(sd) || !(mt_fabsf(sd) > 0.5f)) PT_VALIDATE_FAIL("spin_dir invalid");
        for (int k = 0; k < 3; k++) {
            if (!f_ok(desc->arm_pos_m[i][k])) PT_VALIDATE_FAIL("arm_pos NaN");
        }
    }
    if (!f_ok(desc->ambient_c)) PT_VALIDATE_FAIL("ambient_c invalid");
    if (!f_ok(desc->air_rho_kg_m3) || !(desc->air_rho_kg_m3 > 0.0f))
        PT_VALIDATE_FAIL("air_rho invalid");
    if (!f_ok(desc->idle_current_a) || desc->idle_current_a < 0.0f)
        PT_VALIDATE_FAIL("idle_current invalid");
    if (!f_ok(desc->dt_override_s) || desc->dt_override_s < 0.0f)
        PT_VALIDATE_FAIL("dt_override invalid");
    if (desc->dt_override_s > 0.0f) {
        float d1 = desc->dt_override_s - (1.0f / 4000.0f);
        float d2 = desc->dt_override_s - (1.0f / 8000.0f);
        if (!(mt_fabsf(d1) < 1.0e-7f || mt_fabsf(d2) < 1.0e-7f))
            PT_VALIDATE_FAIL("dt_override must be 0, 1/4000 or 1/8000");
    }
    return MT_OK;
}

/* ---------------- create / destroy / reset ---------------- */
pt_world* pt_create(const pt_desc* desc, const mt_alloc* alloc) {
    if (!desc) return (pt_world*)0;
    if (pt_validate(desc, (char*)0, 0u) != MT_OK) return (pt_world*)0;
    void* mem = (void*)0;
    if (alloc && alloc->alloc) {
        mem = alloc->alloc(alloc->ctx, sizeof(pt_world), 16u);
    } else {
        mem = malloc(sizeof(pt_world));
    }
    if (!mem) return (pt_world*)0;
    memset(mem, 0, sizeof(pt_world));
    pt_world* w = (pt_world*)mem;
    w->magic = PT_WORLD_MAGIC;
    if (alloc) {
        w->alloc = *alloc;
        w->use_alloc = 1;
    }
    pt_reset(w, desc, 0u);
    return w;
}

void pt_destroy(pt_world* w) {
    if (!w) return;
    if (w->magic != PT_WORLD_MAGIC) return;
    if (w->use_alloc && w->alloc.free) {
        w->alloc.free(w->alloc.ctx, w);
    } else {
        free(w);
    }
}

void pt_reset(pt_world* w, const pt_desc* desc, uint64_t seed) {
    if (!w || w->magic != PT_WORLD_MAGIC) return;
    if (desc) w->desc = *desc;
    const pt_desc* d = &w->desc;
    float dt = PT_DT_S;
    if (d->profile == 1u) dt = 1.0f / 4000.0f;
    if (d->dt_override_s > 0.0f) dt = d->dt_override_s;
    w->dt_s = dt;
    w->seed = seed;
    w->tick = 0u;
    w->err_count = 0u;
    w->ibat_a = 0.0f;

    pt_battery_init(&w->bat, &d->battery);
    w->bat.soc = 1.0f;
    for (uint32_t i = 0; i < PT_MAX_MOTORS; i++) {
        pt_motor_init(&w->motor[i], &d->motor[i]);
        pt_esc_init(&w->esc[i], &d->esc[i]);
    }
    w->v_bus_v = pt_battery_ocv(&w->bat, w->bat.soc);
    memset(&w->in, 0, sizeof(w->in));
    memset(&w->out, 0, sizeof(w->out));
}

void pt_get_out(const pt_world* w, pt_out* out) {
    if (!w || !out || w->magic != PT_WORLD_MAGIC) {
        if (out) memset(out, 0, sizeof(*out));
        return;
    }
    memcpy(out, &w->out, sizeof(*out));
}

/* ---------------- gyro torque ---------------- */
void pt_gyro_torque(const pt_world* w, const pt_in* in, float out_body_nm[3]) {
    if (!out_body_nm) return;
    out_body_nm[0] = 0.0f;
    out_body_nm[1] = 0.0f;
    out_body_nm[2] = 0.0f;
    if (!w || !in || w->magic != PT_WORLD_MAGIC) return;
    mt_vec3 omega = in->body_rate_rad_s;
    uint32_t n = w->desc.motor_count;
    if (n > PT_MAX_MOTORS) n = PT_MAX_MOTORS;
    float acc[3] = { 0.0f, 0.0f, 0.0f };
    for (uint32_t i = 0; i < n; i++) {
        float s = w->desc.spin_dir[i] >= 0.0f ? 1.0f : -1.0f;
        float om = mt_fabsf(w->motor[i].omega);
        float hz = -s * w->desc.prop[i].gyro_inertia_kgm2 * om;
        mt_vec3 h = { 0.0f, 0.0f, hz };
        mt_vec3 c;
        mt_vec3_cross(&c, omega, h);
        acc[0] -= c.x;
        acc[1] -= c.y;
        acc[2] -= c.z;
    }
    out_body_nm[0] = acc[0];
    out_body_nm[1] = acc[1];
    out_body_nm[2] = acc[2];
}

/* ---------------- step ---------------- */
void pt_step(pt_world* w, const pt_in* in, pt_out* out) {
    if (!out) return;
    if (!w || !in || w->magic != PT_WORLD_MAGIC) {
        memset(out, 0, sizeof(*out));
        return;
    }
    const pt_desc* d = &w->desc;
    uint32_t n = d->motor_count;
    if (n > PT_MAX_MOTORS) n = PT_MAX_MOTORS;
    float dt = w->dt_s;
    uint32_t err = w->err_count;
    int clamped = 0;

    /* 0. Санитайзер входа */
    pt_in ci = *in;
    for (uint32_t i = 0; i < PT_MAX_MOTORS; i++) {
        ci.dshot[i] = (uint16_t)(ci.dshot[i] & 0xFFFFu);
        if (pt_sanitize_f(&ci.v_ax_m_s[i])) { err++; clamped = 1; }
        if (ci.v_ax_m_s[i] > PT_VEL_CLAMP) { ci.v_ax_m_s[i] = PT_VEL_CLAMP; clamped = 1; }
        if (ci.v_ax_m_s[i] < -PT_VEL_CLAMP) { ci.v_ax_m_s[i] = -PT_VEL_CLAMP; clamped = 1; }
        if (pt_sanitize_f(&ci.v_inplane_frd[i].x)) { err++; clamped = 1; }
        if (pt_sanitize_f(&ci.v_inplane_frd[i].y)) { err++; clamped = 1; }
        if (pt_sanitize_f(&ci.v_inplane_frd[i].z)) { err++; clamped = 1; }
        mt_vec3_clamp(&ci.v_inplane_frd[i], ci.v_inplane_frd[i], -PT_VEL_CLAMP, PT_VEL_CLAMP);
    }
    if (pt_sanitize_f(&ci.body_rate_rad_s.x)) { err++; clamped = 1; }
    if (pt_sanitize_f(&ci.body_rate_rad_s.y)) { err++; clamped = 1; }
    if (pt_sanitize_f(&ci.body_rate_rad_s.z)) { err++; clamped = 1; }
    mt_vec3_clamp(&ci.body_rate_rad_s, ci.body_rate_rad_s, -PT_RATE_CLAMP, PT_RATE_CLAMP);
    if (pt_sanitize_f(&ci.rho_kg_m3)) { err++; clamped = 1; }
    if (!(ci.rho_kg_m3 > 0.0f)) ci.rho_kg_m3 = d->air_rho_kg_m3;
    if (pt_sanitize_f(&ci.ambient_c)) { err++; clamped = 1; }
    if (!(ci.ambient_c > -998.0f)) ci.ambient_c = d->ambient_c;
    float rho = ci.rho_kg_m3 > 0.0f ? ci.rho_kg_m3 : PT_RHO_DEFAULT;
    float ambient = f_ok(ci.ambient_c) ? ci.ambient_c : PT_AMB_C;
    w->in = ci;

    /* принудительный disarm */
    if (!ci.esc_enable) {
        for (uint32_t i = 0; i < n; i++) {
            pt_esc* e = &w->esc[i];
            e->armed = 0u;
            e->state = PT_ESC_ST_DISARMED;
            e->duty_target = 0.0f;
            e->duty_applied = 0.0f;
            e->t_arm_zero_s = 0.0f;
        }
    }

    /* 1. DShot RX */
    for (uint32_t i = 0; i < n; i++) {
        if (ci.dshot_valid & (1u << i)) {
            pt_esc_dshot_rx(&w->esc[i], ci.dshot[i]);
        }
    }

    /* 2. ESC FSM -> скважность */
    float drive[PT_MAX_MOTORS];
    pt_esc_out eo[PT_MAX_MOTORS];
    for (uint32_t i = 0; i < n; i++) {
        pt_esc* e = &w->esc[i];
        pt_motor* m = &w->motor[i];
        float pp = (float)(d->motor[i].pole_pairs ? d->motor[i].pole_pairs : 1u);
        float erpm = m->omega * pp * 60.0f / PT_TWO_PI_F;
        float f_e = pp * mt_fabsf(m->omega) / PT_TWO_PI_F;
        float metric = 0.0f;
        if (f_e > 1.0f) {
            float t_window = 1.0f / (6.0f * f_e);
            float e_ph = w_motor_kt(&d->motor[i]) * mt_fabsf(m->omega);
            float denom = w->v_bus_v - e_ph;
            if (denom < 1.0f) denom = 1.0f;
            float t_demag = d->motor[i].l_phase_h * mt_fabsf(m->current_a) / denom;
            metric = t_demag / t_window;
        }
        e->demag_metric = mt_clampf(metric, 0.0f, 10.0f);
        pt_esc_set_operating_point(e, w->v_bus_v, m->omega);
        e->erpm_meas = erpm;
        pt_esc_step(e, dt, &eo[i]);
        float sign = e->reverse ? -1.0f : 1.0f;
        drive[i] = eo[i].duty * sign;
    }

    /* 3. Алгебра шины */
    pt_battery* bat = &w->bat;
    float r_s = pt_battery_r0_pack(bat, bat->soc, bat->temp_c) + d->battery.r_harness_ohm;
    float v_src = pt_battery_ocv(bat, bat->soc) - bat->v_rc1 - bat->v_rc2;
    float G = 0.0f, H = 0.0f;
    for (uint32_t i = 0; i < n; i++) {
        if (w->motor[i].current_a < 0.0f) continue; /* торможение не возвращает энергию */
        float D = drive[i];
        float ke = w_motor_kt(&d->motor[i]);
        float r_eq = w_motor_r_eq(&d->motor[i], w->motor[i].t_winding_c);
        if (!(r_eq > 1.0e-6f)) r_eq = 1.0e-6f;
        float rds = d->esc[i].rds_on_ohm;
        float denom = r_eq + D * D * rds;
        if (!(denom > 1.0e-6f)) denom = 1.0e-6f;
        G += (D * D) / denom;
        H += (D * ke * w->motor[i].omega) / denom;
    }
    float i_idle = d->idle_current_a;
    float v_bus = (v_src + r_s * (H - i_idle)) / (1.0f + r_s * G);
    if (!(v_bus >= 0.0f)) v_bus = 0.0f;
    if (v_bus > 400.0f) v_bus = 400.0f;

    /* 4. Моторы, пропеллеры, механика */
    float i_bat = i_idle;
    float ibus_motor[PT_MAX_MOTORS];
    pt_motor_out mo[PT_MAX_MOTORS];
    pt_prop_out po[PT_MAX_MOTORS];
    float omega_new[PT_MAX_MOTORS];
    memset(ibus_motor, 0, sizeof(ibus_motor));
    memset(mo, 0, sizeof(mo));
    memset(po, 0, sizeof(po));
    memset(omega_new, 0, sizeof(omega_new));

    for (uint32_t i = 0; i < PT_MAX_MOTORS; i++) omega_new[i] = w->motor[i].omega;

    for (uint32_t i = 0; i < n; i++) {
        pt_motor* m = &w->motor[i];
        float old_omega = m->omega;
        pt_motor_step(m, v_bus, drive[i], old_omega, dt, &mo[i]);
        float ibus = drive[i] * mo[i].current_a;
        if (ibus < 0.0f) ibus = 0.0f;
        ibus_motor[i] = ibus;
        i_bat += ibus;

        pt_prop_eval(&d->prop[i], old_omega, ci.v_ax_m_s[i], ci.v_inplane_frd[i],
                     rho, 1.0f, &po[i]);

        float J = d->prop[i].inertia_kgm2;
        if (!(J > 1.0e-12f)) J = d->motor[i].rotor_inertia_kgm2;
        if (!(J > 1.0e-12f)) J = 1.0e-9f;
        float te = mo[i].torque_nm;
        float qp = po[i].torque_nm;
        float fric = d->motor[i].friction_nm;
        float sgn = old_omega > 0.0f ? 1.0f : (old_omega < 0.0f ? -1.0f : 0.0f);
        float om = old_omega + dt * (te - qp - fric * sgn) / J;
        om = om / (1.0f + dt * d->motor[i].viscous_nm_s / J);
        if (mt_fabsf(om) < 2.0f && mt_fabsf(te - qp) < fric) om = 0.0f;
        om = mt_clampf(om, -PT_OMEGA_MAX, PT_OMEGA_MAX);
        omega_new[i] = om;
    }
    for (uint32_t i = 0; i < n; i++) {
        w->motor[i].omega = omega_new[i];
    }

    /* 5. ESC потери и тепло */
    for (uint32_t i = 0; i < n; i++) {
        pt_esc* e = &w->esc[i];
        float ib = ibus_motor[i];
        float loss = ib * ib * e->desc.rds_on_ohm +
                     e->desc.sw_loss_w_per_khz_a * (float)e->desc.pwm_khz * v_bus * ib;
        if (!(loss >= 0.0f)) loss = 0.0f;
        e->loss_w = loss;
        float c_e = e->desc.thermal_c_j_per_k > 1.0e-9f ? e->desc.thermal_c_j_per_k : 1.0f;
        float r_flow = e->desc.thermal_r_k_per_w > 1.0e-9f ? e->desc.thermal_r_k_per_w : 1.0f;
        float r_stat = e->desc.thermal_r_static_k_per_w > 1.0e-9f
                           ? e->desc.thermal_r_static_k_per_w
                           : 1.0f;
        float wf = mt_saturate(mt_fabsf(w->motor[i].omega) / 200.0f);
        float r_th = mt_lerp(r_stat, r_flow, wf);
        float d_t = (loss - (e->temp_c - ambient) / r_th) / c_e * dt;
        e->temp_c = mt_clampf(e->temp_c + d_t, -50.0f, 250.0f);
    }

    /* 6. Батарея */
    pt_battery_out bo;
    pt_battery_step(bat, i_bat, dt, &bo);
    w->v_bus_v = bo.v_terminal_v;
    w->ibat_a = bo.i_a;

    /* 7. Сборка выхода */
    pt_out o;
    memset(&o, 0, sizeof(o));
    o.tick = w->tick;
    uint32_t flags = 0u;
    int all_armed = 1;
    int any_running = 0, any_desync = 0, any_signal_lost = 0, any_telem = 0, any_stall = 0;
    float yaw = 0.0f;
    for (uint32_t i = 0; i < PT_MAX_MOTORS; i++) {
        if (i >= n) {
            all_armed = 0;
            continue;
        }
        pt_motor* m = &w->motor[i];
        pt_esc* e = &w->esc[i];
        float pp = (float)(d->motor[i].pole_pairs ? d->motor[i].pole_pairs : 1u);
        o.rpm[i] = m->omega * 60.0f / PT_TWO_PI_F;
        o.erpm[i] = m->omega * pp * 60.0f / PT_TWO_PI_F;
        o.thrust_n[i] = po[i].thrust_n;
        o.prop_torque_nm[i] = po[i].torque_nm;
        o.motor_torque_nm[i] = mo[i].torque_nm;
        o.current_a[i] = ibus_motor[i];
        o.duty[i] = e->duty_applied;
        o.motor_temp_c[i] = mo[i].t_winding_c;
        o.bell_temp_c[i] = mo[i].t_bell_c;
        o.esc_temp_c[i] = e->temp_c;
        o.demag_metric[i] = e->demag_metric;
        o.esc_state[i] = e->state;
        o.esc_fault[i] = e->fault;
        o.esc_telem_frame[i] = e->telemetry_frame16;

        if (!e->armed) all_armed = 0;
        if (e->state == PT_ESC_ST_STARTUP || e->state == PT_ESC_ST_RUN) any_running = 1;
        if (e->state == PT_ESC_ST_DESYNC) any_desync = 1;
        if (e->state == PT_ESC_ST_SIGNAL_LOST) any_signal_lost = 1;
        if (e->fault == PT_FAULT_STALL) any_stall = 1;
        if (e->telemetry_frame16 != 0u) any_telem = 1;
        o.esc_faults_packed |= ((uint32_t)(e->fault & 0x0Fu)) << (4u * i);
        yaw += d->spin_dir[i] * po[i].torque_nm;
    }
    o.vbat_v = bo.v_terminal_v;
    o.ibat_a = bo.i_a;
    o.power_w = bo.p_w;
    o.soc = bo.soc;
    o.cell_v_min = bo.cell_v_min;
    o.cell_temp_c = bo.temp_c;
    o.energy_used_wh = bo.energy_used_wh;
    if (bo.flags & (uint32_t)PT_BAT_FLAG_CUTOFF) flags |= PT_OUT_FLAG_BAT_CUTOFF;

    pt_gyro_torque(w, &ci, o.gyro_torque_nm);
    o.yaw_torque_nm = yaw;

    if (all_armed && n > 0u) flags |= PT_OUT_FLAG_ARMED;
    if (any_running) flags |= PT_OUT_FLAG_ANY_RUNNING;
    if (any_desync) flags |= PT_OUT_FLAG_ANY_DESYNC;
    if (any_signal_lost) flags |= PT_OUT_FLAG_SIGNAL_LOST;
    if (any_telem) flags |= PT_OUT_FLAG_TELEM_ACTIVE;
    if (any_stall) flags |= PT_OUT_FLAG_STALL;
    if (clamped) flags |= PT_OUT_FLAG_CLAMPED;
    o.flags = flags;
    o.err_count = err;

    w->err_count = err;
    w->out = o;
    *out = o;
    w->tick++;
}

/* ---------------- canonical hash ---------------- */
static void h_put_u8(uint8_t* p, size_t* n, uint8_t v) { p[(*n)++] = v; }
static void h_put_u16(uint8_t* p, size_t* n, uint16_t v) {
    p[(*n)++] = (uint8_t)(v & 0xFFu);
    p[(*n)++] = (uint8_t)((v >> 8) & 0xFFu);
}
static void h_put_u32(uint8_t* p, size_t* n, uint32_t v) {
    for (int i = 0; i < 4; i++) p[(*n)++] = (uint8_t)((v >> (8 * i)) & 0xFFu);
}
static void h_put_u64(uint8_t* p, size_t* n, uint64_t v) {
    for (int i = 0; i < 8; i++) p[(*n)++] = (uint8_t)((v >> (8 * i)) & 0xFFu);
}
static void h_put_f32(uint8_t* p, size_t* n, float v) {
    uint32_t u;
    memcpy(&u, &v, 4);
    h_put_u32(p, n, u);
}

uint64_t pt_hash(const pt_world* w) {
    if (!w || w->magic != PT_WORLD_MAGIC) return 0u;
    uint8_t buf[384];
    size_t n = 0;
    h_put_u64(buf, &n, (uint64_t)w->tick);
    h_put_f32(buf, &n, w->v_bus_v);
    h_put_f32(buf, &n, w->ibat_a);
    h_put_f32(buf, &n, w->bat.soc);
    h_put_f32(buf, &n, w->bat.v_rc1);
    h_put_f32(buf, &n, w->bat.v_rc2);
    h_put_f32(buf, &n, w->bat.temp_c);
    h_put_f32(buf, &n, w->bat.r_scale);
    h_put_f32(buf, &n, w->bat.ocv_hyst);
    for (uint32_t i = 0; i < PT_MAX_MOTORS; i++) {
        const pt_motor* m = &w->motor[i];
        h_put_f32(buf, &n, m->omega);
        h_put_f32(buf, &n, m->current_a);
        h_put_f32(buf, &n, m->t_winding_c);
        h_put_f32(buf, &n, m->t_bell_c);
        const pt_esc* e = &w->esc[i];
        h_put_u8(buf, &n, e->state);
        h_put_u8(buf, &n, e->armed);
        h_put_u8(buf, &n, e->fault);
        h_put_u8(buf, &n, e->reverse);
        h_put_u16(buf, &n, e->throttle_cmd);
        h_put_f32(buf, &n, e->duty_applied);
        h_put_u32(buf, &n, e->dither_acc);
        h_put_f32(buf, &n, e->t_state_s);
        h_put_f32(buf, &n, e->t_since_frame_s);
        h_put_f32(buf, &n, e->t_arm_zero_s);
        h_put_u8(buf, &n, e->startup_attempts);
        h_put_u8(buf, &n, e->desync_count);
        h_put_f32(buf, &n, e->demag_metric);
        h_put_u8(buf, &n, e->demag_cut);
        h_put_f32(buf, &n, e->temp_c);
        h_put_u16(buf, &n, e->telemetry_field12);
    }
    return mt_xxh64(buf, n, 0u);
}
