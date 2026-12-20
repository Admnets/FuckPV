/* app_level_colliders.h — перенос статических коллайдеров уровня (COLL .mtlvl)
 * в физический мир cp_world (T-094, HR-002-2e).
 *
 * До T-094 mt_app создавал cp_world только с бесконечной плоскостью земли из
 * пресета: геометрия препятствий уровня (COLL) использовалась лишь рендером
 * и raycast'ом спавна, но в физику не попадала — дрон пролетал сквозь все
 * препятствия. Функция добавляет OBB-коллайдеры COLL (box и ограничивающий
 * OBB для convex по вершинам хвоста) в мир и финализирует геометрию.
 */
#ifndef APP_LEVEL_COLLIDERS_H
#define APP_LEVEL_COLLIDERS_H

#include <stdint.h>

#include "mt_api/core_physics.h"
#include "mt_api/render_retro.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Добавить коллайдеры уровня в мир. Должна вызываться до первого cp_step
 * (после cp_create и до/после cp_reset — геометрия не сбрасывается reset'ом).
 * Возвращает число добавленных OBB (>=0) или -1 при ошибке. */
int app_level_colliders_apply(cp_world *w, const rr_level_gpu *level, uint32_t *out_count);

#ifdef __cplusplus
}
#endif

#endif /* APP_LEVEL_COLLIDERS_H */
