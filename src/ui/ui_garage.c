/* ui_garage.c — garage assembly model, compatibility checks, preset JSON. */
#include "ui_internal.h"
#include "mt_api/core_math.h"

#include <string.h>
#include <limits.h>

#define UI_PI_F 3.14159265358979f
#define UI_G_F 9.80665f

static void ui_garage_err(char *err, size_t cap, const char *msg) {
    size_t n;
    if (!err || cap == 0u)
        return;
    n = strlen(msg);
    if (n >= cap)
        n = cap - 1u;
    memcpy(err, msg, n);
    err[n] = '\0';
}

static void ui_copy_str(char *dst, size_t cap, const char *src) {
    size_t n;
    if (!dst || cap == 0u)
        return;
    if (!src) {
        dst[0] = '\0';
        return;
    }
    n = strlen(src);
    if (n >= cap)
        n = cap - 1u;
    memcpy(dst, src, n);
    dst[n] = '\0';
}

ui_result ui_garage_resolve(const ui_parts_catalog *cat, const ui_garage_assembly *a,
                            ui_drone_preset *out_ids) {
    if (!cat || !a || !out_ids)
        return UI_ERR_INVALID;
    if (cat->struct_size != (uint32_t)sizeof(ui_parts_catalog))
        return UI_ERR_INVALID;
    if (a->struct_size != (uint32_t)sizeof(ui_garage_assembly))
        return UI_ERR_INVALID;
    if (out_ids->struct_size != 0u && out_ids->struct_size != (uint32_t)sizeof(ui_drone_preset))
        return UI_ERR_INVALID;
    {
        char keep_id[UI_PART_ID_CAP];
        char keep_name[UI_PART_NAME_CAP];
        uint32_t keep_hint = out_ids->level_hint;
        uint32_t keep_flags = out_ids->flags;
        ui_copy_str(keep_id, sizeof(keep_id), out_ids->id);
        ui_copy_str(keep_name, sizeof(keep_name), out_ids->name);
        memset(out_ids, 0, sizeof(*out_ids));
        out_ids->struct_size = (uint32_t)sizeof(ui_drone_preset);
        ui_copy_str(out_ids->id, sizeof(out_ids->id), keep_id);
        ui_copy_str(out_ids->name, sizeof(out_ids->name), a->name[0] ? a->name : keep_name);
        out_ids->level_hint = keep_hint;
        out_ids->flags = keep_flags;
    }
    if (a->frame != (uint16_t)UI_PART_NONE) {
        if (!cat->frames || a->frame >= cat->frame_count)
            return UI_ERR_INVALID;
        ui_copy_str(out_ids->frame, sizeof(out_ids->frame), cat->frames[a->frame].id);
    }
    if (a->motor != (uint16_t)UI_PART_NONE) {
        if (!cat->motors || a->motor >= cat->motor_count)
            return UI_ERR_INVALID;
        ui_copy_str(out_ids->motor, sizeof(out_ids->motor), cat->motors[a->motor].id);
    }
    if (a->prop != (uint16_t)UI_PART_NONE) {
        if (!cat->props || a->prop >= cat->prop_count)
            return UI_ERR_INVALID;
        ui_copy_str(out_ids->prop, sizeof(out_ids->prop), cat->props[a->prop].id);
    }
    if (a->battery != (uint16_t)UI_PART_NONE) {
        if (!cat->batteries || a->battery >= cat->battery_count)
            return UI_ERR_INVALID;
        ui_copy_str(out_ids->battery, sizeof(out_ids->battery), cat->batteries[a->battery].id);
    }
    if (a->esc != (uint16_t)UI_PART_NONE) {
        if (!cat->escs || a->esc >= cat->esc_count)
            return UI_ERR_INVALID;
        ui_copy_str(out_ids->esc, sizeof(out_ids->esc), cat->escs[a->esc].id);
    }
    if (a->camera != (uint16_t)UI_PART_NONE) {
        if (!cat->cameras || a->camera >= cat->camera_count)
            return UI_ERR_INVALID;
        ui_copy_str(out_ids->camera, sizeof(out_ids->camera), cat->cameras[a->camera].id);
    }
    if (a->vtx != (uint16_t)UI_PART_NONE) {
        if (!cat->vtxs || a->vtx >= cat->vtx_count)
            return UI_ERR_INVALID;
        ui_copy_str(out_ids->vtx, sizeof(out_ids->vtx), cat->vtxs[a->vtx].id);
    }
    if (a->antenna != (uint16_t)UI_PART_NONE) {
        if (!cat->antennas || a->antenna >= cat->antenna_count)
            return UI_ERR_INVALID;
        ui_copy_str(out_ids->antenna, sizeof(out_ids->antenna), cat->antennas[a->antenna].id);
    }
    return UI_OK;
}

ui_result ui_garage_from_preset(const ui_parts_catalog *cat, const ui_drone_preset *p,
                                ui_garage_assembly *out) {
    char tmp[512];
    uint32_t n, i;
    if (!cat || !p || !out)
        return UI_ERR_INVALID;
    if (cat->struct_size != (uint32_t)sizeof(ui_parts_catalog))
        return UI_ERR_INVALID;
    if (p->struct_size != (uint32_t)sizeof(ui_drone_preset))
        return UI_ERR_INVALID;
    if (out->struct_size != 0u && out->struct_size != (uint32_t)sizeof(ui_garage_assembly))
        return UI_ERR_INVALID;
    memset(out, 0, sizeof(*out));
    out->struct_size = (uint32_t)sizeof(ui_garage_assembly);
    ui_copy_str(out->name, sizeof(out->name), p->name);
    out->frame = out->motor = out->prop = out->battery = out->esc = out->camera = out->vtx =
        out->antenna = (uint16_t)UI_PART_NONE;
    /* resolve each part by scanning catalog ids */
#define UI_RESOLVE_PART(field, arr, count, outfield)                                               \
    do {                                                                                           \
        if (p->field[0] != '\0') {                                                                 \
            int found = -1;                                                                        \
            for (i = 0u; i < (count); i++) {                                                       \
                if ((arr) && strcmp((arr)[i].id, p->field) == 0) {                                 \
                    found = (int)i;                                                                \
                    break;                                                                         \
                }                                                                                  \
            }                                                                                      \
            if (found < 0)                                                                         \
                return UI_ERR_CONFIG;                                                              \
            out->outfield = (uint16_t)found;                                                       \
        }                                                                                          \
    } while (0)
    UI_RESOLVE_PART(frame, cat->frames, cat->frame_count, frame);
    UI_RESOLVE_PART(motor, cat->motors, cat->motor_count, motor);
    UI_RESOLVE_PART(prop, cat->props, cat->prop_count, prop);
    UI_RESOLVE_PART(battery, cat->batteries, cat->battery_count, battery);
    UI_RESOLVE_PART(esc, cat->escs, cat->esc_count, esc);
    UI_RESOLVE_PART(camera, cat->cameras, cat->camera_count, camera);
    UI_RESOLVE_PART(vtx, cat->vtxs, cat->vtx_count, vtx);
    UI_RESOLVE_PART(antenna, cat->antennas, cat->antenna_count, antenna);
#undef UI_RESOLVE_PART
    (void)tmp;
    (void)n;
    return UI_OK;
}

static int16_t ui_margin_pct(float value, float limit, int lower_is_bad) {
    int32_t m;
    if (limit <= 0.0f)
        return 0;
    if (lower_is_bad)
        m = (int32_t)(100.0f * (value - limit) / limit + 0.5f);
    else
        m = (int32_t)(100.0f * (limit - value) / limit + 0.5f);
    if (m < -999)
        m = -999;
    if (m > 999)
        m = 999;
    return (int16_t)m;
}

typedef struct {
    ui_garage_metrics *m;
    ui_garage_report *r;
} ui_garage_ctx;

static void ui_issue(ui_garage_ctx *g, uint16_t check, uint8_t sev, float value, float limit,
                     uint32_t refs, int16_t margin) {
    ui_garage_issue *it;
    if (sev == UI_SEV_ERROR)
        g->m->check_errors++;
    else if (sev == UI_SEV_WARN)
        g->m->check_warnings++;
    if (!g->r || g->r->issue_count >= UI_GARAGE_MAX_ISSUES)
        return;
    it = &g->r->issues[g->r->issue_count++];
    memset(it, 0, sizeof(*it));
    it->check = check;
    it->severity = sev;
    it->value = value;
    it->limit = limit;
    it->refs = refs;
    it->margin_pct = margin;
}

ui_result ui_garage_eval(const ui_parts_catalog *cat, const ui_garage_assembly *a,
                         ui_garage_metrics *out_metrics, ui_garage_report *out_report) {
    ui_garage_ctx g;
    ui_garage_metrics zm;
    ui_garage_report zr;
    uint32_t missing = 0u;
    const ui_part_frame *fr;
    const ui_part_motor *mo;
    const ui_part_prop *pr;
    const ui_part_battery *ba;
    const ui_part_esc *es;
    const ui_part_camera *ca;
    const ui_part_vtx *vt;
    const ui_part_antenna *an;
    float m_comps, m_hw, m_dry, m_auw;
    float v_full_cell, v_nom_cell;
    float v_full, s_cells;
    float k_load = 0.66f;
    float n_rpm, n_rps;
    float d_m, area_disk;
    float t_max, p_shaft, p_in, p_in_total, i_peak_m, i_peak_total;
    float thrust_n, thrust_kgf, t_w, tau, tau_sqrt;
    float cap_ah, i_hover, i_mix, t_hover, t_mix;
    float disk, tip;
    float v_nom;
    float motor_temp, cell_temp, p_loss, p_cell;
    float frame_size, frame_max_prop;
    uint16_t frame_mount, esc_mount;
    uint8_t cells_s, cells_p, chem;

    if (!cat || !a || !out_metrics)
        return UI_ERR_INVALID;
    if (cat->struct_size != (uint32_t)sizeof(ui_parts_catalog))
        return UI_ERR_INVALID;
    if (a->struct_size != (uint32_t)sizeof(ui_garage_assembly))
        return UI_ERR_INVALID;

    memset(&zm, 0, sizeof(zm));
    zm.struct_size = (uint32_t)sizeof(zm);
    memset(&zr, 0, sizeof(zr));
    zr.struct_size = (uint32_t)sizeof(zr);
    g.m = &zm;
    g.r = &zr;

    if (a->frame == (uint16_t)UI_PART_NONE || !cat->frames || a->frame >= cat->frame_count)
        missing |= UI_REF_FRAME;
    if (a->motor == (uint16_t)UI_PART_NONE || !cat->motors || a->motor >= cat->motor_count)
        missing |= UI_REF_MOTOR;
    if (a->prop == (uint16_t)UI_PART_NONE || !cat->props || a->prop >= cat->prop_count)
        missing |= UI_REF_PROP;
    if (a->battery == (uint16_t)UI_PART_NONE || !cat->batteries || a->battery >= cat->battery_count)
        missing |= UI_REF_BATTERY;
    if (a->esc == (uint16_t)UI_PART_NONE || !cat->escs || a->esc >= cat->esc_count)
        missing |= UI_REF_ESC;
    if (a->camera == (uint16_t)UI_PART_NONE || !cat->cameras || a->camera >= cat->camera_count)
        missing |= UI_REF_CAMERA;
    if (a->vtx == (uint16_t)UI_PART_NONE || !cat->vtxs || a->vtx >= cat->vtx_count)
        missing |= UI_REF_VTX;
    if (a->antenna == (uint16_t)UI_PART_NONE || !cat->antennas || a->antenna >= cat->antenna_count)
        missing |= UI_REF_ANTENNA;
    if (missing != 0u) {
        ui_issue(&g, UI_CHK_PART_MISSING, UI_SEV_ERROR, 0.0f, 0.0f, missing, -100);
        zr.can_fly = 0u;
        *out_metrics = zm;
        if (out_report)
            *out_report = zr;
        return UI_OK;
    }

    fr = &cat->frames[a->frame];
    mo = &cat->motors[a->motor];
    pr = &cat->props[a->prop];
    ba = &cat->batteries[a->battery];
    es = &cat->escs[a->esc];
    ca = &cat->cameras[a->camera];
    vt = &cat->vtxs[a->vtx];
    an = &cat->antennas[a->antenna];

    m_comps = fr->mass_g + 4.0f * mo->mass_g + 4.0f * pr->mass_g + es->mass_g + ca->mass_g +
              vt->mass_g + an->mass_g;
    m_hw = 0.12f * m_comps;
    if (m_hw < 10.0f)
        m_hw = 10.0f;
    m_dry = m_comps + m_hw;
    m_auw = m_dry + ba->mass_g;
    if (m_auw <= 0.0f)
        m_auw = 1.0f;

    chem = ba->chemistry;
    if (chem == (uint8_t)UI_BATT_LIHV) {
        v_full_cell = 4.35f;
        v_nom_cell = 3.8f;
    } else if (chem == (uint8_t)UI_BATT_LIION) {
        v_full_cell = 4.2f;
        v_nom_cell = 3.6f;
    } else {
        v_full_cell = 4.2f;
        v_nom_cell = 3.7f;
    }
    cells_s = ba->cells_series ? ba->cells_series : 1u;
    cells_p = ba->cells_parallel ? ba->cells_parallel : 1u;
    s_cells = (float)cells_s;
    v_full = s_cells * v_full_cell;
    v_nom = s_cells * v_nom_cell;

    n_rpm = (float)mo->kv * v_full * k_load;
    n_rps = n_rpm / 60.0f;
    d_m = pr->diameter_in * 0.0254f;
    t_max = pr->ct_static * 1.225f * n_rps * n_rps * d_m * d_m * d_m * d_m;
    p_shaft = pr->cp_static * 1.225f * n_rps * n_rps * n_rps * d_m * d_m * d_m * d_m * d_m;
    {
        float eff = mo->peak_eff_pct > 0.0f ? mo->peak_eff_pct * 0.01f : 0.8f;
        p_in = p_shaft / eff;
    }
    p_in_total = 4.0f * p_in;
    i_peak_m = p_in / v_full + mo->i0_a;
    i_peak_total = 4.0f * i_peak_m;
    thrust_n = 4.0f * t_max;
    thrust_kgf = thrust_n / UI_G_F;
    t_w = thrust_kgf / (m_auw * 0.001f);
    if (t_w > 0.0f) {
        tau = mt_sqrt(1.0f / t_w);
        tau_sqrt = mt_sqrt(tau);
    } else {
        tau = 0.0f;
        tau_sqrt = 0.0f;
    }
    cap_ah = (float)ba->cap_mah * 0.001f * (float)cells_p;
    i_hover = 4.0f * (mo->i0_a + (i_peak_m - mo->i0_a) * tau * tau * tau);
    i_mix = 4.0f * (mo->i0_a + (i_peak_m - mo->i0_a) * 0.55f * 0.55f * 0.55f);
    t_hover = (i_hover > 0.0f) ? (60.0f * cap_ah / i_hover) : 0.0f;
    t_mix = (i_mix > 0.0f) ? (60.0f * cap_ah / i_mix) : 0.0f;
    area_disk = 4.0f * UI_PI_F * (d_m * 50.0f) * (d_m * 50.0f);
    disk = (area_disk > 0.0f) ? (m_auw / area_disk) : 0.0f;
    tip = UI_PI_F * d_m * n_rps;

    zm.dry_mass_g = m_dry;
    zm.auw_g = m_auw;
    zm.thrust_total_n = thrust_n;
    zm.thrust_total_kgf = thrust_kgf;
    zm.t_w = t_w;
    zm.hover_throttle = tau;
    zm.hover_current_a = i_hover;
    zm.peak_current_a = i_peak_total;
    zm.est_power_w = p_in_total;
    zm.power_hover_w = p_in_total * tau * tau_sqrt;
    zm.est_flight_cruise_min = t_hover;
    zm.est_flight_mixed_min = t_mix;
    zm.disk_loading_g_cm2 = disk;
    zm.battery_max_current_a = (float)ba->c_rate_max * cap_ah;
    zm.battery_burst_current_a = (float)ba->c_rate_burst * cap_ah;
    zm.motor_max_total_a = 4.0f * mo->max_current_a;
    zm.prop_tip_speed_m_s = tip;

    /* checks */
    if (pr->diameter_in > fr->max_prop_in) {
        ui_issue(&g, UI_CHK_FRAME_PROP_FIT, UI_SEV_ERROR, pr->diameter_in, fr->max_prop_in,
                 UI_REF_FRAME | UI_REF_PROP, ui_margin_pct(pr->diameter_in, fr->max_prop_in, 0));
    } else if (pr->diameter_in > fr->max_prop_in - 0.05f) {
        ui_issue(&g, UI_CHK_FRAME_PROP_FIT, UI_SEV_WARN, pr->diameter_in, fr->max_prop_in,
                 UI_REF_FRAME | UI_REF_PROP, ui_margin_pct(pr->diameter_in, fr->max_prop_in, 0));
    }
    frame_mount = fr->mount_mm_x10;
    esc_mount = es->mount_mm_x10;
    if (frame_mount != esc_mount) {
        ui_issue(&g, UI_CHK_MOUNT_MISMATCH, UI_SEV_ERROR, (float)frame_mount, (float)esc_mount,
                 UI_REF_FRAME | UI_REF_ESC, -100);
    }
    if (cells_s > es->max_cells) {
        ui_issue(&g, UI_CHK_ESC_VOLTAGE, UI_SEV_ERROR, s_cells, (float)es->max_cells, UI_REF_ESC,
                 ui_margin_pct(s_cells, (float)es->max_cells, 0));
    }
    {
        float erpm_full = (float)mo->kv * v_full * k_load;
        if (cells_s > mo->max_cells || erpm_full > 30000.0f) {
            float lim = (cells_s > mo->max_cells) ? (float)mo->max_cells : 30000.0f;
            float val = (cells_s > mo->max_cells) ? s_cells : erpm_full;
            ui_issue(&g, UI_CHK_MOTOR_VOLTAGE, UI_SEV_ERROR, val, lim, UI_REF_MOTOR,
                     ui_margin_pct(val, lim, 0));
        } else if (erpm_full > 28000.0f) {
            ui_issue(&g, UI_CHK_MOTOR_VOLTAGE, UI_SEV_WARN, erpm_full, 30000.0f, UI_REF_MOTOR,
                     ui_margin_pct(erpm_full, 30000.0f, 0));
        }
    }
    if (i_peak_total > zm.battery_burst_current_a) {
        ui_issue(&g, UI_CHK_BATTERY_CRATE, UI_SEV_ERROR, i_peak_total, zm.battery_burst_current_a,
                 UI_REF_BATTERY, ui_margin_pct(i_peak_total, zm.battery_burst_current_a, 0));
    } else if (i_peak_total > 0.8f * zm.battery_max_current_a) {
        ui_issue(&g, UI_CHK_CRATE_MARGIN, UI_SEV_WARN, i_peak_total,
                 0.8f * zm.battery_max_current_a, UI_REF_BATTERY,
                 ui_margin_pct(i_peak_total, zm.battery_max_current_a, 0));
    }
    if (i_peak_m > 1.2f * (float)es->continuous_a) {
        float lim = 1.2f * (float)es->continuous_a;
        ui_issue(&g, UI_CHK_ESC_CURRENT, UI_SEV_ERROR, i_peak_m, lim, UI_REF_ESC | UI_REF_MOTOR,
                 ui_margin_pct(i_peak_m, lim, 0));
    } else if (i_peak_m > (float)es->continuous_a) {
        ui_issue(&g, UI_CHK_ESC_CURRENT, UI_SEV_WARN, i_peak_m, (float)es->continuous_a,
                 UI_REF_ESC | UI_REF_MOTOR, ui_margin_pct(i_peak_m, (float)es->continuous_a, 0));
    }
    if (p_in > 1.25f * mo->max_power_w) {
        float lim = 1.25f * mo->max_power_w;
        ui_issue(&g, UI_CHK_PROP_MOTOR_LOAD, UI_SEV_ERROR, p_in, lim, UI_REF_MOTOR | UI_REF_PROP,
                 ui_margin_pct(p_in, lim, 0));
    } else if (p_in > mo->max_power_w) {
        ui_issue(&g, UI_CHK_PROP_MOTOR_LOAD, UI_SEV_WARN, p_in, mo->max_power_w,
                 UI_REF_MOTOR | UI_REF_PROP, ui_margin_pct(p_in, mo->max_power_w, 0));
    }
    if (t_w < 1.8f) {
        ui_issue(&g, UI_CHK_TW_MIN, UI_SEV_ERROR, t_w, 1.8f, UI_REF_MOTOR,
                 ui_margin_pct(t_w, 1.8f, 1));
    } else if (t_w < 2.5f) {
        ui_issue(&g, UI_CHK_TW_LOW, UI_SEV_WARN, t_w, 2.5f, UI_REF_MOTOR,
                 ui_margin_pct(t_w, 2.5f, 1));
    }
    if (cells_s < vt->min_cells || cells_s > vt->max_cells) {
        ui_issue(&g, UI_CHK_VTX_CELLS, UI_SEV_ERROR, s_cells,
                 (cells_s < vt->min_cells) ? (float)vt->min_cells : (float)vt->max_cells,
                 UI_REF_VTX, -100);
    }
    {
        float i_sus = i_mix * 0.25f;
        p_loss = 1.5f * i_sus * i_sus * mo->r_phase_ohm;
        motor_temp = 25.0f + p_loss * mo->r_th_k_per_w;
        if (motor_temp > 110.0f) {
            ui_issue(&g, UI_CHK_MOTOR_TEMP, UI_SEV_WARN, motor_temp, 110.0f, UI_REF_MOTOR,
                     ui_margin_pct(motor_temp, 110.0f, 0));
        }
        p_cell = (i_mix * i_mix * ba->r_pack_mohm * 0.001f) / s_cells;
        cell_temp = 25.0f + p_cell * ba->r_th_cell_k_per_w;
        if (cell_temp > 55.0f) {
            ui_issue(&g, UI_CHK_BATTERY_TEMP, UI_SEV_WARN, cell_temp, 55.0f, UI_REF_BATTERY,
                     ui_margin_pct(cell_temp, 55.0f, 0));
        }
    }
    if (disk > 1.2f) {
        ui_issue(&g, UI_CHK_DISK_LOADING, UI_SEV_WARN, disk, 1.2f, UI_REF_FRAME | UI_REF_PROP,
                 ui_margin_pct(disk, 1.2f, 0));
    }
    if (tip > 220.0f) {
        ui_issue(&g, UI_CHK_PROP_TIP_MACH, UI_SEV_WARN, tip, 220.0f, UI_REF_PROP | UI_REF_MOTOR,
                 ui_margin_pct(tip, 220.0f, 0));
    }
    if (t_mix < 1.5f) {
        ui_issue(&g, UI_CHK_FLIGHT_SHORT, UI_SEV_WARN, t_mix, 1.5f, UI_REF_BATTERY,
                 ui_margin_pct(t_mix, 1.5f, 1));
    }
    frame_size = fr->size_in > 0.0f ? fr->size_in : 5.0f;
    frame_max_prop = 130.0f * frame_size;
    if (m_auw > frame_max_prop) {
        ui_issue(&g, UI_CHK_IO_OVERHEAD, UI_SEV_WARN, m_auw, frame_max_prop, UI_REF_FRAME,
                 ui_margin_pct(m_auw, frame_max_prop, 0));
    }
    zr.can_fly = (zm.check_errors == 0u) ? 1u : 0u;
    *out_metrics = zm;
    if (out_report)
        *out_report = zr;
    (void)v_nom;
    return UI_OK;
}

/* ------------------------------------------------------------------ cp_desc */

static float ui_cp_kt(float kv) {
    if (kv <= 0.0f)
        return 0.005f;
    return 60.0f / (2.0f * UI_PI_F * kv);
}

ui_result ui_garage_to_cp_desc(const ui_parts_catalog *cat, const ui_garage_assembly *a,
                               cp_desc *out, char *err, size_t err_cap) {
    ui_garage_metrics m;
    ui_garage_report r;
    ui_result res;
    const ui_part_frame *fr;
    const ui_part_motor *mo;
    const ui_part_prop *pr;
    const ui_part_battery *ba;
    uint32_t i;
    float arm_xy, arm_len, l_m, h_m, m_auw_kg;
    if (err && err_cap)
        err[0] = '\0';
    if (!cat || !a || !out) {
        ui_garage_err(err, err_cap, "NULL argument");
        return UI_ERR_INVALID;
    }
    res = ui_garage_eval(cat, a, &m, &r);
    if (res != UI_OK)
        return res;
    if (!r.can_fly) {
        ui_garage_err(err, err_cap, "build is not airworthy");
        return UI_ERR_INVALID;
    }
    fr = &cat->frames[a->frame];
    mo = &cat->motors[a->motor];
    pr = &cat->props[a->prop];
    ba = &cat->batteries[a->battery];
    memset(out, 0, sizeof(*out));
    out->struct_size = (uint32_t)sizeof(cp_desc);
    out->abi_version = CP_API_VERSION;
    out->master_seed = 1u;

    arm_len = 0.5f * fr->size_in * 0.0254f;
    arm_xy = arm_len * 1.28f; /* matches the canonical 5" quad geometry */
    out->body.arm_pos_m[0][0] = arm_xy;
    out->body.arm_pos_m[0][1] = arm_xy;
    out->body.arm_pos_m[0][2] = 0.0f;
    out->body.arm_pos_m[1][0] = -arm_xy;
    out->body.arm_pos_m[1][1] = -arm_xy;
    out->body.arm_pos_m[1][2] = 0.0f;
    out->body.arm_pos_m[2][0] = arm_xy;
    out->body.arm_pos_m[2][1] = -arm_xy;
    out->body.arm_pos_m[2][2] = 0.0f;
    out->body.arm_pos_m[3][0] = -arm_xy;
    out->body.arm_pos_m[3][1] = arm_xy;
    out->body.arm_pos_m[3][2] = 0.0f;
    out->body.thrust_axis[0] = 0.0f;
    out->body.thrust_axis[1] = 0.0f;
    out->body.thrust_axis[2] = -1.0f;
    out->body.spin_dir[0] = 1.0f;
    out->body.spin_dir[1] = -1.0f;
    out->body.spin_dir[2] = 1.0f;
    out->body.spin_dir[3] = -1.0f;
    out->body.dry_mass_kg = m.dry_mass_g * 0.001f;
    out->body.battery_mass_kg = ba->mass_g * 0.001f;
    l_m = fr->size_in * 0.0254f;
    h_m = (float)fr->stack_mm_x10 * 0.0001f;
    m_auw_kg = m.auw_g * 0.001f;
    out->body.inertia_kgm2[0] = m_auw_kg * (l_m * l_m + h_m * h_m) / 12.0f;
    out->body.inertia_kgm2[1] = out->body.inertia_kgm2[0];
    out->body.inertia_kgm2[2] = m_auw_kg * l_m * l_m / 8.0f;
    if (out->body.inertia_kgm2[0] < 1.0e-4f)
        out->body.inertia_kgm2[0] = 1.0e-4f;
    if (out->body.inertia_kgm2[1] < 1.0e-4f)
        out->body.inertia_kgm2[1] = 1.0e-4f;
    if (out->body.inertia_kgm2[2] < 1.0e-4f)
        out->body.inertia_kgm2[2] = 1.0e-4f;
    out->body.drag_area_m2[0] = 0.012f;
    out->body.drag_area_m2[1] = 0.015f;
    out->body.drag_area_m2[2] = 0.024f;
    out->body.k_wash = 0.12f;
    out->body.k_interference = 0.18f;
    out->body.propwash_gain = 1.0f;
    out->body.vrs_gain = 0.25f;
    out->body.ground_effect_max = 1.35f;
    out->body.ground_h_min_frac = 0.75f;
    out->body.gravity_m_s2 = UI_G_F;
    out->body.rho_kg_m3 = 1.225f;
    out->body.ground_y_m = 0.0f;
    out->body.max_speed_m_s = 60.0f;
    out->body.max_rate_rad_s = 40.0f;
    out->body.body_radius_m = 0.085f;
    out->body.body_half_len_m = 0.050f;
    out->body.prop_radius_m = (pr->diameter_in * 0.0254f) * 0.5f;
    if (out->body.prop_radius_m < 0.02f)
        out->body.prop_radius_m = 0.02f;
    out->body.prop_hit_radius_m = out->body.prop_radius_m * 0.85f;
    out->body.collision_mask = CB_COL_STATIC | CB_COL_OBB | CB_COL_PROPS;
    out->body.crash_energy_j = 6.0f;
    out->body.prop_crash_energy_j = 1.5f;
    out->body.crash_time_s = 0.35f;
    out->body.contact_slop_m = 0.0005f;
    out->body.contact_baumgarte = 0.2f;
    out->body.contact_iterations = 8;
    out->body.auto_respawn = 1;

    out->powertrain.format_version = PT_API_VERSION;
    out->powertrain.motor_count = 4u;
    out->powertrain.profile = 0u;
    out->powertrain.flags = PT_DESC_FLAG_NONE;
    {
        pt_battery_desc *b = &out->powertrain.battery;
        float v_hi = 4.2f;
        float v_lo = 3.0f;
        if (ba->chemistry == (uint8_t)UI_BATT_LIHV) {
            v_hi = 4.35f;
            v_lo = 3.1f;
        } else if (ba->chemistry == (uint8_t)UI_BATT_LIION) {
            v_hi = 4.2f;
            v_lo = 2.5f;
        }
        b->chemistry = ba->chemistry <= 2u ? ba->chemistry : (uint8_t)PT_CHEM_LIPO;
        b->cells_series = ba->cells_series ? ba->cells_series : 1u;
        b->cells_parallel = ba->cells_parallel ? ba->cells_parallel : 1u;
        b->flags = 0u;
        b->cap_ah_cell = (float)ba->cap_mah * 0.001f;
        if (b->cap_ah_cell <= 0.0f)
            b->cap_ah_cell = 1.3f;
        for (i = 0u; i < PT_OCV_POINTS; i++) {
            float t = (float)i / (float)(PT_OCV_POINTS - 1u);
            b->ocv_v[i] = v_lo + (v_hi - v_lo) * t;
        }
        b->r0_ohm = 0.0022f;
        b->r1_ohm = 0.0012f;
        b->c1_f = 2.0f;
        b->r2_ohm = 0.0014f;
        b->c2_f = 25.0f;
        b->r_harness_ohm = 0.0012f;
        b->peukert_p = 1.03f;
        b->c_rate_max = (float)(ba->c_rate_max ? ba->c_rate_max : 100u);
        b->c_rate_burst = (float)(ba->c_rate_burst ? ba->c_rate_burst : ba->c_rate_max);
        b->v_cutoff_cell = v_lo;
        b->v_min_cell = (v_lo > 2.6f) ? 2.5f : 2.0f;
        b->mass_kg = ba->mass_g * 0.001f;
        if (b->mass_kg <= 0.0f)
            b->mass_kg = 0.2f;
        b->cp_j_per_kgk = 1000.0f;
        b->r_th_cell_k_per_w = ba->r_th_cell_k_per_w > 0.0f ? ba->r_th_cell_k_per_w : 1.2f;
        b->temp_init_c = 25.0f;
        b->temp_max_c = 70.0f;
        b->deg_cycles = 0.0f;
        b->deg_rate = 0.0f;
        b->ocv_hyst_v = 0.004f;
        b->temp_coeff_r = 0.0f;
        b->e_act_r_j_per_mol = 20000.0f;
    }
    for (i = 0u; i < PT_MAX_MOTORS; i++) {
        pt_motor_desc *md = &out->powertrain.motor[i];
        pt_prop_desc *pd = &out->powertrain.prop[i];
        pt_esc_desc *ed = &out->powertrain.esc[i];
        md->kv = (float)mo->kv;
        md->r_phase_ohm = mo->r_phase_ohm > 0.0f ? mo->r_phase_ohm : 0.075f;
        md->l_phase_h = mo->l_phase_h > 0.0f ? mo->l_phase_h : 15.0e-6f;
        md->rotor_inertia_kgm2 = 2.2e-6f;
        md->kt = ui_cp_kt((float)mo->kv);
        md->viscous_nm_s = 5.0e-7f;
        md->friction_nm = 4.0e-4f;
        md->cogging_nm = 1.5e-3f;
        md->pole_pairs = mo->pole_pairs ? mo->pole_pairs : 7u;
        md->k_hyst_w_per_hz = 1.5e-3f;
        md->k_eddy_w_per_hz2 = 5.0e-7f;
        md->k_arm = 4.0e-4f;
        md->c_winding_j_k = 4.5f;
        md->c_bell_j_k = 7.0f;
        md->r_winding_bell_k_w = 0.8f;
        md->r_bell_amb_k_w = 1.4f;
        md->r_bell_amb_static_k_w = 3.2f;
        md->temp_max_c = 130.0f;
        md->temp_init_c = 25.0f;
        md->magnet_derate_per_k = 0.0015f;
        md->copper_alpha_per_k = 0.00393f;

        pd->diameter_m = pr->diameter_in * 0.0254f;
        pd->pitch_m = pr->pitch_in * 0.0254f;
        pd->blades = pr->blades ? pr->blades : 3u;
        pd->mass_kg = pr->mass_g * 0.001f;
        pd->inertia_kgm2 = 8.5e-6f;
        pd->gyro_inertia_kgm2 = 8.5e-6f;
        pd->ct[0] = pr->ct_static;
        pd->cp[0] = pr->cp_static;
        pd->ct_reverse_scale = 0.65f;
        pd->cp_reverse_scale = 0.75f;
        pd->j_min = -0.6f;
        pd->j_max = 0.75f;
        pd->k_inplane = 0.35f;
        pd->k_incidence = 0.08f;
        pd->c_h = 0.10f;

        ed->pwm_khz = 48u;
        ed->timing = 3u;
        ed->demag = 1u;
        ed->direction = 0u;
        ed->dither = 1u;
        ed->brake_on_stop = 0u;
        ed->bidirectional_telemetry = 0u;
        ed->edt_enable = 0u;
        ed->edt_div = 4u;
        ed->startup_duty_min = 0.08f;
        ed->startup_duty_max = 0.22f;
        ed->startup_ramp_s = 0.08f;
        ed->rpm_power_slope = 9.0f;
        ed->brake_strength = 1.0f;
        ed->temp_prot_c = 0.0f;
        ed->dshot_timeout_ms = 250.0f;
        ed->arm_time_ms = 300.0f;
        ed->idle_duty = 0.005f;
        ed->rds_on_ohm = 0.006f;
        ed->sw_loss_w_per_khz_a = 7.5e-5f;
        ed->max_erpm = 250000.0f;
        ed->thermal_c_j_per_k = 1.5f;
        ed->thermal_r_k_per_w = 6.0f;
        ed->thermal_r_static_k_per_w = 18.0f;
        ed->temp_init_c = 25.0f;
        ed->v_brownout_v = 3.0f;

        out->powertrain.spin_dir[i] = out->body.spin_dir[i];
        out->powertrain.arm_pos_m[i][0] = out->body.arm_pos_m[i][0];
        out->powertrain.arm_pos_m[i][1] = out->body.arm_pos_m[i][1];
        out->powertrain.arm_pos_m[i][2] = out->body.arm_pos_m[i][2];
    }
    out->powertrain.ambient_c = 25.0f;
    out->powertrain.air_rho_kg_m3 = 1.225f;
    out->powertrain.idle_current_a = 0.3f;
    out->powertrain.dt_override_s = 0.0f;
    return UI_OK;
}

/* ------------------------------------------------------------------ JSON */

static void ui_skip_ws(const char *s, size_t len, size_t *p) {
    while (*p < len) {
        char c = s[*p];
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r')
            (*p)++;
        else
            break;
    }
}

static int ui_parse_string(const char *s, size_t len, size_t *p, char *out, size_t cap) {
    size_t o = 0u;
    ui_skip_ws(s, len, p);
    if (*p >= len || s[*p] != '"')
        return 0;
    (*p)++;
    while (*p < len) {
        char c = s[*p];
        (*p)++;
        if (c == '"') {
            if (cap > 0u)
                out[o < cap ? o : cap - 1u] = '\0';
            return 1;
        }
        if (c == '\\') {
            if (*p >= len)
                return 0;
            c = s[*p];
            (*p)++;
            switch (c) {
            case '"':
                c = '"';
                break;
            case '\\':
                c = '\\';
                break;
            case '/':
                c = '/';
                break;
            case 'n':
                c = '\n';
                break;
            case 'r':
                c = '\r';
                break;
            case 't':
                c = '\t';
                break;
            case 'b':
                c = '\b';
                break;
            case 'f':
                c = '\f';
                break;
            case 'u': {
                uint32_t cp = 0u;
                int k;
                if (*p + 4u > len)
                    return 0;
                for (k = 0; k < 4; k++) {
                    char h = s[*p + (size_t)k];
                    cp <<= 4;
                    if (h >= '0' && h <= '9')
                        cp |= (uint32_t)(h - '0');
                    else if (h >= 'a' && h <= 'f')
                        cp |= (uint32_t)(h - 'a' + 10);
                    else if (h >= 'A' && h <= 'F')
                        cp |= (uint32_t)(h - 'A' + 10);
                    else
                        return 0;
                }
                *p += 4u;
                if (cap > 0u && o + 1u < cap) {
                    if (cp < 0x80u) {
                        out[o++] = (char)cp;
                    } else if (cp < 0x800u) {
                        if (o + 2u < cap) {
                            out[o++] = (char)(0xC0u | (cp >> 6));
                            out[o++] = (char)(0x80u | (cp & 0x3Fu));
                        }
                    } else if (o + 3u < cap) {
                        out[o++] = (char)(0xE0u | (cp >> 12));
                        out[o++] = (char)(0x80u | ((cp >> 6) & 0x3Fu));
                        out[o++] = (char)(0x80u | (cp & 0x3Fu));
                    }
                }
                continue;
            }
            default:
                return 0;
            }
        }
        if (cap > 0u) {
            if (o + 1u < cap)
                out[o] = c;
            o++;
        }
    }
    return 0;
}

static int ui_parse_int(const char *s, size_t len, size_t *p, int32_t *out) {
    int neg = 0;
    int64_t v = 0;
    int digits = 0;
    ui_skip_ws(s, len, p);
    if (*p < len && s[*p] == '-') {
        neg = 1;
        (*p)++;
    }
    while (*p < len && s[*p] >= '0' && s[*p] <= '9') {
        v = v * 10 + (int64_t)(s[*p] - '0');
        if (v > 2147483647LL)
            return 0;
        (*p)++;
        digits++;
    }
    if (!digits)
        return 0;
    *out = neg ? (int32_t)-v : (int32_t)v;
    return 1;
}

static void ui_skip_value(const char *s, size_t len, size_t *p) {
    int depth = 0;
    int in_str = 0;
    ui_skip_ws(s, len, p);
    if (*p >= len)
        return;
    if (s[*p] == '"') {
        size_t q = *p;
        char tmp[2];
        (void)ui_parse_string(s, len, &q, tmp, 0u);
        *p = q;
        return;
    }
    if (s[*p] == '{' || s[*p] == '[') {
        char open = s[*p];
        char close = (open == '{') ? '}' : ']';
        while (*p < len) {
            char c = s[*p];
            (*p)++;
            if (in_str) {
                if (c == '\\' && *p < len)
                    (*p)++;
                else if (c == '"')
                    in_str = 0;
            } else if (c == '"')
                in_str = 1;
            else if (c == open)
                depth++;
            else if (c == close) {
                depth--;
                if (depth <= 0)
                    break;
            }
        }
        return;
    }
    while (*p < len) {
        char c = s[*p];
        if (c == ',' || c == '}' || c == ']' || c == ' ' || c == '\n' || c == '\r' || c == '\t')
            break;
        (*p)++;
    }
}

ui_result ui_preset_parse_json(const char *json, size_t len, ui_drone_preset *out, char *err,
                               size_t err_cap) {
    size_t p = 0u;
    int seen_id = 0, seen_name = 0, seen_version = 0;
    if (err && err_cap)
        err[0] = '\0';
    if (!json || !out) {
        ui_garage_err(err, err_cap, "NULL argument");
        return UI_ERR_INVALID;
    }
    if (out->struct_size != 0u && out->struct_size != (uint32_t)sizeof(ui_drone_preset)) {
        ui_garage_err(err, err_cap, "struct_size mismatch");
        return UI_ERR_INVALID;
    }
    memset(out, 0, sizeof(*out));
    out->struct_size = (uint32_t)sizeof(ui_drone_preset);
    ui_skip_ws(json, len, &p);
    if (p >= len || json[p] != '{') {
        ui_garage_err(err, err_cap, "expected JSON object");
        return UI_ERR_CONFIG;
    }
    p++;
    for (;;) {
        char key[48];
        ui_skip_ws(json, len, &p);
        if (p < len && json[p] == '}') {
            p++;
            break;
        }
        if (!ui_parse_string(json, len, &p, key, sizeof(key))) {
            ui_garage_err(err, err_cap, "expected key");
            return UI_ERR_CONFIG;
        }
        ui_skip_ws(json, len, &p);
        if (p >= len || json[p] != ':') {
            ui_garage_err(err, err_cap, "expected ':'");
            return UI_ERR_CONFIG;
        }
        p++;
        if (strcmp(key, "format_version") == 0) {
            int32_t v = 0;
            if (!ui_parse_int(json, len, &p, &v)) {
                ui_garage_err(err, err_cap, "bad format_version");
                return UI_ERR_CONFIG;
            }
            if (v != 1) {
                ui_garage_err(err, err_cap, "unsupported format_version");
                return UI_ERR_CONFIG;
            }
            seen_version = 1;
        } else if (strcmp(key, "id") == 0) {
            seen_id = ui_parse_string(json, len, &p, out->id, sizeof(out->id)) ? 1 : seen_id;
            if (!seen_id) {
                ui_garage_err(err, err_cap, "bad id");
                return UI_ERR_CONFIG;
            }
        } else if (strcmp(key, "name") == 0) {
            seen_name =
                ui_parse_string(json, len, &p, out->name, sizeof(out->name)) ? 1 : seen_name;
            if (!seen_name) {
                ui_garage_err(err, err_cap, "bad name");
                return UI_ERR_CONFIG;
            }
        } else if (strcmp(key, "frame") == 0) {
            if (!ui_parse_string(json, len, &p, out->frame, sizeof(out->frame))) {
                ui_garage_err(err, err_cap, "bad frame");
                return UI_ERR_CONFIG;
            }
        } else if (strcmp(key, "motor") == 0) {
            if (!ui_parse_string(json, len, &p, out->motor, sizeof(out->motor))) {
                ui_garage_err(err, err_cap, "bad motor");
                return UI_ERR_CONFIG;
            }
        } else if (strcmp(key, "prop") == 0) {
            if (!ui_parse_string(json, len, &p, out->prop, sizeof(out->prop))) {
                ui_garage_err(err, err_cap, "bad prop");
                return UI_ERR_CONFIG;
            }
        } else if (strcmp(key, "battery") == 0) {
            if (!ui_parse_string(json, len, &p, out->battery, sizeof(out->battery))) {
                ui_garage_err(err, err_cap, "bad battery");
                return UI_ERR_CONFIG;
            }
        } else if (strcmp(key, "esc") == 0) {
            if (!ui_parse_string(json, len, &p, out->esc, sizeof(out->esc))) {
                ui_garage_err(err, err_cap, "bad esc");
                return UI_ERR_CONFIG;
            }
        } else if (strcmp(key, "camera") == 0) {
            if (!ui_parse_string(json, len, &p, out->camera, sizeof(out->camera))) {
                ui_garage_err(err, err_cap, "bad camera");
                return UI_ERR_CONFIG;
            }
        } else if (strcmp(key, "vtx") == 0) {
            if (!ui_parse_string(json, len, &p, out->vtx, sizeof(out->vtx))) {
                ui_garage_err(err, err_cap, "bad vtx");
                return UI_ERR_CONFIG;
            }
        } else if (strcmp(key, "antenna") == 0) {
            if (!ui_parse_string(json, len, &p, out->antenna, sizeof(out->antenna))) {
                ui_garage_err(err, err_cap, "bad antenna");
                return UI_ERR_CONFIG;
            }
        } else if (strcmp(key, "level_hint") == 0) {
            int32_t v = 0;
            if (!ui_parse_int(json, len, &p, &v) || v < 0) {
                ui_garage_err(err, err_cap, "bad level_hint");
                return UI_ERR_CONFIG;
            }
            out->level_hint = (uint32_t)v;
        } else if (strcmp(key, "flags") == 0) {
            ui_skip_ws(json, len, &p);
            if (p < len && json[p] == '[') {
                p++;
                for (;;) {
                    char fl[24];
                    ui_skip_ws(json, len, &p);
                    if (p < len && json[p] == ']') {
                        p++;
                        break;
                    }
                    if (!ui_parse_string(json, len, &p, fl, sizeof(fl))) {
                        ui_garage_err(err, err_cap, "bad flags");
                        return UI_ERR_CONFIG;
                    }
                    if (strcmp(fl, "builtin") == 0)
                        out->flags |= UI_PRESET_BUILTIN;
                    else if (strcmp(fl, "user") == 0)
                        out->flags |= UI_PRESET_USER;
                    ui_skip_ws(json, len, &p);
                    if (p < len && json[p] == ',') {
                        p++;
                        continue;
                    }
                    if (p < len && json[p] == ']') {
                        p++;
                        break;
                    }
                    ui_garage_err(err, err_cap, "bad flags array");
                    return UI_ERR_CONFIG;
                }
            } else {
                ui_garage_err(err, err_cap, "flags must be array");
                return UI_ERR_CONFIG;
            }
        } else {
            ui_skip_value(json, len, &p);
        }
        ui_skip_ws(json, len, &p);
        if (p < len && json[p] == ',') {
            p++;
            continue;
        }
        if (p < len && json[p] == '}') {
            p++;
            break;
        }
        ui_garage_err(err, err_cap, "expected ',' or '}'");
        return UI_ERR_CONFIG;
    }
    if (!seen_version) {
        ui_garage_err(err, err_cap, "missing format_version");
        return UI_ERR_CONFIG;
    }
    if (out->flags == 0u)
        out->flags = UI_PRESET_USER;
    if (!seen_id || out->id[0] == '\0') {
        ui_garage_err(err, err_cap, "missing id");
        return UI_ERR_CONFIG;
    }
    if (!seen_name || out->name[0] == '\0') {
        ui_garage_err(err, err_cap, "missing name");
        return UI_ERR_CONFIG;
    }
    if (out->frame[0] == '\0' || out->motor[0] == '\0' || out->prop[0] == '\0' ||
        out->battery[0] == '\0' || out->esc[0] == '\0' || out->camera[0] == '\0' ||
        out->vtx[0] == '\0' || out->antenna[0] == '\0') {
        ui_garage_err(err, err_cap, "missing part id");
        return UI_ERR_CONFIG;
    }
    return UI_OK;
}

static size_t ui_json_esc(char *buf, size_t cap, size_t pos, const char *s) {
    while (s && *s) {
        char c = *s++;
        if (c == '"' || c == '\\') {
            if (pos + 1u < cap)
                buf[pos] = '\\';
            pos++;
            if (pos + 1u < cap)
                buf[pos] = c;
            pos++;
        } else if ((unsigned char)c < 0x20u) {
            if (pos + 1u < cap)
                buf[pos] = ' ';
            pos++;
        } else {
            if (pos + 1u < cap)
                buf[pos] = c;
            pos++;
        }
    }
    return pos;
}

static size_t ui_json_put(char *buf, size_t cap, size_t pos, const char *s) {
    while (*s) {
        if (pos + 1u < cap)
            buf[pos] = *s;
        pos++;
        s++;
    }
    return pos;
}

ui_result ui_preset_write_json(const ui_drone_preset *p, char *json, size_t cap, size_t *out_len) {
    size_t pos = 0u;
    if (!p || !json || cap == 0u)
        return UI_ERR_INVALID;
    if (p->struct_size != (uint32_t)sizeof(ui_drone_preset))
        return UI_ERR_INVALID;
    pos = ui_json_put(json, cap, pos,
                      "{\n  \"format_version\": 1,\n  \"kind\": \"drone_preset\",\n  \"id\": \"");
    pos = ui_json_esc(json, cap, pos, p->id);
    pos = ui_json_put(json, cap, pos, "\",\n  \"name\": \"");
    pos = ui_json_esc(json, cap, pos, p->name);
    pos = ui_json_put(json, cap, pos, "\",\n  \"frame\": \"");
    pos = ui_json_esc(json, cap, pos, p->frame);
    pos = ui_json_put(json, cap, pos, "\",\n  \"motor\": \"");
    pos = ui_json_esc(json, cap, pos, p->motor);
    pos = ui_json_put(json, cap, pos, "\",\n  \"prop\": \"");
    pos = ui_json_esc(json, cap, pos, p->prop);
    pos = ui_json_put(json, cap, pos, "\",\n  \"battery\": \"");
    pos = ui_json_esc(json, cap, pos, p->battery);
    pos = ui_json_put(json, cap, pos, "\",\n  \"esc\": \"");
    pos = ui_json_esc(json, cap, pos, p->esc);
    pos = ui_json_put(json, cap, pos, "\",\n  \"camera\": \"");
    pos = ui_json_esc(json, cap, pos, p->camera);
    pos = ui_json_put(json, cap, pos, "\",\n  \"vtx\": \"");
    pos = ui_json_esc(json, cap, pos, p->vtx);
    pos = ui_json_put(json, cap, pos, "\",\n  \"antenna\": \"");
    pos = ui_json_esc(json, cap, pos, p->antenna);
    pos = ui_json_put(json, cap, pos, "\",\n  \"level_hint\": ");
    {
        char nb[24];
        (void)ui_fmt_int(nb, sizeof(nb), (int32_t)p->level_hint);
        pos = ui_json_put(json, cap, pos, nb);
    }
    pos = ui_json_put(json, cap, pos, ",\n  \"flags\": [");
    if ((p->flags & UI_PRESET_BUILTIN) && (p->flags & UI_PRESET_USER))
        pos = ui_json_put(json, cap, pos, "\"builtin\", \"user\"");
    else if (p->flags & UI_PRESET_BUILTIN)
        pos = ui_json_put(json, cap, pos, "\"builtin\"");
    else
        pos = ui_json_put(json, cap, pos, "\"user\"");
    pos = ui_json_put(json, cap, pos, "]\n}\n");
    if (out_len)
        *out_len = pos;
    if (pos + 1u > cap) {
        json[cap - 1u] = '\0';
        return UI_ERR_OVERFLOW;
    }
    json[pos] = '\0';
    return UI_OK;
}
