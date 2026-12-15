/* pt_esc.c — поведенческая модель Bluejay v0.21 (BLHeli_S rev 16.7):
 * приём DShot, FSM, скважность + дитеринг, телеметрия, защита по току/температуре.
 * Основа: bluejay_emulation.md §3–§8, report.md §5.1.
 */
#include "pt_internal.h"

#define ESC_F_START_HZ     120.0f
#define ESC_F_HANDOFF_HZ   500.0f
#define ESC_DESYNC_TIME_S  0.06f
#define ESC_FAULT_RETRY_S  1.0f

static float esc_throttle_x(const pt_esc* e) {
    return mt_saturate(mt_fabsf(e->throttle_norm));
}

static void esc_execute_cmd(pt_esc* e, uint16_t cmd) {
    switch (cmd) {
        case PT_CMD_SPIN_DIRECTION_1:
        case PT_CMD_SPIN_DIRECTION_NORMAL:
            if (e->desc.direction < PT_DIR_BIDIR) e->desc.direction = PT_DIR_NORMAL;
            break;
        case PT_CMD_SPIN_DIRECTION_2:
        case PT_CMD_SPIN_DIRECTION_REVERSED:
            if (e->desc.direction < PT_DIR_BIDIR) e->desc.direction = PT_DIR_REVERSED;
            break;
        case PT_CMD_3D_MODE_OFF:
            if (e->desc.direction >= PT_DIR_BIDIR) {
                e->desc.direction = e->reverse ? PT_DIR_REVERSED : PT_DIR_NORMAL;
            }
            break;
        case PT_CMD_3D_MODE_ON:
            if (e->desc.direction < PT_DIR_BIDIR) {
                e->desc.direction = PT_DIR_BIDIR;
            }
            break;
        case PT_CMD_EDT_ENABLE:
            e->desc.edt_enable = 1u;
            break;
        case PT_CMD_EDT_DISABLE:
            e->desc.edt_enable = 0u;
            break;
        case PT_CMD_SIGNAL_LINE_TELEM_DISABLE:
            e->desc.bidirectional_telemetry = 0u;
            break;
        case PT_CMD_SIGNAL_LINE_TELEM_ENABLE:
            e->desc.bidirectional_telemetry = 1u;
            break;
        default:
            /* beep/info/save/ext-telem: изменения состояния нет */
            break;
    }
}

void pt_esc_init(pt_esc* e, const pt_esc_desc* d) {
    if (!e || !d) return;
    memset(e, 0, sizeof(*e));
    e->magic = PT_ESC_MAGIC;
    e->desc = *d;
    e->state = PT_ESC_ST_DISARMED;
    e->fault = PT_FAULT_NONE;
    e->temp_c = d->temp_init_c;
    if (d->direction == PT_DIR_REVERSED || d->direction == PT_DIR_BIDIR_REVERSED) {
        e->reverse = 1u;
    }
}

void pt_esc_dshot_rx(pt_esc* e, uint16_t dshot_frame) {
    if (!e || e->magic != PT_ESC_MAGIC) return;
    uint16_t value12 = 0;
    uint8_t telem = 0;
    if (pt_dshot_decode(dshot_frame, e->desc.bidirectional_telemetry,
                        &value12, &telem) != MT_OK) {
        e->crc_errors++;
        return;
    }
    e->frames_ok++;
    e->last_frame = dshot_frame;
    e->telem_req = telem;
    e->t_since_frame_s = 0.0f;
    e->demag_cut = 0u;

    uint16_t cmd = value12;
    if (cmd < PT_DSHOT_MIN_THROTTLE) {
        if (cmd == e->last_cmd) {
            if (e->cmd_repeat < 1000u) e->cmd_repeat++;
        } else {
            e->last_cmd = cmd;
            e->cmd_repeat = 1u;
        }
        if (e->cmd_repeat >= PT_CMD_REPEAT_COUNT_6) {
            int stopped = (e->state == PT_ESC_ST_IDLE || e->state == PT_ESC_ST_DISARMED);
            if (stopped) esc_execute_cmd(e, cmd);
            e->cmd_repeat = 0u;
        }
    } else {
        e->cmd_repeat = 0u;
    }
    e->throttle_cmd = cmd;
}

void pt_esc_set_operating_point(pt_esc* e, float v_bus, float omega_rad_s) {
    if (!e || e->magic != PT_ESC_MAGIC) return;
    e->v_bus_v = v_bus;
    e->omega_rad_s = omega_rad_s;
    e->erpm_meas = omega_rad_s * (float)PT_DEFAULT_POLE_PAIRS * 60.0f / PT_TWO_PI_F;
}

static float esc_apply_duty(pt_esc* e, float duty) {
    const pt_esc_desc* d = &e->desc;
    int nbits = 10;
    if (d->pwm_khz >= 96u) nbits = 8;
    else if (d->pwm_khz >= 48u) nbits = 9;
    uint32_t maxcode = (1u << nbits) - 1u;
    float dd = mt_saturate(duty);
    uint32_t code;
    if (d->dither) {
        /* First-order dither поверх nbits-квантования: дробная часть в Q16
         * накапливается, перенос добавляет +1 код; среднее = dd*maxcode. */
        float target = dd * (float)maxcode;
        uint32_t base = (uint32_t)target;
        if (base > maxcode) base = maxcode;
        float frac = target - (float)base;
        if (!(frac > 0.0f)) frac = 0.0f;
        if (frac > 1.0f) frac = 1.0f;
        uint32_t f16 = (uint32_t)(frac * 65536.0f);
        if (f16 > 65535u) f16 = 65535u;
        uint32_t acc = e->dither_acc + f16;
        uint32_t carry = acc >> 16;
        e->dither_acc = acc & 0xFFFFu;
        code = base + carry;
    } else {
        float c = mt_roundf(dd * (float)maxcode);
        code = (uint32_t)mt_clampf(c, 0.0f, (float)maxcode);
    }
    if (code > maxcode) code = maxcode;
    return (float)code / (float)maxcode;
}

static void esc_update_telemetry(pt_esc* e) {
    if (!e->desc.bidirectional_telemetry) {
        e->telemetry_field12 = 0u;
        e->telemetry_frame16 = 0u;
        return;
    }
    uint8_t div = e->desc.edt_div ? e->desc.edt_div : 1u;
    uint16_t field;
    if (e->desc.edt_enable && ((e->edt_phase % div) == 0u)) {
        int tc = (int)mt_roundf(e->temp_c);
        if (tc < 0) tc = 0;
        if (tc > 255) tc = 255;
        field = pt_telemetry_edt_field((uint8_t)PT_EDT_TYPE_TEMPERATURE, (uint8_t)tc);
    } else {
        uint32_t erpm = (uint32_t)mt_fabsf(e->erpm_meas);
        field = pt_telemetry_encode_erpm(erpm);
    }
    e->edt_phase++;
    e->telemetry_field12 = field;
    e->telemetry_frame16 = pt_telemetry_frame16(field);
}

static void esc_update_throttle_norm(pt_esc* e) {
    const pt_esc_desc* d = &e->desc;
    uint16_t cmd = e->throttle_cmd;
    if (d->direction == PT_DIR_BIDIR || d->direction == PT_DIR_BIDIR_REVERSED) {
        float norm;
        if (cmd >= PT_DSHOT_3D_FORWARD_MIN) {
            norm = (float)(cmd - PT_DSHOT_3D_FORWARD_MIN) /
                   (float)(PT_DSHOT_MAX_THROTTLE - PT_DSHOT_3D_FORWARD_MIN);
        } else if (cmd >= PT_DSHOT_MIN_THROTTLE) {
            norm = -(float)(PT_DSHOT_3D_REVERSE_MAX - cmd) /
                   (float)(PT_DSHOT_3D_REVERSE_MAX - PT_DSHOT_MIN_THROTTLE);
        } else {
            norm = 0.0f;
        }
        if (d->direction == PT_DIR_BIDIR_REVERSED) norm = -norm;
        e->throttle_norm = norm;
    } else {
        float norm = 0.0f;
        if (cmd >= PT_DSHOT_MIN_THROTTLE) {
            norm = (float)(cmd - PT_DSHOT_MIN_THROTTLE) / (float)PT_DSHOT_RANGE;
        }
        e->throttle_norm = mt_saturate(norm);
        e->reverse = (d->direction == PT_DIR_REVERSED) ? 1u : 0u;
    }
}

void pt_esc_step_ex(pt_esc* e, float v_bus, float omega_rad_s, float dt, pt_esc_out* out) {
    if (!e || e->magic != PT_ESC_MAGIC) {
        if (out) memset(out, 0, sizeof(*out));
        return;
    }
    pt_esc_set_operating_point(e, v_bus, omega_rad_s);
    pt_esc_step(e, dt, out);
}

void pt_esc_step(pt_esc* e, float dt, pt_esc_out* out) {
    if (!e || !out || e->magic != PT_ESC_MAGIC) {
        if (out) memset(out, 0, sizeof(*out));
        return;
    }
    const pt_esc_desc* d = &e->desc;
    pt_sanitize_f(&dt);
    if (!(dt > 0.0f)) dt = PT_DT_S;
    pt_sanitize_f(&e->v_bus_v);
    pt_sanitize_f(&e->omega_rad_s);
    float v_bus = e->v_bus_v;
    float omega = e->omega_rad_s;

    e->t_state_s += dt;
    e->t_since_frame_s += dt;

    esc_update_throttle_norm(e);
    float x = esc_throttle_x(e);
    int cmd_zero = (e->throttle_cmd < PT_DSHOT_MIN_THROTTLE);

    /* таймер arming: 300 мс нулевого троттла */
    float arm_s = d->arm_time_ms * 1.0e-3f;
    if (cmd_zero) e->t_arm_zero_s += dt;
    else e->t_arm_zero_s = 0.0f;
    if (arm_s <= 0.0f) arm_s = 0.3f;
    if (e->t_arm_zero_s >= arm_s) e->armed = 1u;

    /* потеря сигнала */
    float timeout_s = d->dshot_timeout_ms * 1.0e-3f;
    if (timeout_s <= 0.0f) timeout_s = 0.25f;
    if (e->t_since_frame_s > timeout_s) {
        if (e->state != PT_ESC_ST_SIGNAL_LOST) {
            e->state = PT_ESC_ST_SIGNAL_LOST;
            e->t_state_s = 0.0f;
        }
    } else if (e->state == PT_ESC_ST_SIGNAL_LOST) {
        e->state = PT_ESC_ST_IDLE;
        e->t_state_s = 0.0f;
    }

    /* brownout */
    if (v_bus < d->v_brownout_v) {
        if (e->state == PT_ESC_ST_RUN || e->state == PT_ESC_ST_STARTUP) {
            e->state = PT_ESC_ST_FAULT;
            e->fault = PT_FAULT_BROWNOUT;
            e->t_state_s = 0.0f;
        }
    }

    /* демодуляция (метрику задаёт pt_world / обратная связь) */
    if (e->demag_metric > e->demag_metric_max) e->demag_metric_max = e->demag_metric;
    if ((e->state == PT_ESC_ST_RUN || e->state == PT_ESC_ST_STARTUP) &&
        e->demag_metric > 0.0f) {
        if (d->demag == PT_DEMAG_OFF) {
            if (e->demag_metric > 1.0f) {
                e->state = PT_ESC_ST_DESYNC;
                e->fault = PT_FAULT_DESYNC;
                e->desync_count++;
                e->t_state_s = 0.0f;
            }
        } else {
            float thr = (d->demag == PT_DEMAG_HIGH) ? 0.75f : 0.95f;
            if (e->demag_metric > thr) {
                e->demag_cut = 1u;
                /* desync при срезе на низких оборотах (потеря синхронизации) */
                float low_w = 0.25f * PT_TWO_PI_F * ESC_F_HANDOFF_HZ /
                              (float)PT_DEFAULT_POLE_PAIRS;
                if (mt_fabsf(omega) < low_w) {
                    e->state = PT_ESC_ST_DESYNC;
                    e->fault = PT_FAULT_DESYNC;
                    e->desync_count++;
                    e->t_state_s = 0.0f;
                }
            }
        }
    }

    /* температурная защита */
    float temp_mult = 1.0f;
    if (d->temp_prot_c > 0.0f && e->temp_c > d->temp_prot_c) {
        temp_mult = mt_clampf(1.0f - (e->temp_c - d->temp_prot_c) / 10.0f, 0.0f, 1.0f);
        if (e->temp_c > d->temp_prot_c + 10.0f) {
            e->fault = PT_FAULT_OVERTEMP;
        }
    }

    float handoff_omega = PT_TWO_PI_F * ESC_F_HANDOFF_HZ / (float)PT_DEFAULT_POLE_PAIRS;

    switch (e->state) {
        case PT_ESC_ST_DISARMED:
            e->duty_target = 0.0f;
            if (e->armed) {
                e->state = PT_ESC_ST_IDLE;
                e->t_state_s = 0.0f;
            }
            break;

        case PT_ESC_ST_IDLE:
            e->duty_target = 0.0f;
            if (!e->armed) {
                e->state = PT_ESC_ST_DISARMED;
                e->t_state_s = 0.0f;
            } else if (!cmd_zero) {
                /* выбор направления для 3D/реверса */
                if (d->direction == PT_DIR_BIDIR || d->direction == PT_DIR_BIDIR_REVERSED) {
                    e->reverse = (e->throttle_norm < 0.0f) ? 1u : 0u;
                }
                e->state = PT_ESC_ST_STARTUP;
                e->t_state_s = 0.0f;
                e->startup_attempts = 0u;
            }
            break;

        case PT_ESC_ST_STARTUP: {
            if (!e->armed || cmd_zero) {
                e->state = PT_ESC_ST_IDLE;
                e->t_state_s = 0.0f;
                e->duty_target = 0.0f;
                break;
            }
            float duty_start = mt_clampf(
                d->startup_duty_min + (d->startup_duty_max - d->startup_duty_min) * x,
                0.02f, 0.6f);
            if (e->startup_attempts > 0u) {
                duty_start *= (1.0f + 0.3f * (float)e->startup_attempts);
            }
            e->duty_target = mt_saturate(duty_start) * temp_mult;
            float ramp = d->startup_ramp_s > 1.0e-4f ? d->startup_ramp_s : 0.08f;
            float frac = mt_saturate(e->t_state_s / ramp);
            float f_now = ESC_F_START_HZ + (ESC_F_HANDOFF_HZ - ESC_F_START_HZ) * frac;
            float omega_target = PT_TWO_PI_F * f_now / (float)PT_DEFAULT_POLE_PAIRS;
            int spin_ok = (mt_fabsf(omega) >= 0.5f * omega_target) ||
                          (mt_fabsf(omega) >= 0.5f * handoff_omega);
            if (spin_ok && e->t_state_s >= 0.01f) {
                e->state = PT_ESC_ST_RUN;
                e->t_state_s = 0.0f;
                e->fault = PT_FAULT_NONE;
            } else if (e->t_state_s >= ramp) {
                e->startup_attempts++;
                if (e->startup_attempts > 3u) {
                    e->state = PT_ESC_ST_FAULT;
                    e->fault = PT_FAULT_STALL;
                    e->t_state_s = 0.0f;
                    e->duty_target = 0.0f;
                } else {
                    e->t_state_s = 0.0f;
                }
            }
            break;
        }

        case PT_ESC_ST_RUN: {
            if (!e->armed) {
                e->state = PT_ESC_ST_IDLE;
                e->t_state_s = 0.0f;
                e->duty_target = 0.0f;
                break;
            }
            if (cmd_zero) {
                e->state = PT_ESC_ST_BRAKE;
                e->t_state_s = 0.0f;
                e->duty_target = 0.0f;
                break;
            }
            if ((d->direction == PT_DIR_BIDIR || d->direction == PT_DIR_BIDIR_REVERSED)) {
                uint8_t want_rev = (e->throttle_norm < 0.0f) ? 1u : 0u;
                if (want_rev != e->reverse) {
                    e->state = PT_ESC_ST_BRAKE;
                    e->t_state_s = 0.0f;
                    e->duty_target = 0.0f;
                    break;
                }
            }
            float target = d->idle_duty + (1.0f - d->idle_duty) * x;
            /* RPM Power Protection: ограничение скорости нарастания скважности */
            if (d->rpm_power_slope > 0.0f) {
                float rs = 200.0f * (d->rpm_power_slope + 1.0f) / 13.0f;
                float max_delta = rs * dt;
                float diff = target - e->duty_applied;
                if (diff > max_delta) diff = max_delta;
                if (diff < -max_delta) diff = -max_delta;
                target = e->duty_applied + diff;
                target = mt_saturate(target);
            }
            if (d->max_erpm > 0.0f && mt_fabsf(e->erpm_meas) > d->max_erpm) {
                if (target > e->duty_applied) target = e->duty_applied;
            }
            target *= temp_mult;
            e->duty_target = mt_saturate(target);
            if (e->demag_cut) e->duty_target = 0.0f;
            break;
        }

        case PT_ESC_ST_BRAKE: {
            e->duty_target = 0.0f;
            if (!e->armed) {
                e->state = PT_ESC_ST_IDLE;
                e->t_state_s = 0.0f;
                break;
            }
            float aomega = mt_fabsf(omega);
            if (aomega < 40.0f) {
                uint8_t want_rev = e->reverse;
                int rev_req = 0;
                if ((d->direction == PT_DIR_BIDIR || d->direction == PT_DIR_BIDIR_REVERSED) &&
                    !cmd_zero) {
                    want_rev = (e->throttle_norm < 0.0f) ? 1u : 0u;
                    rev_req = 1;
                }
                if (rev_req && want_rev != e->reverse) {
                    e->reverse = want_rev;
                    e->state = PT_ESC_ST_STARTUP;
                    e->t_state_s = 0.0f;
                    e->startup_attempts = 0u;
                } else if (!rev_req || aomega < 2.0f) {
                    if (aomega < 2.0f) {
                        e->state = PT_ESC_ST_IDLE;
                        e->t_state_s = 0.0f;
                    }
                }
            }
            break;
        }

        case PT_ESC_ST_DESYNC:
            e->duty_target = 0.0f;
            if (e->t_state_s >= ESC_DESYNC_TIME_S) {
                e->state = e->armed ? PT_ESC_ST_STARTUP : PT_ESC_ST_IDLE;
                e->t_state_s = 0.0f;
                e->fault = PT_FAULT_NONE;
            }
            break;

        case PT_ESC_ST_FAULT:
            e->duty_target = 0.0f;
            if (e->t_state_s >= ESC_FAULT_RETRY_S) {
                e->fault = PT_FAULT_NONE;
                e->t_state_s = 0.0f;
                e->startup_attempts = 0u;
                e->state = e->armed ? PT_ESC_ST_IDLE : PT_ESC_ST_DISARMED;
            }
            break;

        case PT_ESC_ST_SIGNAL_LOST:
        default:
            e->duty_target = 0.0f;
            break;
    }

    e->duty_applied = esc_apply_duty(e, e->duty_target);
    esc_update_telemetry(e);

    /* выход */
    memset(out, 0, sizeof(*out));
    out->duty = e->duty_applied;
    out->throttle_norm = e->throttle_norm;
    out->erpm = e->erpm_meas;
    out->period_us = (mt_fabsf(e->erpm_meas) > 1.0f)
                         ? (60000000.0f / mt_fabsf(e->erpm_meas))
                         : 0.0f;
    out->temp_c = e->temp_c;
    out->loss_w = e->loss_w;
    out->demag_metric = e->demag_metric;
    out->state = e->state;
    out->fault = e->fault;
    out->armed = e->armed;
    out->reverse = e->reverse;
    out->telemetry_field12 = e->telemetry_field12;
    out->telemetry_frame16 = e->telemetry_frame16;
    uint32_t flags = 0u;
    if (e->armed) flags |= PT_ESC_OUT_ARMED;
    if (e->state == PT_ESC_ST_STARTUP || e->state == PT_ESC_ST_RUN) flags |= PT_ESC_OUT_RUNNING;
    if (e->state == PT_ESC_ST_BRAKE) flags |= PT_ESC_OUT_BRAKING;
    if (e->state == PT_ESC_ST_DESYNC) flags |= PT_ESC_OUT_DESYNC;
    if (e->state == PT_ESC_ST_SIGNAL_LOST) flags |= PT_ESC_OUT_SIGNAL_LOST;
    if (e->demag_cut) flags |= PT_ESC_OUT_DEMAG_CUT;
    if (d->dither) flags |= PT_ESC_OUT_DITHER_ACT;
    out->flags = flags;
}
