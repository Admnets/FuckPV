/* SPDX-License-Identifier: GPL-3.0-or-later */
/* fc_parity_test_hooks.h — T-133: приватные хуки паритетного набора
 * `flight_control_parity` (НЕ публичный ABI; include/mt_api/ заморожен).
 *
 * Реализация — только в betaflight-бэкенде (fc_betaflight.c). Cleanroom
 * всегда работает в airmode-off семантике профиля ADR-040
 * (fc_parity_profile.airmode_off_mix_scaling по умолчанию включён), поэтому
 * для него отдельный переключатель не нужен.
 *
 * // thread: sim thread only (до fc_create/fc_reset); // deterministic: yes.
 */
#ifndef FC_SITL_FC_PARITY_TEST_HOOKS_H
#define FC_SITL_FC_PARITY_TEST_HOOKS_H

#ifdef __cplusplus
extern "C" {
#endif

/* Явно включить/выключить air mode в Betaflight host-HAL для последующих
 * fc_create/fc_reset (по умолчанию — штатное поведение BF, air mode включён). */
void fc_parity_bf_set_airmode(int enabled);

/* Фактическое состояние air mode в BF (1 = включён, 0 = выключен). */
int fc_parity_bf_airmode_enabled(void);

#ifdef __cplusplus
}
#endif

#endif /* FC_SITL_FC_PARITY_TEST_HOOKS_H */
