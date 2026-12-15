/* mt_sim_fc.h — app-level адаптер между core_physics и fc_sitl для mt_sim (ADR-023).
 * Не публичный API (include/mt_api заморожен). Используется только приложением.
 *
 * // thread: sim thread only
 * // deterministic: yes
 */
#ifndef MT_SIM_FC_H
#define MT_SIM_FC_H

#include <stdint.h>

#include "mt_api/mt_types.h"
#include "mt_api/core_physics.h"
#include "mt_api/fc_sitl.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Конфиг clean-room FC для сценария mt_sim: 8k/8k, High, внутренний IMU-шум от seed,
 * OSD выключен, blackbox выключен, CRSF 16 каналов, board из пресета (cell_count,
 * motor_pole_pairs). Заполняет *out полностью (memset). */
void mt_sim_fc_default_config(const cp_desc* desc, uint64_t master_seed, fc_config* out);

/* Сценарный RC-ZOH для hover_fc: стики по центру, газ throttle_us, AUX1 = 1000
 * (DISARM) на первых MT_SIM_FC_ARM_DELAY_TICKS тиках и 2000 (ARM) далее. Каналы в
 * порядке Betaflight/AETR: roll, pitch, throttle, yaw, AUX1.. (rc_us[16]).
 * Задержка 2600 тиков (325 мс) >= arm_time_ms ESC (300 мс нулевого газа с валидными
 * кадрами) — до ARM FC отдаёт dshot=0, ESC успевает заармиться (как SCEN_ARM_TICKS). */
#define MT_SIM_FC_ARM_DELAY_TICKS 2600u
void mt_sim_fc_fill_rc(uint64_t fc_tick, uint16_t throttle_us, fc_rc_input* out);

/* Сценарный RC-ZOH для hover_bf (desktop Betaflight 4.5.1, T-014). Реальные
 * требования ARM Betaflight: BOXARM на AUX1 (>=1700 мкс), RXLOSS-recovery ~0.5 с
 * после старта RX-линка (CRSF 250 Гц), калибровка гироскопа 500 мс
 * (gyroCalibrationDuration=50) и проверка «газ низкий при ARM».
 * Фазы (тики 8 кГц):
 *   [0; MT_SIM_FC_BF_BOOT_TICKS)                — AUX1=1000, throttle=1000;
 *   [BOOT_TICKS; BOOT_TICKS+ARM_TICKS)          — AUX1=2000, throttle=1000 (ARM);
 *   [THROTTLE_TICK; ...)                        — AUX1=2000, throttle=throttle_us.
 * Каналы в порядке Betaflight/AETR: roll, pitch, throttle, yaw, AUX1.. */
#define MT_SIM_FC_BF_BOOT_TICKS      5200u /* 0.650 с: boot/RX link/калибровка */
#define MT_SIM_FC_BF_ARM_TICKS       600u  /* 0.075 с: AUX1 high, газ низкий (ARM) */
#define MT_SIM_FC_BF_THROTTLE_TICK \
    (MT_SIM_FC_BF_BOOT_TICKS + MT_SIM_FC_BF_ARM_TICKS)
void mt_sim_fc_fill_rc_bf(uint64_t fc_tick, uint16_t throttle_us, fc_rc_input* out);

/* Сенсоры из свежего cp_state. gyro_rad_s = st->gyro_body (FRD, identity — cleanroom
 * ждёт FRD). accel_m_s2 = diag(1,1,-1) * st->accel_body: core_physics хранит удельную
 * силу в FRD (в покое ≈ (0,0,-9.80665)), контракт fc_sitl ждёт ≈ (0,0,+9.80665).
 * tick = fc_tick (0,1,2... синхронно с внутренним счётчиком FC). */
void mt_sim_fc_fill_sensors(const cp_state* st, uint64_t fc_tick, fc_sensors* out);

/* App-level sim_state_hash = xxHash64(seed=0) по 16-байтовому LE-буферу
 * [cp_state_hash, fc_state_hash] (ADR-023). */
uint64_t mt_sim_fc_combined_hash(uint64_t cp_hash, uint64_t fc_hash);

#ifdef __cplusplus
}
#endif

#endif /* MT_SIM_FC_H */
