/* SPDX-License-Identifier: GPL-3.0-or-later */
/* bf_host.h — внутренний интерфейс host-HAL библиотеки fc_sitl_bf (Betaflight
 * 4.5.1, desktop, ADR-025 / T-005).
 *
 * Сюда вынесены виртуальные часы от тика симуляции (tick * 125 мкс) и
 * служебные шимы, которые нужны скомпилированному ядру Betaflight без
 * wall-clock, pthread и POSIX-сокетов. Заголовок не включает заголовков
 * Betaflight (контракт check_deps для модуля fc_sitl).
 */
#ifndef FC_SITL_BF_HOST_H
#define FC_SITL_BF_HOST_H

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

#ifdef __cplusplus
}
#endif

#endif /* FC_SITL_BF_HOST_H */
