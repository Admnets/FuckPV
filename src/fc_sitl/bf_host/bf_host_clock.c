/* SPDX-License-Identifier: GPL-3.0-or-later */
/* bf_host_clock.c — виртуальные часы и доступ к идентификатору сборки
 * Betaflight (host-HAL, ADR-025 / T-005).
 *
 * Время Betaflight (micros/millis/getCycleCounter/delay) берётся только из
 * счётчика тиков симуляции (тик = 125 мкс), без wall-clock, nanosleep и
 * busy-wait. delay/delayMicroseconds — no-op: виртуальные устройства готовы
 * сразу (см. research/02_fc_sitl/betaflight_integration.md §3.1).
 */
#include "bf_host.h"

#include <stddef.h>

static uint64_t bf_tick;

/* SITL использует SystemCoreClock = 500 МГц (target.h/исходный sitl.c). */
uint32_t SystemCoreClock = 500000000u;

void bf_host_reset(void) {
    bf_tick = 0u;
}

void bf_host_set_tick(uint64_t tick) {
    bf_tick = tick;
}

uint64_t bf_host_tick(void) {
    return bf_tick;
}

uint32_t bf_host_time_us(void) {
    return (uint32_t)(bf_tick * 125u);
}

/* Сигнатуры совпадают с drivers/time.h и drivers/system.h Betaflight
 * (timeUs_t/timeMs_t == uint32_t при отсутствии USE_64BIT_TIME). */
uint32_t micros(void) {
    return (uint32_t)(bf_tick * 125u);
}

uint32_t millis(void) {
    return (uint32_t)((bf_tick * 125u) / 1000u);
}

uint32_t getCycleCounter(void) {
    return (uint32_t)(bf_tick * 125u);
}

uint32_t clockMicrosToCycles(uint32_t us) {
    return us;
}

int32_t clockCyclesToMicros(int32_t clockCycles) {
    return clockCycles;
}

float clockCyclesToMicrosf(int32_t clockCycles) {
    return (float)clockCycles;
}

void delay(uint32_t ms) {
    (void)ms;
}

void delayMicroseconds(uint32_t us) {
    (void)us;
}

/* build/version.o (реальный код Betaflight 4.5.1). */
extern const char* const targetName;
extern const char* const shortGitRevision;

const char* bf_host_target_name(void) {
    return targetName ? targetName : "SITL";
}

const char* bf_host_build_revision(void) {
    return shortGitRevision ? shortGitRevision : "4.5.1";
}
