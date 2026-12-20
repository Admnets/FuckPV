# handoff: core_body (Stage 1)

**Состояние:** реализован по `include/mt_api/core_body.h` v0.2 в `src/core/body/`:
- `cb_world.c` — `cb_create/destroy/reset/validate`, геометрия мира (материалы, меши, OBB, триггеры),
  `cb_world_finalize`, `cb_world_move_obb`, `cb_get_state`, `cb_set_env`, `cb_trigger_poll`,
  `cb_set_checkpoint`, `cb_respawn`, `cb_is_crashed`, `cb_state_size/serialize/hash`;
- `cb_aero.c` — `cb_airflow_sample`, индукция/интерференция, drag по проекционным площадям,
  ground effect (Cheeseman–Bennett), VRS, propwash, ветер/Dryden-турбулентность/порывы;
- `cb_collide.c` — BVH (median split, стабильно), `cb_raycast`, `cb_overlap_sphere`, узкая фаза
  сфера-треугольник/OBB/земля, CCD, импульсный решатель, триггеры;
- `cb_integrator.c` — `cb_step` (полунеявный Эйлер + exp-map кватерниона, насыщения, контакты,
  crash/respawn, NaN-политика R14), `cb_step_wrench`;
- `cb_internal.h` — приватные типы; внешние символы `core_math` (`mt_xxh64`, `mt_put_*le`)
  объявлены на границе библиотек (DAG `core_body -> core_math`, приватный `mt_xxh64.h` не включается,
  `stdlib.h` не включается — libc-фолбэк malloc/free объявлен extern и используется только вне тика).

**Проверено (Windows GCC 16.2.0):** `test_core_body` (T-PHY-01..10, raycast/overlap/OBB/триггеры,
`cb_validate` 36 негативов, NaN, детерминизм, сериализация 452 Б, `hash == xxh64(serialize)`) PASS;
свободное падение бит-в-бит с `trajectories.json` (dt 1/8000 → финальный `0xA7722B724A049FFC`,
dt 1/4000 → `0xBA893F477E7CBEAB`); `check_deps/flags/symbols` OK; WASM ctest PASS.

**Отклонения/нюансы (см. ADR-020):**
- ориентация «горизонт»: `q_level = (0.5, 0.5, -0.5, 0.5)` (не identity); `cb_reset` использует `spawn->rot` как есть;
- контакты/триггеры разрешаются в конце тика (после интегратора) — для устойчивого покоя на земле;
- канон `cb_state_serialize` 452 Б основан на `determinism_spec.md §4.1` (+`seed`, `prop_damage[4]`, `last_dt`, `gust_t0`);
- VRS — квазистатическая формула, окно `r∈[0.45,1.9]`; 40-мс гистерезис отложен;
- турбулентность — xoshiro256** (`core_math`), 3× `mt_rng_gauss`/тик при включённой турбулентности;
- `cb_world_move_obb` берёт скорость OBB через `last_dt` последнего `cb_step`;
- CCD — conservative advancement при `|v| > 8 м/с`; дискретные контакты в конце тика.

**Производительность:** `cb_step` пустой мир 0,95 мкс/тик (`docs/perf/core_body.md`).

**Следующий шаг:** использовать `core_body` через фасад `core_physics`; при необходимости —
40-мс гистерезис VRS, spawn-поза в API, ревью `collision_and_world.md §7`.

**T-125 (2026-12-20): контактная опора 4 сферы и дедупликация ground/OBB.**

- **Контактная геометрия.** `cb_collide.c` (`cb_build_primitives`) собирает тело из **4 сфер
  радиуса `body_radius_m` в точках лучей `arm_pos_m`** (FR, RL, FL, RR) + 4 винтовых сфер радиуса
  `prop_hit_radius_m` при `CB_COL_PROPS`; `cb_collect_contacts` и `cb_ccd_sweep` используют один
  набор примитивов. Три коллинеарные сферы вдоль X удалены; 4 точки образуют невырожденный
  опорный многоугольник (момент для нормальных реакций по крену/тангажу). `body_half_len_m`
  остаётся в ABI/валидации, но в контактной геометрии не используется. `CB_MAX_CONTACTS` = 16.
- **Совместимость.** `collision_mask`, `ground_y_m`, `body_radius_m`, `prop_hit_radius_m` и винтовые
  контакты сохранены; пустой мир/тесты по-прежнему опираются на плоскость `ground_y_m`.
  Дедупликация: контакт плоскости для примитива отбрасывается, если у того же примитива уже есть
  контакт OBB/меша с `normal.y > 0.99` и глубиной в пределах `1e-4` м от глубины плоскости;
  остаётся контакт OBB/меша (флаг `CB_CONTACT_GROUND` ставит solver по нормали). На полу уровня
  T-094 (`race_ring`/`bando`, верх OBB y=0) это даёт 4 контакта OBB вместо 8 (плоскость+OBB).
- **Результат в покое:** 3"/5"/7" × yaw 0/30/60/90 — `|roll|,|pitch| ≤ 0.0013°` (было −0.287° по
  тангажу), `Teff_scatter ≤ 4e-6`, `y = body_radius − 0.0005` (slop); на склоне 12° тело
  удерживается параллельно (`tilt_err = 0.0000°`, дрейф = только начальный зазор 0.021 м);
  у края платформы 4 точки — устойчиво, 2 точки за краем — опрокидывание; посадка с 0.2 м — без
  краша и с `|roll|,|pitch| ≤ 0.03°`.
- **Тесты:** `core_body_unit` (`test_ground_support_geometry`: 4 контакта в точках лучей, OBB-пол
  на y=0 — 4 OBB-контакта, пол ниже плоскости — плоскость сохранена); новый `ground_support_test`
  (`tests/unit/test_ground_support.c`, 187 проверок: пресеты 3/5/7 × yaw, `cp_world` + OBB-пол,
  посадка, склон, край, perf); `level_colliders_test` 29 PASS; `mt_app_e2e` PASS.
- **Golden/детерминизм:** изменился только сценарий `crash` (первый контакт тик 4322; новые 121
  хеш, финал `0x5e795a66d27d90e8`). `tests/replays/crash.mtreplay` и
  `tests/determinism/golden/crash.hashes` перегенерированы (`mt_sim --gen-replay` ×2 бит-в-бит;
  `run_determinism.py` PASS). `free_fall/hover/step/terminal/hover_fc/hover_bf` не изменились.
  Сериализация/`cb_hash` (452 Б) не менялись.
- **Производительность (реальные замеры, clang-cl 20.1.8, headless cleanroom `build-T-125`):**
  `cb_step` пустой мир 0.68–0.74 мкс/тик (100k, QPC); контактный `cb_step` 4+4 сфер (5", покой)
  9.49–9.63 мкс/тик (100k, `clock()`); контактный `cp_step` 10.68–11.14 мкс/тик — в бюджете ≤25 мкс/тик;
  подробности — `docs/perf/core_body.md`, `docs/perf/core_physics.md`.
