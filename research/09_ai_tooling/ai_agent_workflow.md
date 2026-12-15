# ai_agent_workflow.md — рецепт для агента-дизайнера уровней

Версия документа: 1.0 (2026-12-15). Инструмент: `mtool 1.0.0` (`tools/mtool/`).
Связанные документы: `tool_specs.md` (CLI и отчёты), `report.md`, `procedural_meshes.md`,
`procedural_textures.md`, `lightmap_baker.md`, `../05_graphics_levels/level_schema.json`.

## 1. Цикл работы агента

```
spec → generate → validate → preview PNG → iterate → commit
```

| Шаг | Команда (пример) | Успех | Провал |
|---|---|---|---|
| 1. spec | выбор шаблона + `--params` | — | — |
| 2. generate | `mtool gen-level --template race_ring --id my_track --seed 1001` | exit 0 | exit 1 — ошибка параметров/self-check |
| 3. generate assets | `mtool gen-mesh --all --gen-dir levels/my_track/gen` · `mtool gen-texture --all --gen-dir levels/my_track/gen` | exit 0 | 1 — спека; 2 — бюджет меша |
| 4. validate | `mtool validate levels/my_track/level.json --report out/validation_report.json` | exit 0 | 1 — правила/схема; 2 — бюджет |
| 5. fix | правка `level.json` по `issues[]` (§6) | — | — |
| 6. preview | `mtool preview levels/my_track/level.json --out out/my_track_map.png --renderer map` | exit 0 | 1 — нет камеры/субъекта |
| 7. iterate | вернуться к шагу 4, пока не 0 ошибок и картинка приемлема | — | — |
| 8. build | `mtool bake-level levels/my_track/level.json --out levels/my_track/my_track.mtlvl --release --strip-editor --report-dir out/my_track --preview out/my_track/preview.png --check-determinism` | exit 0 | 1/2/3/4 (§`tool_specs.md` §1) |
| 9. registry | `mtool registry update --gen-dir levels/my_track/gen` · `mtool registry verify --check-license --lock assets.lock.json` | exit 0 | 1 — хеш/лицензия |
| 10. commit | коммит JSON + gen-описаний + `.mtlvl` + отчётов (§9) | — | — |

Правила агента:
* **Править только JSON** (`level.json`, `gen/*.gen.json`, `*.mat.json`), никогда — `.mtlvl`,
  `.mtmesh`, `.mttex`, `lm_index.json` и `assets.lock.json` вручную.
* Один цикл правок — одно логическое изменение (ворота / бюджеты / свет / пропы); после каждой
  правки — `validate`, а не «накопить и потом».
* Не менять `format_version`, не добавлять поля вне схемы (`additionalProperties: false`),
  не трогать `meta.created`/`meta.modified` без причины, не использовать `time()`/`random()`.
* Сид — только явный (`--seed`/`seed` в спеке); при смене сида пересъёмка ассетов и хешей.
* Если после 3 итераций ошибка повторяется — сменить подход (увеличить проём, раздвинуть
  ворота, уменьшить плотность), а не подгонять числа на глаз.

## 2. Промпт-шаблон для агента-дизайнера уровней

```text
Ты — агент-дизайнер уровней FPV-симулятора MultiTool (ретро-эстетика 2000–2005, GL 2.1).
Задача: создать уровень <ID> по шаблону <race_ring|bando|freestyle_spot>.
Параметры: тема=<THEME>, сложность=<1..5>, класс дрона=<5inch_open|5inch_freestyle>,
seed=<u32>, длина круга/площадка=<...>, особые требования=<...>.

Жёсткие рамки:
- level_schema.json format_version 1.0 без изменений; все объекты внутри world.bounds.
- Бюджеты: ≤400 000 треугольников в уровне, ≤150 000 в кадре, ≤250 draw calls,
  ≤8 страниц лайтмапов 512², текстуры ≤64 МБ, геометрия ≤24 МБ, ≤24 динамических пропов.
- Все ассеты процедурные (CC0-1.0), генерируются mtool; никаких внешних моделей и текстур.
- Ворота: проём ≥ 0.60×0.60 м, клиренс ≥ 0.10 м при конверте дрона 0.16 м, между воротами
  8…120 м, поворот ≤ 90°, коридор свободен от коллайдеров, pass_direction = normalize(rot·(0,0,-1)).
- Работай только командами mtool; бинарные ассеты руками не редактируй; время/случайность запрещены.

Цикл: gen-level → validate (JSON-отчёт) → правки JSON по issues[].fix_hint → … → preview PNG →
registry update/verify → bake-level --check-determinism → коммит.

Критерий готовности: validate exit 0 (0 errors), bake-level exit 0, детерминизм подтверждён
(одинаковый content_hash двух прогонов), превью просмотрено, registry verify exit 0.
Верни: пути level.json, validation_report.json, bake_report.json, preview.png; source_hash и
content_hash; список изменённых относительно шаблона полей; 3 строки описания уровня.
```

## 3. Пошаговый рецепт (команды)

```bash
# 0. окружение: Python 3.11+, numpy из lock; C-инструменты в build/tools
export MTOOL_TOOLCHAIN_DIR=build/tools
python -m pip install -r tools/mtool/requirements.lock

# 1. заготовка уровня (level.json + gen/*.mesh.gen.json + gen/*.tex.gen.json + materials/*.mat.json)
python tools/mtool/mtool.py gen-level --template race_ring --id my_track --seed 1001 \
       --out levels/my_track/level.json

# 2. ассеты из описаний (детерминированно; повтор = те же байты)
python tools/mtool/mtool.py gen-mesh --all --gen-dir levels/my_track/gen --force
python tools/mtool/mtool.py gen-texture --all --gen-dir levels/my_track/gen --force

# 3. проверка (отчёт — машиночитаемый; коды 0/1/2)
python tools/mtool/mtool.py validate levels/my_track/level.json --report out/my_track/validation_report.json

# 4. правка level.json по issues[] (см. §4 и §6) и повтор шага 3

# 5. превью: карта (всегда) и, после сборки, рендер rr_ref
python tools/mtool/mtool.py preview levels/my_track/level.json --out out/my_track/map.png --renderer map

# 6. полная сборка + превью + проверка детерминизма
python tools/mtool/mtool.py bake-level levels/my_track/level.json \
       --out levels/my_track/my_track.mtlvl --release --strip-editor \
       --report-dir out/my_track --preview out/my_track/preview.png --check-determinism

# 7. реестр и lock
python tools/mtool/mtool.py registry update --gen-dir levels/my_track/gen
python tools/mtool/mtool.py registry lock --out assets.lock.json
python tools/mtool/mtool.py registry verify --check-license --lock assets.lock.json
```

## 4. Какие поля JSON менять

| Поле | Как менять | Инвариант / проверка |
|---|---|---|
| `meta.name`, `description`, `difficulty` (1…5), `tags` (≤16 уник.), `class` | текст/значения | схема (V-01); `class` влияет на конверт дрона |
| `meta.id` | только при создании | `^[a-z0-9][a-z0-9_.-]{0,63}$`, совпадает с каталогом `levels/<id>/` |
| `meta.created`, `meta.modified` | один раз при создании (`--date`) | формат `YYYY-MM-DD`; изменение меняет `source_hash` |
| `world.bounds` | AABB площадки (±10–150 м по XZ) | все объекты ⊆ bounds + 8 м (V-04); ворота внутри (G7) |
| `world.geometry_mode` | `grid` (открытый) / `bsp` (интерьер) | для `bsp` обязателен `world.bsp` (схема) |
| `world.sky.sun.direction`, `intensity` | направление на солнце (ед. вектор), 0…8 | длина ∈ [0.999, 1.001]; влияет на яркость лайтмапа |
| `world.fog.end_m` | дальность прорисовки 40…400 м | жёсткий draw distance; меньше — дешевле кадр |
| `world.lightmap.*` | `max_pages` ≤ 8, `default_luxels_per_meter` 4…32 | V-26; `overbright_scale` 2.0 по умолчанию |
| `world.detail_props.*` | `max_instances` ≤ 3500 (MEDIUM) | V-24/V-25; `rules[].density_per_m2` 0…4 |
| `static_geometry[]` | `id`, `mesh`, `material`, `transform`, `lightmap.luxels_per_meter` 2…32, `collision`, `flags`, `lod` | `id` уникален (V-02); меш существует в `assets/baked`; поворот — кватернион нормы 1 (V-36); масштаб > 0 (V-35) |
| `props[]` | `static: true` (мержится) / `false` (динамический, ≤ 24) | V-30; `animation.kind` flag/sway/blink; `collider` |
| `gates[].transform.position` | центр проёма, y = высота над землёй | внутри bounds; до следующего ворот 8…120 м (G4); рельеф/коллайдеры не в проёме |
| `gates[].transform.rotation` + `gates[].pass_direction` | кватернион `[x,y,z,w]` и **точно** `normalize(rot·(0,0,-1))` | G3: `dot ≥ 0.999`; норма кватерниона 1 |
| `gates[].inner_size` | `width_m`, `height_m` 0.6…8.0 | G1 (≥ 0.6), G2 (клиренс ≥ 0.10), G8 (видимость ≥ 24 px) |
| `gates[].corridor` | `radius_m` (по умолч. `min(w,h)/2 − 0.20`), `approach_m` 18, `exit_m` 12 | G6: цилиндр коридора не пересекает коллайдеры |
| `gates[].frame.feet` | `poles` (высота центра < 4 м), `none`/`hanging` (выше) | визуал; меш-рама строится компилятором/`gen-mesh` |
| `gates[].style` | `number`, `light_color`, `light_mode`, `light_intensity`, `arrow`, `banner_text` | `banner_text` ≤ 16 символов; без `null` (не писать поле) |
| `checkpoints[]` | `index` 0…N−1 без дыр, `gate_id`, `transform` = ворота, `radius_m = min(w,h)/2`, `direction` | V-03 (ссылки), V-20 (достижимость) |
| `spawn_points[]` | `race`-спавн за 10–15 м до стартовых ворот, направление = `pass_direction`; `freestyle`; `respawn` | V-11 (не в геометрии), V-12 (видит первый чекпоинт); `altitude_agl_m` 0.5…30 |
| `colliders[]` | `col_ground` (box, верх на y=0), здания/контейнеры; `material.surface` | V-08/V-09 (без самопересечений/пересечений > 1 мм); покрытие пола (V-10) |
| `race.*` | `laps`, `time_limit_s` 10…3600, `start_gate`/`finish_gate`, `respawn`, `penalties` | при `mode = "race"` обязательно; `start_gate`/`finish_gate` существуют (V-03) |
| `nav` | `nodes[]`, `edges[]` (опционально) | если задан: связен (V-38), рёбра не в стенах (V-39), `a`/`b` существуют |

## 5. Критерии приёмки

1. `mtool validate` → exit 0, `summary.errors = 0`, `summary.budget_errors = 0`; warnings ≤ 3
   (при `--strict` — 0). `report_hash` зафиксирован в отчёте.
2. `mtool bake-level … --check-determinism` → exit 0, `.mtlvl` создан; два прогона дают одинаковые
   `content_hash`/`source_hash`; `mtlvl_validate --binary` без ошибок.
3. Бюджеты (из `validation_report.budgets`): `triangles_level ≤ 400000`, `triangles_frame ≤ 150000`,
   `draw_calls ≤ 250` (предупреждение при > 200), `lightmap_pages ≤ 8`, `texture_bytes ≤ 64 МБ`,
   `geometry_bytes ≤ 24 МБ`, `max_mesh_vertices ≤ 60000`, `dynamic_props ≤ 24`, `vram_bytes ≤ 96 МБ`;
   желателен запас ≥ 15 % по треугольникам и draw calls.
4. `preview.png` (map и/или ref) просмотрен: ворота читаются, коридоры не пересекают препятствия,
   спавн смотрит на первый чекпоинт, нет «дыр» и чёрных областей.
5. `registry verify --check-license --lock assets.lock.json` → exit 0; все ассеты `CC0-1.0`,
   `providers` — только `mtool gen-mesh`/`gen-texture` (процедурные).
6. `mtool diff` против предыдущей версии показывает только намеренные изменения; размер `.mtlvl`
   в пределах 1,5–5 МБ (типично), вклад в пакет < 100 МБ (C6) учтён.
7. `bake_report.json`: `status = "ok"`, `pages_used ≤ pages_limit`, `seam`-тест текстур пройден,
   `psnr_db ≥ 30` для DXT1-текстур.

## 6. Типовые ошибки валидатора и как их чинить

Формат `issues[]`: `{code, severity, category, path, message, measured, limit, unit, fix_hint}`.
`path` — JSON Pointer на поле-виновника; `measured`/`limit` — числа для быстрой оценки зазора.
Коды с `exit 2`: V-23…V-30, V-41 (бюджет).

| Код | Пример сообщения | Причина | Как чинить |
|---|---|---|---|
| V-01 | `additionalProperties 'foot' not allowed at /gates/2/frame` | опечатка/лишнее поле; `null` вместо отсутствия | убрать поле, свериться со схемой; для `pass_direction` — массив 3 чисел |
| V-01 | `required 'license' missing at /meta` | нет обязательного поля | добавить `meta.license: "CC0-1.0"` |
| V-02 | `duplicate id 'gate_03' in /gates` | два объекта с одним `id` | переименовать (`gate_03` → `gate_06`), обновить ссылки |
| V-03 | `gate_02.checkpoint = 7 has no checkpoint` | индекс чекпоинта не существует | привести `checkpoints[].index` к 0…N−1 и синхронизировать `gate.checkpoint` |
| V-03 | `cp 4 gate_id 'gate_9' not found` | ссылка на несуществующие ворота | исправить `gate_id` |
| V-04 | `prop pr_crane outside bounds+8m: z=108.5` | объект за пределами мира | сдвинуть внутрь `world.bounds` или расширить bounds |
| V-05 | `collider col_shell has 14 open edges` | незамкнутый коллайдер-меш | заменить `collision` на `box`/`convex` или замкнуть меш |
| V-06 | `degenerate triangles 0.4% > 0.1%` | вырожденные треугольники в меше | убрать дубли/нулевой масштаб, перегенерировать меш |
| V-10 | `no ground hit at (34.2, —, -12.7)` | нет пола/коллайдера под точкой трассы | добавить `col_ground` (box, верх y=0) или террейн-коллайдер |
| V-11 | `spawn sp_race_a intersects col_ground` | спавн в геометрии | поднять `altitude_agl_m` (≥ 0.5) или сдвинуть XZ |
| V-12 | `spawn sp_race_a does not see checkpoint 0` | спавн смотрит не на первые ворота | повернуть `spawn.transform.rotation` = quat ворот `gate_00`, поставить за 10–15 м до них |
| G1 | `gate_07 opening 0.50 < 0.60` | проём меньше минимума | `inner_size.width_m/height_m ≥ 0.60` |
| G2 | `gate_02 clearance 0.08 < 0.10` | проём узкий для конверта 0.16 м | увеличить `inner_size` до ≥ 0.52·2 с запасом (рекомендуется ≥ 1.5 м) |
| G3 | `gate_01 pass_direction dot = 0.978 < 0.999` | направление не совпадает с поворотом | `pass_direction = normalize(rot·(0,0,-1))` (см. формулу кватерниона ниже) |
| G4 | `gates 03→04 distance 5.2 < 8.0` | ворота слишком близко | раздвинуть ≥ 8 м (рекомендуется 30–70 м) |
| G4 | `gates 05→00 distance 131.0 > 120.0` | разрыв трассы | добавить промежуточные ворота или сократить радиус кольца |
| G5 | `turn at gate_04 = 96.3° > 90°` | резкий поворот траектории | сдвинуть ворота по окружности (угол 60–72° на кольце), уменьшить разброс радиусов |
| G6 | `corridor of gate_02 intersects col_container_01 at t=-4.2 m` | коридор упирается в коллайдер | убрать/сдвинуть коллайдер (≥ `radius_m` + 0.5 м от оси) или перенести ворота |
| G7 | `gate_05 AABB outside world.bounds` | ворота за границей мира | расширить `world.bounds` или приблизить ворота |
| G8 | `gate width 18 px < 24 px at 23 m` | ворота плохо видны с дистанции решения | увеличить `inner_size` (≥ 1.5 м), сократить дистанцию между воротами |
| G9 | `inner corner outside 90% safe area at gate_01` | ворота вне кадра на подходе | снизить/поднять высоту, уменьшить `approach_m`/наклон |
| V-20 | `segment cp2→cp3 blocked by col_warehouse at 32%` | прямой перелёт между чекпоинтами перекрыт | обойти препятствие воротами/сдвинуть здание, убрать коллайдер с линии |
| V-21 | `climb cp1→cp2 = 41° > 35°` | слишком крутой набор/спуск между чекпоинтами | сгладить высоты ворот (перепад ≤ 0.7·distanсе) |
| V-22 | `lap length 124.7 < 150` | короткий круг (частый случай у 3 ворот) | увеличить радиус кольца (≥ 28 м для 5 ворот) или добавить ворота |
| V-23 | `triangles_level 412300 > 400000` | перебор геометрии уровня | упростить статику/здания, уменьшить `detail_props.max_instances`, LOD-меши |
| V-24 | `triangles_frame 162000 > 150000` | перебор в кадре (оценка из 8 точек) | уменьшить `detail_props`, плотность пропов, `fog.end_m` |
| V-25 | `draw calls 262 > 250` | много батчей | `static: true` для пропов, объединить материалы, атласы текстур |
| V-26 | `lightmap pages 9 > 8` | не хватает страниц 512² | `luxels_per_meter` 8→6 у крупных поверхностей, `lightmap.mode: "vertex"` мелким пропам |
| V-27 | `texture bytes 71.2 MB > 64 MB` | тяжёлые текстуры (RGB565-фолбэк/много 512²) | 512→256, атласы, DXT1, убрать лишние материалы |
| V-28 | `geometry bytes 26.4 MB > 24 MB` | много вершин/индексов | LOD L1/L2, прореживание террейна (96→64), меньше пропов |
| V-29 | `mesh terrain vertex_count 65000 > 60000` | меш слишком детальный | уменьшить `cells` (128→96), разбить на чанки |
| V-30 | `dynamic props 27 > 24` | слишком много `static: false` | перевести в `static: true` (без анимации) или убрать |
| V-31 | `content_hash differs between runs` | ручная правка бинаря/недетерминированная спека | удалить правленый `.mtlvl`, пересобрать `bake-level`; проверить сиды |
| V-33 | `path 'levels\\x\\mesh' must use '/'` | обратные слэши/`..`/абсолютный путь | относительные POSIX-пути в `resource_ref` |
| V-34 | `NaN at /gates/4/pass_direction/1` | деление на ноль/битое число | задать явное число; проверить нормализацию |
| V-36 | `quat norm 1.004 at /gates/1/transform/rotation` | кватернион не единичный | нормировать (`|q| ∈ [0.999, 1.001]`) |
| V-37 | `duplicate geometry 6.2% > 5%` | дубликаты пропов/статики | удалить совпадающие объекты, разнести по позициям |
| V-38 | `nav node 7 unreachable from node 0` | разорван nav-граф | соединить рёбрами или удалить `nav` |
| V-41 | `vram 98.4 MB > 96 MB` | перебор VRAM (текстуры+лайтмапы+геометрия) | уменьшить текстуры/страницы/геометрию (см. V-26…V-28) |

Формула `pass_direction` из кватерниона `q = [x, y, z, w]` (локальный `-Z`):
`v' = v + 2·cross(q.xyz, cross(q.xyz, v) + w·v)`, где `v = (0, 0, -1)`; результат нормируется.
Для поворота только по рысканью (`q = [0, sin(yaw/2), 0, cos(yaw/2)]`) это `(−sin yaw, 0, −cos yaw)`;
`yaw = atan2(−d.x, −d.z)` для желаемого направления `d`.

## 7. Шаблоны уровней (JSON-скелеты)

Во всех шаблонах: `format_version: "1.0"`, `license: "CC0-1.0"`, сид по умолчанию = `seed` из
`gen-level`, геометрия/материалы ссылаются на процедурные ассеты `mesh://…`/`mat://…` (генерируются
`gen-mesh`/`gen-texture`). Ассеты `shared/*` создаются один раз и переиспользуются.

### 7.1 `race_ring` — кольцевая трасса (mode `race`, grid)

6 ворот (2.0 / 1.5 / 1.5 / 1.6 / 1.5 / 1.5 м), круг 353,4 м, высоты 2,2–5,0 м, повороты 32–78°.

```json
{
  "format_version": "1.0",
  "meta": {
    "id": "race_ring", "name": "Race Ring", "mode": "race", "author": "level_agent", "license": "CC0-1.0",
    "description": "Шаблон кольцевой трассы: 6 ворот, круг 353 м, открытый рельеф, склад в центре.",
    "created": "2026-12-15", "modified": "2026-12-15", "difficulty": 2,
    "tags": ["race", "outdoor", "template"], "class": "5inch_open",
    "preview_camera": { "position": [-66.0, 14.0, 42.0], "yaw_deg": 140.0, "pitch_deg": -18.0, "fov_h_deg": 90.0, "cam_tilt_deg": 0.0 },
    "build": { "lightmap_quality": "normal", "bake_bounce": 1, "detail_props": true, "merge_static_props": true }
  },
  "world": {
    "bounds": { "min": [-100.0, -2.0, -100.0], "max": [100.0, 60.0, 100.0] },
    "geometry_mode": "grid",
    "grid": { "cell_size_m": 24.0, "pvs_mode": "heightfield", "pvs_eye_height_m": 1.5 },
    "sky": {
      "kind": "gradient", "zenith_color": [0.1, 0.2, 0.42], "horizon_color": [0.62, 0.58, 0.5], "ground_color": [0.16, 0.14, 0.12],
      "sun": { "direction": [-0.42, 0.72, 0.55], "color": [1.0, 0.92, 0.78], "intensity": 2.2, "angular_radius_deg": 0.8, "disc": true },
      "clouds": { "coverage": 0.42, "scale": 1.3, "speed_m_s": 3.0, "height_m": 1100.0 }, "stars": false
    },
    "fog": { "mode": "exp2", "color": [0.58, 0.56, 0.52], "start_m": 60.0, "end_m": 240.0, "density": 0.0045, "height_falloff": 0.35, "ground_z": 0.0 },
    "ambient": { "color": [0.24, 0.27, 0.33], "intensity": 1.0 },
    "lightmap": { "page_size": 512, "format": "rgb565", "max_pages": 8, "default_luxels_per_meter": 8, "overbright_scale": 2.0, "bounce": 1 },
    "detail_props": { "enabled": true, "max_instances": 3000, "cell_m": 6.0, "rules": [
      { "mesh": "mesh://shared/meshes/bush_small.mtmesh", "density_per_m2": 0.02, "scale_range": [0.7, 1.3], "material": "mat://shared/foliage_atlas", "on_material": "mat://shared/terrain_grass", "max_slope_deg": 30.0 }
    ] }
  },
  "static_geometry": [
    { "id": "sg_terrain", "mesh": "mesh://levels/race_ring/meshes/terrain.mtmesh", "material": { "id": "mat://shared/terrain_grass", "variant": "lightmap" },
      "lightmap": { "mode": "bake", "luxels_per_meter": 6.0, "cast_shadow": false, "receive_shadow": true }, "collision": "mesh" },
    { "id": "sg_warehouse", "mesh": "mesh://shared/meshes/warehouse_12x8x6.mtmesh", "material": { "id": "mat://shared/concrete_wall", "variant": "lightmap" },
      "lightmap": { "mode": "bake", "luxels_per_meter": 8.0 }, "collision": "box" }
  ],
  "props": [
    { "id": "pr_flag_start", "mesh": "mesh://shared/meshes/flag_1x2.mtmesh", "material": { "id": "mat://shared/flag_cloth", "variant": "vertexlit" },
      "transform": { "position": [-55.0, 2.5, 31.5] }, "static": false, "shadow": "blob", "animation": { "kind": "flag", "amplitude_m": 0.12, "frequency_hz": 1.4, "axis": [0.0, 0.0, 1.0] } }
  ],
  "gates": [
    { "id": "gate_00", "kind": "start_finish", "transform": { "position": [-50.2295, 2.6, 29.0], "rotation": [0.0, -0.8875, 0.0, 0.4608] },
      "inner_size": { "width_m": 2.0, "height_m": 2.0 }, "frame": { "thickness_m": 0.09, "depth_m": 0.12, "feet": "poles" },
      "pass_direction": [0.8179, 0.0, 0.5754], "corridor": { "radius_m": 0.8, "approach_m": 18.0, "exit_m": 12.0 }, "checkpoint": 0,
      "style": { "number": 0, "light_color": [0.2, 1.6, 2.4], "light_mode": "chase", "light_intensity": 2.5, "arrow": true, "banner_text": "START" } },
    { "id": "gate_01", "kind": "race", "transform": { "position": [2.3034, 3.2, 65.9598], "rotation": [0.0, -0.4006, 0.0, 0.9163] },
      "inner_size": { "width_m": 1.5, "height_m": 1.5 }, "frame": { "thickness_m": 0.09, "depth_m": 0.12, "feet": "poles" },
      "pass_direction": [0.7341, 0.0, -0.679], "corridor": { "radius_m": 0.55, "approach_m": 18.0, "exit_m": 12.0 }, "checkpoint": 1,
      "style": { "number": 1, "light_color": [2.4, 0.9, 0.15], "light_mode": "chase", "light_intensity": 2.5, "arrow": true } },
    { "id": "gate_02", "kind": "race", "transform": { "position": [48.9406, 2.2, 22.8214], "rotation": [0.0, 0.1276, 0.0, 0.9918] },
      "inner_size": { "width_m": 1.5, "height_m": 1.5 }, "frame": { "thickness_m": 0.09, "depth_m": 0.12, "feet": "poles" },
      "pass_direction": [-0.253, 0.0, -0.9675], "corridor": { "radius_m": 0.55, "approach_m": 18.0, "exit_m": 12.0 }, "checkpoint": 2,
      "style": { "number": 2, "light_color": [2.4, 0.9, 0.15], "light_mode": "chase", "light_intensity": 2.5, "arrow": true } },
    { "id": "gate_03", "kind": "race", "transform": { "position": [35.238, 5.0, -29.5682], "rotation": [0.0, 0.5059, 0.0, 0.8626] },
      "inner_size": { "width_m": 1.6, "height_m": 1.6 }, "frame": { "thickness_m": 0.09, "depth_m": 0.12, "feet": "none" },
      "pass_direction": [-0.8728, 0.0, -0.488], "corridor": { "radius_m": 0.6, "approach_m": 18.0, "exit_m": 12.0 }, "checkpoint": 3,
      "style": { "number": 3, "light_color": [2.4, 0.9, 0.15], "light_mode": "chase", "light_intensity": 2.5, "arrow": true } },
    { "id": "gate_04", "kind": "race", "transform": { "position": [-15.5291, 2.4, -57.9555], "rotation": [0.0, 0.9132, 0.0, 0.4076] },
      "inner_size": { "width_m": 1.5, "height_m": 1.5 }, "frame": { "thickness_m": 0.09, "depth_m": 0.12, "feet": "poles" },
      "pass_direction": [-0.7443, 0.0, 0.6678], "corridor": { "radius_m": 0.55, "approach_m": 18.0, "exit_m": 12.0 }, "checkpoint": 4,
      "style": { "number": 4, "light_color": [2.4, 0.9, 0.15], "light_mode": "chase", "light_intensity": 2.5, "arrow": true } },
    { "id": "gate_05", "kind": "race", "transform": { "position": [-66.9669, 3.0, -11.8081], "rotation": [0.0, -0.9811, 0.0, 0.1934] },
      "inner_size": { "width_m": 1.5, "height_m": 1.5 }, "frame": { "thickness_m": 0.09, "depth_m": 0.12, "feet": "poles" },
      "pass_direction": [0.3795, 0.0, 0.9252], "corridor": { "radius_m": 0.55, "approach_m": 18.0, "exit_m": 12.0 }, "checkpoint": 5,
      "style": { "number": 5, "light_color": [2.4, 0.9, 0.15], "light_mode": "chase", "light_intensity": 2.5, "arrow": true } }
  ],
  "checkpoints": [
    { "index": 0, "gate_id": "gate_00", "transform": { "position": [-50.2295, 2.6, 29.0], "rotation": [0.0, -0.8875, 0.0, 0.4608] }, "radius_m": 1.0, "kind": "gate", "direction": [0.8179, 0.0, 0.5754], "angle_tolerance_deg": 75.0 },
    { "index": 1, "gate_id": "gate_01", "transform": { "position": [2.3034, 3.2, 65.9598], "rotation": [0.0, -0.4006, 0.0, 0.9163] }, "radius_m": 0.75, "kind": "gate", "direction": [0.7341, 0.0, -0.679], "angle_tolerance_deg": 75.0 },
    { "index": 2, "gate_id": "gate_02", "transform": { "position": [48.9406, 2.2, 22.8214], "rotation": [0.0, 0.1276, 0.0, 0.9918] }, "radius_m": 0.75, "kind": "gate", "direction": [-0.253, 0.0, -0.9675], "angle_tolerance_deg": 75.0 },
    { "index": 3, "gate_id": "gate_03", "transform": { "position": [35.238, 5.0, -29.5682], "rotation": [0.0, 0.5059, 0.0, 0.8626] }, "radius_m": 0.8, "kind": "gate", "direction": [-0.8728, 0.0, -0.488], "angle_tolerance_deg": 75.0 },
    { "index": 4, "gate_id": "gate_04", "transform": { "position": [-15.5291, 2.4, -57.9555], "rotation": [0.0, 0.9132, 0.0, 0.4076] }, "radius_m": 0.75, "kind": "gate", "direction": [-0.7443, 0.0, 0.6678], "angle_tolerance_deg": 75.0 },
    { "index": 5, "gate_id": "gate_05", "transform": { "position": [-66.9669, 3.0, -11.8081], "rotation": [0.0, -0.9811, 0.0, 0.1934] }, "radius_m": 0.75, "kind": "gate", "direction": [0.3795, 0.0, 0.9252], "angle_tolerance_deg": 75.0 }
  ],
  "spawn_points": [
    { "id": "sp_race_a", "transform": { "position": [-60.0443, 1.2, 22.0948], "rotation": [0.0, -0.8875, 0.0, 0.4608] }, "kind": "race", "drone_class": "5inch_open", "altitude_agl_m": 1.2, "clearance_check": true },
    { "id": "sp_freestyle", "transform": { "position": [0.0, 1.2, 12.0], "rotation": [0.0, 0.0, 0.0, 1.0] }, "kind": "freestyle", "drone_class": "5inch_open", "altitude_agl_m": 1.2, "clearance_check": true }
  ],
  "colliders": [
    { "id": "col_ground", "type": "box", "transform": { "position": [0.0, -0.5, 0.0] }, "half_extents": [98.0, 0.5, 98.0], "material": { "friction": 0.9, "restitution": 0.05, "surface": "dirt" }, "flags": ["solid"] },
    { "id": "col_warehouse", "type": "box", "transform": { "position": [0.0, 3.0, 0.0] }, "half_extents": [6.0, 3.0, 4.0], "material": { "friction": 0.6, "restitution": 0.2, "surface": "concrete" }, "flags": ["solid"] }
  ],
  "race": {
    "laps": 3, "time_limit_s": 210.0, "class": "5inch_open", "require_gate_order": true, "countdown_s": 3.0,
    "start_gate": "gate_00", "finish_gate": "gate_00",
    "respawn": { "mode": "last_checkpoint", "delay_s": 1.5, "max_respawns": 3 },
    "penalties": { "missed_gate_s": 5.0, "wrong_direction": "ignore" },
    "leaderboard": { "track_id": "race_ring_v1" }
  }
}
```

### 7.2 `bando` — заброшенный склад + двор (mode `freestyle`, BSP)

Чистый фристайл-спот без ворот и чекпоинтов (`gates: []`, `checkpoints: []`, `race: {}`); если
нужны ворота — добавляйте их по правилам G1–G9. Склад 16×10×6 м в центре, двор 80×80 м.

```json
{
  "format_version": "1.0",
  "meta": {
    "id": "bando_yard", "name": "Bando Yard", "mode": "freestyle", "author": "level_agent", "license": "CC0-1.0",
    "description": "Шаблон бандо: склад 16x10x6 м (BSP, 2 проёма) и двор 60x60 м с контейнерами и рампой.",
    "created": "2026-12-15", "modified": "2026-12-15", "difficulty": 3,
    "tags": ["freestyle", "bando", "bsp", "template"], "class": "5inch_freestyle",
    "preview_camera": { "position": [26.0, 12.0, 28.0], "yaw_deg": 225.0, "pitch_deg": -20.0, "fov_h_deg": 90.0, "cam_tilt_deg": 0.0 },
    "build": { "lightmap_quality": "normal", "bake_bounce": 1, "detail_props": true, "merge_static_props": true }
  },
  "world": {
    "bounds": { "min": [-40.0, -2.0, -40.0], "max": [40.0, 40.0, 40.0] },
    "geometry_mode": "bsp",
    "bsp": { "max_leaf_size_m": 8.0, "min_plane_thickness_m": 0.125, "pvs_compress": "rle", "max_leafs": 2048 },
    "sky": {
      "kind": "gradient", "zenith_color": [0.12, 0.18, 0.34], "horizon_color": [0.55, 0.52, 0.47], "ground_color": [0.14, 0.13, 0.12],
      "sun": { "direction": [0.35, 0.62, -0.70], "color": [1.0, 0.88, 0.72], "intensity": 1.9, "angular_radius_deg": 0.9, "disc": true },
      "clouds": { "coverage": 0.55, "scale": 1.1, "speed_m_s": 2.0, "height_m": 900.0 }, "stars": false
    },
    "fog": { "mode": "linear", "color": [0.5, 0.49, 0.47], "start_m": 30.0, "end_m": 120.0, "density": 0.008, "height_falloff": 0.1, "ground_z": 0.0 },
    "ambient": { "color": [0.22, 0.24, 0.28], "intensity": 1.0 },
    "lightmap": { "page_size": 512, "format": "rgb565", "max_pages": 8, "default_luxels_per_meter": 8, "overbright_scale": 2.0, "bounce": 1 },
    "detail_props": { "enabled": true, "max_instances": 1200, "cell_m": 6.0, "rules": [
      { "mesh": "mesh://shared/meshes/bush_small.mtmesh", "density_per_m2": 0.015, "scale_range": [0.6, 1.2], "material": "mat://shared/foliage_atlas", "on_material": "mat://shared/ground_dirt", "max_slope_deg": 20.0 }
    ] }
  },
  "static_geometry": [
    { "id": "sg_yard_ground", "mesh": "mesh://levels/bando_yard/meshes/yard_ground.mtmesh", "material": { "id": "mat://shared/asphalt_tarmac", "variant": "lightmap", "uv_scale": [1.0, 1.0] },
      "lightmap": { "mode": "bake", "luxels_per_meter": 6.0, "cast_shadow": false, "receive_shadow": true }, "collision": "mesh" },
    { "id": "sg_warehouse", "mesh": "mesh://levels/bando_yard/meshes/warehouse_shell.mtmesh", "material": { "id": "mat://shared/concrete_wall", "variant": "lightmap", "uv_scale": [1.0, 1.0] },
      "lightmap": { "mode": "bake", "luxels_per_meter": 8.0 }, "collision": "mesh", "flags": ["two_sided"] }
  ],
  "props": [
    { "id": "pr_container_a", "mesh": "mesh://shared/meshes/container_20ft.mtmesh", "material": { "id": "mat://shared/metal_painted_rust" },
      "transform": { "position": [22.0, 0.0, -14.0] }, "static": true, "shadow": "blob",
      "collider": { "type": "box", "half_extents": [6.06, 1.295, 2.44], "offset": [0.0, 1.295, 0.0] } },
    { "id": "pr_container_b", "mesh": "mesh://shared/meshes/container_20ft.mtmesh", "material": { "id": "mat://shared/metal_galv" },
      "transform": { "position": [22.0, 2.59, -14.0], "rotation": [0.0, 0.2164, 0.0, 0.9763] }, "static": true, "shadow": "blob",
      "collider": { "type": "box", "half_extents": [6.06, 1.295, 2.44], "offset": [0.0, 1.295, 0.0] } },
    { "id": "pr_ramp_a", "mesh": "mesh://shared/meshes/ramp_3x1_2.mtmesh", "material": { "id": "mat://shared/metal_painted_rust" },
      "transform": { "position": [-22.0, 0.0, 8.0] }, "static": true, "shadow": "projected",
      "collider": { "type": "box", "half_extents": [1.5, 0.75, 3.0], "offset": [0.0, 0.75, 0.0] } },
    { "id": "pr_flag_a", "mesh": "mesh://shared/meshes/flag_1x2.mtmesh", "material": { "id": "mat://shared/flag_cloth", "variant": "vertexlit" },
      "transform": { "position": [-9.5, 2.5, 9.0] }, "static": false, "shadow": "blob", "animation": { "kind": "flag", "amplitude_m": 0.12, "frequency_hz": 1.4, "axis": [0.0, 0.0, 1.0] } },
    { "id": "pr_tree_a", "mesh": "mesh://shared/meshes/tree_oak_small.mtmesh", "material": { "id": "mat://shared/foliage_atlas", "variant": "masked" },
      "transform": { "position": [-28.0, 0.0, -26.0] }, "static": true, "shadow": "blob" }
  ],
  "gates": [],
  "checkpoints": [],
  "spawn_points": [
    { "id": "sp_freestyle", "transform": { "position": [0.0, 1.2, 24.0], "rotation": [0.0, 0.0, 0.0, 1.0] }, "kind": "freestyle", "drone_class": "5inch_freestyle", "altitude_agl_m": 1.2, "clearance_check": true },
    { "id": "sp_respawn", "transform": { "position": [0.0, 2.0, 0.0], "rotation": [0.0, 0.0, 0.0, 1.0] }, "kind": "respawn", "drone_class": "5inch_freestyle", "altitude_agl_m": 2.0, "clearance_check": true }
  ],
  "colliders": [
    { "id": "col_ground", "type": "box", "transform": { "position": [0.0, -0.5, 0.0] }, "half_extents": [39.0, 0.5, 39.0], "material": { "friction": 0.9, "restitution": 0.05, "surface": "dirt" }, "flags": ["solid"] }
  ],
  "audio_emitters": [
    { "id": "amb_hum", "position": [0.0, 5.0, 0.0], "sound": "snd://amb/industrial_hum", "gain_db": -12.0, "radius_m": 40.0, "loop": true }
  ],
  "race": {}
}
```

### 7.3 `freestyle_spot` — площадка с 5 фристайл-воротами (mode `freestyle`, grid)

5 ворот 2.0×2.0 м на кольце R = 28 м (хорда 32,9 м, поворот 72°, круг 164,7 м), пропы в центре
(радиус ≤ 12 м, вне коридоров).

```json
{
  "format_version": "1.0",
  "meta": {
    "id": "freestyle_spot", "name": "Freestyle Spot", "mode": "freestyle", "author": "level_agent", "license": "CC0-1.0",
    "description": "Шаблон фристайл-спота: 5 ворот-колец 2x2 м, центральная зона с контейнерами, рампами и деревьями.",
    "created": "2026-12-15", "modified": "2026-12-15", "difficulty": 3,
    "tags": ["freestyle", "outdoor", "gates", "template"], "class": "5inch_freestyle",
    "preview_camera": { "position": [0.0, 26.0, 44.0], "yaw_deg": 180.0, "pitch_deg": -32.0, "fov_h_deg": 90.0, "cam_tilt_deg": 0.0 },
    "build": { "lightmap_quality": "normal", "bake_bounce": 1, "detail_props": true, "merge_static_props": true }
  },
  "world": {
    "bounds": { "min": [-50.0, -2.0, -50.0], "max": [50.0, 40.0, 50.0] },
    "geometry_mode": "grid",
    "grid": { "cell_size_m": 16.0, "pvs_mode": "heightfield", "pvs_eye_height_m": 1.5 },
    "sky": {
      "kind": "gradient", "zenith_color": [0.11, 0.21, 0.40], "horizon_color": [0.60, 0.57, 0.52], "ground_color": [0.15, 0.14, 0.12],
      "sun": { "direction": [0.45, 0.70, 0.55], "color": [1.0, 0.93, 0.80], "intensity": 2.1, "angular_radius_deg": 0.8, "disc": true },
      "clouds": { "coverage": 0.38, "scale": 1.2, "speed_m_s": 2.5, "height_m": 1000.0 }, "stars": false
    },
    "fog": { "mode": "exp2", "color": [0.57, 0.56, 0.53], "start_m": 50.0, "end_m": 180.0, "density": 0.006, "height_falloff": 0.25, "ground_z": 0.0 },
    "ambient": { "color": [0.25, 0.27, 0.32], "intensity": 1.0 },
    "lightmap": { "page_size": 512, "format": "rgb565", "max_pages": 8, "default_luxels_per_meter": 8, "overbright_scale": 2.0, "bounce": 1 },
    "detail_props": { "enabled": true, "max_instances": 800, "cell_m": 6.0, "rules": [
      { "mesh": "mesh://shared/meshes/grass_tuft.mtmesh", "density_per_m2": 0.3, "scale_range": [0.7, 1.3], "material": "mat://shared/foliage_atlas", "on_material": "mat://shared/terrain_grass", "max_slope_deg": 25.0 }
    ] }
  },
  "static_geometry": [
    { "id": "sg_terrain", "mesh": "mesh://levels/freestyle_spot/meshes/terrain.mtmesh", "material": { "id": "mat://shared/terrain_grass", "variant": "lightmap" },
      "lightmap": { "mode": "bake", "luxels_per_meter": 6.0, "cast_shadow": false, "receive_shadow": true }, "collision": "mesh" }
  ],
  "props": [
    { "id": "pr_container_a", "mesh": "mesh://shared/meshes/container_20ft.mtmesh", "material": { "id": "mat://shared/metal_painted_rust" },
      "transform": { "position": [-4.0, 0.0, 2.0] }, "static": true, "shadow": "blob",
      "collider": { "type": "box", "half_extents": [6.06, 1.295, 2.44], "offset": [0.0, 1.295, 0.0] } },
    { "id": "pr_ramp_a", "mesh": "mesh://shared/meshes/ramp_3x1_2.mtmesh", "material": { "id": "mat://shared/wood_planks" },
      "transform": { "position": [6.0, 0.0, 2.0] }, "static": true, "shadow": "projected",
      "collider": { "type": "box", "half_extents": [1.5, 0.75, 3.0], "offset": [0.0, 0.75, 0.0] } },
    { "id": "pr_tree_a", "mesh": "mesh://shared/meshes/tree_oak_small.mtmesh", "material": { "id": "mat://shared/foliage_atlas", "variant": "masked" },
      "transform": { "position": [-9.0, 0.0, -6.0] }, "static": true, "shadow": "blob" },
    { "id": "pr_flag_a", "mesh": "mesh://shared/meshes/flag_1x2.mtmesh", "material": { "id": "mat://shared/flag_cloth", "variant": "vertexlit" },
      "transform": { "position": [0.0, 2.5, 30.5] }, "static": false, "shadow": "blob", "animation": { "kind": "flag", "amplitude_m": 0.12, "frequency_hz": 1.5, "axis": [0.0, 0.0, 1.0] } }
  ],
  "gates": [
    { "id": "gate_00", "kind": "freestyle", "transform": { "position": [0.0, 2.8, 28.0], "rotation": [0.0, 0.454, 0.0, 0.891] },
      "inner_size": { "width_m": 2.0, "height_m": 2.0 }, "frame": { "thickness_m": 0.09, "depth_m": 0.12, "feet": "poles" },
      "pass_direction": [-0.809, 0.0, -0.5878], "corridor": { "radius_m": 0.8, "approach_m": 18.0, "exit_m": 12.0 }, "checkpoint": 0,
      "style": { "number": 0, "light_color": [0.2, 1.6, 2.4], "light_mode": "pulse", "light_intensity": 2.5, "arrow": true } },
    { "id": "gate_01", "kind": "freestyle", "transform": { "position": [-26.6296, 4.0, 8.6525], "rotation": [0.0, -0.1564, 0.0, 0.9877] },
      "inner_size": { "width_m": 2.0, "height_m": 2.0 }, "frame": { "thickness_m": 0.09, "depth_m": 0.12, "feet": "none" },
      "pass_direction": [0.309, 0.0, -0.9511], "corridor": { "radius_m": 0.8, "approach_m": 18.0, "exit_m": 12.0 }, "checkpoint": 1,
      "style": { "number": 1, "light_color": [2.4, 0.9, 0.15], "light_mode": "pulse", "light_intensity": 2.5, "arrow": true } },
    { "id": "gate_02", "kind": "freestyle", "transform": { "position": [-16.458, 3.2, -22.6525], "rotation": [0.0, -0.7071, 0.0, 0.7071] },
      "inner_size": { "width_m": 2.0, "height_m": 2.0 }, "frame": { "thickness_m": 0.09, "depth_m": 0.12, "feet": "poles" },
      "pass_direction": [1.0, 0.0, 0.0], "corridor": { "radius_m": 0.8, "approach_m": 18.0, "exit_m": 12.0 }, "checkpoint": 2,
      "style": { "number": 2, "light_color": [2.4, 0.9, 0.15], "light_mode": "pulse", "light_intensity": 2.5, "arrow": true } },
    { "id": "gate_03", "kind": "freestyle", "transform": { "position": [16.458, 4.6, -22.6525], "rotation": [0.0, -0.9877, 0.0, 0.1564] },
      "inner_size": { "width_m": 2.0, "height_m": 2.0 }, "frame": { "thickness_m": 0.09, "depth_m": 0.12, "feet": "none" },
      "pass_direction": [0.309, 0.0, 0.9511], "corridor": { "radius_m": 0.8, "approach_m": 18.0, "exit_m": 12.0 }, "checkpoint": 3,
      "style": { "number": 3, "light_color": [2.4, 0.9, 0.15], "light_mode": "pulse", "light_intensity": 2.5, "arrow": true } },
    { "id": "gate_04", "kind": "freestyle", "transform": { "position": [26.6296, 3.0, 8.6525], "rotation": [0.0, 0.891, 0.0, 0.454] },
      "inner_size": { "width_m": 2.0, "height_m": 2.0 }, "frame": { "thickness_m": 0.09, "depth_m": 0.12, "feet": "poles" },
      "pass_direction": [-0.809, 0.0, 0.5878], "corridor": { "radius_m": 0.8, "approach_m": 18.0, "exit_m": 12.0 }, "checkpoint": 4,
      "style": { "number": 4, "light_color": [2.4, 0.9, 0.15], "light_mode": "pulse", "light_intensity": 2.5, "arrow": true } }
  ],
  "checkpoints": [
    { "index": 0, "gate_id": "gate_00", "transform": { "position": [0.0, 2.8, 28.0], "rotation": [0.0, 0.454, 0.0, 0.891] }, "radius_m": 1.0, "kind": "gate", "direction": [-0.809, 0.0, -0.5878], "angle_tolerance_deg": 75.0 },
    { "index": 1, "gate_id": "gate_01", "transform": { "position": [-26.6296, 4.0, 8.6525], "rotation": [0.0, -0.1564, 0.0, 0.9877] }, "radius_m": 1.0, "kind": "gate", "direction": [0.309, 0.0, -0.9511], "angle_tolerance_deg": 75.0 },
    { "index": 2, "gate_id": "gate_02", "transform": { "position": [-16.458, 3.2, -22.6525], "rotation": [0.0, -0.7071, 0.0, 0.7071] }, "radius_m": 1.0, "kind": "gate", "direction": [1.0, 0.0, 0.0], "angle_tolerance_deg": 75.0 },
    { "index": 3, "gate_id": "gate_03", "transform": { "position": [16.458, 4.6, -22.6525], "rotation": [0.0, -0.9877, 0.0, 0.1564] }, "radius_m": 1.0, "kind": "gate", "direction": [0.309, 0.0, 0.9511], "angle_tolerance_deg": 75.0 },
    { "index": 4, "gate_id": "gate_04", "transform": { "position": [26.6296, 3.0, 8.6525], "rotation": [0.0, 0.891, 0.0, 0.454] }, "radius_m": 1.0, "kind": "gate", "direction": [-0.809, 0.0, 0.5878], "angle_tolerance_deg": 75.0 }
  ],
  "spawn_points": [
    { "id": "sp_freestyle", "transform": { "position": [8.09, 1.2, 33.878], "rotation": [0.0, 0.454, 0.0, 0.891] }, "kind": "freestyle", "drone_class": "5inch_freestyle", "altitude_agl_m": 1.2, "clearance_check": true },
    { "id": "sp_respawn", "transform": { "position": [0.0, 1.5, 0.0], "rotation": [0.0, 0.0, 0.0, 1.0] }, "kind": "respawn", "drone_class": "5inch_freestyle", "altitude_agl_m": 1.5, "clearance_check": true }
  ],
  "colliders": [
    { "id": "col_ground", "type": "box", "transform": { "position": [0.0, -0.5, 0.0] }, "half_extents": [48.0, 0.5, 48.0], "material": { "friction": 0.9, "restitution": 0.05, "surface": "grass" }, "flags": ["solid"] }
  ],
  "race": {}
}
```

## 8. Чек-лист «уровень готов»

- [ ] `level.json` проходит `mtool validate --strict` с exit 0 (0 errors, 0 warnings); `report_hash` записан.
- [ ] `budgets` отчёта: все `status = "ok"`; по треугольникам/байтам запас ≥ 15 % до лимита.
- [ ] Ворота: G1–G9 чисто; проёмы ≥ 1.5 м (рекомендация), `pass_direction` совпадает с поворотом,
      коридоры свободны, `approach_m`/`exit_m` не пересекают стены и пропы.
- [ ] Спавн: `race`-спавн за 10–15 м до стартовых ворот, смотрит на `gate_00`; `altitude_agl_m`
      задан, `clearance_check` включён.
- [ ] Пол покрыт (`col_ground`/террейн): V-10 без «дыр» на 200 точках трассы.
- [ ] `mtool gen-mesh`/`gen-texture --all` → exit 0; манифесты: LOD-бюджеты и `clearance.passes_g2 = true`.
- [ ] Текстуры: `seam.pass = true`, `psnr_db ≥ 30` (DXT1), размеры 256²/512² (степени 2).
- [ ] `mtool preview --renderer map` → PNG просмотрен: ворота, стрелки, коридоры, спавн, коллайдеры.
- [ ] `mtool bake-level … --release --strip-editor --check-determinism` → exit 0; `.mtlvl` 1,5–5 МБ;
      `bake_report.status = "ok"`, `pages_used ≤ 8`, `pages_hash` стабилен.
- [ ] `mtool preview … --renderer ref` (если доступен `mt_ref_render`) → PNG не чёрный, SSIM с эталоном ≥ 0.98 (CI Agent 05).
- [ ] `mtool registry update` + `registry lock` + `registry verify --check-license --lock` → exit 0.
- [ ] `mtool diff` с предыдущей версией — только намеренные изменения; `assets.lock.json` обновлён.
- [ ] Коммит содержит `level.json`, `gen/*.gen.json`, `materials/*.mat.json`, `.mtlvl`, отчёты и PNG;
      сообщение коммита — с `source_hash` и `content_hash` (см. §9).
- [ ] Пакет (C6): вклад уровня в дистрибутив учтён, суммарно < 100 МБ (`check_size.py`, Agent 08).

## 9. Коммит и PR

* Файлы: `levels/<id>/level.json`, `levels/<id>/gen/*`, `levels/<id>/materials/*`, `levels/<id>/<id>.mtlvl`,
  `out/<id>/validation_report.json`, `out/<id>/bake_report.json`, `out/<id>/preview.png`, `assets/registry.json`,
  `assets.lock.json`. Бинарные `.mtlvl`/`.mtmesh`/`.mttex` не мержатся вручную — только пересборкой.
* Сообщение коммита (шаблон): `level(<id>): <краткое изменение>` + тело:
  `source_hash=0x… content_hash=0x… triangles=… lightmap_pages=… validate=0 errors bake=0 ok`.
* PR: приложить `preview.png` (map + ref) и diff отчёта `mtool diff --include-stats`; ревьюер проверяет
  бюджеты, детерминизм (CI `lvl-determinism`) и визуал; при изменении `level_schema.json` или
  `binary_format` — метка «contract-change» (Agent 01/05).
