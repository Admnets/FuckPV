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

/* T-134: единый канонический газ висения/демо 5" пресета для cleanroom и
 * Betaflight в общем профиле ADR-040. Hover-hold test_flight_control_parity
 * (чистый сенсор, высота 10 м) даёт ~1232–1234 мкс у обоих бэкендов
 * (|CR-BF| <= 3 мкс); 1242 мкс — рабочая точка для 60-с hover-сценариев с
 * реалистичным IMU и просадкой батареи (CR/BF держат высоту около стартовой,
 * y ∈ [-24; +9] м), а также прежний дефолт Betaflight/приложения. Используется
 * сценариями mt_sim (hover_fc/hover_bf), приложением mt_app (default
 * --throttle-us), MSP-мостом и e2e-проверками — без backend-зависимых значений. */
#define MT_SIM_FC_HOVER_THROTTLE_US 1242u

/* Конфиг FC для приложения и сценариев mt_sim (T-134/ADR-040): единые дефолты
 * cleanroom и Betaflight — 8k/8k, High, ICM42688P + FC_IMU_INTERNAL (одинаковый
 * реалистичный IMU-профиль, T-126), OSD/blackbox выключены, CRSF 16 каналов
 * 250 Гц, калиброванные знаки сенсоров FRD→BF, tune=0 (приложение не обходит
 * parity-профиль ADR-040), board из пресета (cell_count, motor_pole_pairs).
 * Заполняет *out полностью (memset). */
void mt_sim_fc_default_config(const cp_desc* desc, uint64_t master_seed, fc_config* out);

/* T-134: единый сценарный RC-ZOH таймлайн для cleanroom и Betaflight (8 кГц):
 *   [0; MT_SIM_FC_BF_BOOT_TICKS)                — AUX1=1000, throttle=1000;
 *   [BOOT_TICKS; BOOT_TICKS+ARM_TICKS)          — AUX1=2000, throttle=1000 (ARM);
 *   [THROTTLE_TICK; ...)                        — AUX1=2000, throttle=throttle_us.
 * Таймлайн задан требованиями Betaflight (BOXARM на AUX1 >=1700 мкс,
 * RXLOSS-recovery ~0.5 с, калибровка гироскопа 500 мс, «газ низкий при ARM») и
 * применяется к обоим бэкендам одинаково: cleanroom армится по AUX1 на том же
 * фронте, ESC успевает заармиться за 0.65 с нулевого газа (arm_time_ms=300).
 * Каналы в порядке Betaflight/AETR: roll, pitch, throttle, yaw, AUX1.. */
#define MT_SIM_FC_BF_BOOT_TICKS      5200u /* 0.650 с: boot/RX link/калибровка */
#define MT_SIM_FC_BF_ARM_TICKS       600u  /* 0.075 с: AUX1 high, газ низкий (ARM) */
#define MT_SIM_FC_BF_THROTTLE_TICK \
    (MT_SIM_FC_BF_BOOT_TICKS + MT_SIM_FC_BF_ARM_TICKS)
#define MT_SIM_FC_SCEN_ARM_TICKS     MT_SIM_FC_BF_BOOT_TICKS
#define MT_SIM_FC_SCEN_THROTTLE_TICKS MT_SIM_FC_BF_THROTTLE_TICK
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
