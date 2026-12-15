/* SPDX-License-Identifier: GPL-3.0-or-later */
/* bf_host.h — внутренний интерфейс host-HAL библиотеки fc_sitl_bf
 * (Betaflight 4.5.1, desktop, ADR-025 / T-008).
 *
 * Заголовок не включает заголовков Betaflight (контракт check_deps для
 * модуля fc_sitl). Реализация BF-зависимой части — в bf-src (патч-сет,
 * src/main/target/SITL/fc_host.c), где доступны глобальные объекты BF.
 */
#ifndef FC_SITL_BF_HOST_H
#define FC_SITL_BF_HOST_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Виртуальные часы host-HAL: состояние задаётся фасадом перед каждым тиком. */
void bf_host_reset(void);
void bf_host_set_tick(uint64_t tick);
uint64_t bf_host_tick(void);
uint32_t bf_host_time_us(void);

/* Идентификатор сборки Betaflight (из build/version.o, доказывает линковку
 * реальных объектов upstream). Возвращает "SITL"/ревизию или безопасный
 * дефолт, если символ не слинкован. */
const char* bf_host_target_name(void);
const char* bf_host_build_revision(void);

/* Инициализация реального цикла Betaflight (pgResetAll + host-config +
 * sensors/gyro/acc + pid/mixer/rx/tasks). Возвращает 0 при успехе. */
typedef struct {
    uint32_t loop_rate_hz;   /* 2000 / 4000 / 8000 (сетка fc_step 8 kHz) */
    uint8_t  motor_count;    /* ожидается 4 (quad X)                 */
    uint8_t  motor_pole_pairs;
} bf_host_init_cfg;

int bf_host_init(const bf_host_init_cfg* cfg);

/* Принудительный DISARM (безопасный сброс при рассинхроне тика). */
void bf_host_force_disarm(void);

/* Один шаг контура (сетка 8 кГц): входы в рамке Betaflight (gyro/accel —
 * в системе координат датчика BF), RC-каналы в порядке Betaflight (AETR,
 * AUX1=индекс 4), напряжение/ток батареи в СИ. Вызывает scheduler() BF. */
void bf_host_step(const float gyro_rad_s[3], const float accel_m_s2[3],
                  const uint16_t rc_us[16], uint8_t rc_channels,
                  float vbat_v, float ibat_a);

/* Сырые выходы моторного слоя BF (PWM-значение минус idlePulse =
 * mincommand; для нашего host-HAL 0..1000). Индекс — порядок BF:
 * 0=RR, 1=FR, 2=RL, 3=FL. */
int16_t bf_host_motor_get_pwm(int index);
uint8_t bf_host_motor_count(void);

/* Канонический снимок состояния контура BF для fc_state_hash. */
typedef struct {
    uint8_t  armed;
    uint8_t  reserved0[3];
    uint32_t arming_flags;
    uint16_t flight_mode_flags;
    uint16_t reserved1;
    float    gyro_dps[3];      /* filtered gyro (BF axes), deg/s      */
    float    rc_command[4];    /* ROLL, PITCH, YAW, THROTTLE          */
    uint16_t rc_data[4];       /* ROLL, PITCH, YAW, THROTTLE          */
    int16_t  motor_pwm[4];     /* порядок BF RR,FR,RL,FL (0..1000)    */
    float    motor_mix[4];     /* значения до микшер-масштабирования? */
    float    pid_p[3];
    float    pid_i[3];
    float    pid_d[3];
    float    pid_sum[3];
    float    mixer_throttle;
    uint16_t batt_voltage_cv;
    int32_t  batt_current_ca;
    uint32_t motor_protocol_enabled;
    uint32_t motor_hw_enabled;
} bf_host_state;

void bf_host_get_state(bf_host_state* st);

/* Границы данных/метаданных BF (секции bf_data, bf_data_rl, bf_data_r,
 * bf_bss) для детерминированного soft-reset между прогонами: data-регионы
 * восстанавливаются из снимка, bss обнуляется. Возвращает 0 при успехе. */
#define BF_HOST_MAX_DATA_REGIONS 3
typedef struct {
    void* start;
    size_t size;
} bf_host_mem_region;

int bf_host_get_regions(bf_host_mem_region data[BF_HOST_MAX_DATA_REGIONS],
                        int* data_count,
                        bf_host_mem_region bss[1], int* bss_count);

#ifdef __cplusplus
}
#endif

#endif /* FC_SITL_BF_HOST_H */
