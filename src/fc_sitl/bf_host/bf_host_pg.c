/* SPDX-License-Identifier: GPL-3.0-or-later */
/* bf_host_pg.c — границы секций реестра parameter groups для host-HAL
 * (ADR-025 / T-005).
 *
 * Upstream pg.h ожидает линкерные символы __pg_registry_start/end и
 * __pg_resetdata_start/end (в прошивке их задаёт pg.ld). В первом срезе T-005
 * регистрации PG ещё нет: оба конца каждой секции алиасятся на один пустой
 * объект, поэтому PG_REGISTRY_SIZE == 0 и циклы PG_FOREACH не выполняются.
 * Реальные PG (gyro/max7456/flash/serial/rx/...) подключаются в T-008+.
 */
#include <stdint.h>

const unsigned char bf_pg_registry_empty[1] = { 0 };
const unsigned char bf_pg_resetdata_empty[1] = { 0 };

extern const unsigned char __pg_registry_start[1] __attribute__((alias("bf_pg_registry_empty")));
extern const unsigned char __pg_registry_end[1] __attribute__((alias("bf_pg_registry_empty")));
extern const unsigned char __pg_resetdata_start[1] __attribute__((alias("bf_pg_resetdata_empty")));
extern const unsigned char __pg_resetdata_end[1] __attribute__((alias("bf_pg_resetdata_empty")));
