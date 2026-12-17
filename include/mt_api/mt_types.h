/* include/mt_api/mt_types.h — общие типы публичного C ABI (mt_api v1.1, ADR-030)
 *
 * Единицы СИ: м, с, рад, кг, Н. Мир — правая тройка, Y-up, -Z forward.
 * Корпус — FRD (Forward, Right, Down), как в аэрокосмике и Betaflight.
 * // thread: any  // owns: none  // deterministic: yes (POD)
 */
#ifndef MT_API_MT_TYPES_H
#define MT_API_MT_TYPES_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MT_TICK_HZ       8000u
#define MT_DT_S          (1.0f / 8000.0f)   /* 1.25e-4f; 4k/2k: 2*MT_DT_S, 4*MT_DT_S */
#define MT_API_VERSION   0x0110u

typedef uint64_t mt_tick_t;
typedef uint32_t mt_id_t;

typedef struct { float x, y, z; }    mt_vec3;
typedef struct { float x, y, z, w; } mt_quat;   /* w — скалярная часть */

typedef struct {
    mt_vec3 pos;      /* world, m, Y-up */
    mt_quat rot;      /* FRD -> world, единичный */
    mt_vec3 vel;      /* world, m/s */
    mt_vec3 ang_vel;  /* body FRD, rad/s */
} mt_pose;

typedef enum {
    MT_OK = 0,
    MT_ERR_INVALID = 1,
    MT_ERR_NOMEM = 2,
    MT_ERR_CONFIG = 3,
    MT_ERR_SIM = 4
} mt_status;

/* Абстракция памяти; NULL allocator => libc malloc/free (только вне тика). */
typedef struct mt_alloc mt_alloc;
struct mt_alloc {
    void* (*alloc)(void* ctx, size_t size, size_t align);
    void  (*free)(void* ctx, void* ptr);
    void* ctx;
};

#ifdef __cplusplus
}
#endif

#endif /* MT_API_MT_TYPES_H */
