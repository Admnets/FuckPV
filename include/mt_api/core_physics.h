/* include/mt_api/core_physics.h — фасад физики (cp_*): мир + силовая установка + снапшоты.
 *
 * Зависимости: только core_powertrain (pt_*) и core_body (cb_*), ADR-17.
 * НЕ зависит от fc_sitl. Все POD-структуры — только C ABI.
 */
#ifndef MT_API_CORE_PHYSICS_H
#define MT_API_CORE_PHYSICS_H

#include <stdint.h>
#include <stddef.h>
#include "mt_api/mt_types.h"
#include "mt_api/core_body.h"
#include "mt_api/core_powertrain.h"

#ifdef __cplusplus
extern "C" {
#endif

#define CP_API_VERSION 0x0110u   /* v1.1, ADR-030: append-only spawn/флаги/pt_err_count */

typedef struct cp_world cp_world;

/* Вход от рантайма: команды ESC от fc_sitl (DShot 0..2047, как в Betaflight). */
typedef struct {
    uint16_t dshot[4];        /* 0..2047; 0 = idle/off */
    float    motor_cmd[4];    /* 0..1 нормализованная команда (после декодера) */
    uint8_t  turtle_mode[4];  /* 0/1 — реверс */
    uint8_t  dshot_valid;     /* бит i = кадр i валиден на этом тике */
    uint8_t  reserved[3];
} cp_esc_input;

/* Описание мира: тело + силовая установка. Поля валидируются cp_validate. */
typedef struct {
    uint32_t struct_size;
    uint32_t abi_version;
    cb_desc  body;
    pt_desc  powertrain;
    uint64_t master_seed;
    /* --- append-only (v1.1, ADR-030) --- */
    mt_vec3  spawn_pos;      /* world, м; нулевой вектор = (0,0,0)       */
    mt_quat  spawn_rot;      /* FRD->world, единичный; нулевой = канон.   */
} cp_desc;

/* Read-only снапшот состояния (для fc_sitl, render, audio, ui).
 * Каноническая раскладка хешируется cp_state_hash; explicit padding, LE. */
typedef struct {
    mt_tick_t tick;
    mt_pose   pose;                     /* pos, rot (FRD->world), vel (world), ang_vel (FRD) */
    mt_vec3   accel_body;               /* FRD, удельная сила, m/s^2 */
    mt_vec3   gyro_body;                /* FRD, rad/s */
    float     rpm[4];                   /* механические об/мин */
    float     erpm[4];                  /* электрические об/мин (ADR-04) */
    float     motor_cmd_applied[4];     /* 0..1 */
    float     thrust_n[4];              /* тяга, Н */
    float     thrust_eff_n[4];          /* с граунд-эффектом/VRS/propwash, Н */
    float     torque_nm[4];             /* момент на раме от пропеллера, Н·м */
    float     vbat_v;
    float     ibat_a;
    float     soc;                      /* 0..1 */
    float     temp_cell_c;
    float     esc_temp_c[4];
    float     airspeed_m_s;
    uint32_t  contact_flags;
    float     energy_used_wh;
    /* --- append-only (Agent 04, deviation #3) --- */
    float     v_i_m_s[4];               /* индуктивная скорость, м/с */
    mt_vec3   wind_world;               /* ветер + турбулентность, м/с */
    float     g_load;                   /* |accel_body| / g */
    float     height_agl_m;             /* высота над землёй, м */
    float     impact_energy_j;          /* энергия последнего удара, Дж */
    uint32_t  flags;                    /* CP_STATE_FLAG_* */
    int32_t   nan_count;
    uint32_t  reserved0;
    mt_vec3   last_contact_point;       /* world, м */
    mt_vec3   last_contact_normal;      /* world, единичный */
    /* --- append-only (v1.1, ADR-030) --- */
    uint32_t  pt_err_count;             /* pt_out.err_count (не входит в cp_state_hash) */
} cp_state;

/* cp_state.flags (v1.1, ADR-030). Биты 0..7 сохраняют значения CB_FLAG_* (core_body);
 * биты 8..11 агрегируют состояние powertrain/контакта. В cp_state_hash не входят. */
#define CP_STATE_FLAG_CRASHED     (1u << 0)  /* == CB_FLAG_CRASHED     */
#define CP_STATE_FLAG_RESPAWNED   (1u << 1)  /* == CB_FLAG_RESPAWNED   */
#define CP_STATE_FLAG_SAT_SPEED   (1u << 2)  /* == CB_FLAG_SAT_SPEED   */
#define CP_STATE_FLAG_SAT_RATE    (1u << 3)  /* == CB_FLAG_SAT_RATE    */
#define CP_STATE_FLAG_NAN_REPLACED (1u << 4) /* == CB_FLAG_NAN_REPLACED*/
#define CP_STATE_FLAG_VRS_ON      (1u << 5)  /* == CB_FLAG_VRS_ON      */
#define CP_STATE_FLAG_GROUND_EFF  (1u << 6)  /* == CB_FLAG_GROUND_EFF  */
#define CP_STATE_FLAG_ON_GROUND   (1u << 7)  /* == CB_FLAG_ON_GROUND   */
#define CP_STATE_FLAG_CONTACT     (1u << 8)  /* contact_flags != 0 на тике */
#define CP_STATE_FLAG_ESC_FAULT   (1u << 9)  /* любой pt_out.esc_fault != 0 */
#define CP_STATE_FLAG_BAT_CUTOFF  (1u << 10) /* PT_OUT_FLAG_BAT_CUTOFF  */
#define CP_STATE_FLAG_SIGNAL_LOST (1u << 11) /* PT_OUT_FLAG_SIGNAL_LOST */

typedef struct {
    float wind[3];            /* мировой ветер, м/с */
    float turbulence_sigma;   /* 0..1 */
    uint32_t turbulence_seed; /* зарезервировано (ADR-030): игнорируется, seed = аргумент cp_reset */
    uint32_t reserved;
} cp_env_state;

/* --- жизненный цикл --- */
cp_world* cp_create(const cp_desc* desc, const mt_alloc* alloc);
void      cp_destroy(cp_world* w);
void      cp_reset(cp_world* w, const cp_desc* desc, uint64_t seed);
void      cp_set_env(cp_world* w, const cp_env_state* env);
void      cp_get_desc(const cp_world* w, cp_desc* out);

/* --- тик: 1 вызов = 1/8000 с --- */
/* // thread: sim  // owns: out  // deterministic: yes  // alloc: 0 */
void      cp_step(cp_world* w, const cp_esc_input* in, cp_state* out);
void      cp_get_state(const cp_world* w, cp_state* out);
uint64_t  cp_state_hash(const cp_world* w);   /* xxHash64 канонического состояния */
mt_status cp_validate(const cp_desc* desc, char* err, size_t err_cap);

#ifdef __cplusplus
}
#endif

#endif /* MT_API_CORE_PHYSICS_H */
