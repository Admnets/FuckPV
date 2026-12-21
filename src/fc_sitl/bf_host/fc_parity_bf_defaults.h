/* SPDX-License-Identifier: GPL-3.0-or-later */
/* fc_parity_bf_defaults.h — дефолты ADR-040 для betaflight-бэкенда (T-131).
 *
 * Приватный заголовок src/fc_sitl/bf_host/: не входит в include/mt_api/.
 * Betaflight-сборка не линкует src/fc_sitl/fc_parity.c (только cleanroom и
 * отдельный test_fc_parity), поэтому fc_parity_default() здесь недоступен.
 * Значения — в точности дефолты fc_parity_default() / Betaflight 4.5.1;
 * синхронизация с fc_parity.c обязательна при изменении профиля v1.
 *
 * // thread: any; // deterministic: yes; // owns: nothing
 */
#ifndef FC_SITL_BF_PARITY_DEFAULTS_H
#define FC_SITL_BF_PARITY_DEFAULTS_H

#include <string.h>

#include "bf_host.h"

/* static inline: не требует отдельного объектного файла/изменения CMake. */
static inline bf_host_parity_cfg bf_host_parity_default(void) {
    bf_host_parity_cfg p;
    memset(&p, 0, sizeof(p));
    p.struct_size = (uint32_t)sizeof(p);
    p.version = BF_HOST_PARITY_VERSION;
    p.rates_type = 0u; /* ACTUAL */
    for (int i = 0; i < 3; i++) {
        p.rc_rate[i] = 7.0f;
        p.rate[i] = 67.0f;
        p.expo[i] = 0.0f;
        p.rate_limit[i] = 2000.0f;
    }
    p.pid_p[0] = 45.0f;
    p.pid_p[1] = 47.0f;
    p.pid_p[2] = 45.0f;
    p.pid_i[0] = 80.0f;
    p.pid_i[1] = 84.0f; /* BF 4.5.1 PID_PITCH_DEFAULT.I */
    /* T-146: yaw I 20 вместо BF-дефолта 80 — синхронно с fc_parity.c для
     * устойчивости при исправленном демпфировании yaw 2 1/с (cb_integrator.c). */
    p.pid_i[2] = 20.0f;
    p.pid_d[0] = 40.0f;
    p.pid_d[1] = 46.0f;
    p.pid_d[2] = 0.0f;
    p.pid_ff[0] = 120.0f;
    p.pid_ff[1] = 125.0f;
    p.pid_ff[2] = 120.0f;
    p.d_min[0] = 30.0f;
    p.d_min[1] = 34.0f;
    p.d_min[2] = 0.0f;
    p.iterm_relax = 1u; /* RP */
    p.iterm_relax_type = 0u;
    p.iterm_relax_cutoff_hz = 15.0f;
    p.tpa_mode = 0u;
    p.tpa_rate_pct = 65.0f;
    p.tpa_breakpoint_us = 1350.0f;
    p.tpa_low_rate_pct = 20.0f;
    p.tpa_low_breakpoint_us = 1050.0f;
    p.tpa_low_always = 0u;
    p.anti_gravity = BF_PARITY_FLAG_DEFAULT;
    p.anti_gravity_gain = 80.0f;
    p.anti_gravity_cutoff_hz = 5.0f;
    p.anti_gravity_p_gain = 100.0f;
    p.airmode_off_mix_scaling = BF_PARITY_FLAG_DEFAULT;
    p.gyro_lpf_min_hz = 250.0f;
    p.gyro_lpf_max_hz = 500.0f;
    p.gyro_lpf_expo = 5.0f;
    p.gyro_lpf2_hz = 500.0f;
    p.dterm_lpf_min_hz = 75.0f;
    p.dterm_lpf_max_hz = 150.0f;
    p.dterm_lpf_expo = 5.0f;
    p.dterm_lpf2_hz = 150.0f;
    p.d_min_gain = 37.0f;
    p.d_min_advance = 20.0f;
    p.dyn_lpf = BF_PARITY_FLAG_DEFAULT;
    p.use_d_min = BF_PARITY_FLAG_DEFAULT;
    p.rc_smoothing_mode = BF_PARITY_FLAG_DEFAULT;
    p.rc_smoothing_auto_factor = 30.0f;
    p.feedforward_smooth_pct = 25.0f;
    p.feedforward_jitter = 7.0f;
    p.feedforward_boost = 15.0f;
    p.feedforward_max_rate_pct = 90.0f;
    p.yaw_lpf_hz = 100.0f;
    p.pid_sum_limit = 500.0f;
    p.pid_sum_limit_yaw = 400.0f;
    p.iterm_limit = 400.0f;
    p.iterm_windup_pct = 85.0f;
    p.throttle_boost = BF_PARITY_FLAG_DEFAULT;
    p.throttle_boost_pct = 5.0f;
    p.throttle_boost_cutoff_hz = 15.0f;
    p.mincheck_us = 1050.0f;
    p.minthrottle_us = 1070.0f;
    p.maxthrottle_us = 2000.0f;
    p.mincommand_us = 1000.0f;
    p.motor_idle = 0.070f;
    p.motor_range = 0.930f;
    p.sag_compensation = 0.0f;
    p.rc_center_us = 1500.0f;
    p.rc_deadband_us = 2.0f;
    p.rx_rate_hz = 250u;
    return p;
}

#endif /* FC_SITL_BF_PARITY_DEFAULTS_H */
