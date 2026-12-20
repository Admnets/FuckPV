/* cp_world_geom.h — приватное расширение фасада core_physics (не публичный ABI).
 *
 * T-094: приложению нужен способ передать статическую геометрию уровня
 * (OBB из COLL .mtlvl) в cb_world внутри cp_world. Публичный include/mt_api/
 * core_physics.h заморожен (добавление функции — только через ADR), поэтому
 * расширение объявлено здесь и используется только интеграционным слоем
 * (src/app) до финализации геометрии мира. Детерминизм/тик не затрагиваются:
 * геометрия добавляется один раз при создании мира, cb_hash её не хеширует.
 */
#ifndef CP_WORLD_GEOM_H
#define CP_WORLD_GEOM_H

#include "mt_api/core_physics.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Установить таблицу материалов (до добавления геометрии/финализации). */
mt_status cp_world_set_materials(cp_world *w, const cb_material *mats, uint32_t count);
/* Добавить статический OBB в мир (до финализации). */
mt_status cp_world_add_obb(cp_world *w, const cb_obb_desc *obb, uint32_t *out_index);
/* Финализировать геометрию мира (BVH и запрет дальнейшего добавления). */
mt_status cp_world_finalize_geometry(cp_world *w);

#ifdef __cplusplus
}
#endif

#endif /* CP_WORLD_GEOM_H */
