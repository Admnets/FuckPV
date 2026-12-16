# ADR-029 — Уровни Stage 3: схема 1.1 и каталог props, привязка материалов, draw calls/detail props, границы

**Дата:** 2026-12-16. **Статус:** принято оркестратором по итогам ресерча `01_levels_common`
(`docs/current_research/01_levels_common/report.md`, PR #42, `ead0304`) и ответов Product Owner
2026-12-16 (L-059).

## Контекст
Ресерч `01_levels_common` (и артефакты в его папке) зафиксировал:
- текущий пайплайн доводит `level.json` 1.0 до `.mtlvl` v1 и рендера, но не умеет связывать
  материалы с текстурами (`MATL.diffuse_tex/detail_tex = 0xFFFFFFFF`), не имеет генераторов
  `mtool gen-mesh/gen-texture`, сборщика `.mtbs` и `mtlvl_build --lightmap-dir`;
- каждый видимый `SURF`/`PROP` в рантайме — отдельный draw call; merge статических пропов и
  генерация `detail_props` не реализованы (V-25 не учитывает инстансы);
- PO утвердил концепцию «УРОВЕНЬ — неизменяемая локация, ТРАССА — изменяемое дополнение»:
  трассы после MVP, в MVP элементы трассы — обычные пропы в `level.json` без механики таймера;
  слой трассы спроектировать без механики; переиспользуемые объекты — каталог props +
  `.mtmesh`/`.mttex` + JSON-манифест; PO-решения 2026-12-16 по бюджетам, границам, текстурам,
  элементам трасс и приёмке T-042.

## Решение

### 1. Схема уровня 1.1 (JSON) и слой `track`
- Принимается **аддитивная схема `1.1`** по проекту `01_levels_common`:
  `format_version: "1.0" | "1.1"`; новые опциональные поля: `track` (маршрут-ориентир без
  механики: `id`, `kind`, `closed`, `route.nodes[]`, `elements[]`), `world.out_of_bounds`,
  `material_ref.diffuse`/`detail` (`tex://...mttex`), `props[].prefab` (и аналогично в
  `static_geometry[]`/`track.elements[]`), в 1.1 `race` может отсутствовать или быть `{}`.
- Каноническая схема 1.1 хранится **вне `research/`** (read-only архив): `tools/schemas/`
  (например, `tools/schemas/level_schema_1_1.json`); схема 1.0 в `research/05_graphics_levels/`
  не изменяется. Валидатор/компилятор принимают `1.0` и `1.1`; файлы 1.0 компилируются
  байт-в-байт как раньше (регрессия: фикстура `example_level.mtlvl` 15816 Б,
  `content_hash=0x7a2a3b5f73850db7`).
- `.mtlvl` в MVP остаётся **v1** и не получает новых секций; `track` в MVP не компилируется
  (будущая секция `TRCK` — пост-MVP, только план в отчёте 01 §6.4).
- MVP-уровни: `meta.mode = "freestyle"`, без `gates[]`/`checkpoints[]`/race-механики; визуальные
  ворота/флаги/маркеры — `props[]`/`static_geometry[]` (в т.ч. в `race_ring` — хардкод пропов).
  В `race_ring` добавляется опциональный слой `track` как справочный маршрут (решение PO
  2026-12-16): без таймера/очков/обязательного порядка; проверки `T-01…T-10` из отчёта 01.
- Валидатор 1.1 добавляет проверки `T-01…T-10` (track/prefab), `F-01…F-06` и ассетные
  бюджеты; `mtool validate` — официальная точка входа (обёртка над `mtlvl_build.py validate`
  в T-038/39), с продуктовым лимитом ≤150k tris на уровень как **error** (цель 50–100k —
  warning; канонические V-23 400k/V-24 не отменяются).

### 2. Каталог переиспользуемых объектов (props) и `prefab://`
- Раскладка: `assets/props/<namespace>/<category>/<id>/` с `prop.json` (`mt_prop-1.0`),
  `.mtmesh`, `.mttex`, `gen/*.gen.json`; индекс `assets/props/catalog.json`
  (`mt_props_catalog-1.0`, сортировка по `id`, `manifest_hash`). Схема и примеры —
  `docs/current_research/01_levels_common/props_catalog.schema.proposed.json` и примеры рядом.
- Ссылка из `level.json`: `"prefab": "prefab://<namespace>/<category>/<id>"` (схема `prefab://`
  уже разрешена `resource_ref`); `transform`/`material_patch`/`collider` — на уровне. Резолвер
  (T-038) разворачивает `prefab` в `mesh`/`material`/`collider` до `validate`/`compile`;
  `props[]` остаётся в `PROP`/`MATL`/`MESI`/`MESD`, `static_geometry[]` — в `SURF`/`MESI`/`MESD`.
  Бинарный формат `.mtlvl` не меняется. Объекты каталога — только собственная процедурная
  генерация, `license: CC0-1.0` (PO 2026-12-16; совместимо с GPL-3.0-or-later продукта).
- Валидатор с `--props-dir` проверяет существование манифеста, тип, габариты/AABB, коллизии,
  бюджеты, `caps.lightmap` для `static_geometry`; id/uri совпадают, пути относительные POSIX.

### 3. Привязка материал→текстура (блокер визуала)
- Канонический способ для MVP — аддитивные поля `material_ref.diffuse` и `material_ref.detail`
  (`tex://...mttex`) в схеме 1.1 (а также `materials[].diffuse/detail` в `prop.json` каталога).
  Вариант с обязательными `materials/*.mat.json` для MVP не требуется (совместим, но не
  канон). В `mtlvl_build.py` (T-039) это должно заполнять `MATL.diffuse_tex`/`detail_tex`
  индексом соответствующей записи `TEXI` (а не `0xFFFFFFFF`) и включать текстуры в `TEXD`.
- Критерий приёмки T-039: собранный `.mtlvl` содержит ненулевые привязки материалов к `TEXI`
  и реально отображается в `rr_ref`/GL (без ручного патча байтов, как в `make_synthetic.py`).

### 4. Draw calls, merge статики и `detail_props`
- В рантайме Stage 3 каждый видимый `SURF`/`PROP` = 1 draw call (`docs/current_research/
  01_levels_common/report.md` §4.2/вывод 8). **Merge статических пропов и генерация
  `detail_props` в MVP не реализуются**; `detail_props.enabled = false` в уровнях MVP.
  Оценки DC в отчётах 02/03, предполагавшие merge/detail, пересчитываются по фактическому
  числу видимых `SURF`+`PROP`.
- Конвенция контента: **≤150–200 видимых `SURF`+`PROP`** на уровень/кадр (жёсткий предел
  бюджета — ≤250 draw calls). `V-25` не является единственной оценкой; фактические
  `draw_calls/triangles` берутся из `rr_stats` в T-042 (`mt_gl_smoke --bench`).
- Если реальные сцены A/B/C превысят 250 DC — отдельная задача на merge/инстансинг
  (пост-MVP/отдельный срез), а не тихая деградация бюджета. `tint/uv_scale/uv_offset/emissive/
  lightmap_rect/mip` в GL-пути доводятся до паритета с `rr_ref` в T-042 (R-04).

### 5. Границы уровня, выход за границы и respawn
- В схему 1.1 добавляется `world.out_of_bounds`: `enabled` (default true), `hard_wall` (true),
  `warning_distance_m` (по умолчанию 8 м / 3 м — значение задаётся в уровне),
  `respawn_after_s` в диапазоне 5…10 с, `respawn_point` (id из `spawn_points[]`,
  по умолчанию `kind="respawn"`), `warning_message_key` (RU/EN в UI). Поля необязательны,
  дефолты применяет приложение.
- Для обоих MVP-уровней твёрдые границы задаются невидимыми `box`-коллайдерами в `colliders[]`
  (4 стены по `world.bounds` + потолок, стык встык без пересечений >1 мм — V-09), в дополнение
  к `world.bounds`. Предупреждение «вернуться в границы» и respawn по таймеру 5–10 с —
  механика `mt_app` **Stage 4** (детерминированно от тика); `triggers[]` — опционально,
  не канон для таймера. Уровень 03 (`bando`) приводится к этой же схеме при T-041.
- Врата/рамы ворот `race_ring`: по решению PO 2026-12-16 — **полный коллайдер с проёмом**
  (сегменты рамы/стоек в `colliders[]` вокруг проёма, без перекрытия прохода; проверить V-09
  и G6/коридоры). Ворота остаются пропами (без `gates[]`).

### 6. Ответы Product Owner 2026-12-16 (14 вопросов, L-059)
- Лимит треугольников: **≤150k tris на уровень** (error в валидаторе); цель 50–100k —
  warning; оценка `race_ring` ≈10–12k tris **принята** (искусственно не добивать).
- Лицензия уровней/ассетов: **CC0-1.0** (`meta.license`, `prop.license`), собственная
  процедурная генерация.
- Класс дрона: добавить **`7inch_longrange`** в enum `meta.class`/`spawn_point.drone_class`
  в схеме 1.1 (уровни доступны всем пресетам).
- RU/EN: в генератор шрифта (T-038) добавить **кириллицу**; PNG-примеры T-043, уже
  поставленные в работу с ASCII-надписями по `texture_request.md`, остаются ASCII-артефактами
  исследования; при необходимости RU-надписи в уровнях генерируются кириллическим шрифтом.
- Коммит: **исходники + финальный `.mtlvl` + golden-хеши** (`level.json`, `gen/*`,
  `assets/props/**` манифесты/спеки, `.mtlvl`, golden); `.mtmesh`/`.mttex`/лайтмапы
  пересобираются и сверяются побайтово; PNG-примеры — только в папках исследований.
- T-042: замеры/SSIM — сцена с **`RR_FLAG_NO_POST`** (пост/OSD/UI — Stage 4), отдельно
  указать ограничение в отчёте.
- `bando`: масштаб **160×120×46 м** (ядро 144×104 м); элементы трассы — **только `props[]`**
  (0 `gates[]`: 4 кольца, 6 флагов, 6 баннеров, 12 стрелок, 16 конусов).
- `race_ring`: 6 динамических флагов (`static=false`) допустимо; ворота — полный коллайдер с
  проёмом (см. п.5).
- `audio_emitters`, `nav`, `wind_volumes` в уровнях MVP — **пустые**.
- `mtool validate` + продуктовый лимит 150k — вводить в T-038/T-039 (error); `registry`,
  `diff`, `--full`, декодер V-32 — отложить на пост-MVP.
- Слой `track` (справочный маршрут без механики) — **включить в `race_ring`**.

## Влияние
- **T-038** (Dev-H): stdlib-генераторы `mtool gen-mesh`/`gen-texture` (включая шрифт с
  кириллицей), каталог props `mt_prop-1.0`/`mt_props_catalog-1.0` + резолвер `prefab://`,
  схема 1.1 в `tools/schemas/`, поддержка `format_version` 1.0/1.1 в валидаторе/компиляторе,
  `mtool validate/compile/info/check-source`, тесты. Существующая фикстура 1.0 — байт-в-байт.
- **T-039** (Dev-H/Dev-D): сборщик `.mtbs`, `mtool bake-lightmaps`/`bake-level`,
  `mtlvl_build --lightmap-dir`, заполнение `MATL.diffuse_tex/detail_tex` из
  `material_ref.diffuse/detail`, валидатор с `--asset-dir`/`--props-dir` (T-*, F-*, лимит
  150k), реальный расчёт страниц лайтмапов ≤8×512².
- **T-040 / T-041**: контент `race_ring`/`bando` по схеме 1.1 с учётом решений (track в
  `race_ring`; коллайдеры ворот с проёмом; `world.out_of_bounds` + стены/потолок; без
  `detail_props`; лимит видимых объектов; CC0-1.0; маршруты и объекты из отчётов 02/03).
- **T-042**: golden/SSIM и `--bench` на реальных уровнях с `NO_POST`; фактические DC/tris/VRAM
  и 60 FPS; исправление GL-паритета (R-04) при необходимости.
- **T-043** (Dev-H, запущена): PNG-примеры текстур 02/03 (16+17) по `texture_request.md` в
  ветке `task/T-043-research-texture-samples`; после приёмки PNG исследователи 02/03 переводят
  отчёты в `review`.
- Риски: без merge статики число draw calls зависит от дисциплины контента (T-042 покажет
  факт); привязка материалов и `--lightmap-dir` — обязательные объёмы T-039; кириллица в
  генераторе шрифта расширяет T-038; коллайдеры ворот требуют проверки V-09/коридоров; web-
  форматы текстур (ETC1/RGBA4444) остаются Stage 5.
- `include/mt_api/*` не изменяется; `research/` не редактируется; новых зависимостей нет.
