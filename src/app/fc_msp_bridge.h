/* SPDX-License-Identifier: GPL-3.0-or-later */
/* fc_msp_bridge.h — T-019: транспортно-независимое ядро MSP-моста
 * (виртуальный VCP Betaflight 4.5.1 <-> Configurator/CLI/Blackbox) для
 * desktop-сборки MT_FC_BACKEND=betaflight.
 *
 * Ядро владеет симуляцией (core_physics + fc_sitl betaflight) и продвигает
 * её по сетке 8 кГц; байты Configurator'а подаются в fc_msp_rx(), ответы
 * забираются fc_msp_poll(). MSP/CLI-трафик не входит в fc_state_hash и
 * sim_state_hash (проверяется тестом test_fc_sitl_bf_bridge).
 *
 * // thread: single thread (владелец — fc_e2e_bridge / тест)
 * // deterministic: yes для заданных (opts, последовательность тиков/байтов)
 */
#ifndef FC_MSP_BRIDGE_H
#define FC_MSP_BRIDGE_H

#include <stddef.h>
#include <stdint.h>

#include "mt_api/fc_sitl.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct fc_msp_bridge fc_msp_bridge;

typedef struct {
    uint64_t master_seed;       /* сид RNG/физики, 0 => 1                    */
    uint8_t  arm_sim;           /* 1: RC-сценарий hover (ARM, газ MT_SIM_FC_HOVER_THROTTLE_US);
                                 * 0: disarmed bench (throttle/AUX=1000)     */
    uint8_t  enable_blackbox;   /* Blackbox на W25Q128/flashfs               */
    uint8_t  enable_osd;        /* MAX7456 OSD (FC_OSD_MODE_MAX7456)         */
    uint8_t  enable_dshot;      /* bidir DShot telemetry + RPM filter        */
    uint8_t  gyro_model;        /* fc_gyro_model (по умолчанию ICM42688P)    */
    uint8_t  reserved[3];
} fc_msp_bridge_opts;

/* Дефолты: seed=1, arm_sim=0, blackbox=1, osd=1, dshot=1, ICM42688P. */
void fc_msp_bridge_opts_default(fc_msp_bridge_opts* out);

/* Создаёт мир core_physics (дефолтный 5" пресет) и FC Betaflight-бэкенда.
 * Возвращает NULL при ошибке валидации конфига/выделения памяти. */
fc_msp_bridge* fc_msp_bridge_create(const fc_msp_bridge_opts* opts);
void fc_msp_bridge_destroy(fc_msp_bridge* b);

/* Сброс состояния VCP/CLI при подключении/отключении клиента. */
void fc_msp_bridge_on_connect(fc_msp_bridge* b);
void fc_msp_bridge_on_disconnect(fc_msp_bridge* b);

/* Байты от клиента -> fc_msp_rx(); возвращает число принятых байт. */
size_t fc_msp_bridge_receive(fc_msp_bridge* b, const uint8_t* data, size_t len);

/* Ответы FC -> клиенту (fc_msp_poll()). */
size_t fc_msp_bridge_poll(fc_msp_bridge* b, uint8_t* out, size_t cap);

/* Продвигает симуляцию и FC на ticks тиков 8 кГц. */
void fc_msp_bridge_step(fc_msp_bridge* b, uint32_t ticks);

uint64_t fc_msp_bridge_tick(const fc_msp_bridge* b);
uint64_t fc_msp_bridge_fc_hash(const fc_msp_bridge* b);
uint64_t fc_msp_bridge_sim_hash(const fc_msp_bridge* b);

/* 1, если FC запросил перезагрузку (CLI save / MSP reboot). */
int fc_msp_bridge_reboot_pending(const fc_msp_bridge* b);

/* Эмуляция перезагрузки FC/симуляции (сохраняет подключение транспорта). */
void fc_msp_bridge_reboot(fc_msp_bridge* b);

uint32_t fc_msp_bridge_bbl_size(const fc_msp_bridge* b);

/* Записывает текущий Blackbox-лог (.bbl) в файл. Возвращает 0 при успехе. */
int fc_msp_bridge_dump_bbl(fc_msp_bridge* b, const char* path);

/* T-078: доступ к OSD-кадру/шрифту FC (проверка загрузки через Configurator,
 * e2e-тесты; указатели валидны до следующего шага/уничтожения моста). */
const fc_osd_frame* fc_msp_bridge_osd_frame(const fc_msp_bridge* b);
const uint8_t* fc_msp_bridge_osd_font(const fc_msp_bridge* b, size_t* out_size);

#ifdef __cplusplus
}
#endif

#endif /* FC_MSP_BRIDGE_H */
