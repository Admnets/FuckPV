# handoff: render_retro — Stage 3: `.mtlvl` (T-009), шейдеры (T-020), `mtool preview` (T-021), рантайм шейдеров (T-023), GL-ядро (T-024/T-028), CPU `rr_ref`/`mt_ref_render` (T-026), BSP/PVS (T-027), OCTR/GRID/LOD (T-030), `mtbake` (T-029)

**Состояние:** реализованы (а) детерминированный компилятор/валидатор JSON→`.mtlvl` в
`tools/mtlvl_build.py` (stdlib Python, без внешних зависимостей), (б) CPU-загрузчик/валидатор
`.mtlvl` в модуле `render_retro` (`src/render/`, C17, без GL/окна/glad/SDL) по замороженному
`include/mt_api/render_retro.h` (v0.2) и канону
`research/05_graphics_levels/binary_format_mtlvl.md` (v1, LE), (в) офлайн-конвейер шейдеров
`shaders/` + `tools/shader_gen.py` (T-020, 12 программ, 25 вариантов × 2 диалекта = 50
заголовков; с T-023 — ещё C-каталог `shader_catalog.h/.c`), (г) детерминированное PNG-превью
уровня без GPU `tools/mtool.py preview` (T-021, `--renderer map`/`auto`, `--mode map|top`),
(д) рантайм шейдеров `rr_shader.c/.h` + приватный `rr_gl.h` (T-023: выбор программы/варианта по
material class/флагам, разбиение блоба по `//#stage fragment` с префиксом fragment, компиляция/
линковка/кэш/униформы через таблицу `rr_gl_api`, mock-GL тест), (е) GL-ядро слой 1 в
`rr_core.c/.h` (T-024: привязка расширенной таблицы `rr_gl_api`, `rr_init`/`rr_shutdown`/
`rr_resize`, `rr_get_caps`, RT/FBO, профили качества, статистика и интеграция `rr_shader_init`;
только mock-GL, без реального GL/окна) и (ж) эталонный CPU-растеризатор `rr_ref`
(`src/render/ref/rr_ref.c`, T-026), CLI `mt_ref_render` (собственный stdlib PNG-энкодер) и
`mtool preview --renderer ref` (выбор `auto`/`ref`/`map`, `--ref-renderer`/`MT_REF_RENDER`), а
также (з) `BSPL`/`LEAF`/`PVSD` и `geometry_mode=bsp` в компиляторе `.mtlvl` и CPU-загрузчике
(T-027: осевое BSP-деление, консервативный PVS, приватные read-only view), (и) GL-ядро слой 2a —
upload текстур/мешей/уровня через `rr_gl_api` (T-028, mock-GL), (к) рекурсивный `OCTR`,
`SURF→GRID` с heightfield-LOS `PVSD` и каноническая LOD-таблица `.mtmesh` (T-030) и (л) C11
`mtbake` (T-029: `.mtbs` v1, BVH, прямой свет/небо/AO, dilate 2, skyline, RGB565/overbright,
`lm_index`/`bake_report`; `bounce>0`/hero/потоки отложены). Реальный GL-загрузчик
(`glad`/WebGL1) и окно, `rr_render_frame`/`rr_capture`/frame-пассы, GPU-пассы/постобработка,
`mtbake` radiosity/hero, golden SSIM против GPU и проверки валидатора, требующие ассетов
(полностью V-05/08/23/24/27/28/29/32 и V-13…V-19 зарезервированы каноном) — следующие
срезы / отдельные решения; см. раздел «Валидатор уровня T-036».

## Инструмент `tools/mtlvl_build.py`

Зависимости: только стандартная библиотека Python 3.12+ (`mtlvl_hash.py` — xxHash64/xxHash32/FNV,
канонический JSON; `mtlvl_schema.py` — мини-валидатор JSON Schema + семантика).

```text
python tools/mtlvl_build.py validate <level.json> [--json] [--report PATH] [--schema PATH]
python tools/mtlvl_build.py compile  <level.json> -o <out.mtlvl>
        [--release] [--strip-editor] [--no-detail-props] [--force] [--schema PATH]
python tools/mtlvl_build.py info     <file.mtlvl> [--json]
python tools/mtlvl_build.py check-source <level.json> <file.mtlvl>
```

Коды возврата (контракт `mtool`): `0` успех, `1` ошибка валидации/формата, `2` превышение
бюджета, `3` IO (нет файла/не пишется/существует без `--force`), `4` внутренняя ошибка.

Что делает:
- `validate`: V-01 (подмножество Draft 2020-12 по `level_schema.json`: типы/обязательные поля/
  `additionalProperties:false`/enum/диапазоны/pattern/allOf/if-then для использованных
  конструкций; не полный движок 2020-12), семантика:
  V-02 уникальность id, V-03 ссылочная целостность (gate.checkpoint, checkpoint.gate_id,
  race.start/finish_gate, trigger.action_index/spawn_id, nav edges), V-04 границы мира (+8 м),
  G1/G2 проём/клиренс, G3 pass_direction vs кватернион (dot ≥ 0.999), G4 дистанция между
  воротами 8…120 м, G5 горизонтальный поворот ≤ 90°, G7 AABB ворот в bounds, V-22 длина круга
  150…900 м, V-30 динамические пропы ≤ 24 (бюджетный код 2), V-33 resource-пути (схема, `..`,
  `\`), V-34 NaN/Inf, V-35 отрицательный scale, V-36 норма кватерниона [0.999, 1.001],
  V-38 связность nav-графа (BFS от узла 0), V-40 audio radius > 0.
  Отчёт — JSON-массив `{code, severity, path, message, measured, limit}` (`--json`/`--report`),
  детерминированный порядок, UTF-8, LF.
- `compile`: детерминированная сборка `.mtlvl` v1 (см. ниже). Сначала `validate`; ошибки → ненулевой
  код, выходной файл не создаётся; запись атомарная (`*.tmp` + `os.replace`).
- `info`: заголовок, таблица секций, 3 хеша (`header_hash`, `content_hash`, `file_hash`) и их
  проверка; `--json` для машинного чтения.
- `check-source`: пересчитывает `source_hash` из JSON и сверяет с заголовком `.mtlvl`
  (эквивалент `mtlvl_build --check-source` из канона).

Канонизация JSON для `source_hash`: ключи отсортированы, без пробелов, числа `%.9g`, UTF-8 без
BOM, без переводов строк (компактно). `xxHash64` (seed 0) и `xxHash32` (seed 0, `level_id`)
сверены с C-реализацией `src/core/math/mt_xxh64.c` и известными векторами.

### Компилируемые секции (example, grid)

Порядок секций — по канонической таблице §1 (streaming: INFO, STRT, MATL, MESI, …, NAVG), не
лексикографический; все смещения 16-aligned, pad-байты нулевые, LE, трейлер `file_hash`.
Для `example_level.json` собрано 16 секций (11 128 байт):

| Секция | Содержимое |
|---|---|
| INFO (160 B) | meta/мир/гонка/небо/fog/ambient/sun, счётчики и смещения строк в STRT |
| STRT | `name/desc/author` + ресурсные строки и тексты триггеров (дубликаты не схлопываются; смещения от начала секции, первая строка = 4) |
| MATL (64 B × 8) | материалы из `static_geometry`/`props`; `mat_class` по `shaders/README.md` (0 lightmap, 1 vertexlit, …), флаги варианта, `program_hash` = FNV-1a64(`variant|flags|class`) & 0xFFFFFFFF |
| MESI (64 B × 16) | уникальные mesh-ссылки (static/lod/prop/trimesh/detail); `vertex_count=0`, `index_count=0` (ассетов геометрии нет), LOD-связка для `sg_warehouse_a` → `_l1` |
| SURF (48 B × 7) | батчи статической геометрии (`batch_group = material_id`, `lightmap_page=0xFFFF`, `leaf_index=0xFFFFFFFF`) |
| GRID | сетка 12×12 (cell 24 м) от `world.bounds`; ячейки `vis_offset=0` |
| PROP (80 B × 9) | инстансы пропов (static/blob/anim/lod флаги, anim_kind, transform, collider_half) |
| OCTR (24 B × 1) | плоский корень (все пропы в одном узле; рекурсивное дробление отложено) |
| GATE (96 B × 6) | ворота, checkpoint_index, corridor/approach/exit, style_flags (1 arrow, 2 banner, 4 pulse, 8 chase) |
| CKPT (64 B × 6) | чекпоинты, gate_id — индекс в GATE, direction |
| SPWN (64 B × 3) | точки спавна; INFO.spawn_default/freestyle — индексы в SPWN |
| TRIG (80 B × 10) | триггеры; action_index: checkpoint_index / spawn-индекс / смещение строки в STRT; плоскостей convex нет → elem_size=80 |
| COLL (64 B × 10 + tail) | коллайдеры; для convex (col_ramp) в хвост пишутся локальные вершины (f32[3]) и выпуклые плоскости (f32[4], нормали наружу, brute-force hull) |
| CBVH (32 B × 5) | бинарное BVH над AABB box/convex-коллайдеров (листья — непрерывные диапазоны примов) |
| AUDI (64 B × 3) | аудио-эмиттеры, `sound_id` = смещение строки в STRT |
| NAVG (16 + 24·12 + 12·12) | nav-узлы/рёбра (индексы узлов, bidirectional флаг) |

Заголовок: magic `MTLVL\0\0\0`, version 1, header_size 128, flags `0x7` (LE | NAVG | GRID),
build_tool_version `0x00010000`, `level_id` = xxHash32(`meta.id`), `mesh_count=16`,
`texture_count=0`, `lightmap_count=0`, `tri_count=0`, `section_table_offset=128`.
Хеши примера (актуально после T-030; исторические значения T-009/T-025 — `0xe5294f8db7436ff4` и 11128 Б): `source_hash=0xe60c85054bfe1557`, `content_hash=0x7a2a3b5f73850db7`, файл 15816 Б, 17 секций (`flags=0xF`).

Секции, требующие ассетов/бейка, в этом срезе **не генерируются** и честно отсутствуют:
`MESD`, `TEXI`, `TEXD`, `LMPI`, `LMPD`, `BSPL/LEAF/PVSD` (для `geometry_mode=bsp` компилятор
возвращает ошибку «not supported in T-009 slice 1»). `MESI` содержит индексы ресурсов с
нулевой геометрией; `tri_count=0`. Загрузчик валидирует эти секции при их наличии (см. ниже).

### Отклонения/интерпретации канона

- `uuid` = два xxHash64 от канонического JSON (seed 0 и seed `0x9E3779B97F4A7C15`), а не
  xxHash3-128: в stdlib Python нет XXH3; требование канона «детерминированный, не случайный»
  выполнено. Замена фиксируется здесь; при появлении XXH3 обновить версию инструмента.
- `TRIG`/`COLL` с хвостом (convex-плоскости/вершины) имеют `elem_size = 0` (переменная секция),
  без хвоста — 80/64 соответственно: иначе нарушается проверка `size == count*elem_size`.
- В каноне у `COLL` нет полей `vertex_count/plane_count` для convex-хвоста; компилятор пишет
  хвост последовательно (вершины, затем плоскости) в порядке COLL; загрузчик проверяет границы
  и finiteness хвоста, но не разбирает per-collider convex-хвост (пробел канона).
- `GATE.style_flags`: биты 1/2/4/8 = arrow/banner/pulse/chase (канон печатает «3 pulse» —
  трактуется как бит 2).
- `GRID`: ячейки без привязки к поверхностям (`surf_count=0`) — привязка требует границ
  геометрии, которой нет без MESD.
- `CBVH`: примы — box/convex-коллайдеры (`prim_offset` — индекс прима, `prim_count=1`),
  trimesh-примы отсутствуют (нет меша).
- `filename`/пути в STRT: относительные, прямые слэши; `AUDI.sound_id` и строковые
  `TRIG.action_index` — байтовые смещения от начала секции STRT.
- `editor_hints` и `world.detail_props`/`wind_volumes` не входят в бинарь (секций под них в
  каноне нет); `build_flags` биты `--release/--strip-editor/--no-detail-props` пишутся в
  заголовок.

## CPU-загрузчик `render_retro` (`src/render/`, без GL)

Сборка: `mt_add_deterministic_module(render_retro ...)` (строгие FP-флаги, `-O2`, `-Wall
-Wextra -Werror`; без GL/SDL/glad; в CPU-пути нет libm/double/time/rand).
`modules.json` не менялся (модуль `render_retro` уже описан с deps).
Файлы: `rr_hash.c/.h` (частный xxHash64, LE-чтение), `rr_internal.h` (error-буфер),
`rr_level_internal.h`, `rr_level.c` (load/free/info/probes), `rr_level_validate.c`
(заголовок/таблица/хеши/бюджеты), `rr_level_sections.c` (семантика секций), `rr_cpu_api.c`
(`rr_status_string`, `rr_last_error`, GL-заглушки).

**Экспортированные символы (CPU-путь):**
`rr_level_load`, `rr_level_free`, `rr_level_info_get`, `rr_upload_level` (→ `RR_ERR_GL`),
`rr_level_unload`, `rr_level_id` (0 без GL-upload), `rr_level_raycast`,
`rr_level_overlap_sphere`, `rr_last_error`, `rr_status_string`, `rr_get_caps` (→`RR_ERR_STATE`),
`rr_init` (→`RR_ERR_GL`), `rr_shutdown`, `rr_resize`, `rr_set_quality`, `rr_get_quality`,
`rr_set_debug_flags`, `rr_upload_texture`, `rr_release_texture`, `rr_upload_mesh`,
`rr_release_mesh`, `rr_render_frame` (→`RR_ERR_GL`), `rr_draw_list_*` (минимальные заглушки),
`rr_osd_*` (валидация аргументов → `RR_ERR_STATE`, upload=0), `rr_get_stats/reset_stats/
set_stats_enabled`, `rr_debug_*`, `rr_capture`. `rr_ref_*` **не экспортируются** из `render_retro` — отдельная
библиотека `rr_ref` (`src/render/ref`, реализована в T-026, см. ниже).
Примечание: в замороженном `render_retro.h` функции уровня/кадров объявлены с типом `mt_status`,
а коды ошибок — `rr_status`; реализация возвращает числовые коды `rr_status`, приведённые к
`mt_status` (заголовок не менялся).

`rr_level_load` копирует образ файла в кучу (1 аллокация образа + структура; освобождается
`rr_level_free`), валидирует без аллокаций и без GL. Порядок проверок канона §5:
размер≥136 / magic `MTLVL\0\0\0` / version 1 / header_size 128 / flags (LE bit0 обязателен,
reserved 4…31 = 0) / section_count 1…32 / file_size==size → `header_hash` → таблица
(таблица в границах, offset 16-aligned ≥ data_start, без перекрытий, `elem_size!=0 ⇒
size==count*elem_size`, теги 4 печатных символа, известные теги index=0 без дублей,
неизвестные теги игнорируются) → `file_hash` (трейлер) → `content_hash` → семантика →
бюджеты (`tri_count≤400000`, `lightmap_count≤16`, `mesh_count≤4096`, `texture_count≤2048`,
превышение → `RR_ERR_BUDGET`).

Семантика (при наличии секции): INFO/STRT (обязательны, count=1/160 B, `total_size==size`,
4-aligned, строковые смещения валидны/NUL-terminated, счётчики совпадают с секциями, spawn
индексы в диапазоне, finite floats); MATL (elem 64, `mat_class≤7`, texture refs в диапазоне);
MESI (elem 64, mesh_id, vertex_format≤2, vertex_count≤60000, index_count%3==0, lod_next,
границы вершин/индексов в MESD и 16-alignment блоков; при отсутствии MESD геометрия обязана быть
нулевой); TEXI/TEXD (elem 40, formats 0…7, mip-сумма == data_size по формуле канона, границы и
alignment в TEXD); LMPI/LMPD (elem 32, размеры 256…2048, formats 0…2, data_size, границы);
SURF (elem 48, индексы mesh/material/lightmap/leaf в диапазоне, index range в меше);
BSPL/LEAF/PVSD (elem 32/48, индексы, PVS RLE: run_len≠0 и сумма == ceil(leaf_count/8));
GRID (заголовок 32 B, cell_count==dim_x*dim_z, size==32+16·cell_count, ссылки в SURF/PVSD);
PROP (elem 80, mesh/material/collider индексы, anim_kind≤4, finite); OCTR (elem 24, prop range,
depth≤8); GATE (elem 96, kind≤2, checkpoint_index, banner_tex, finite); CKPT (elem 64,
gate_id/kind, finite); SPWN (elem 64, kind/drone_class, finite); TRIG (elem 80/0 + хвост
плоскостей, shape/action/once, action_index по типу, sound_id — валидное смещение STRT,
plane_offset/count в хвосте, finite); COLL (elem 64/0, type≤2, surface≤7, prim range, finite);
CBVH (elem 32, индексы детей/листьев в границах, без self-reference); AUDI (elem 64, sound_id —
валидное смещение STRT, loop/has_cone, finite); NAVG (size==16+24·nodes+12·edges, индексы
рёбер, finite). При ошибке — `RR_ERR_FORMAT` и текст в `rr_last_error()` с номером секции, тегом,
смещением и (для элементов) номером элемента.

`rr_level_info_get`: требует `out->struct_size == sizeof(rr_level_info)`, заполняет
`struct_size, format_version, build_tool_version, flags, content_hash, source_hash, name[64],
tri_count, vertex_count, draw_calls_est (=число SURF), lightmap_pages, gate/checkpoint/trigger
count, texture/geometry/lightmap_bytes, bounds_min/max`.

CPU-пробы: `rr_level_raycast` / `rr_level_overlap_sphere` работают по CPU-копии COLL:
box — точный OBB (обратный кватернион, slab); convex — в T-058 переведён на точный тест по
плоскостям/вершинам (см. раздел «Рейкаст уровня T-058», при одном convex-коллайдере; иначе
консервативный OBB по `half_extents`); trimesh — в `.mtlvl` v1 COLL нет ссылки на меш/треугольники
(пробел канона), поэтому используется консервативная оценка OBB по `half_extents` (не skip).
Нет попадания → `RR_ERR_INVALID` с текстом в `rr_last_error()`.

### Тесты

- `mtlvl_unit` (`tests/unit/test_render_retro_level.c`): загрузка фикстуры, golden-хеши
  (актуально после T-030: `content_hash=0x7a2a3b5f73850db7`, `source_hash=0xe60c85054bfe1557`), поля `rr_level_info`,
  детерминизм повторной загрузки/`info_get`, независимость от буфера вызывающего, CPU-пробы
  (`col_ground` id=3, t≈5, surface=dirt), негативные кейсы (NULL/size, magic, version,
  header_size, file_size, flags, section_count, `header_hash`, uuid, elem_size/offset/overflow
  таблицы, усечение, порча payload → `file_hash`, порча + исправленный трейлер → `content_hash`,
  семантика GATE/MATL с пересчитанными хешами, игнорирование неизвестного тега `ZZZZ`),
  GL-заглушки (`rr_init`/`rr_render_frame` → `RR_ERR_GL`, stats, OSD invalid len).
- `mtool_mtlvl` (`tests/tooling/test_mtlvl_build.py`): `validate` good/bad (V-01, V-02, V-03,
  G3, V-33, V-35, V-36, V-30→код 2), детерминизм `compile` (два прогона и совпадение с
  фикстурой побайтово), `info` (хеши/секции/выравнивание), `check-source` (изменение
  `meta.license` меняет `source_hash`, но не `content_hash`), отказ перезаписи без `--force`
  (код 3), отказ компиляции битого JSON без создания файла, кросс-проверка только что
  скомпилированного `.mtlvl` C-загрузчиком (`--check`).

Фикстуры (закоммичены, ~11 КБ бинарь — тест-ассет):
- `tests/fixtures/mtlvl/example_level.json` — копия `research/05_graphics_levels/example_level.json`;
- `tests/fixtures/mtlvl/example_level.mtlvl` — сгенерирован `tools/mtlvl_build.py compile`
  (после T-030: 15816 байт, `content_hash=0x7a2a3b5f73850db7`, `source_hash=0xe60c85054bfe1557`).

Проверено локально (Windows GCC 16.2.0, strict-FP; T-009 + актуализация T-010):
- default cleanroom: сборка OK, `ctest` **19/19 PASS** (`mtlvl_unit`, `mtool_mtlvl`,
  `check_symbols_selftest` + 16 прежних);
- stub: сборка OK, `ctest` **18/18 PASS**;
- `check_deps` OK (14 модулей, граф ацикличен); `check_flags` OK (20 файлов cleanroom / 19 stub —
  включая 5 файлов `src/render`); `check_symbols --platform windows` OK (6 библиотек, включая
  `librender_retro.a`: 5 объектов, 4505 инструкций; дизасм-счётчик/порог A-001). С T-010
  (покрытие D-11) `scripts/check_flags.py` матчит `/src/render/`, а `scripts/check_symbols.py`
  включает `render_retro` в `DET_MODULES`/`DISASM_MODULES`; нарушений в `render_retro` нет.

## Шейдерный конвейер (T-020, Stage 3 срез 2)

**Файлы:** `shaders/src/*.glsl` (12 программ: 4 референсных из
`research/05_graphics_levels/shaders/src/` перенесены байт-в-байт + 8 новых:
`prop_vertexlit`, `sky`, `sprite_gate`, `particle`, `decal`, `ui_quad`, `post_grade`,
`debug_line`), `shaders/variants.json` (копия канона research),
`shaders/README.md` (описание, униформы, формат вывода), `tools/shader_gen.py` (Python 3.11+
stdlib), `tests/tooling/test_shader_gen.py`, тест `shader_gen_test` в `CMakeLists.txt`,
`docs/perf/render_retro.md`. C-модули `src/render/` и `include/mt_api/` не менялись.

**Генератор (`python tools/shader_gen.py [--shaders shaders] [--out build/gen/shaders]`):**
- читает `shaders/variants.json`; для каждого варианта и диалекта (`glsl120`, `es100`)
  раскрывает `//#include "..."` рекурсивно (путь относительно включающего файла, только
  внутри `shaders/src/`; `..`, абсолютные пути, `\`, циклы запрещены; `#pragma once`
  поддерживается), нормализует BOM/CRLF (CR) → LF;
- мини-препроцессор: `#define` (object-like), `#undef`, `#ifdef`/`#ifndef`/`#if`/`#elif`/
  `#else`/`#endif`, `#error`, `#pragma once`; `#if` — только `defined(X)`, целые литералы,
  `!`, `&&`, `||`, `==`, `!=` (и скобки); строка `//#include` в неактивной ветке
  пропускается;
- префиксы: desktop `#version 120\n#define MT_DESKTOP 1\n`; web `#version 100\n
  #define MT_WEBGL 1\n` + блок `precision` из research §5.1 (`GL_FRAGMENT_PRECISION_HIGH` →
  highp/mediump float + `precision mediump int;`);
- FNV-1a64: `dialect=<d>\n` + отсортированные `define=<name>\n` + `---\n` + итоговый
  текст (UTF-8), 16 hex; пишет `build/gen/shaders/<program>_<variant>.<dialect>.<hash>.h`
  с `static const char rr_shader_<variant>_<dialect>_src[]` (NUL-terminated, 0x00 в конце) и
  `shader_manifest.json` (`format_version=1`, `generator="tools/shader_gen.py 1.0"`,
  `variants[]` → `name/program/variant/defines`, `dialects.glsl120|es100` → `{file, hash}`);
- отклоняет запрещённые общим подмножеством конструкции с файлом/строкой: `in`/`out`,
  `texture(`, `textureLod(`, `texture2DLod(`, `textureCubeLod(`, `layout(`, `gl_FragData`,
  `gl_FragDepth`, `dFdx`/`dFdy`/`fwidth`, `uint`, `uvec*`, конструкторы `ivec*`;
- коды возврата 0/1; при ошибке заголовки не пишутся; повторный прогон байт-в-байт
  идентичен (манифест SHA-256 `650cdc7b…129a17`, два прогона совпали, Python 3.13.3 и
  3.15.2 дают одинаковый манифест); старые сгенерированные `*.h` в out-каталоге чистятся;
- CLI-вывод: `shader_gen: generated 12 programs, 25 variants, 50 files -> ...` и путь
  манифеста.

**Контракт заголовка для будущего `rr_shader`:** один `char[]`-блоб на вариант+диалект
содержит общий префикс (`#version`/`#define`/`precision`) и обе стадии, разделённые
маркером `//#stage fragment` (маркер сохранён). Рендерер делит блоб по маркеру; для
fragment-стадии к её телу подставляется тот же префикс (в одном массиве префикс один раз).
Сгенерированные заголовки — артефакты сборки, в репозиторий не коммитятся.

**Тесты (`tests/tooling/test_shader_gen.py`, ctest `shader_gen_test`):** 742 проверки в T-020
(757 после T-023, включая проверки каталога) —
50 заголовков (12 программ × 25 вариантов × 2 диалекта), манифест (число вариантов,
имена, defines, `file`/`hash`, пересчёт FNV-1a64 из payload), детерминизм двух прогонов
байт-в-байт, препроцессор (`#if`/`defined`/`!`/`&&`/`==`/`!=`, `#ifdef`/`#ifndef`/`#elif`/
`#else`/`#endif`, `#define` object-like, `#undef`, `#error` активный/неактивный,
`#include` рекурсивный и `#pragma once`, цикл include), выход include за `shaders/src`,
BOM/CRLF-нормализация (сравнение хешей CRLF+BOM и LF), отказ на `in`/`out`/`texture(`/
`layout(`/`textureLod(` с внятным сообщением, проверка 12 исходников (маркер, скобки,
запрещённые конструкции, 4 референса байт-в-байт равны research), опциональная
компиляция всех 25 GLSL 120 вариантов через `glslangValidator` при наличии в PATH.

**Проверки локально (Windows GCC 16.2.0, strict-FP):** см. `docs/perf/render_retro.md`
(генератор 0,35–0,36 с/прогон; 618 068 Б на 50 заголовков; `shader_gen_test` 742/742);
cleanroom `ctest` 20/20, stub 19/19; `check_deps`/`check_flags`/`check_symbols` OK.
Компиляция всех 50 сгенерированных заголовков как C17 проверена отдельно GCC
`-Wall -Wextra -Werror` (50 символов, NUL-терминация). `glslangValidator`/GL/ANGLE на
машине отсутствуют — валидация GLSL только структурная (честно отражено в тесте/перф-доке).

**Отклонения/интерфейсные уточнения T-020:**
- один заголовок = один `char[]` с общим префиксом и маркером стадии (а не два массива
  VS/FS); будущий `rr_shader` обязан делить по `//#stage fragment` и применять префикс к
  обеим стадиям;
- `//#include` разрешается относительно каталога включающего файла (в пределах
  `shaders/src/`), а не только от корня `src/`;
- `#if` дополнительно допускает скобки и hex-литералы (сверх минимального списка), голые
  идентификаторы и функции-макросы запрещены с ошибкой;
- VS-бюджеты `decal` (5 vec4 при целевых 3) и `debug_line` (4 при 1) превышены на 1–3
  vec4 из-за `mat4` (`u_mvp`/`u_view_proj`), FS в пределах ≤9 vec4; лимит WebGL1 VS 128
  vec4 не затронут;
- референсные 4 исходника скопированы с исходными BOM/CRLF (research не трогался);
  нормализация происходит только на генерации; `precision`-блок в них дублируется с
  web-префиксом (в ES повторное объявление precision допустимо);
- `glslangValidator`/ANGLE-проверка ветки 100 — в CI/следующем срезе, локально PENDING.

## `mtool preview` (T-021, Stage 3 срез 3)

**Файлы:** `tools/mtool.py` (Python 3.11+, только stdlib: `argparse/json/math/os/struct/sys/zlib/
hashlib/pathlib`, без numpy/time/random), `tests/tooling/test_mtool_preview.py` (ctest
`mtool_preview_test`, 129 проверок). C-модули, `include/mt_api/`, `shaders/`, `research/` и
`tools/mtlvl_*.py` не менялись.

```text
python tools/mtool.py preview <level.json|file.mtlvl> --out <out.png>
       [--renderer auto|map|ref] [--mode map|top]
       [--overlay gates,corridors,colliders,spawn,nav,labels,grid]
       [--width W] [--height H] [--report mt_output.json] [--mtlvl PATH]
       [--camera start|preview|<name>|x,y,z,yaw,pitch[,fov]] [--force]
```

- **Вход:** `level.json` (читает `meta`, `world.bounds/grid`, `gates`, `checkpoints`,
  `colliders`, `props[].collider`, `spawn_points`, `nav`) или `.mtlvl` v1 (заголовок/границы,
  `INFO`/`STRT` для имени, `GRID`, `GATE`, `CKPT`, `SPWN`, `COLL`, `PROP`, `NAVG`; convex-хвост
  без per-collider смещений из канона не разбирается — convex рисуется по `half_extents`).
  Ассетных секций нет — превью честно схемное, без текстур. `--mtlvl PATH` с JSON-субъектом
  принимается и проверяется на magic/version v1 (для будущего `ref`; `map` рисует JSON).
- **Рендереры/режимы:** `--renderer auto` → `map` (тихо); `--renderer ref` → exit 3
  `MT-E-TOOL-MISSING` без создания/перезаписи `--out` (пока нет `rr_ref`/`mt_ref_render`);
  `--mode map` — схема с рамкой мира, сеткой, коллайдерами (повёрнутый контур box, выпуклая
  проекция convex, маркер trimesh, коллайдеры пропов), воротами (окружность/створ, номер `CPn`,
  стрелка `pass_direction`), коридорами (`radius_m` окружность + `approach_m`/`exit_m`
  штриховые), спавном (треугольник направления), nav-графом, подписями встроенным 5×7
  ASCII-шрифтом (A–Z, 0–9, пунктуация; lowercase → uppercase) и легендой; `--mode top` —
  орто-карта высот по верхним Y коллайдеров с цветовой шкалой и легендой (без terrain-меша).
- **Overlay:** по умолчанию все 7 (`gates,corridors,colliders,spawn,nav,labels,grid`);
  выключение любого меняет PNG; порядок в отчёте канонический. `labels` управляет id
  коллайдеров/спавнов/nav-узлов и координатной строкой.
- **Размеры:** 320…2560 по W и H (по умолчанию 640×360); иное → exit 1 `MT-E-ARG`.
- **PNG:** собственный энкодер (`zlib`+`struct`), 8-bit RGB, filter 0, только чанки
  `IHDR/IDAT/IEND`, без `tIME`/текстовых чанков. Два прогона на одной машине побайтово равны.
  Golden зафиксирован по SHA-256 распакованных пикселей
  (`a21dd861…dbb906c`, `example_level.json`, map 640×360): сжатие zlib различается между
  сборками (Python 3.13 zlib 1.3.1 → 8172 Б, Python 3.15 zlib-ng → 8174 Б, пиксели совпали);
  байтовый PNG-детерминизм проверяется между двумя прогонами на одной машине.
- **Отчёт `--report` (`mt_output-1.0`):** `tool`, `subject` (kind/path/sha256/size_bytes/
  level_id; для `.mtlvl` — `source_hash`/`content_hash`), `renderer`, `mode`, `width/height`,
  `bounds`, `overlays`, `overlay_lists` (gates/corridors/colliders/spawn/nav/grid/props по
  включённым overlay), `png` (path/size_bytes/sha256), `camera` только при наличии. Без
  timestamp/абсолютных путей, UTF-8 LF, детерминирован. `--camera` валидируется
  (`start|preview|<name>|5/6 чисел`) и попадает в отчёт, но на map-рендер не влияет (камера —
  будущий `ref`); это ограничение среза.
- **Запись/коды:** атомарно (`<target>.tmp` + `os.replace`), существующий `--out`/`--report`
  без `--force` → exit 3 `MT-E-IO-EXISTS` до записи; при ошибке файлы не создаются/не
  меняются. Коды: 0 успех; 1 ошибка входа/формата/аргументов/пустой `world.bounds`/нечего
  рендерить; 3 IO/`ref`/`MT-E-TOOL-MISSING`; 4 внутренняя ошибка.
- **Ограничения среза:** только 2D `map`/`top` (без GL/SDL/окна), нет `persp`/`wire`, `ref`,
  `rr_ref`, 3D-камеры/текстур/лайтмапов; `top` использует top-Y коллайдеров (не terrain-меш);
  нижний регистр подписей отображается заглавными (5×7 ASCII-шрифт); `.mtlvl` convex-хвост
  не читается по-элементно (AABB-box-приближение по `half_extents`). `rr_ref`/`mt_ref_render`
  и `--renderer ref` — следующий срез.

## Валидатор уровня T-022 (Stage 3, срез 4, PR #24)

`tools/mtlvl_schema.py` дополнен проверками по доступным JSON/коллайдерам:
G6 (коридор ворот — 16-гранная призма вокруг цилиндра против box/OBB и convex/AABB),
G8 (ширина ворот ≥24 px на 1280/HFOV 120° при дистанции решения 15 м),
G9 (4 угла в safe area 90 % на 3 точках подхода, cam tilt +25°),
V-11 (сфера спавна 0.16 м vs коллайдеры), V-12 (видимость первого CP race-спавном:
frustum 120°/16:9 + raycast), V-20 (отрезок CP→CP; на `example_level.json` находит пересечение
CP2→CP3 с `col_warehouse_02` при t=0.55 — пока **warning**, чтобы не менять фикстуру/golden),
V-21 (подъём/спуск ≤35°, error только при `>1` нарушении), V-37 (дубликаты box/convex
коллайдеров по мировым вершинам ≤5 %), V-39 (nav-рёбра против коллайдеров).
Trimesh без `.mtmesh` и mesh-дубликаты дают явные warning-пропуски.
Открытый вопрос: severity V-20/исправление фикстуры — решение оркестратора (D-21).
`tests/tooling/test_mtlvl_build.py` — 90 проверок (`mtool_mtlvl` PASS); compile/хеши фикстуры
не изменились.

## Валидатор уровня T-036 (Stage 3, срез 18)

`tools/mtlvl_schema.py` дополнен отложенными проверками канона
(`research/05_graphics_levels/report.md` §6.5, `research/09_ai_tooling/tool_specs.md`);
существующие G6/G8/G9/V-11/V-12/V-20/V-21/V-37/V-39 и их severity не менялись, warning V-20
на `tests/fixtures/mtlvl/example_level.json` (CP2→CP3 × `col_warehouse_02`, t=0.55) сохранён,
фикстура/golden не менялись. Коды и severity:

| Код | Статус | Что сделано / причина частичности |
|---|---|---|
| V-05 | частично | Замкнутость тримеш-коллайдеров требует треугольников `.mtmesh` (в `level.json` их нет): на каждый trimesh-коллайдер — явный warning-пропуск `mesh data unavailable`; box/convex замкнуты по построению. |
| V-06 | частично | Дублирующиеся вершины convex-коллайдера → error (`vertices`); треугольники trimesh недоступны → warning-пропуск. |
| V-07 | частично | Нулевой/отрицательный экстент box/convex (вырожденная геометрия, нормали/площадь) → error; нормали trimesh-треугольников требуют `.mtmesh` → warning-пропуск. |
| V-08 | частично | Самопересечение тримеш-коллайдера требует BVH/треугольников `.mtmesh` → warning-пропуск; box/convex выпуклы по построению. |
| V-09 | полностью (доступные примитивы) | box/convex OBB SAT, глубина проникновения > 1 мм → error; пары с merge-тегом (`merge`/`merge_tag`/flag `merge`) исключены; trimesh → warning-пропуск. Для convex используется world-AABB (как в G6/CBVH). |
| V-10 | полностью (по коллайдерам) | 200 точек полилинии CP→CP (race, XZ, старт на `min(y_a,y_b)`), луч вниз до 30 м по box/convex OBB; нет попадания → error; trimesh → warning-пропуск. |
| V-23 | частично | Треугольники `.mtmesh` недоступны без `--asset-dir` → conservative warning с числом mesh-ссылок; при компиляции с ассетами бюджет `tri_count ≤ 400000` проверяет `mtlvl_build.py` (`BudgetError`, exit 2). |
| V-24 | частично | Треугольники в кадре требуют grid-видимости и счётчиков треугольников мешей → conservative warning. |
| V-25 | полностью (оценка) | Консервативная оценка draw calls по JSON: уникальные пары material(id,variant) static/props (с учётом `meta.build.merge_static_props`), динамические пропы, пропы без merge и ворота; `> 250` → error (бюджетный код, exit 2). Точное отсечение конусом 120°/frustum — при наличии геометрии. |
| V-26 | частично | Явный `world.lightmap.max_pages > 8` → error (exit 2); фактическое число страниц `ceil(Σ люкселей / площадь)` требует площадей мешей → warning-пропуск. |
| V-27 | частично | Байты текстур требуют `.mttex` (размеры/мипы) → conservative warning при наличии `tex://`-ссылок. |
| V-28 | частично | Байты геометрии требуют `.mtmesh` (VBO+IBO) → conservative warning при наличии mesh-ссылок. |
| V-29 | частично | `vertex_count ≤ 60000` требует заголовков `.mtmesh` → conservative warning при наличии mesh-ссылок. |
| V-31 | полностью | Два in-memory вызова `compile_level(doc, 0)` (через `mtlvl_build`); расхождение байт/`content_hash` → error; ошибка компиляции/отсутствие модуля → warning-пропуск. По `tool_specs.md` §3.1 V-31/V-32 — `--full`-проверки: в обычном `validate` тяжёлый двойной compile не запускается (валидатор быстрый); доступны `semantic_validate(..., full=True)`/`_v31_findings(doc, build_mod)`; на фикстуре детерминизм сборки дополнительно проверяет `mtool_mtlvl` (два `compile` байт-в-байт). |
| V-32 | полностью (T-063) | Декодер `.mtlvl → JSON` (`tools/mtlvl_decode.py`) и round-trip-проверка (семантическое сравнение + `source_hash`; утраченные v1-поля перечислены в `unrecoverable`); вечный warning-пропуск удалён. |
| V-41 | частично | Known VRAM = объявленные страницы лайтмапов (`max_pages × page_size² × bpp`: rgb565/rgba4444 = 2 Б/пиксель, dxt1 = 0.5 Б/пиксель) + 8 МиБ фиксированных буферов; `> 96 МиБ` → error (exit 2); неизвестные байты текстур/геометрии → warning при наличии ссылок. |
| V-13…V-19 | не реализуются | Зарезервированы канонической нумерацией (`research/09_ai_tooling/report.md`: «V-13…V-19 зарезервированы»), правил в §6.5 нет — коды не выдаются, поведение не выдумывалось. |

`tests/tooling/test_mtlvl_build.py` — 1309 проверок (`mtool_mtlvl` PASS): позитивные/негативные
тесты на каждый новый код (код, severity, path), проверка сохранения V-20 warning, отсутствия
зарезервированных V-13…V-19 и отсутствия новых ошибок на фикстуре. Синтетический obstacle в
существующем тесте V-20 уменьшен по Y (`half_extents` 3.0 → 2.0 м), чтобы он не проникал в
`col_ground` на 0.1 м и не давал новую (корректную) V-09-ошибку. Compile/хеши фикстуры
(`content_hash=0x7a2a3b5f73850db7`, `source_hash=0xe60c85054bfe1557`, 15816 Б) не изменились.

## Рантайм шейдеров T-023 (Stage 3, срез 5, ветка `task/T-023-shader-runtime`)

**Файлы:** `tools/shader_gen.py` (генератор 1.1: к 50 заголовкам и `shader_manifest.json`
добавлен C-каталог `shader_catalog.h` + `shader_catalog.c`), `src/render/rr_gl.h` (приватные
типы/константы и таблица `rr_gl_api` для GL 2.1), `src/render/rr_shader.h` (внутренний API,
не публичный `include/mt_api/`), `src/render/rr_shader.c` (реализация), `tests/unit/test_rr_shader.c`
(ctest `render_retro_shader_unit`, 1624 проверки), `CMakeLists.txt` (генерация каталога в
`${CMAKE_BINARY_DIR}/gen/shaders` через `${Python3_EXECUTABLE}`, включение `rr_shader.c` и
`shader_catalog.c` в `render_retro`, тест и WASM link-флаги), `tests/tooling/test_shader_gen.py`
(обновлены проверки под каталог; 12/25/50/детерминизм/запреты сохранены),
`shaders/README.md` (раздел 7 дополнен каталогом), `docs/perf/render_retro.md`.
`include/mt_api/`, `research/`, `docs/STATUS.md`, `docs/ORCHESTRATOR_LOG.md`, `docs/adr/` и
чужие модули не менялись; `rr_init`/`rr_render_frame` по-прежнему заглушки из `rr_cpu_api.c`.

### Каталог (`build/gen/shaders/shader_catalog.h/.c`)

Генерируется детерминированно из того же `variants.json`/исходников; заголовок содержит:

- счётчики `RR_SHADER_CATALOG_{PROGRAM,VARIANT,DIALECT,BLOB,BINDING}_COUNT` (12/25/2/50/18),
  `FORMAT_VERSION 1`, макросы `RR_SHADER_DEF_*` (11 define-битов из `variants.json`) и
  `RR_SHADER_MATF_*` (флаги материала);
- `rr_shader_catalog_dialect` — `id` (`glsl120`/`es100`), `prefix` (`#version`/`#define`/precision-
  блок), `prefix_length`, `index` (0/1). Префиксы берутся из тех же констант генератора, что
  вставлены в блобы, поэтому split не дублирует их по длине «на глаз»;
- `rr_shader_catalog_program` — `name`, `used_by` (из `variants.json`), `variant_first/count`,
  бюджеты `vs/fs_uniform_vec4`, `fs_samplers`, `varyings`, `fs_alu`, `fs_tex`, `vs_alu`;
- `rr_shader_catalog_variant` — `name` (`<program>_<variant>`), `program`, `variant`, `defines`
  (строка через пробел), `program_index`, `variant_index`, `define_mask`, и `blobs[2]`:
  `{source (NUL-terminated блоб), length (без NUL), hash (16 hex), hash64}` — `source` указывает
  на сгенерированный `static const char rr_shader_<variant>_<dialect>_src[]`;
- `rr_shader_catalog_binding` — `material_class` (0…7), `flags_mask`, `flags_value`,
  `variant_index`; таблица упорядочена по приоритету (первое совпадение маски), для каждого
  класса 0…7 есть правило по умолчанию (`mask=0`). 18 правил: class 0 base/detail/fog_exp2,
  class 1 base/emissive/fog_exp2, class 2 base/wind/wind_fog, class 3 → `prop_vertexlit_emissive`,
  class 4 base/no_clouds, class 5 base/additive, class 6 alpha/additive, class 7 blob/cutout.

`shader_catalog.c` включает все 50 заголовков (массивы блобов лежат только в этом TU — в
`render_retro` и тест не попадают дубликаты данных). Флаги материала: биты 0…5 — канонические
`MATL.flags` (`two_sided=1`, `unlit=2`, `emissive=4`, `alpha_test=8`, `additive=16`, `decal=32`),
биты 8…12 — внутренние селекторы вариантов, которых нет в канонических флагах (`DETAIL`,
`WIND`, `NO_CLOUDS`, `CUTOUT`, `FOG_EXP2`). `shader_gen.py` остаётся обратно совместимым:
50 заголовков и поля манифеста не изменены (обновлены `generator` до `tools/shader_gen.py 1.1`
и операция добавления каталога); для кастомных фикстур теста неизвестные define остаются строкой
без бита, а отсутствующие варианты просто не попадают в таблицу bindings. Сгенерированные
файлы — артефакты сборки, в репозиторий не коммитятся.

### Внутренний API (`src/render/rr_shader.h`, `rr_gl.h`)

`rr_gl.h`: `rr_gl_enum/uint/int/sizei/char/boolean`, константы `RR_GL_{VERTEX,FRAGMENT}_SHADER`,
`COMPILE_STATUS`, `LINK_STATUS`, `INFO_LOG_LENGTH`, `TRUE/FALSE/NO_PROGRAM` и таблица `rr_gl_api`
(`struct_size` + 15 указателей: `create_shader`, `shader_source`, `compile_shader`,
`get_shader_iv`, `get_shader_info_log`, `delete_shader`, `create_program`, `attach_shader`,
`bind_attrib_location`, `link_program`, `get_program_iv`, `get_program_info_log`, `use_program`,
`delete_program`, `get_uniform_location`). Никакие GL-заголовки/библиотеки не подключаются.

`rr_shader.h` (внутренний, не публичный):
- lifecycle: `rr_shader_init(const rr_gl_api*, rr_shader_dialect)`, `rr_shader_shutdown()`,
  `rr_shader_is_initialized()`; init проверяет `struct_size`, диалект, все 15 указателей,
  копирует таблицу и **не вызывает GL**; повторный init без shutdown → `RR_ERR_STATE`;
- выбор: `rr_shader_find_program`, `rr_shader_find_variant`, `rr_shader_find_variant_by_name`,
  `rr_shader_material_variant(class, flags)` (возвращает индекс варианта или -1);
- `rr_shader_split_blob(blob, dialect, out)` — проверяет префикс, находит ровно один маркер
  `//#stage fragment`, отдаёт `vs` (префикс + vertex-тело), `fs_prefix` (тот же префикс) и
  `fs_body` (fragment-тело после строки маркера); ошибки — `RR_ERR_INVALID`/`RR_ERR_FORMAT`;
- компиляция/кэш: `rr_shader_get(variant)` (без `glUseProgram`), `rr_shader_use(variant)`
  (get + `glUseProgram`), `rr_shader_use_material(class, flags)`, `rr_shader_use_named(program,
  variant)`; `out` обнуляется при ошибке; кэш — фиксированный массив 64 записей
  `(variant_index, dialect)` без `malloc` (максимум 25 на диалект, 50 при смене диалекта);
- униформы: `rr_shader_uniform_name`, `rr_shader_uniform_loc(prog, which, &loc)` — ленивый
  `glGetUniformLocation` с кэшем на программу (46 имён `u_*`, покрывают базовые проходы;
  неактивная униформа возвращает `-1` с `RR_OK`);
- `rr_shader_program_gl/name`.

Порядок компиляции: create VS → shader_source(VS, 1 строка) → compile → get_shader_iv
(COMPILE_STATUS); create FS → shader_source(FS, **2 строки**: `fs_prefix` + `fs_body`) → compile →
status; create_program → attach VS/FS → `glBindAttribLocation` 0..4 (`a_pos`, `a_nrm`, `a_uv0`,
`a_uv1`, `a_color`) → link → get_program_iv(LINK_STATUS) → `glDeleteShader` обоих шейдеров.
При ошибке компиляции шейдер удаляется, при ошибке линковки удаляются оба шейдера и программа
(утечек/висячих объектов нет; лог через `INFO_LOG_LENGTH` + `INFO_LOG` попадает в
`rr_last_error()`). `rr_shader_shutdown` вызывает `glUseProgram(0)` (если что-то было активно),
удаляет все кэшированные программы и сбрасывает состояние. В `rr_shader.c` нет `malloc/free`,
floating-point/double и libm; модуль собирается strict-FP-флагами `render_retro`.

### Тесты и проверки T-023

`tests/unit/test_rr_shader.c` (ctest `render_retro_shader_unit`, **1624 проверки**): mock-GL
таблица без реального GL — валидация указателей/struct_size/диалекта; проверка структуры
каталога (12/25/2/50/18, имена/индексы/маски); `rr_shader_split_blob` для **всех 25×2 блобов**
(префикс VS, непустой VS/FS-код, отсутствие маркера в стадиях, FS = префикс + fragment-тело,
`void main`, NUL-termination/длина) и негативные кейсы split (нет маркера, пустая стадия,
двойной маркер, неверный префикс); все material class/flags правила и ошибки неизвестного
класса; точная последовательность 20 GL-вызовов первого compile + `glBindAttribLocation`
0..4 имена; кэш (повторный get/use_material не компилирует, `use` вызывает `glUseProgram`);
униформы (ленивый вызов один раз, кэш, -1, невалидные хендлы); mock-компиляция всех 50
блобов двумя диалектами и сравнение отправленного в GL VS/FS с ожидаемым split; ошибки
компиляции VS/FS и линковки с логом и последующей успешной компиляцией (кэш не загрязняется,
live shaders/programs = 0); cleanup при shutdown; детерминизм входов компиляции двойным прогоном.

Проверено локально (Windows GCC 16.2.0 w64devkit, strict-FP; Python 3.15.2 для CMake):
- cleanroom configure+build: OK, `ctest` **22/22 PASS** (`render_retro_shader_unit` 1624/1624,
  `shader_gen_test` 757/757);
- stub: OK, `ctest` **21/21 PASS**;
- WASM (Emscripten 7.0.5, Node 24.19.0, wabt 1.0.42): build OK, `ctest` **22/22 PASS**
  (включая `render_retro_shader_unit` под Node);
- `check_deps.py` OK (14 модулей); `check_flags.py` OK (22 файла cleanroom / 20 stub / 22 WASM,
  `--wasm`); `check_symbols.py` OK: Windows 6 библиотек/30515 инструкций (cleanroom) и
  29004 (stub), WASM 6 библиотек/62612 инструкций; нарушений `render_retro` нет;
- генератор два прогона: 53 файла (50 заголовков + `shader_catalog.h/.c` + манифест) побайтово
  идентичны; `shader_manifest.json` SHA-256 `33a9a6fb…e9ea01`, `shader_catalog.h` SHA-256
  `5f53c0d7…581af9`, `shader_catalog.c` SHA-256 `bd477583…27cef`.

### Отклонения/открытые вопросы T-023

- Канонические `MATL.flags` не содержат битов для `detail`/`wind`/`no_clouds`/`cutout`/
  `fog_exp2`; введены внутренние биты 8…12 (`RR_SHADER_MATF_*`) — будущему GL-ядру нужно
  выставлять их из данных материала/стиля SURF (`detail`) и параметров конкретного прохода
  (например, `sky.clouds=false`, decal cutout, wind).
- Референсные исходники используют имена атрибутов `a_ca` (`world_lightmap`), `a_uv`/`a_col`
  (`osd_glyph`), тогда как `shaders/README.md` §2 и задача T-023 фиксируют 5 канонических
  имён (`a_pos,a_nrm,a_uv0,a_uv1,a_color`); `rr_shader` привязывает ровно 0..4 канонических.
  `variants.json` содержит алиас `a_uv: 2`, но не `a_col`/`a_ca`. Нужно решение GL-ядра:
  добавить алиас-биндинги (например `a_uv`→2, `a_col`→4) или переименовать атрибуты в
  исходниках через отдельный PR; пока поведение для этих референсных программ по атрибутам
  не проверено на реальном GL. **Закрыто в T-037:** алиас-биндинги `a_uv`→2, `a_col`→4,
  `a_ca`→4 в `rr_shader.c` + привязка слота 4 (`ca` offset 15) для `RR_VF_WORLD` в `rr_core.c`
  (см. раздел «Паритет `rr_ref`/GL для SSIM T-037»).
- Реальный GL/GLSL-компилятор (драйвер GL 2.1, ANGLE/WebGL1) не запускался: проверены только
  разбиение/префиксы/вызовы через mock-GL и структурные проверки T-020; `glslangValidator` на
  машине отсутствует. Ошибка компиляции в реальном драйвере проявится только в GL-ядре.
- Кэш фиксированный (64 записи), без аллокаций; при смене диалекта нужен `rr_shader_shutdown` +
  `rr_shader_init` (диалект фиксируется на init). Программы компилируются лениво по первому
  запросу, а не все 12 в `rr_init` — распределение стоимости компиляции решит GL-ядро.
- Лог компиляции ограничен 512 Б, `rr_last_error()` — 256 Б (общий буфер `rr_cpu_api.c`).

## GL-ядро T-024 (Stage 3, срез 6, слой 1, без реального GL)

**Файлы:** `src/render/rr_gl.h` (расширенная приватная таблица GL 2.1), новые
`src/render/rr_core.h` и `src/render/rr_core.c`, точечно сокращён `src/render/rr_cpu_api.c`
(удалены заглушки `rr_init`/`rr_shutdown`/`rr_resize`/`rr_get_caps`/`rr_set_quality`/
`rr_get_quality`/`rr_set_debug_flags`/`rr_get_stats`/`rr_reset_stats`/`rr_set_stats_enabled` —
теперь они в `rr_core.c`; остальные заглушки сохранены), `tests/unit/test_rr_core.c`
(ctest `render_retro_core_unit`, **402 проверки**), `CMakeLists.txt` (`rr_core.c` в
`render_retro`, тест, WASM link-флаги как у `test_rr_shader`), `docs/handoff/render_retro.md`,
`docs/perf/render_retro.md`. `include/mt_api/`, `research/`, `rr_level*`, `rr_shader.c/.h`,
`tools/mtlvl*`, `tools/shader_gen.py`, `shaders/`, `levels/` и чужие зоны не менялись.

### Таблица GL (`rr_gl.h`, `rr__core_bind_gl`)

- `rr_gl_api` дополнен до **47 указателей**: первые 15 (shader, T-023) сохранены в том же
  порядке/типах; добавлены 15 state (`enable/disable/viewport/clear_color/clear_depth/clear/
  depth_func/depth_mask/cull_face/front_face/blend_func/color_mask/pixel_storei/read_pixels/
  get_error`), 11 texture/FBO (`gen_textures/bind_texture/tex_image2d/tex_parameteri/
  delete_textures/gen_framebuffers/bind_framebuffer/framebuffer_texture2d/
  check_framebuffer_status/delete_framebuffers`), 4 buffer (`gen_buffers/bind_buffer/buffer_data/
  delete_buffers`) и 2 query (`get_string/get_integer`). Типы/константы — с префиксом `rr_gl_`;
  GL-заголовки/библиотеки не подключаются. `rr_shader_init` по-прежнему проверяет свой
  `struct_size == sizeof(rr_gl_api)` и 15 shader-указателей, поэтому `test_rr_shader` компилируется
  и проходит без изменений (`make_mock_gl` заполняет shader-подмножество, остальные поля нулевые —
  это допустимо для shader-runtime, но не для ядра).
- **Привязка таблицы:** внутренний хук `rr_status rr__core_bind_gl(const rr_gl_api*)`
  (`rr_core.h`) — для будущего реального загрузчика (`glad`/WebGL1) и mock-тестов; публичный API
  не менялся. Проверяет `NULL`, `struct_size == sizeof(rr_gl_api)` и наличие **всех 47**
  указателей (ошибка называет отсутствующую функцию), копирует таблицу к себе. Повторная
  привязка/привязка при инициализированном ядре → `RR_ERR_STATE`;
  `rr__core_unbind_gl()` возвращает `RR_ERR_STATE` пока ядро инициализировано, после shutdown —
  `RR_OK` (идемпотентно); `rr__core_gl()` отдаёт копию/NULL. `rr_init` при отсутствии
  привязанной таблицы возвращает `RR_ERR_GL` (контракт CPU-теста `rr_init(&zero_cfg) ==
  RR_ERR_GL` сохранён).
- Константы GL 2.1 (значения стандартные): `RGBA8/RGBA/UNSIGNED_BYTE`,
  `DEPTH_COMPONENT16/DEPTH_COMPONENT/UNSIGNED_SHORT`, `FRAMEBUFFER/COLOR_ATTACHMENT0/DEPTH_ATTACHMENT`,
  `FRAMEBUFFER_COMPLETE`, `LINEAR/NEAREST/CLAMP_TO_EDGE`, state-константы и pname лимитов.
  `clear_depth` принимает `float` (desktop-адаптер кастует в `GLdouble`, WebGL `clearDepth` —
  `float`), чтобы strict-FP модуль не использовал `double`.

### `rr_init` / caps / RT / качество

- Валидация `rr_config`: `struct_size`, `dialect` (`GLSL120|ES100`), `quality`
  (`LOW|MEDIUM|HIGH`), `width/height` (≥0, ≤16384; `0/0` → дефолт профиля: LOW 960×540,
  MEDIUM/HIGH 1280×720; один нулевой размер выводится из другого по 16:9 через
  `(other*16+8)/9` / `(other*9+8)/16`), `internal_scale_pct` (0 → дефолт профиля: LOW 75,
  MEDIUM 100, HIGH 125 (SSAA); явный диапазон 25…200; иное → `RR_ERR_INVALID`). Поля
  `window`/`gl`/`alloc` не используются (окно/процедурный резолвер — следующий слой).
- **Caps** заполняются один раз в `rr_init`: `renderer/gl_version/glsl_version` из
  `get_string`, лимиты из `get_integer` (`MAX_TEXTURE_SIZE`, `MAX_TEXTURE_IMAGE_UNITS`,
  `MAX_VERTEX_ATTRIBS`, `MAX_VARYING_FLOATS/4`, `MAX_VERTEX_UNIFORM_COMPONENTS/4`,
  `MAX_FRAGMENT_UNIFORM_COMPONENTS/4`; обязательные лимиты ≤0 или компоненты <4 → `RR_ERR_GL`).
  Флаги (упрощения зафиксированы):
  - `FBO` — версия ≥2.0, подстрока `framebuffer_object` или диалект `ES100`;
  - `VAO` — `vertex_array_object` или версия ≥3.0; `S3TC` — `s3tc`;
    `ETC1` — `ETC1`; `ASTC` — `compression_astc`; `ANISO` — `texture_filter_anisotropic` и
    запрос `MAX_TEXTURE_MAX_ANISOTROPY_EXT > 1` (иначе `max_aniso=1`, флаг снят);
    `TIMER_QUERY` — `timer_query`; `NPOT` — версия ≥2.0 или
    `texture_non_power_of_two`/`OES_texture_npot`; `FLOAT_TEXTURE` — `texture_float`/
    `texture_half_float`; `CUBE_MAP` — версия ≥1.3 или `texture_cube_map`; `WEBGL` — диалект
    `ES100` или `OpenGL ES` в строке версии; `HALF_FLOAT_VBO` — `vertex_half_float`/
    `half_float_vertex`.
  - Разбор версии берёт первое число в строке (работает и для `"2.1 ..."`, и для
    `"OpenGL ES 2.0 ..."`). Список сжатых форматов GL не запрашивается — флаги S3TC/ETC1/ASTC
    отражают только наличие расширения, фактическая загрузка форматов не проверялась.
- **Render target:** внутренний размер `round(backbuffer * scale_pct / 100)` (минимум 1);
  превышение `caps.max_texture_size` → `RR_ERR_UNSUPPORTED` до создания GL-объектов.
  Создаются: `gen_textures(3)` → color0/color1 `RGBA8/RGBA/UNSIGNED_BYTE` с `NULL`-данными
  (`LINEAR/CLAMP_TO_EDGE`), depth `DEPTH_COMPONENT16/DEPTH_COMPONENT/UNSIGNED_SHORT`
  (`NEAREST/CLAMP_TO_EDGE`), `bind_texture(0)`, `gen_framebuffers(2)`: `scene` = color0+depth,
  `post` = color1 (без depth); `check_framebuffer_status == FRAMEBUFFER_COMPLETE` для обоих
  (иначе `RR_ERR_GL`, сообщение `scene/post framebuffer incomplete (status 0x…)`), затем
  `bind_framebuffer(0)` и один `get_error()` (не 0 → `RR_ERR_GL`). Перед созданием —
  `pixel_storei(UNPACK_ALIGNMENT, 1)`.
- **Порядок init:** `rr_shader_init(&g_gl, dialect)` (без GL-вызовов) → создание RT → при
  ошибке RT частичные объекты удаляются, вызывается `rr_shader_shutdown`, исходное сообщение
  об ошибке сохраняется → `reset_state`: `viewport(0,0,w,h)`, `DEPTH_TEST` on/`LEQUAL`/
  `depth_mask(TRUE)`, `CULL_FACE` on/`BACK`, `front_face(CCW)`, `BLEND` off,
  `blend_func(SRC_ALPHA, ONE_MINUS_SRC_ALPHA)`, `clear_color(0,0,0,1)`,
  `clear_depth(1)`, `color_mask(TRUE×4)`, `bind_framebuffer(0)`. `clear()`/`read_pixels()`/
  `*_buffers()` в этом срезе не вызываются (только обязательны в таблице). Итого happy-path
  init делает ровно **55 GL-вызовов** (зафиксировано тестом).
- `rr_resize(w,h)`: требует init (`RR_ERR_STATE`), `1..16384` (`RR_ERR_INVALID`), проверяет
  лимит текстуры (`RR_ERR_UNSUPPORTED`); создаёт **новый** RT, при успехе удаляет старый
  (атомарно: при ошибке новый частичный RT чистится, старый остаётся), обновляет viewport,
  размеры backbuffer и `vram_estimate_kb`; качество/диалект/caps/шейдерный рантайм сохраняются.
- `rr_set_quality(q)`: валидирует; до init просто запоминает; при init и смене качества
  пересоздаёт RT с дефолтным `internal_scale_pct` нового профиля (backbuffer/viewport не
  меняются), та же ошибка/отказ → старый RT и качество сохраняются; повтор того же качества —
  no-op; невалидное значение игнорируется с записью в `rr_last_error`. `rr_get_quality`
  возвращает текущее (после `rr_shutdown` — `MEDIUM`). `rr_set_debug_flags` запоминает флаги.
- `rr_get_caps(out)`: проверяет `out`/`struct_size` (`RR_ERR_INVALID`), до init —
  `RR_ERR_STATE`, после — копия сохранённых caps.
- **Stats:** базовая реализация без GPU-замеров: `rr_get_stats` валидирует `out`/`struct_size`
  и отдаёт сохранённую структуру; `vram_estimate_kb = ceil(rt_w * rt_h * 10 / 1024)` (2×RGBA8 +
  D16), счётчики нулевые; `rr_reset_stats` обнуляет и пересчитывает VRAM при init;
  `rr_set_stats_enabled(0)` сбрасывает счётчики и выключает флаг.
- **`rr_shutdown`:** идемпотентен; `bind_framebuffer(0)`, `delete_framebuffers(2)` +
  `delete_textures(3)`, `rr_shader_shutdown()`, сброс caps/флагов/размеров/quality/stats;
  привязанная таблица GL остаётся до `rr__core_unbind_gl`.

### Что пока заглушки

- `rr_upload_texture`/`rr_release_texture`, `rr_upload_mesh`/`rr_release_mesh`,
  `rr_upload_level`/`rr_level_unload`/`rr_level_id` (→ `RR_ERR_GL`/0), `rr_render_frame`
  (→ `RR_ERR_GL`), `rr_capture` (→ `RR_ERR_STATE`), `rr_draw_list_*` (NULL/`RR_ERR_STATE`),
  `rr_osd_*` (валидация, upload=0), `rr_debug_*` (no-op) — `rr_cpu_api.c`. CPU-загрузчик
  `rr_level_*` работает как в T-009. `rr_ref_*` не экспортируются.

### Тесты и гейты T-024

`tests/unit/test_rr_core.c` (ctest `render_retro_core_unit`, **402 проверки**) с полным
mock-GL: mock таблица считает вызовы в фиксированном порядке, проверяет аргументы/хендлы,
ведёт live-текстуры/FBO/буферы и умеет инжектировать сбои (`get_integer`, статус FBO, `get_error`,
нулевые id, ошибочный `gen_textures/gen_framebuffers`). Покрытие: привязка таблицы
(NULL/struct_size/отсутствующие указатели/повтор/rebind при init), init/shutdown/повторный
init, caps (лимиты, расширения, ES100/WebGL, GL 3.0, анизотропия, кастомные лимиты),
дефолты профилей и `internal_scale_pct` (LOW/MEDIUM/HIGH, явные 50/75/25/200, частичные
размеры 16:9), точный размер RT/FBO/форматы/параметры/привязки, дефолтное state, stats
(VRAM, валидация, reset, disable), `rr_set_quality` до/после init и пересоздание RT,
`rr_resize` (успех, невалидные размеры, лимит текстуры, сбои check_framebuffer_status на
scene/post, сбой `get_error`, атомарность и отсутствие утечек), ошибки `rr_init`
(NULL/struct_size/dialect/quality/negative/scale/get_integer/oversize/FBO/get_error/gen_*),
интеграция `rr_shader_init` (`rr_shader_is_initialized` и компиляция `ui_quad/solid` через
таблицу, удаление программ при `rr_shutdown`), детерминированная последовательность 55 вызовов
двумя прогонами. Проверено локально (Windows GCC 16.2.0 w64devkit, strict-FP; Python 3.15.2):

- cleanroom: build OK, `ctest` **23/23 PASS** (`render_retro_core_unit` 402/402,
  `render_retro_shader_unit` 1624/1624);
- stub: build OK, `ctest` **22/22 PASS**;
- WASM (Emscripten 7.0.5, Node 24.19.0, wabt 1.0.42): build OK, `ctest` **23/23 PASS**;
- `check_deps.py`: OK (14 модулей); `check_flags.py`: OK (cleanroom 23, stub 21, WASM 23
  детерминированных файла); `check_symbols.py`: OK — Windows 6 библиотек / 32064 инструкции
  (`render_retro` 7371, 0 нарушений), WASM 6 библиотек / 66806 инструкций.

### Отклонения и открытые вопросы T-024

- Реальный GL/контекст/драйвер, `glad`/WebGL1-загрузчик, окно/SDL и процедурный резолвер не
  подключались: таблица привязывается только внутренним `rr__core_bind_gl`; `rr_config.window/
  gl/alloc` пока игнорируются. Реальная компиляция GLSL/ANGLE/llvmpipe не проверялась.
- Caps определяются по строкам версии/расширений (подстрочный матчинг, документирован выше),
  без запроса `GL_COMPRESSED_TEXTURE_FORMATS`; фактическая поддержка DXT/ETC1/ASTC-форматов не
  проверяется. `glsl_version` копируется как строка без валидации.
- `internal_scale_pct` по умолчанию: LOW 75 (в заголовке упомянуты 75/50; 50 доступен явно),
  MEDIUM 100, HIGH 125 (трактовка «1.25x SSAA» как линейного множителя 1600×900 при 720p).
  Дефолтный backbuffer без окна: LOW 960×540, MEDIUM/HIGH 1280×720.
- `DEPTH_COMPONENT16/RS` выбраны для GL 2.1/WebGL1-совместимости; на реальном драйвере
  глубинная текстура/FBO-комплектность требует проверки (возможно, понадобится
  `EXT_depth_texture`/`GL_DEPTH_COMPONENT24` или renderbuffer — решение в GL-загрузчике).
- `clear_depth` в таблице — `float` (адаптер desktop кастует в `GLdouble`); `clear/read_pixels/
  buffers` в слое 1 не вызываются. Реальные `rr_set_quality`/`rr_resize` при сбое сохраняют
  старый RT (атомарность), но GPU-память и пиксели не проверялись.
- Публичный `rr_init` без привязанной таблицы по-прежнему возвращает `RR_ERR_GL` (совместимо с
  CPU-тестом T-009); реальный загрузчик должен вызвать `rr__core_bind_gl` до `rr_init`.
- Отдельный вопрос из T-023 (алиас-биндинги `a_ca/a_uv/a_col` для референсных шейдеров) остаётся
  открытым для GL-слоя проходов.

## Ассетные секции T-025 (Stage 3, срез 7, PR #26)

**Компилятор (`tools/mtlvl_build.py` 1.1):** добавлена детерминированная компиляция `MESD`
(вершины/индексы LOD0 из `.mtmesh` v1, 16-aligned), `TEXI`/`TEXD` (мип-цепочки из `.mttex` v1,
проверка xxHash64/формата), `LMPI`/`LMPD` (`--synthetic-lightmaps`: детерминированные 256×256
RGB565 страницы, overbright q8=512, по одной на bake-поверхность); CLI `compile` получил
`--asset-dir PATH` (URI `mesh://…`/`tex://….mttex` разрешаются только внутри каталога, запрет
`..`/абсолютных путей/`\\`/выхода; нет файла → exit 3, битый формат → exit 1) и
`--synthetic-lightmaps`. Заполняются `mesh_count/texture_count/lightmap_count/tri_count`,
`SURF.lightmap_page/rect`, `banner_tex`; бюджеты: tri ≤400000, меши ≤4096, текстуры ≤2048,
лайтмапы ≤16, геометрия ≤24 МиБ, текстуры ≤64 МиБ (exit 2). Без новых параметров фикстура
компилируется байт-в-байт (на момент T-025: 11128 Б, `content_hash 0xe5294f8db7436ff4`, `source_hash
0xe60c85054bfe1557`; после T-030 фикстура обновлена — см. раздел T-030); `info --json` дополнен
`geometry_bytes/texture_bytes/lightmap_bytes`.

**CPU-загрузчик:** в `rr_level_internal.h`/`rr_level_sections.c` — приватные `rr__mesh_view`,
`rr__texture_view`, `rr__lightmap_view` и `rr__level_{mesh,texture,lightmap}_{count,get}`
(указатели внутрь копии образа, без аллокаций), проверки границ/16-alignment/конечности
вершин/диапазона индексов/резервных полей и бюджетов; `rr_level_free` очищает указатели;
`rr_level_info` заполняет `tri_count/vertex_count/texture_bytes/geometry_bytes/lightmap_bytes/
lightmap_pages`. Тесты: `mtool_mtlvl` 227 проверок (synthetic `.mtmesh/.mttex`, два прогона
побайтово, ошибки/бюджеты/C-загрузчик), `mtlvl_unit` 96 проверок.

**Ограничения/вопросы:** `--synthetic-lightmaps` — не `mtbake`; `BSPL/LEAF/PVSD`,
`geometry_mode=bsp`, рекурсивные `OCTR`, реальный lightmap bake, привязка `SURF` к `GRID` и GPU
upload — следующие срезы; заголовочные флаги присутствия ассетных секций каноном не заданы;
`.mttex.flags` (`tileable/atlas/has_alpha`) отображены на `TEXI.flags` (`MIPMAP` при
`mip_count>1`, `WRAP_CLAMP` при `tileable=false`); LOD-таблица `.mtmesh` трактуется как
непрерывная (`first_index` — накопленное число индексов).

## CPU-растеризатор `rr_ref` и `mt_ref_render` (T-026, Stage 3, срез 8)

**Файлы:** `src/render/ref/rr_ref.c` (библиотека `rr_ref`, `modules.json` не менялся),
`tools/mt_ref_render.c` (CLI-цель `mt_ref_render`, исключается на Emscripten), `tools/mtool.py`
(`--renderer ref`, `auto` → `ref`/`map`, `--ref-renderer`, env `MT_REF_RENDER`, `--camera` JSON),
`tests/unit/test_rr_ref.c` (ctest `render_retro_ref_unit`, 73 проверки),
`tests/tooling/test_mt_ref_render.py` (ctest `mt_ref_render_test`),
`tests/tooling/test_mtool_preview.py` (обновлён: 166 проверок с реальным `mt_ref_render`, без
инструмента — по-прежнему exit 3 `MT-E-TOOL-MISSING`), `tests/fixtures/rr_ref/
synthetic_assets.mtlvl` (152 760 Б; после T-030 SHA-256
`fd5b72be4056ee930d56d2dfecb9f2115138ad2ab4b4a2797aa842ee7f2e5bab`, генерируется
`tests/fixtures/rr_ref/make_synthetic.py` через `tools/mtlvl_build.py` + патч
`MATL.diffuse_tex`/`SURF.index_count` с пересчётом хешей),
`CMakeLists.txt` (`rr_ref`, `mt_ref_render`, тесты; WASM-линковка `test_rr_ref`), docs.

**Публичный API (`include/mt_api/render_retro.h`, не менялся):**
- `rr_ref_create(const rr_level_gpu*, rr_ref**)` — проверяет NULL/INFO, аллоцирует инстанс и
  глубинный буфер `RR_REF_MAX_PIXELS = 3 686 400` (2560×1440, `uint16_t`, ~7 МБ; create only).
- `rr_ref_destroy(rr_ref*)` — освобождает буфер и инстанс (NULL безопасен).
- `rr_ref_render(rr_ref*, const rr_frame_desc*, rr_image*)` — без `malloc`, проверяет
  `struct_size` frame/image, `format` 0 (RGBA8) / 1 (RGB8), `width/height > 0`, `stride`,
  `capacity` (последняя строка может быть короче stride), viewport (0,0,0,0 = весь кадр),
  конечность/ненулевость `cam.view`/`cam.proj`; превышение лимита пикселей → `RR_ERR_BUDGET`.
- `rr_ref_hash(const rr_image*)` — потоковый xxHash64 (seed 0, integer-only) по каноническому
  блоку: 16-байтный LE-заголовок `(format,width,height,stride)` + строки пикселей
  `width*bpp` (padding между строками не входит; смена stride/format меняет хеш); ошибки → 0.

**Что реально рендерит `rr_ref`:**
- фон — вертикальный градиент `INFO.sky.zenith_color → horizon_color` (если оба нулевые —
  тёмный fallback `(18,22,30)`), clear всего изображения; `RR_FLAG_*` принимаются, но
  игнорируются (постобработки нет; `RR_FLAG_NO_POST` допустим);
- клип-пайплайн: `clip = proj * view * world`, отсечение полигона Сазерлендом–Ходжманом по
  6 плоскостям (near `z>=-w`, far `z<=w`, left/right/top/bottom), перспективное деление,
  24.8 fixed-point экранные координаты, целочисленные edge-функции (int64), 1 сэмпл/пиксель,
  16-битный z-буфер (строгое `<`), перспективно-корректная интерполяция UV/CA/цвета через 1/w;
- `SURF`: треугольники из `MESD`/`MESI` по `first_index/index_count`; **если
  `SURF.index_count == 0`, используется весь меш** (компилятор T-025 пишет 0 — интерпретация
  зафиксирована здесь); статические вершины — world-координаты (трансформ `SURF` в формате
  отсутствует), vertex format 0 (world) и 1 (prop-подобный);
- `PROP`: инстансы с `position`/`rotation` (кватернион)/`scale`, меши форматов 0/1, полный
  диапазон индексов; vertex-lit формула как в `prop_vertexlit.glsl` (vertex color + N·L солнца
  по грани + ambient·AO);
- материалы `MATL`: `tint`, `alpha_ref`/`alpha_test` (discard при `tex.a < alpha_ref`), `unlit`,
  `emissive`, `uv_scale`/`uv_offset` (для статики); флаги `SURF`: `unlit` (бит 2), `detail`
  и др. не реализованы;
- текстуры `TEXI/TEXD` (mip 0, nearest, wrap/clamp/mirror по `TEXI.flags`): форматы 0 RGBA8,
  1 RGB565, 2 DXT1 (декод блока на лету, 3/4-цветный режим), 7 R8; DXT5/ETC1/ETC1+alpha/ASTC
  и мипы >0 не поддержаны (неподдержанный формат даёт непрозрачный белый);
- лайтмапы `LMPI/LMPD`: форматы 0 RGB565, 1 DXT1, 2 RGBA4444, nearest, clamp; учёт
  `overbright_scale_q8/256`, `SURF.lightmap_rect` (маппинг `uv1` из [0,1] в прямоугольник
  страницы; если прямоугольник вырожден — `uv1` как есть), `ambient*intensity*CA` из `INFO`;
  при отсутствии лайтмапа — аппроксимация `ambient*CA + sun*nl*CA`; линейный fog по `INFO.fog`;
- вывод RGBA8/RGB8 с произвольным stride и sub-viewport; альфа всегда 255.

**Честные ограничения T-026:** нет backface culling (двусторонняя растеризация), билинейной/
мип-фильтрации, прозрачных/additive проходов, спрайтов (формат 2), геометрии ворот/неба/
декалей/частиц, OSD/UI/draw-list/постобработки, использования `cp_state`/`osd` из
`rr_frame_desc`; `cam.view/proj` обязательны (fallback по `pos/forward/fov` не строится — их
собирает вызывающий); `INFO.time_of_day`/`flags` не влияют. `rr_ref_hash` — собственный
потоковый xxHash64 (seed 0), эталонные golden-хеши кадров не фиксировались (см.
`docs/perf/render_retro.md`).

**`mt_ref_render` CLI** (`tools/mt_ref_render.c`, только не-Emscripten):
`mt_ref_render --level <file.mtlvl> --out <PNG> [--camera start|preview|x,y,z,yaw,pitch[,fov]|
cam.json|{json}] [--width W] [--height H] [--force]`.
Камера: `start`/`preview` — первый race-спавн `SPWN` (иначе первый спавн, иначе камера от
`bounds`), `yaw/pitch/fov` в градусах (yaw 0 → −Z, положительный yaw → +X; fov горизонтальный,
по умолчанию 120), JSON-объект (`position`/`pos`/`x,y,z` + `yaw,pitch` | `forward`/`dir` |
`look_at`/`target`, `fov`/`fov_deg`). PNG — собственный энкодер: 8-bit RGB, filter 0, zlib
stored blocks (0x78 0x01, блоки ≤65535) + CRC32/Adler32, только `IHDR/IDAT/IEND`, без
`tIME`/текстовых чанков, запись `<out>.tmp` + rename. Stdout:
`mt_ref_render: OK level=... width=... height=... hash=0x... out=... bytes=...`. Коды: 0 успех;
1 аргументы/формат/камера/лимит (`MT-E-ARG`/`MT-E-FORMAT`); 3 IO/перезапись без `--force`
(`MT-E-IO-*`); 4 внутренняя ошибка.

**`mtool preview --renderer ref`:** поиск `mt_ref_render`: `--ref-renderer PATH` → env
`MT_REF_RENDER` (пустое значение = «нет инструмента», без fallback) → `PATH` → сосед
`mtool.py`. `auto`: `ref`, если есть `.mtlvl`-субъект или `--mtlvl` **и** найден инструмент,
иначе `map`. Для `ref` нужен `.mtlvl` (субъект или `--mtlvl`; иначе exit 1 `MT-E-ARG`), режим
отчёта `persp` (`--mode top` с `ref` → exit 1), камера по умолчанию `preview`, `--camera`
поддерживает inline JSON. PNG от инструмента пишется во временный файл, затем атомарно
(`.tmp` + `os.replace`) вместе с `--report`; при отсутствии инструмента — exit 3
`MT-E-TOOL-MISSING` до создания/перезаписи `--out`/`--report`. `map`/`top`, golden T-021 и
отсутствие инструмента для `auto` сохранены.

**Проверки T-026 (локально, Windows GCC 16.2.0, strict-FP):**
- cleanroom: `ctest` **25/25 PASS** (`render_retro_ref_unit` 73/73, `mt_ref_render_test` PASS,
  `mtool_preview_test` 166/166); stub: **24/24 PASS**; WASM (Emscripten 7.0.5, Node 26.13.1,
  wabt 1.0.42): build OK, `ctest` **24/24 PASS** (включая `render_retro_ref_unit` под Node;
  `mt_ref_render` на Emscripten не собирается);
- `check_deps.py` OK (14 модулей); `check_flags.py` OK (cleanroom 24 / WASM 24 файла);
  `check_symbols.py` OK: Windows 7 библиотек / 36 117 инструкций (`rr_ref`: 3 433, double/FMA/
  libm нарушений нет), WASM 7 библиотек / 73 995 инструкций (`rr_ref`: 6 113).
- synthetic fixture: `test_render_retro_level --check` проходит (`meshes=2, textures=2,
  lightmaps=1, tris=24, verts=48`); существующая фикстура/golden не изменены.
- Linux CI: `mt_ref_render_test` использует `--workdir .../mt_ref_render_test_work`, чтобы не
  конфликтовать с бинарником `mt_ref_render` без расширения (фикс `c387945`).

## BSP/PVS `BSPL`/`LEAF`/`PVSD` (T-027, Stage 3, срез 9)

**Файлы:** `tools/mtlvl_build.py` (`geometry_mode="bsp"`, `_build_bsp_layout`, `_pvs_rle_encode`),
`src/render/rr_level_internal.h`, `src/render/rr_level_sections.c`, `src/render/rr_level.c`,
`tests/tooling/test_mtlvl_build.py`, `tests/unit/test_render_retro_level.c`. Публичный API и
`mtlvl_schema.py` не менялись (`world.bsp` уже покрыт схемой).

**Формат и алгоритм:**
- `BSPL` (32 Б): плоскость `vec4` f32 (нормаль + `d`), `front`/`back` i32, `leaf_index` u32,
  `reserved=0`. Записи в pre-order: внутренний узел — `leaf_index=0xFFFFFFFF`, `front/back` —
  индексы дочерних `BSPL`; терминальный лист — `front=back=-1`, `leaf_index` — индекс в `LEAF`;
  корень — запись 0.
- `LEAF` (48 Б): AABB листа (`mins`/`maxs`), непрерывный диапазон `SURF`
  (`first_surface/surface_count`), `pvs_offset/pvs_size` (от начала `PVSD`), `cluster_id=leaf
  index`, `flags=0`.
- `PVSD`: канонический RLE (`run_len` 1…255, `bits`), сумма run_len каждого листа ==
  `ceil(leaf_count/8)`, padding-биты сверх `leaf_count` нулевые.
- BSP — детерминированное осевое рекурсивное деление `world.bounds` по максимальному extent
  пополам (f32, tie x/y/z; остановка по `max_leaf_size_m`, `max_leafs`, `min_plane_thickness_m`
  или глубине 24), не polygon-CSG. `SURF` в bsp-режиме переупорядочивается по листьям
  (поверхность относится к листу, содержащему её `transform.position`), `GRID` не пишется; в
  `hflags` выставляется бит 3 `PVSD` (LE | NAVG | PVSD).
- PVS — консервативный битсет по центрам листьев: для ≤256 листьев два листа видят друг друга,
  если отрезок центров не пересекает AABB твёрдого box/convex-коллайдера (trimesh
  пропускается); выше порога — all-visible. `pvs_compress="none"` в v1 всё равно пишется
  RLE-парами с `run_len=1`.

**CPU-загрузчик:** проверки парности `BSPL`/`LEAF`, конечности/единичности нормали и
`reserved==0`, диапазонов `front/back` и запрета self-reference, семантики leaf/внутренних
записей, `LEAF→SURF`, `mins<=maxs`, флагов листа, границ/чётности PVS, `run_len!=0` и суммы RLE,
согласованности бита PVSD с таблицей секций. Приватные read-only view без аллокаций:
`rr__level_bsp_count`, `rr__level_leaf_count`, `rr__level_pvs_size`,
`rr__level_geometry_is_bsp`, `rr__level_bsp_get`, `rr__level_leaf_get`,
`rr__level_leaf_pvs_expand`; `rr_level_free` очищает новые поля.

**Проверки T-027:**
- synthetic bsp-клон `example_level.json` (в temp): два прогона побайтово равны, SHA-256
  `071785b04d5c04f408be08c039feaa2c648a56ae741f424497f8a82610431339`, `content_hash
  0x0d090d50f7e2c406`, `source_hash 0x498776ff9fd7d673`; `check: OK ... bsp=63 leaves=32
  pvs_bytes=64`; негативные мутации RLE/ссылок/заголовка отвергаются.
- golden grid на момент T-027 не изменился: 11128 Б, SHA-256
  `2906698851fcdd2162cafb1c69e54cc17e5ff0c9a1b370c0cee876eac6ca2962`, `content_hash
  0xe5294f8db7436ff4`, `source_hash 0xe60c85054bfe1557` (в T-030 фикстура обновлена — см. T-030).
- `mtool_mtlvl` 1063 проверки, `mtlvl_unit` 959 проверок; cleanroom 23/23 и stub 22/22 в ветке
  T-027; после объединения с T-026 cleanroom 25/25, stub 24/24; `check_deps` OK (14),
  `check_flags` OK (23 gcc в ветке; 24 gcc в combined main), `check_symbols` OK (6 библиотек /
  33 224 инструкции в ветке; combined main — 7 / 36 657).

**Ограничения T-027:** рекурсивный `OCTR`, привязка `SURF→GRID`, реальный lightmap bake и GPU
upload — следующие срезы; BSP/PVS — осевое разбиение пространства и консервативная видимость,
не polygon-CSG и не точная occlusion-геометрия. Уровни `race_ring`/`bando` не создавались
(on hold). (На момент T-027 фикстура grid была без изменений; в T-030 она обновлена — см. ниже.)

## GL upload T-028 (Stage 3, срез 10, PR #32)

**Файлы:** `src/render/rr_core.c/.h`, `src/render/rr_cpu_api.c`, `src/render/rr_gl.h`,
`tests/unit/test_rr_core.c`; `src/render/rr_level.c` — только удаление старых заглушек
`rr_upload_level`/`rr_level_unload`/`rr_level_id` (логика CPU-загрузчика не менялась).

**Что реализовано:** `rr_upload_texture`/`rr_release_texture` (валидация дескриптора, мипы,
`row_pitch`, форматы R8/RGBA8/RGB565/DXT1/DXT5/ETC1/ASTC при наличии caps; `ETC1_ALPHA` —
`RR_ERR_UNSUPPORTED`; `RR_TEX_OWN_DATA` — рендерер копирует payload в CPU-память и освобождает
копию, исходный указатель не освобождается); `rr_upload_mesh`/`rr_release_mesh` (форматы
WORLD/PROP/SPRITE, вершины/индексы в VBO/IBO, проверка индексов/AABB/LOD-метаданных, non-indexed
и indexed); `rr_upload_level`/`rr_level_unload`/`rr_level_id` (preflight, загрузка текстур/мешей/
лайтмапов через `rr_gl_api`, собственная копия активного уровня для будущего кадра,
идемпотентность по тому же handle, освобождение старого уровня, стабильный id, бюджеты 64 МБ
текстур / 24 МБ геометрии, 2048 текстур / 4096 мешей / 16 лайтмапов / ≤60000 вершин, атомарная
очистка при ошибках). В `rr_stats` обновляются `texture_bytes`/`buffer_bytes`; приватный
`rr__core_resource_stats_get` и `rr__core_mesh_info_get`. В `rr_gl_api` в конец добавлен
`compressed_tex_image2d` (первые 47 полей сохранены), валидация и mock-таблица обновлены.

**Тесты/гейты:** `render_retro_core_unit` **842 проверки**; cleanroom 25/25, stub 24/24 в ветке
(combined main — 26/26 и 25/25); WASM собирает `test_rr_core` и проходит выбранные тесты, но
фикстурные level-тесты под `__EMSCRIPTEN__` пропущены (нет NODERAWFS в CMake);
`check_deps`/`check_flags`/`check_symbols` PASS (Windows 7 библиотек / 39 697 инструкций в ветке).
**Ограничение:** только mock-GL; реальный GL-загрузчик, `rr_render_frame` и `rr_capture` —
следующие срезы (D-27).

## `mtbake` T-029 (Stage 3, срез 11, PR #31)

**Файлы:** `tools/mtbake/{mtbake.h,mtbake.c,mtb_math.c,mtb_json.c,mtb_scene.c,mtb_bake.c,mtb_report.c}`,
`tests/tooling/test_mtbake.py`, `CMakeLists.txt` (цель `mtbake` host-only + ctest
`mtbake_core_test`). **CLI:** `mtbake --scene <scene.mtbs> --out <dir> [--quality fast|normal|high]
[--bounce 0..2] [--jobs N] [--report PATH] [--no-hero] [--bench]`, коды 0/1/2/3/4.

**Реализовано:** `.mtbs` v1 (surface 48 Б, triangle 64 Б, chart 84 Б — в research §3 заявлено
80 Б, но перечисленные поля дают 84 Б), минимальный JSON-парсер настроек, binned-SAH BVH
(12 корзин, leaf ≤4, pre-order), Мёллер–Трумбор, растеризация чартов в люксели, прямой свет
(Hammersley-диск, 8/16/32 сэмплов), небо/ambient + AO (16/32/64 сэмплов), собственные
`sin/cos/pow`, dilate 2 BFS, skyline-упаковка страниц 256…2048 (тесты на 512²), RGB565 LE с
`overbright_scale`/q8, `lm_index.json` (`mt_lm_index-1.0`) и `bake_report.json`
(`mt_bake_report-1.0`, `tool.implementation="c11"`), атомарная запись.

**Ограничения среза 1 (D-28):** `bounce=0` only (`--bounce 1/2` → exit 1 `MT-E-ARG`;
`lightmap.bounce>0` без `--bounce 0` → exit 1 `MT-E-FORMAT`), hero/радиосити отложены;
однопоточное выполнение (`--jobs` 1..64 валидируется, байты страниц и `lm_index` от jobs не
зависят, отчёт отличается только `settings.jobs`/`report_hash`); только `format=rgb565`,
`sky.kind=gradient`, один чарт на bake-поверхность; `input_hash` без канонического алгоритма
(проверяется на ненулевость/целостность), `lightmap_key` = xxh64(le64(input_hash ^
xxh64("mtbake 1.0.0"))); `level_id`/`mesh_uris` — необязательные поля JSON. `mtbake_core_test`
**131 проверка**, ctest ~0,8–1,3 с; в combined main cleanroom 26/26, stub 25/25.

## OCTR/GRID/LOD T-030 (Stage 3, срез 12, PR #30)

**Файлы:** `tools/mtlvl_build.py`, `src/render/rr_level_internal.h`, `rr_level_sections.c`,
`rr_level.c`, `tests/tooling/test_mtlvl_build.py`, `tests/unit/test_render_retro_level.c`,
`tests/fixtures/mtlvl/example_level.mtlvl`, `tests/fixtures/rr_ref/synthetic_assets.mtlvl`.

**Реализовано:**
- **OCTR:** BFS-раскладка узлов (дети подряд по октантам; биты `+X/+Y/+Z`), куб от
  `world.bounds` с расширением до позиций пропов, лист ≤8 пропов, глубина 0..7; `PROP`
  переупорядочен по листьям с сохранением `prop_id`; внутренние узлы имеют нулевой диапазон;
  загрузчик проверяет BFS-связность/циклы/глубину/границы/геометрию parent→child; view
  `rr__level_octr_*`, `rr__level_prop_*`.
- **SURF→GRID и PVS:** `SURF` группируются по ячейкам `GRID` по `static_geometry.transform.position`
  (работает без MESD), диапазоны непрерывны; `pvs_mode=heightfield` — консервативный LOS между
  центрами ячеек на высоте 1.5 м с упрощённой ground/box/convex-окклюзией, сэмпл 2 м, ≤512 ячеек
  (выше — all-visible); `vis_offset=0` = видит всё; `pvs_compress="none"` → пары RLE
  `run_len=1`; `GRID`/PVSD валидируются, legacy-grid с пустыми диапазонами принимается; view
  `rr__level_grid_*`, `rr__level_surf_*`. BSP/T-027 не затронут.
- **LOD `.mtmesh`:** каноническая 16-байтная LOD-таблица `{first_index,index_count,
  target_ratio_q16,reserved}`, проверки границ/непересечения/флагов/индексов; в `MESD`
  экспортируется LOD0; `MESI.lod_next`/`lod_distance_m` — цепочка по `lod.meshes`/`distances_m`,
  проверки self/циклов/отрицательной дистанции. Полей `first_vertex/vertex_count/lod_distance_m`
  в LOD-таблице канон не содержит.

**Фикстуры и проверки:** `example_level.mtlvl` — **15816 Б**, 17 секций, `flags=0xF`,
`content_hash=0x7a2a3b5f73850db7`, `source_hash=0xe60c85054bfe1557`; `synthetic_assets.mtlvl`
перегенерирована (`152760 Б`, SHA-256 `fd5b72be4056ee930d56d2dfecb9f2115138ad2ab4b4a2797aa842ee7f2e5bab`,
`content_hash=0x24579457bc416759`, `source_hash=0x2395a5c16b39de7a`). `mtool_mtlvl` **1254
проверки**, `mtlvl_unit` **1150**, combined cleanroom 26/26 / stub 25/25; `check_deps` OK (14),
`check_flags` OK (24 gcc), `check_symbols` OK (7 библиотек / 40 721 инструкция). Открытый вопрос:
`world.grid.pvs_compress` не описан в JSON-схеме (только `world.bsp`), поддерживается через
API/`compile_level` (D-29).

## `rr_render_frame` и `rr_capture` T-031 (Stage 3, срез 13, PR #34)

**Файлы:** `src/render/rr_core.c/.h`, `rr_cpu_api.c`, `rr_gl.h`, `tests/unit/test_rr_core.c`.

**Реализовано:** `rr_render_frame` строит кадр по `rr_frame_desc` поверх загруженных T-028
ресурсов/уровня: проверка состояния/аргументов, clear, PVS/GRID + frustum/distance cull,
LOD по MESI/дистанции, сортировка и батчинг, выбор программы/варианта через
`rr_shader_use_material`, uniforms через `rr_shader_uniform_loc`, привязка VBO/IBO/текстур/
лайтмапов, проходы WORLD/PROPS/ALPHA_TEST/SKY/TRANSPARENT, обновление `rr_stats` (`draw_calls`,
`triangles`, `batches`, `state_changes`, `pvs_leafs`, `visible_leafs`, `objects_culled`,
`objects_drawn`, `overflow_cmds`). `rr_capture` читает кадр в `rr_image` RGBA8/RGB8 (stride,
capacity, ошибки); без `RR_FLAG_CAPTURE` → `RR_ERR_STATE`; без GL-таблицы `rr_render_frame` →
`RR_ERR_GL`, при таблице без `rr_init` → `RR_ERR_STATE`. `rr_gl_api` расширена append-only до
**63 полей** (attrib pointers/enable, draw arrays/elements, active texture, uniform setters,
matrix3fv/4fv). Ориентация capture — верхняя строка первой (как `rr_ref`), viewport — в
пикселях scene RT с GL-ориентацией.

**Ограничения (D-30):** пост A/B, OSD, UI draw-list, частицы, декали, debug и флаги
`NO_POST/OSD/UI/DEBUG/WIREFRAME/VSYNC` — заглушки Stage 4; `lightmap_rect` (кроме полной
страницы), `tint/uv_scale/uv_offset`, ветер и two-sided cull не применяются; BSP-ветка PVS
реализована, но фикстурой покрыта только GRID. `render_retro_core_unit` **1132 проверки**;
в combined `main` cleanroom 27/27, stub 26/26; `check_deps/flags/symbols` PASS.

## Реальный GL-loader и headless-контекст T-032 (Stage 3, срез 14, PR #35, ADR-028)

**Файлы:** `src/platform/mt_platform.c`, `src/render/rr_gl_loader.c/.h`,
`tools/mt_gl_smoke.c`, `tests/tooling/test_mt_gl_smoke.py`, `CMakeLists.txt` (цели `mt_platform`,
`mt_gl_smoke`, ctest `mt_gl_smoke_test`), `docs/adr/ADR-028-stage3-gl-loader-platform.md`.

**Реализовано:** встроенный GL 2.1 loader без SDL3/glad2: Win32 — скрытое окно + WGL
compatibility-контекст; Linux — surfaceless/pbuffer EGL и GLX fallback через `dlopen`;
Emscripten — компиляционная заглушка (`mt_gl_create` → `MT_ERR_CONFIG`, loader →
`RR_ERR_UNSUPPORTED`). `rr_gl_loader` заполняет 63 указателя `rr_gl_api` и проверяет GL≥2.1;
`mt_platform` — минимальный desktop-render subset (без HID/аудио/ФС), `samples>0`/`webgl` на
desktop → `MT_ERR_CONFIG`. `mt_gl_smoke` рендерит synthetic-уровень через реальный GL и пишет
PNG; ctest `mt_gl_smoke_test` (62 проверки) SKIP-ит при коде 77, если контекст недоступен.

**Проверено локально (Windows, RX 550):** GL 4.6.0 Compatibility Profile, `GLSL 4.60`;
`draw_calls=3`, `triangles=26`, `batches=3`, `state_changes=7`, `pvs_leafs=4`,
`visible_leafs=4`, `objects_culled=0`, `objects_drawn=2`, `overflow_cmds=0`,
`hash=0x1d820dbba7be50b6`; PNG 640×360 — 691 678 Б. **Не проверено:** Linux EGL/GLX и
llvmpipe (только синтаксис/сборка), реальный WebGL1-путь и браузерный smoke (Stage 5),
SSIM против `rr_ref`, FPS/VRAM. Combined cleanroom 27/27, stub 26/26, WASM 24/24.

## `mtbake` bounce и hero T-033 (Stage 3, срез 15, PR #33)

**Файлы:** `tools/mtbake/*`, `tests/tooling/test_mtbake.py` (при необходимости `CMakeLists.txt`).

**Реализовано:** `bounce=0/1/2` (default 1), патчи `patch_size_m` с детерминированным порядком
`surface_id,row,col`, patch-patch перенос по BVH с `bounce_radius_m`, 3-NN перенос на люксели,
hero-люксели top-64/128, `--no-hero`, обновление `patches`/`stats`/`settings` в `bake_report.json`;
`--jobs` валидируется, но остаётся однопоточным, байты страниц/`lm_index` от `jobs` не зависят.
**Отклонения (D-30):** hero-люксели выбираются по весу прямой радиации (в `.mtbs` нет флага
hero-поверхности); `hero_share`/`hero_luxel_limit` в схему `mt_bake_report-1.0` не входят;
`patches.bounce_patch_pairs` считает фактические лучи. `mtbake_core_test` **171 проверка**,
ctest ~2,1 с; combined cleanroom 27/27, stub 26/26.

## Golden-ракурсы и SSIM T-034 (Stage 3, срез 16, PR #36)

**Файлы:** `tests/fixtures/rr_ref/golden_cameras.json`, `golden_hashes.json`,
`tools/mt_ssim.py`, `tests/tooling/test_render_golden.py`, `CMakeLists.txt` (ctest
`render_golden_test`, host-only, `SKIP_RETURN_CODE 77`), `docs/perf/render_retro.md` §16.

**Реализовано:** 9 числовых ракурсов 640×360 вокруг `synthetic_assets.mtlvl`; `golden_hashes.json`
хранит `rr_ref_hash` (PNG-эталоны не коммитятся, CPU-кадр генерируется на лету);
`mt_ssim.py` (stdlib) считает luma BT.601, SSIM с C1/C2 по непересекающимся окнам 8×8 и outlier
`|ΔY|>8/255`, CLI коды 0/1/2; `test_render_golden.py` проверяет CPU-хеши, детерминизм,
негативы и на реальном GL сравнивает GPU-кадр с CPU (порог 0.98/0.5 %, без GL — SKIP 77).
После T-037 `golden_hashes.json` перегенерированы; `render_golden_test` **248/248 PASS** на
RX 550 (mean SSIM 0.999834, min 0.999696, max outlier 0.0052 %), cleanroom 28/28, stub 27/27,
WASM 24/24, CI PR #36 6/6 PASS; D-32.

## Перф-замеры T-035 (Stage 3, срез 17, PR #38)

**Файлы:** `tools/mt_gl_smoke.c`, `tests/tooling/test_mt_gl_smoke.py`, `docs/perf/render_retro.md`
§15.

**Реализовано:** `mt_gl_smoke --bench N` (3 прогревочных кадра, N кадров с `RR_FLAG_NO_POST`,
`glFinish`, QPC/`clock_gettime`, capture/PNG вне замера, строка `BENCH` со stats/hash и
`texture_bytes`/`buffer_bytes`/`vram_estimate_kb`); без `--bench` поведение и вывод не изменены.
`mt_gl_smoke_test` — **97 проверок** (валидация N, тайминги, совпадение stats/hash/PNG, 640×360
и 1280×720, SKIP 77). RX 550 synthetic, N=600: 640×360 — 0.101–0.123 мс/кадр (8150–9871 FPS),
1280×720 — 0.236–0.242 мс/кадр (4130–4231 FPS), `draw_calls=3`, `triangles=26`, `batches=3`;
CPU `rr_ref` 1280×720 — 55.4–61.7 мс wall-clock (включая PNG). Валиден только synthetic-замер;
перф на реальных сценах/уровнях, 60 FPS/VRAM-бюджеты на реальных сценах, llvmpipe/CI без GL —
PENDING (D-32).

## Паритет `rr_ref`/GL для SSIM T-037 (Stage 3, срез 19, PR #39)

**Цель:** закрыть T-037 — на 9 golden-ракурсах 640×360 (T-034) CPU-эталон `rr_ref` и реальный
GL-пайплайн `render_retro` должны давать SSIM ≥0,98 и outlier ≤0,5 % без ослабления порога и без
подгонки эталона под GPU. До T-037 (T-034, RX 550): средний SSIM 0,846479, минимум 0,716657
(`prop_close`), outlier по камерам 69,7–91,3 %.

**Файлы:** `src/render/rr_shader.c`, `src/render/rr_core.c`, `src/render/ref/rr_ref.c`,
`tests/unit/test_rr_shader.c`, `tests/unit/test_rr_core.c`, `tests/unit/test_rr_ref.c`,
`docs/handoff/render_retro.md`. `include/mt_api/`, `research/`, `shaders/src/*.glsl`,
`tools/shader_gen.py`, `tools/mt_ssim.py`, `tests/tooling/test_render_golden.py`,
`tests/fixtures/rr_ref/golden_*` (ветка T-034) не менялись; перегенерация каталога шейдеров не
требовалась (текст шейдеров не менялся).

### Решения и причины

- **D-22 (алиасы атрибутов).** По канону `research/05_graphics_levels/report.md` §4/`README.md`:
  `RR_VF_WORLD` = 32 B: `pos f32x3` (0..11), `nrm i8x3` (12..14), **`ca u8` (15)**, `uv0`
  (16..23), `uv1` (24..31); `RR_VF_PROP` = `pos` 12, `nrm` 4, `color RGBA8` (16..19), **`uv0`
  (20..27)**, pad 4. Референсные исходники из research (перенесены байт-в-байт) используют
  исторические имена: `world_lightmap.glsl` — `a_ca` (float 1 B, normalized byte — baked corner
  occlusion, комментарий шейдера «4 a_ca»), `osd_glyph.glsl` — `a_uv` и `a_col`. Выбран
  алиас-биндинг в `rr_shader.c` до линковки, без переименования канонических исходников:
  `a_uv→2 (a_uv0)`, `a_col→4 (a_color)`, `a_ca→4` (слот 4 — общий «vertex extra»: у
  `RR_VF_WORLD` это `ca` offset 15 size 1 UNSIGNED_BYTE normalized, у `RR_VF_PROP` —
  `a_color` offset 16 size 4; раскладки не смешиваются). Слоты 0…4 укладываются в WebGL1
  `MAX_VERTEX_ATTRIBS=8`. В `rr_core.c` `frame_set_attribs_format` для `RR_VF_WORLD` теперь
  включает атрибут 4 (`size=1`, `UNSIGNED_BYTE`, normalized, offset 15); ранее статика в GL
  получала `a_ca=0` и была чёрной. Попутно исправлен баг привязки: для `RR_VF_PROP` `a_uv0`
  указывал на offset 16 (цвет) вместо канонического 20 — UV пропа читались как RGBA-байты
  цвета, из-за чего текстура пропа в GL была мусорной (основной вклад в `prop_close`).
- **Небо.** Референсной функцией выбран `shaders/src/sky.glsl` (боевой GL-рендерер,
  world-anchored 3D-небо через `u_inv_vp`; в research точной формулы нет — `sky` описан
  спецификацией). `rr_ref` приведён к той же функции: тот же cofactor-инверс `vp` (как
  `frame_mat4_invert` в `rr_core.c`), луч на пиксель через `inv_vp`, `h=clamp(dir.y*0.5+0.5)`,
  `horizon=mix(zenith, sun_color, 0.35+0.25*0.45)` (rr_core передаёт `u_zenith.a=0.45`),
  `col=mix(horizon, zenith, pow(h,0.55))`, ниже горизонта `mix(horizon, horizon*0.55,
  clamp(-dir.y*2.5,0,1))`, солнце `sun_color*(pow(sd,256)*1.5 + pow(sd,8)*0.18)*sun_intensity`,
  без облаков (GL всегда использует вариант `sky/no_clouds`). `INFO.horizon_color` в шейдере не
  участвует (только clear color GL) — `rr_ref` также его не использует. `pow/log2/exp2`
  реализованы детерминированно на float без libm (требование `check_symbols`); fallback
  `(18,22,30)` сохранён только если оба sky-цвета нулевые (для GL это редкий случай; отмечено).
- **Фильтрация.** В синтетической фикстуре `TEXI.flags=0` (компилятор пишет NEAREST только при
  явном флаге, которого в каноне `.mttex` нет) → GL использует LINEAR; `rr_ref` ранее всегда
  брал nearest. Реализовано билинейное сэмплирование диффузных текстур (с учётом
  `RR_TEX_FILTER_NEAREST`, иначе GL_LINEAR; mip0) и билинейное `CLAMP_TO_EDGE` для лайтмапов
  (GL загружает страницы с LINEAR/CLAMP; канон требует pad 2 текселя под билинейное
  сэмплирование). Мипы >0 в `rr_ref` по-прежнему не сэмплируются (ограничение).
- **Culling.** GL включает `CULL_FACE/BACK`, `front_face(CCW)` для WORLD/PROPS; `rr_ref` теперь
  отсекает back-face треугольники (в y-down растеризаторе фронт — отрицательная площадь
  edge-функции), для материалов с `alpha_test` оставлена двусторонняя растеризация. На закрытой
  коробке картинка снаружи не менялась, но открытая геометрия/внутренние ракурсы теперь
  совпадают с GL.
- **Fog.** `rr_ref` смешивал к `fog_color*0.5`; приведено к шейдеру (прямой `fog_color`).
  На golden-ракурсах туман не активен (дистанции < `fog.start_m=30`).

### Замер SSIM (Windows RX 550, GL 4.6, 640×360, 9 ракурсов T-034)

| Ракурс | SSIM до | outlier до | SSIM после | outlier после |
|---|---:|---:|---:|---:|
| `front_spawn` | 0,878345 | 79,55 % | 0,999838 | 0 % (0 px) |
| `front_high` | 0,830792 | 85,29 % | 0,999874 | 0 % (0) |
| `right_side` | 0,900155 | 69,71 % | 0,999814 | 0 % (0) |
| `left_side` | 0,842351 | 77,60 % | 0,999807 | 0,0052 % (12) |
| `back` | 0,865131 | 81,32 % | 0,999846 | 0 % (0) |
| `corner_left_low` | 0,858673 | 79,39 % | 0,999815 | 0 % (0) |
| `corner_right_high` | 0,850262 | 77,37 % | 0,999874 | 0 % (0) |
| `top_down` | 0,875946 | 91,33 % | 0,999943 | 0 % (0) |
| `prop_close` | 0,716657 | 70,97 % | 0,999696 | 0,0013 % (3) |

Сводка после: средний SSIM **0,999834**, минимум **0,999696** (`prop_close`), максимум outlier
по камере **0,000052** (12 px, `left_side`), агрегатный outlier **0,000007** (15 px из 2 073 600).
Пиксельные остатки — край силуэта пропа (столбец x=332 в `left_side`, 3 px у нижней границы
кадра в `prop_close`): различие правил заполнения/субпиксельного растеризатора CPU и GPU, не
систематическая ошибка. Порог 0,98/0,5 % не менялся.

**T-034 (PR #36, merged `ebcecbd`):** после T-037 `golden_hashes.json` перегенерированы под
новый `rr_ref` (`front_spawn 0x8d9c3988a7ef01a3`, `front_high 0x43dcabc8fcb60b34`,
`right_side 0xb5fc4989a730ebaa`, `left_side 0x7266cb8b66e8e945`, `back 0x92fb8d8923093388`,
`corner_left_low 0xb1aa6e72df140bda`, `corner_right_high 0x175ee02685713bd5`,
`top_down 0x3951f2d429dd1738`, `prop_close 0x6aa4570bcdca7e61`); `render_golden_test` на RX 550
проходит **248/248 проверок, 0 FAIL** (все 9 камер SSIM ≥0,999696, outlier ≤0,000052);
cleanroom 28/28, stub 27/27, WASM 24/24, CI PR #36 6/6 PASS.

**Тесты/гейты T-037:** cleanroom `ctest` **27/27 PASS** (`render_retro_shader_unit` — 23 GL-вызова
на компиляцию и проверки алиасов; `render_retro_core_unit` — атрибут 4 `a_ca` offset 15, `a_uv0`
offset 20; `render_retro_ref_unit` — 76 проверок: каноническое небо (zenith + sun glow),
culling изнутри коробки); stub `ctest` **26/26 PASS**; `check_deps` OK (14 модулей);
`check_flags` OK (25 детерминированных файлов); `check_symbols` OK (7 библиотек, 46 754
инструкции, нарушений `rr_ref`/`render_retro` нет, libm/double отсутствуют);
`shader_gen_test` PASS (исходники шейдеров не менялись).

**Остаточные ограничения/открытые вопросы:** `rr_ref` по-прежнему сэмплирует только mip 0;
`rr_ref` применяет `tint/uv_scale/uv_offset/emissive` статики, а GL-путь эти поля не применяет
(D-30) — на фикстуре значения нейтральные, для реальных уровней может дать расхождение;
`rr_ref` не рисует облака (как и GL-путь, всегда `no_clouds`); `INFO.horizon_color` шейдером не
используется; пиксельные различия на силуэтах — субпиксельная растеризация CPU/GPU; Linux/llvmpipe
не проверялся (локально только Windows RX 550).

## Ядро инструментов уровней T-038 (Stage 3, срез 20, PR T-038)

**Файлы:** `tools/schemas/level_schema_1_1.json`, `tools/props_catalog.py`,
`tools/mtlvl_schema.py`, `tools/mtlvl_build.py`, `tools/mtool.py`,
`tests/tooling/test_mtlvl_1_1.py`, `CMakeLists.txt`, `docs/handoff/render_retro.md`.
`include/mt_api/`, `research/`, `src/`, `levels/`, PNG/текстуры не менялись;
новых зависимостей нет (stdlib Python 3.11+).

**Схема 1.1 и выбор схемы.**
- `tools/schemas/level_schema_1_1.json` — аддитивная Draft 2020-12 схема от
  `research/05_graphics_levels/level_schema.json` (сам архив не изменён):
  `format_version` enum `["1.0","1.1"]`; `meta.class`/`spawn_point.drone_class`/
  `race.class` + `7inch_longrange`; `race` необязателен; опциональные `track`
  (`id`, `name?`, `description?`, `kind` loop|slalom|freestyle_route|corridor,
  `track_version?`, `closed`, `route.nodes[]` с `id/kind/position/pass_direction?/
  prop?/radius_m?/tags?`, `elements[]?` с `role`, `tags?`, `extensions?`),
  `world.out_of_bounds` (`enabled?`, `hard_wall?`, `warning_distance_m?`
  0.5..20, `respawn_after_s?` 5..10, `respawn_point?`, `warning_message_key?`),
  `material_ref.diffuse`/`detail` (`tex://...mttex`), формы `props[]`,
  `static_geometry[]`, `track.elements[]` с `prefab` (без `mesh`/`material`;
  `transform`, `material_patch?`, `collider?`, `static?`, `shadow?`,
  `animation?`, `lod?`). 1.0-поля и `research/.../level_schema.json` не тронуты.
- `mtlvl_schema.default_schema_path()` по-прежнему указывает на схему 1.0;
  `select_schema_path(doc, explicit)` выбирает 1.0 для `"1.0"` и 1.1 для
  `"1.1"` (явный `--schema` имеет приоритет). В компактный валидатор добавлен
  `oneOf` (формы prop/static_geometry); `additionalProperties`, `$ref`,
  `enum`/`pattern` и т.д. работают как раньше. Файл 1.0 валидируется старой
  схемой и компилируется побайтово: `example_level.json` → 15816 Б,
  `content_hash=0x7a2a3b5f73850db7`, `source_hash=0xe60c85054bfe1557`.

**Каталог props и резолвер (`tools/props_catalog.py`).**
- Манифест `prop.json` (`mt_prop-1.0`) и индекс `catalog.json`
  (`mt_props_catalog-1.0`) по формату ресерча 01; канонический JSON
  (`mtlvl_hash.canonical_json`), `manifest_hash = xxHash64(canonical JSON
  манифеста)`, `catalog_hash = xxHash64(canonical JSON индекса без
  catalog_hash)`, сортировка записей индекса по `id`, относительные POSIX-пути
  без `..`/`\`/абсолютных, без timestamp. Проверяются schema/format_version,
  id/uri (совпадение `prefab://<id>`), semver, тип/лицензия, enums, габариты/
  AABB (`bounds_min<=bounds_max`, `aabb_min<=aabb_max`), коллизия, бюджеты,
  provenance, `files[]` (существование, размер при `size_bytes>0`, xxHash64
  `file_hash`/`content_hash` при ненулевом значении; нулевые хеши/размер —
  заглушки и пропускаются), сверка манифеста с записью индекса (id/uri/type/
  version/`manifest_hash`), сверка `catalog_hash`.
- `resolve_level_prefabs(doc, props_dir=None)` (и класс `PropsResolver`) читает
  `props_dir/catalog.json` (если есть) и манифест (при отсутствии индекса —
  `props_dir/<id>/prop.json`); по умолчанию `props_dir = assets/props`, если
  каталог существует. Разворачивает `props[]` и `static_geometry[]` в
  legacy-формы: `mesh` из `mesh.uri`, `material` из `materials[0]` (+
  `material_patch` с проверкой `placement.allow_material_patch`), `collider`
  из `collision` или override (`allow_collider_override`), `static/shadow/
  animation` из `placement` или instance, `collision`/`lightmap`/`flags`/`lod`
  статики. Для `static_geometry[]` требуется `capabilities.lightmap=true`
  (иначе `P-02`). `track.elements[]` валидируются по каталогу, но в `.mtlvl`
  не компилируются (MVP `track` не компилируется). Отсутствие каталога/
  манифеста/файлов, несовпадения/битые хеши — ошибки `P-01`; ошибки резолва
  дают exit 1 в `validate`/`compile`, `compile` без `--props-dir` (и без
  `assets/props`) падает с `P-01`. Оценка треугольников для `V-42` без
  ассетов считается по `mesh.triangles_lod0` уникальных mesh-URI манифестов.

**Семантика 1.1 (`mtlvl_schema.py`).** Новые проверки выполняются только для
`format_version="1.1"` (вывод/варнинги 1.0 не меняются):
- `T-01` уникальность id между `track.id`, `static_geometry[]`, `props[]`,
  `track.elements[]`, `track.route.nodes[]`; `T-02` `node.prop` ссылается на
  `props[]`/`track.elements[]`; `T-03` позиции узлов в `world.bounds` (без
  маржи +8 м); `T-04` норма `pass_direction` ∈ [0.999,1.001]; `T-05`
  `closed=true` → ≥2 узлов; `T-06` `kind="loop"` требует `closed=true`
  (error); `T-07` узел `kind="gate"` без `prop` — warning; `T-08`
  `respawn_after_s` ∈ [5,10] (плюс `V-03` на несуществующий `respawn_point`);
  `T-09` неизвестные ключи в `track`/`route`/узле/элементе — error (дублирует
  `V-01` схемы); `T-10` поля будущей механики (в т.ч. в `extensions`) —
  warning.
- `F-01` пол под спавнами/узлами маршрута (луч вниз ≤30 м) — warning; `F-02`
  стартовый коридор 10 м без коллайдеров — warning; `F-03` прямая достижимость
  соседних узлов `track` цилиндром радиуса `radius_m` (по умолчанию 0.45) —
  warning. Advisory-проверки не влияют на exit code.
- Продуктовый лимит PO 2026-12-16: новый код `V-42` (в `BUDGET_CODES`,
  exit 2 при error): `tri_count > 150000` — error, `100000 < tri_count <=
  150000` — warning (цель 50k–100k, ниже цели warning нет). Канонические
  `V-23` (400k) и `V-24` (150k в кадре) сохранены; `V-42` — отдельный
  продуктовый лимит, сообщение ссылается на PO/цель/канон. В `validate`
  `tri_count` берётся из `--asset-dir` (сумма LOD0 уникальных `.mtmesh`) или
  из оценки резолвера по манифестам; без ассетов остаются прежние
  warning-пропуски `V-23/V-24/...`. В `compile` `compile_level` дополнительно
  отклоняет `mesh_tris > 150000` как `BudgetError` (exit 2), а `cmd_compile`
  печатает warning `V-42` в stderr при 100001..150000.

**Компилятор 1.1 (`mtlvl_build.py`).** `.mtlvl` остаётся v1 без новых секций;
`track` игнорируется; развёрнутые `prefab` попадают в существующие
`MATL/MESI/MESD/TEXI/TEXD/SURF/PROP`; `material_ref.diffuse`/`detail`
сохраняются в материальной записи и попадают в `TEXI/TEXD` при `--asset-dir`,
но `MATL.diffuse_tex/detail_tex` остаются `0xFFFFFFFF` (заполнение — T-039).
`source_hash` считается по исходному (неразвёрнутому) `level.json`
(`source_doc`), поэтому `check-source` с исходным 1.1-файлом совпадает;
1.0-вывод побайтово прежний. `compile_level(..., props_dir=...)` умеет
резолвить префабы и как API; неразрешённый `prefab` в документе →
`CompileError`. Опции CLI: `validate`/`compile` получили `--props-dir`;
`validate` — также `--asset-dir` (для подсчёта треугольников).
`spawn_point.drone_class="7inch_longrange"` принимается схемой 1.1; в `.mtlvl`
v1 `SPWN.drone_class` по-прежнему 0..4 (C-загрузчик отвергает >4), поэтому
компилятор отображает неизвестный класс в 0 — бинарный формат/`src/` не
меняются (новое значение enum — отдельный ADR/пост-MVP).

**CLI `mtool.py`.** Подкоманды `validate`, `compile`, `info`, `check-source`
— тонкие обёртки-делегаты в `mtlvl_build.main(argv)` через
`importlib.import_module` (AST-проверка preview-теста «stdlib only» проходит);
stdout/exit-коды и опции (`--json`, `--report`, `--schema`, `--props-dir`,
`--asset-dir`, `-o/--out`, `--force` и т.д.) прокидываются без дублирования
кода. `preview` не изменён. `gen-*`/`bake-*` в T-038 не реализовывались
(вынесены в T-044/T-039).

**Тесты/гейты T-038.** Новый `tests/tooling/test_mtlvl_1_1.py` (ctest
`mtool_mtlvl_1_1`, 157 проверок): схема 1.1 позитив/негатив, T-01…T-10,
F-01…F-03, каталог props (canonical hashes, negative-валидация), prefab-
резолв (валидный/невалидные: нет каталога/манифеста, битые хеши, id/uri
mismatch, `caps.lightmap`, `material_patch`, `track.elements`), `out_of_bounds`,
`material_ref.diffuse/detail`, `7inch_longrange`, 150k error/100k warning
(validate+compile), CLI-обёртки `mtool` (включая совпадение stdout/байтов с
`mtlvl_build`), регрессия 1.0-фикстуры побайтово. Существующие `mtool_mtlvl`
(1309 проверок) и `mtool_preview_test` (129) — PASS. `cleanroom ctest`,
`check_*` — см. отчёт PR.

**Отклонения/открытые вопросы T-038:**
- `V-42` — новый код (после `V-41`), не канонический V-код; выбран, чтобы не
  менять смысл/пороги V-23 (400k) и V-24 (150k кадр); порог 100k — целевой
  warning (выше цели), ниже 50k warning нет (PO: искусственно не добивать).
- `F-01..F-03` — advisory-подмножество §5.3 на доступных JSON/коллайдерах;
  `F-04` покрыт `V-04`, `F-05` — `V-09`, `F-06` (draw calls/tris по факту) —
  T-042/`rr_stats`; `--asset-dir` в `validate` пока считает только `tri_count`.
- Нулевые `content_hash`/`file_hash`/`size_bytes` в `files[]` трактуются как
  заглушки и пропускаются («хеши, если есть»); ненулевые проверяются.
- `track.elements[]` не компилируются в `PROP` в MVP (визуал — `props[]`,
  `track` в `.mtlvl` не компилируется); их `prefab` валидируется резолвером.
- `7inch_longrange` в схеме 1.1 не имеет значения в v1 enum `SPWN.drone_class`
  (0..4, C-загрузчик `rr_level_sections.c`); компилятор пишет 0. Расширение
  бинарного enum требует ADR/изменения `src/` (вне T-038).
- Полный аудит ассетных бюджетов (V-23/24/27/28/29/41 по реальным
  `.mtmesh`/`.mttex`), заполнение `MATL.diffuse_tex/detail_tex`, `--lightmap-dir`,
  `bake-*` и `gen-*` — T-039/T-044. `registry`/`diff`/`--full`/V-32 — пост-MVP.

## Генераторы контента T-044 (`mtool gen-texture`, `mtool gen-mesh`, кириллица)

**Файлы:** пакет `tools/mtgen/` (stdlib Python 3.11+, без numpy/PIL/новых зависимостей):
`texcore.py` (PNG, toroidal noise/fBm, RGB565+Bayer4, DXT1/BC1 encoder/decoder,
мип-цепочка, `.mttex` writer, xxHash64), `font5x7.py` (ASCII + кириллица А…Я/Ё),
`textures.py` (все типы текстур 02/03 + generic), `texspec.py` (`gen-texture`);
`meshlib.py` (MeshBuilder, примитивы, вершины world/prop, `.mtmesh` writer, LOD),
`meshcommon.py` (контуры ворот/вписанная окружность, value noise, параметры),
`meshbase.py`/`meshind.py`/`meshind2.py` (генераторы мешей), `meshes.py` (реестр),
`meshspec.py` (`gen-mesh`). `tools/mtool.py` 1.2.0 получил лениво
импортируемые подкоманды `gen-texture` и `gen-mesh` (верхнеуровневые импорты
`mtool.py` остались только stdlib). `tools/research_textures/` (T-043),
`include/mt_api/`, `src/`, `research/`, `levels/`, PNG в `textures/`,
`docs/STATUS.md`, `docs/ORCHESTRATOR_LOG.md`, `docs/adr/` не менялись.

### Команды

```text
python tools/mtool.py gen-texture SPEC... --out PATH | --asset-dir DIR
        [--formats dxt1,rgb565,rgba8,r8] [--png] [--report manifest.json]
        [--set KEY=VALUE]... [--force]
python tools/mtool.py gen-mesh SPEC... --out PATH.mtmesh|DIR | --asset-dir DIR
        [--lod 1|2|3] [--report manifest.json] [--set KEY=VALUE]... [--force]
```

- `--out` — файл (`.mttex`/`.mtmesh`, только одна спека/один формат) или
  каталог; `--asset-dir DIR` — альтернативный корень вывода (имя файла из `id`
  или spec-stem, POSIX-подкаталоги `id` разрешены, `..`/`\`/абсолютные пути
  запрещены). При `--asset-dir` результат годится для `mtlvl_build.py
  compile --asset-dir DIR`.
- Коды: `0` успех; `1` ошибка спеки/параметра/формата/размера/клиренса;
  `2` превышение `budget_tris_lod0` (файл не создаётся); `3` IO (нет файла,
  нет `--out/--asset-dir`, файл существует без `--force`, ошибка записи);
  `4` внутренняя ошибка. Запись атомарная (`*.tmp` + replace), все проверки
  существования целей выполняются до записи; при ошибке файлы не создаются.
- `--report` пишет детерминированный JSON (`mt_texture_manifest-1.0` /
  `mt_mesh_manifest-1.0`, без timestamp/абсолютных путей).

### `mtool gen-texture` и `mt_texgen-1.0`

Спека: `schema: "mt_texgen-1.0"` (или `format_version: "1.0"|"1.1"`),
`type` (он же `generator`), `params`, `seed` (u32, обязателен), `w`/`h` или
`width`/`height` или `size: [w, h]` (степени двойки 64…1024; по умолчанию —
канонический размер типа), `format` (`dxt1|rgb565|rgba8|r8` или `0|1|2|7`;
также `formats: [...]`), опционально `id`, `output`, `tileable`, `mips`,
`quantize`, `atlas`. Неизвестный тип/параметр/поле, битый JSON, дубли
ключей, недопустимый формат (например, DXT1 для альфа-типа) → exit 1.

Выход — `.mttex` v1 ровно по формату `mtlvl_build.py`: 8-байтовая магия
`MTTEX\0\0\0`, version 1, header_size 40, format `0 RGBA8 / 1 RGB565 / 2 DXT1 /
7 R8`, width/height, `mip_count = log2(max(w,h)) + 1` (мипы **обязательны**,
всегда полная цепочка), flags (бит 0 `tileable`, бит 1 `atlas`, бит 2
`has_alpha`), data_size, reserved u64=0, данные с offset 48, трейлер xxHash64.
Мипы — целочисленный box 2×2 после синтеза; для атласов мип-уровни внутри
ячеек не заходят за границы ячеек (пока размер ячейки ≥1), на крошечных
уровнях — общий box. DXT1/BC1 — собственный детерминированный encoder:
4-цветный режим (`c0 > c1`), 4×4 блоки row-major, оценка по SSE, кандидаты
min/max + mean-split + 2 итерации уточнения, константные блоки (`v`, `v-1`;
чёрный `1/0` с индексами 1), блоки 2×2/1×1 добиваются копией угла. RGB565
кодируется с Bayer 4×4 (5-6-5, `floor(v·L + b)`), R8 — яркость
`(77R+150G+29B+128)>>8` или готовый серый, RGBA8 — без изменений.
PSNR считается своим `log10` (без `math`).

Типы текстур (обе заявки; дефолтный формат/тайлинг/атлас):
`race_ring` — `terrain_atlas` (2×2, DXT1, tileable, atlas), `asphalt_worn`,
`concrete_wall`, `corrugated_metal`, `metal_painted`, `metal_galvanized`,
`wood_planks`, `hazard_stripes`, `checker_start`, `flag_cloth_red`
(DXT1 tileable), `banner_start` («START», 512×128 RGBA8), `sign_ring` («RING»,
512×128 RGBA8), `gate_numbers_atlas` (4×2 512×256 RGBA8), `chevron_arrow`
(256² RGBA8, бинарная альфа), `foliage_atlas` (2×2 DXT1), `detail_noise`
(256² R8);
`bando` — `asphalt_yard`, `concrete_wall`, `concrete_floor`,
`metal_corrugated_rust`, `metal_painted_rust`, `prop_atlas` (2×2 DXT1),
`concrete_raw`, `metal_galvanized`, `brick_old`, `wood_planks_old`,
`hazard_stripes`, `roof_tar_gravel`, `flag_cloth`, `detail_noise`, `weeds`
(RGBA8, alpha-test), `banner_bando` («BANDO 9», 256×64 RGBA8), `arrow_decal`
(128² RGBA8); алиасы `weeds_256`, `arrow_decal_128`. Также поддержаны
generic-типы `concrete`, `metal`, `brick`, `wood`, `ground`, `markings`,
`label`, `banner`, `sign`, `detail` и параметры палитры/`tileable`/`seed`.
Шрифт `font5x7.py` — собственный 5×7 (ASCII 32…126 байт-в-байт как у T-043 +
кириллица А…Я/Ё, lowercase→uppercase); `label`/`banner`/`sign` принимают
кириллический `params.text`, неподдерживаемый символ → exit 1; PNG-примеры
T-043 и `verify_textures.py` не затронуты.

### `mtool gen-mesh` и `mt_meshgen-1.0`

Спека: `schema: "mt_meshgen-1.0"` (или `format_version: "1.0"|"1.1"`),
`type` (он же `generator`), `params`, `seed` (u32, обязателен), опционально
`lod` (1…3, по умолчанию 3), `lods` (число/массив ratios/объект
`{ratios,count}`; также `params.lods`), `vertex_format` (`world|prop|0|1`),
`budget_tris_lod0`, `id`, `output`. Выход — `.mtmesh` v1: заголовок 64 Б
(`MTMSH\0\0\0`, version 1, header_size 64, flags бит 0 `uv1` / бит 1
`lod_count>1`, vertex_format 0 world / 1 prop, vertex_count ≤ 60000,
lod_count 1…3, AABB, lod_table_offset 64), LOD-таблица 16 Б
(`first_index`, `index_count`, `target_ratio_q16`, 0), вершины 32 Б,
16-выровненные буферы, u16-индексы (LOD0, LOD1, LOD2 подряд, диапазоны не
пересекаются), трейлер xxHash64; парсер `tools/mtlvl_build.py` принимает файлы
без изменений. Вершина world: `pos f32×3, nrm i8×3, ca u8, uv0 f32×2,
uv1 f32×2`; prop: `pos, nrm i8×3, pad, col RGBA8, uv0 f32×2, pad4`. Нормали
квантуются в i8 [-127,127], позиции/UV — к f32.

Генераторы (параметры валидируются, неизвестные → exit 1):
- базовые: `quad` (`width_m/height_m/size_m`, `axis xy|xz|yz`, `two_sided`),
  `box` (`size_m`, `anchor center|bottom`), `pole` (`radius_m/height_m/sides`),
  `terrain` (сетка/heightfield: `origin_m`, `size_m`, `cells` ≤128, `base_y_m`,
  `amp_m`, `feature_m`, `freq`, `octaves`, `gain`, `ridged_mix`, `flatten[]`,
  `tile_m`; общие вершины, нормали центральными разностями, tint4 по крутизне;
  LOD1/2 — реальное прореживание сетки 2×/4×), `gate` (`shape
  square|hex|hoop|arch`, `inner_size`, `frame`, `feet none|poles|hanging`,
  `pole`, `banner`, `number_plate`, `arrow`, `lights`, `hoop_segments`,
  `arc_segments`; проверка клиренса вписанной окружности ≥0.10 м при конверте
  0.16 м, origin = центр проёма, −Z проход; L0 32/98/146/138 tris при
  полностью включённом декоре ≤ бюджетов 120/140/180/170),
  `container` (6.06×2.59×2.44 по умолчанию, 40 tris), `ramp` (наклон ≤35°,
  >30° warning в манифесте), `building` (склад с дверью/крышей: модульная
  сетка стен, точные прямоугольные проёмы + откосы, плоская/двускатная крыша,
  люки `side:"roof"`, пол, этажи, лестницы, парапет; `footprint_m`/`size_m` =
  `[W,D,H]`, `height_m`, `openings[]`: side n/s/e/w/roof, offset_m, kind,
  width_m, height_m, sill_m/x_m/z_m/depth_m), `hangar` (алиас building,
  дефолт 36×22×10; задаётся `size_m:[W,D,H]`), `flag` (сетка cols×rows,
  градиент `col.rgb`, вес качания `col.a`), `banner` (квад + 2 стержня),
  `tree`, `bush`;
- промышленные `bando`: `frame` (колонны/плиты/балки, 4 этажа, проём плиты
  2×2), `scaffold` (стойки/связи/настилы `decks`), `silo`
  (радиус/высота/площадка/лестница), `pipe` (`axis x|y|z`), `pipe_rack`
  (трубы/опоры), `tower_crane` (мачта/стрела/контрстрела/крюк),
  `arch_portal` (проём, бычки, парапет), `fence`/`perimeter` (линейный/прямоугольный
  периметр, секции), `ground_slab` (сетка + борта), `prop_kit` (`item:
  crate|barrel|pallet|cone|light_pole|trailer|generator|barrier`; алиасы —
  отдельные типы `crate`, `barrel`, `pallet`, `cone`, `light_pole`,
  `trailer`, `generator`, `barrier`), `weeds` (карточки alpha-test),
  `rubble` (кластер низкополигональных камней, seed-зависимый).
- LOD: по умолчанию 3 уровня (`target_ratio_q16` 65536/29491/10486); для
  `terrain` — реальные coarse-индексы по общим вершинам; для остальных
  LOD1/2 — детерминированный поднабор треугольников LOD0 (общий буфер вершин,
  валидная LOD-таблица и бюджеты; полноценный QEM-дециматор — отдельный
  срез). `budget_tris_lod0` проверяется по LOD0: превышение → exit 2, файл не
  создаётся.
- Фактические L0 при дефолтных параметрах: terrain 16×16 = 512; gate
  square/hex/hoop/arch = 86/98/146/138; container 40; ramp 24; building
  12×8×6 = 478; hangar 36×22×10 = 2702, 28×18×12 = 2070; frame 736;
  scaffold 432; silo 526; pipe 28; pipe_rack 344; crane 916; arch_portal 96;
  fence 240 м = 1004; ground_slab 872; prop_kit 12…84; weeds 4; rubble 40 —
  все в пределах бюджетов отчётов 02/03 и ≤60000 вершин.

**Ограничения T-044:** `.mtmesh` не содержит material slots (материалы
назначаются уровнем/каталогом); `uv1` для world-формата — поэлементная
локальная [0,1]-развёртка (упаковка lightmap-чартов — T-039), у prop-формата
`uv1` нет; LOD1/2 кроме terrain — поднабор LOD0 (не QEM); коробчатые
геометрии используют плоские нормали; у `building`/`hangar` проёмы
прямоугольные (арочные формы — через `arch_portal`/`gate arch`); `gen-texture`
не пишет palette-индексный PNG (поддержаны RGB/RGBA/Gray PNG и форматы
`.mttex` 0/1/2/7); DXT1 — только opaque 4-цветный режим (альфа-типы → RGBA8).
Детерминизм: запрещены `time/random/datetime/secrets/uuid/math/numpy/PIL/os/
os.urandom/getenv/environ/hash()` в `tools/mtgen/*` (AST-тест), своя
детерминированная математика (`**0.5`, Taylor sin/cos, splitmix64/cell_hash),
два прогона побайтово идентичны.

### Тесты T-044

`tests/tooling/test_gen_texture.py` (ctest `mtool_gen_texture_test`, 538
проверок): все 33 типа текстур 02/03 на компактных размерах, заголовок/хеши/
мипы/флаги/размеры, детерминизм ×2, отчёт-манифест, форматы 0/1/2/7,
независимая сверка RGB565 с Bayer4 по PNG-источнику, декодирование DXT1 и
PSNR ≥30 дБ, константные DXT1-блоки, R8=gray, RGBA8-альфа 0/255,
кириллические глифы и надписи, негативные спеки/IO/exit-коды, AST-скан
`tools/mtgen`, компиляция временного уровня 1.1 с `--asset-dir`/`--props-dir`
через `mtool compile`/`info`/`check-source`. `tests/tooling/test_gen_mesh.py`
(ctest `mtool_gen_mesh_test`, 731 проверка): все базовые/промышленные типы,
парсинг `mtlvl_build._parse_mtmesh`, заголовок/LOD/хеш/вершины/AABB,
детерминизм ×2, бюджеты L0, terrain LOD 512/128/32, `lod=1`, seed-зависимость
heightfield, геометрия/габариты gate/container/hangar/quad, exit 2 бюджета,
негативные спеки. Оба теста добавлены в `CMakeLists.txt`.

## Пайплайн лайтмапов и привязка материалов T-039 (`tools/mtbs_build.py`)

**Реализовано:** сборщик `.mtbs` v1 (stdlib Python, `tools/mtbs_build.py`), команды
`mtool bake-lightmaps` и `mtool bake-level`, `mtlvl_build compile --lightmap-dir`
(реальные `LMPI`/`LMPD` 512² RGB565, `SURF.lightmap_page/lightmap_rect`),
привязка `MATL.diffuse_tex/detail_tex` из `material_ref.diffuse/detail` (а также
`prop.json`/prefab-материалов) к индексам `TEXI`, валидатор с реальными ассетами
(`validate --asset-dir/--props-dir`). Фикстура 1.0 по-прежнему компилируется
байт-в-байт (15816 Б, `content_hash=0x7a2a3b5f73850db7`).

### Команды

```text
python tools/mtool.py bake-lightmaps --level LEVEL.json --asset-dir DIR
        --out DIR [--props-dir DIR] [--mtbake PATH]
        [--bounce 0|1|2] [--quality fast|normal|high] [--jobs N]
        [--no-hero] [--report PATH] [--force]
python tools/mtool.py bake-level --level LEVEL.json --asset-dir DIR
        --out DIR [--props-dir DIR] [--mtbake PATH] [--bounce 0|1|2]
        [--quality fast|normal|high] [--jobs N] [--no-hero]
        [--report PATH] [--force]
python tools/mtool.py compile LEVEL.json -o OUT.mtlvl --asset-dir DIR
        [--props-dir DIR] --lightmap-dir DIR [--force]
python tools/mtool.py validate LEVEL.json --asset-dir DIR [--props-dir DIR]
        [--json] [--report PATH]
```

- `mtbake` ищется по `--mtbake PATH`, env `MTBAKE`, `PATH`, затем рядом со
  скриптом/`build`; при отсутствии — exit 3 `MT-E-TOOL-MISSING`.
- `bake-lightmaps`: валидирует уровень (`validate` с ассетами) → собирает
  `<out>/<level_id>.mtbs` → вызывает C11 `mtbake --scene ... --out <out> [--jobs N]
  [--report PATH]` → `validate`/хеши `lm_index.json`; выход
  `<out>/lightmaps/lm_index.json`, `<out>/lightmaps/page_NNN.bin` (512² RGB565),
  `<out>/bake_report.json` (или `--report`). Повторная запись в существующий
  каталог — только с `--force` (иначе exit 3 `MT-E-IO-EXISTS`).
- `bake-level`: validate → bake-lightmaps → `compile --asset-dir --lightmap-dir`
  (два независимых прогона, побайтовое равенство) → проверка `info`
  (`inspect_mtlvl`, все хеши/размеры) и соответствия `lightmap_count` страницам →
  повторный независимый bake во временный каталог и сверка `.mtbs`/`lm_index`/
  страниц/`bake_report` побайтово → `<out>/<id>.mtlvl` и
  `<out>/build_report.json` (или `--report`). Коды: 0 ok, 1 правила/формат,
  2 бюджет, 3 IO/нет инструмента, 4 внутренняя ошибка.
- `compile --lightmap-dir DIR`: `DIR` может содержать `lm_index.json` напрямую
  или в `DIR/lightmaps/`. Проверяются: схема `mt_lm_index-1.0`/версия 1.0,
  `page_size` (256/512/1024/2048) совпадает с `world.lightmap.page_size`,
  `format=rgb565`, `overbright_scale_q8`, страницы `page_id` 0..N-1 без дыр,
  `size_bytes`/`hash` каждой страницы (xxHash64) и `pages_hash`; `level_id` и
  `source_hash` совпадают с уровнем; число страниц ≤8 и ≤ объявленного
  `max_pages`; для каждой bake-поверхности (`material.variant=lightmap`,
  `lightmap.mode=bake`) есть запись `surfaces[]` с `mode=bake`, валидным
  `page_id` и `rect_uv` в [0,1]. Ошибки: нет файла/страницы → exit 3
  `MT-E-IO-NOTFOUND`; несовпадение хеша/версии/source_hash/поверхности → exit 1
  `MT-E-RULES`/`MT-E-FORMAT`; >8 страниц/превышение `max_pages` → exit 2
  `MT-E-BUDGET`; без `--lightmap-dir` (и без `--synthetic-lightmaps`) секции
  `LMPI/LMPD` не пишутся, `SURF.lightmap_page=0xFFFF`; `--synthetic-lightmaps`
  сохранён для тестов (256², по странице на bake-поверхность).
- `BUDGET_LIGHTMAPS` выровнен с V-26: **8** страниц (было 16; существующие тесты
  синтетического бюджета по-прежнему exit 2).

### `.mtbs` v1 и правила сборки

- Формат — как в `tools/mtbake/mtbake.h`: заголовок 64 Б, surface 48 Б,
  triangle 64 Б, chart **84 Б** (факт D-28), `file_hash` в конце; суффикс
  `input_hash` = xxHash64(settings_json + surface-записи + треугольники +
  чарты) (ненулевой), `source_hash` = xxHash64 канонического JSON исходного
  `level.json` (совпадает с `source_hash` `.mtlvl`).
- `settings`: `level_id`, `mesh_uris` (выровнены с таблицей поверхностей),
  `sun` из `world.sky.sun` (direction нормализуется, intensity/color/angular_radius;
  при отсутствии солнца intensity=0), `sky.kind=gradient` (иные kind — явная
  ошибка), `ambient` из `world.ambient`, `lightmap`: `page_size` (по умолчанию
  512; допустимы 256…2048), `format=rgb565` (иное — явная ошибка), `max_pages`
  (1…8; >8 — ошибка бюджета V-26), `default_luxels_per_meter` (4…32),
  `overbright_scale` (1…4), `bounce` (0…2; `--bounce` переопределяет),
  `bake.quality` из `meta.build.lightmap_quality` (`--quality` переопределяет).
- Поверхности: все `static_geometry[]`, отсортированные по `id`; `surface_id` =
  индекс в этом сортированном списке (совпадает с `orig_i` в компиляторе).
  Bake-поверхность = `material.variant=lightmap` и `lightmap.mode=bake`:
  обязателен world-меш (`vertex_format=0`, есть `uv1`) и ровно один chart.
  Остальные поверхности попадают в BVH как источники теней с флагами
  `VERTEX_MODE`/`FLAT_MODE` (без чарта; в `lm_index` `mode=vertex|flat`).
  Флаги `receive_shadow`/`cast_shadow` берутся из `lightmap.*` (по умолчанию true),
  albedo = RGB из `material.tint` (clamp 0…1), emissive из `material.emissive`.
- Чарт: least-squares аппроксимация `p_world ≈ O + u·U + v·V` по вершинам
  поверхности с локальным `uv1` из T-044 (D-34); требуется плоская аффинная
  развёртка (ортогональный базис, остаток в пределах допуска), диапазон `uv1`
  в [0,1] и охват [0,1] по обеим осям; `axis_u/axis_v` — нормированные
  `U/V`, `min_p`/`extent_m` — по проекциям вершин, `density=luxels_per_meter`,
  `width/height_luxels = ceil(extent·density)`; `tri_first/tri_count` — диапазон
  треугольников этой поверхности. Явные ошибки: prop-формат меша (нет `uv1`),
  непланарная/вырожденная/неортогональная развёртка, чарт не влезает в страницу
  (`width/height + 4 > page_size`, exit 2), отсутствующий/битый `.mtmesh`/
  `.mttex` (exit 3/1), отсутствие bake-поверхностей (exit 1).
- Текстуры: все `tex://...mttex` уровня (включая `material_ref.diffuse/detail`
  и материалы, развёрнутые из `prefab://`) проверяются на существование и
  формат при сборке `.mtbs`.

### Привязка `MATL` → `TEXI`/`TEXD`

- При `--asset-dir` ссылки `tex://...mttex` собираются из всего документа
  (включая разрешённые prefab-материалы), сортируются, пишутся в `TEXI`/`TEXD`.
  Для каждого материала `MATL.diffuse_tex`/`detail_tex` = индекс соответствующей
  записи `TEXI`, если у материала есть `material_ref.diffuse`/`detail`; иначе
  `0xFFFFFFFF`. Ссылка `diffuse/detail`, не попавшая в собранный набор `TEXI`,
  — явная ошибка компиляции. Без `--asset-dir` привязки остаются `0xFFFFFFFF`
  (регрессия 1.0-фикстуры байт-в-байт сохранена).
- Проверено на реальном `.mtlvl` (ассеты из `mtool gen-texture`/`gen-mesh`):
  `rr_level_load`/`rr_level_info_get` (`test_render_retro_level --check`) принимают
  файл, `MATL.diffuse_tex/detail_tex != 0xFFFFFFFF`, `LMPI`/`LMPD` содержат
  страницы `mtbake`, `SURF.lightmap_page/rect` соответствуют `lm_index`.

### Валидатор с ассетами

- `validate --asset-dir DIR` (совместно с `--props-dir` и `prefab://`-резолвером
  T-038) собирает реальные метрики: `tri_count` (LOD0 по уникальным `mesh://`),
  `vertex_count`, `geometry_bytes` (размер `MESD` с 16-выравниванием),
  `texture_bytes` (размер `TEXD`), `max_mesh_vertices`, `texture_count`; оценивает
  страницы лайтмапов по чартам bake-поверхностей (`ceil(Σ (w+4)(h+4) /
  page_size²)`), `lightmap_bytes` и VRAM.
- При полном наборе ассетов проверки `V-23` (>400k tris), `V-24` (>150k в кадре,
  консервативно по `tri_count`), `V-27` (>64 MiB текстур), `V-28` (>24 MiB
  геометрии), `V-29` (вершин на меш >60000), `V-26` (расчётные страницы >
  `min(8, max_pages)` или объявленный `max_pages>8`), `V-41` (VRAM: 8 MiB буферов
  + лайтмапы + текстуры + геометрия > 96 MiB) выдаются по факту, без
  warning-пропусков; `V-42` (PO: >150k error / >100k warning) и прежние проверки
  T-036/T-038 сохранены. Если ассеты недоступны/неполны, сохраняются прежние
  warning-пропуски (компилятор/`bake-lightmaps` при этом падают с явной ошибкой
  IO/формата).

### Ограничения T-039

- `mtbake` v1 поддерживает один планарный чарт на bake-поверхность: меши с
  несколькими непланарными/перекрывающимися локальными UV1-развёртками (например,
  здание с разной ориентацией стен) отклоняются явной ошибкой — такие объекты
  нужно разбивать на отдельные поверхности или использовать `vertex`/`flat`-режим.
- Albedo для бейка берётся из `material.tint` (без усреднения текстуры);
  пропы в BVH shadows не включаются (только `static_geometry[]`).
- Сборщик применяет `static_geometry.transform` (позиция/поворот/масштаб) к
  вершинам для чарта и `.mtbs`, тогда как компилятор `.mtlvl`/рендер хранят
  `MESD` как world-координаты (у `SURF` трансформа в формате нет) — статика
  уровня должна быть авторирована в world-координатах (identity transform).
- `--jobs` в `mtbake` по-прежнему однопоточный (значение только записывается в
  отчёт); `--synthetic-lightmaps` — только для тестов, не для поставки.

### Тесты T-039

`tests/tooling/test_lightmap_pipeline.py` (ctest `mtool_lightmap_test`, 144
проверки): генерация `.mtmesh`/`.mttex` через `mtool gen-mesh`/`gen-texture`,
синтетический уровень 1.1, `validate --asset-dir` (реальные бюджеты без warning-
пропусков), `bake-lightmaps` ×2 (побайтовый детерминизм `.mtbs`/`lm_index`/
`page_000.bin`/`bake_report`, `pages_used ≤8`, `--bounce 0`, `--force`),
`compile --lightmap-dir` (LMPI/LMPD, SURF.lightmap_page/rect, MATL.diffuse_tex/
detail_tex, C-загрузчик `--check`, без `--lightmap-dir`), негативные кейсы (нет
каталога/страницы/битый JSON/хеш/level_id/source_hash/нет поверхности/>8 страниц/
нет текстуры/prop-меш на bake/max_pages=9), `bake-level` (детерминизм, отчёт,
C-загрузчик, отсутствие `mtbake`), валидатор (V-42 100001/150001, V-29 60001,
V-26 >8 страниц по чартам), регрессия 1.0-фикстуры. Обновлена проверка
`test_mtlvl_1_1.py` (ранее ожидала `MATL.diffuse_tex/detail_tex=0xFFFFFFFF`,
теперь проверяет индексы `TEXI`; 158 проверок). Cleanroom `ctest` — 32/32 PASS.

## T-042: приёмка рендера реальных уровней `race_ring`/`bando` (Stage 3, PR — см. STATUS)

**Файлы (только зона Dev-D/Dev-G + docs handoff/perf):**
- `shaders/src/alpha_test.glsl`, `shaders/src/world_lightmap.glsl`,
  `shaders/src/prop_vertexlit.glsl`, `shaders/README.md`;
- `src/render/rr_core.c`, `src/render/ref/rr_ref.c`, `src/render/rr_shader.h`,
  `src/render/rr_shader.c`;
- `tests/fixtures/rr_ref/level_render_cameras.json`,
  `tests/fixtures/rr_ref/level_render_hashes.json`;
- `tests/tooling/test_render_golden.py`, `tools/mt_gl_smoke.c` (не менялся — уже принимает
  `--level`/числовую камеру/`--bench`), `tests/unit/test_rr_core.c` (обновлено ожидание
  числа uniform-вызовов), `tests/tooling/test_shader_gen.py` (документированные T-042
  дополнения к двум референсным шейдерам), `CMakeLists.txt` (аргументы/COST
  `render_golden_test`), `docs/perf/render_retro.md`, `docs/handoff/render_retro.md`.

**Что сделано:**
1. **Паритет реальных уровней rr_ref ↔ GL** (порог SSIM/outlier не ослаблялся, эталон не
   подгонялся):
   - исправлена реальная ошибка компиляции `alpha_test` в GL: `u_sun`/`u_sun_color` не были
     объявлены во fragment-стадии (на synthetic-фикстуре шейдер не компилировался);
   - GL: `u_tint`, `u_uv` (uv_scale/offset статики), `u_lm_rect` (маппинг rect лайтмапа),
     нормаль alpha_test через `u_normal`, ветка статики `RR_VF_WORLD` в `prop_vertexlit`
     (`u_static`), emissive `u_emissive=(1,1,1,emissive)`;
   - `rr_ref`: класс материала и emissive-класс 3, коэффициент солнца 0.35 для alpha_test,
     вершинные нормали (поворот/масштаб пропа, интерполяция, flip на backface для
     two-sided alpha_test), вершинный туман с клампом на вершинах (как в шейдерах),
     сэмплирование мип-цепи с аналитическим экранным LOD (трилинейно для
     `LINEAR_MIPMAP_LINEAR`); synthetic golden T-034 сохранён (хеши совпали);
   - GL-мипмаппинг (`LINEAR_MIPMAP_LINEAR`) оставлен включённым; PVS сделан консервативным:
     SURF с mesh AABB вне своей ячейки/листа (world-space статика D-35 с якорем (0,0,0)) не
     отсекается PVS (иначе в `bando` при камерах вне видимости ячейки (0,0,0) пропадала вся
     статика).
2. **Golden/SSIM реальных уровней:** 7 детерминированных ракурсов `race_ring` + 7 `bando`
   зафиксированы в `level_render_cameras.json`; `rr_ref_hash` для каждого снят дважды
   (PNG/хеши байт-в-байт совпали, все различны) в `level_render_hashes.json`. `render_golden_test`
   расширен фазой реальных уровней: fixture-схема, детерминизм ×2, golden-хеши, непустые
   кадры, негативные CLI/format-кейсы, GL-кадры, SSIM/outlier по каждому ракурсу
   (пороги 0,98 / 0,5 %). Итог: `checks=569 fails=0`; `race_ring` mean SSIM **0,997312**, min
   **0,994539**, max outlier **0,000694** (160 px); `bando` mean SSIM **0,992621**, min
   **0,984230**, max outlier **0,004023** (927 px) — все 14 ракурсов PASS. Остаточные
   пиксели — 1-px отличия силуэтов/тонких рёбер (субпиксельная растеризация) и мип-переходы.
3. **Перф-замеры `mt_gl_smoke --bench` (NO_POST, warmup 3, `glFinish`, без swap/vsync,
   `N=600`, 3 прогона, RX 550):** реальные сцены — `race_ring` (аналог B: spawn 42 DC /
   6 238 tris, худший `start_gate` 66 DC / 6 948 tris), `bando` (аналог A: spawn 85 DC /
   12 380 tris, `site_overview` 56 DC / 11 256 tris, стресс `yard_overview` 110 DC /
   13 186 tris); сцены C (плотный фристайл) в MVP нет. 1280×720: median FPS 4 236,87
   (`race_ring/start_gate`) — 4 466,56 (`bando/start_spawn`), 4 327 (стресс); 640×360:
   5 328–8 632 FPS. `texture_bytes` 3 626 485 Б (`race_ring`) / 2 490 545 Б (`bando`);
   `buffer_bytes` 190 720 / 834 444 Б; `vram_estimate_kb` 2 250 (640×360) / 9 000 (1280×720);
   всего оценка VRAM при 1280×720 ≈ 12,43 / 11,96 МиБ. Бюджеты Stage 3: ≤250 DC **PASS**
   (max 110), ≤150k tris **PASS** (max 13 186), VRAM ≤64 МБ **PASS** (≤3,46 МиБ текстур),
   60+ FPS **PASS** (min median 4 236 FPS). **Не выполнена** цель research по
   `state_changes ≤120` (97–246; per-item draw без merge, D-30) — в гейты T-042 не входит,
   зафиксировано в `docs/perf/render_retro.md` §17.4. Полный кадр Stage 4 (post/OSD/UI) и
   эталон 8600 GT не проверялись; CI без GPU → SKIP 77; Linux/llvmpipe не запускался.
4. **Тесты/гейты:** default `ctest -LE slow -j 4` — **34/34 PASS** (82,83 с на полном
   прогоне; повторный чистый прогон 99,31 с — вариативность доминирующего
   `level_race_ring_test`: 81,7–97,9 с; `render_golden_test` отдельно 20,3 с, 65,5 с под
   параллельной нагрузкой); `check_deps` OK (14), `check_flags` OK (25 файлов),
   `check_symbols` OK (7 библиотек / 47 876 инструкций, Windows);
   `render_golden_test` `SKIP_RETURN_CODE 77` (без GL — SKIP). `test_shader_gen.py` теперь
   проверяет, что `world_lightmap.glsl`/`alpha_test.glsl` совпадают с research-эталоном
   после обратной подстановки документированных T-042 правок, а `osd_glyph.glsl`/
   `post_distort.glsl` остаются байт-в-байт.

**Отклонения/открытые вопросы:** `state_changes` превышает ориентир research (см. выше);
`INFO.horizon_color` по-прежнему не используется шейдером (не влияет на SSIM, фон рисует
sky); detail-вариант `world_lightmap` не включается (SURF.flags=0 на реальных уровнях, оба
пути его игнорируют); Linux/llvmpipe и WebGL1-smoke остаются на следующие среды/Stage 5;
PVS-консерватизм для world-space статики — временная мера до исправления привязки SURF к
ячейкам/компилятора (зона levels/compiler вне T-042).

## Linux EGL/GLX + Mesa llvmpipe smoke (T-047, Stage 3, закрытие A-001 AUDIT-007a/007b)

**Файлы:** `.github/workflows/ci.yml` (job `llvmpipe-smoke`), `src/platform/mt_platform.c`
(фикс surfaceless-EGL), `tests/tooling/test_mt_gl_smoke.py` (strict-режим
`--require-renderer`/`MT_GL_REQUIRE_RENDERER`), `docs/perf/render_retro.md` §18,
`docs/handoff/ci_testing.md`, `docs/DEV_SETUP.md`.

1. **CI job `llvmpipe-smoke`** (`ubuntu-latest`, timeout 30 мин, на PR и push): apt-пакеты
   `ninja-build cmake gcc binutils mesa-utils libegl1 libegl-mesa0 libgl1 libgl1-mesa-dri
   libglx-mesa0 libx11-6 xvfb`; configure default cleanroom + build `mt_gl_smoke`
   `mt_ref_render`; probe и bench — **EGL surfaceless без X-сервера**, ctest — под
   `xvfb-run -a`; `LIBGL_ALWAYS_SOFTWARE=1 GALLIUM_DRIVER=llvmpipe`,
   `MT_GL_REQUIRE_RENDERER=llvmpipe`. Job падает, если тест SKIP(77), нет рендера
   `llvmpipe`, не выполнены фазы golden (`frames=9`/`frames=14`) или `checks=... fails=0`;
   логи — артефакт `llvmpipe-smoke-logs`.
2. **Дефект Linux-пути (исправлен):** `try_egl` искал только `eglGetPlatformDisplayEXT` через
   `dlsym`; glvnd-`libEGL` 1.7.0 экспортирует core EGL 1.5 `eglGetPlatformDisplay`, поэтому
   без `DISPLAY` surfaceless-контекст не поднимался (`MT-E-GL-UNAVAILABLE: ... no EGL/GLX OpenGL
   context available`). Теперь резолвятся оба символа (EXT — также через `eglGetProcAddress`),
   оба surfaceless-дисплея (`0x31DD`) пробуются до `eglGetDisplay(NULL)`; GLX/X11 — fallback.
3. **Фактический прогон (CI run `49991134097`, job `154094795894`, success, 50 с):**
   `GL_VENDOR=Mesa`, `GL_RENDERER=llvmpipe (LLVM 22.1.2, 256 bits)`,
   `GL_VERSION=4.6 (Compatibility Profile) Mesa 26.2.4-1ubuntu1~26.04.1`, `GLSL=4.60`;
   Ubuntu runner image `ubuntu-26.04` (`libegl-mesa0/libgl1-mesa-dri/libglx-mesa0 26.2.4`,
   `libegl1/libgl1 1.7.0-3`). Probe: `mt_gl_smoke: OK ... draw_calls=3 triangles=26 batches=3
   state_changes=7 pvs_leafs=4 visible_leafs=4 objects_culled=0 objects_drawn=2
   overflow_cmds=0 hash=0x619775204626036f ... bytes=691678`.
   `mt_gl_smoke_test` — **98 проверок, 0 fails** (0,64 с, не SKIP; 97 базовых + strict
   renderer); `render_golden_test` — **569 проверок, 0 fails** (10,44 с, не SKIP);
   `ctest -R '^(mt_gl_smoke_test|render_golden_test)$' -V` — 100% passed out of 2, 11,12 с.
4. **SSIM на llvmpipe (пороги не менялись: ≥0,98 / outlier ≤0,005):** synthetic 9 ракурсов —
   mean 0,999992, min 0,999969 (`prop_close`), max outlier 0,000043; `race_ring` 7 ракурсов —
   mean 0,998454, min 0,996357 (`arena_overview`), max outlier 0,000690; `bando` 7 ракурсов —
   mean 0,993512, min 0,984758 (`site_overview`), max outlier 0,004019 (926 px); все 14
   реальных ракурсов PASS. GL-хеши llvmpipe отличаются от RX 550 (software-растеризация), но
   golden сравнивает GL с CPU `rr_ref` по SSIM.
5. **Bench llvmpipe (NO_POST, warmup 3, glFinish, без Xvfb):** synthetic 640×360 N=30 —
   0,7864 мс/кадр (1 271,62 FPS), 1280×720 N=10 — 3,0411 мс/кадр (328,82 FPS);
   `race_ring/start_spawn` 640×360 N=5 — 3,1638 мс/кадр (316,07 FPS), 42 DC / 6 238 tris,
   state_changes=95; `bando/yard_overview` (стресс) 1280×720 N=3 — 11,9655 мс/кадр
   (83,57 FPS), 110 DC / 13 186 tris, state_changes=246. Это замеры CPU-растеризатора, не
   GPU-бюджет 60 FPS; полный перечень/оговорки — `docs/perf/render_retro.md` §18.5.
6. **Локально (Windows, свежая сборка):** `ctest -LE slow -j 4` — 34/34 PASS (85,69 с),
   `check_deps` OK (14), `check_flags` OK (25), `check_symbols` OK (7 библиотек / 47 876
   инструкций). `test_mt_gl_smoke.py` без strict-режима сохраняет прежнее поведение (GL нет →
   SKIP 77; на RX 550 — обычный PASS).

**Остатки/открытые вопросы:** WebGL1-таблица и браузерный smoke — Stage 5 (Emscripten-заглушка);
llvmpipe FPS не заменяет замер целевого GPU/полного кадра Stage 4; `render_golden_test` не
имеет собственного strict-флага (в CI job проверяются отсутствие SKIP, наличие обеих фаз
golden и `checks=... fails=0`, а рендерер проверяется probe-шагом тем же бинарником и
strict-режимом `mt_gl_smoke_test`).

## T-050: синтетическая стресс-сцена C (Stage 3 бюджеты вблизи лимитов)

**Задача:** закрыть AUDIT-007a A-004 (MINOR: стресс-ракурс `bando/yard_overview` давал только
110 DC / 13 186 tris ≈ 9 % лимита 150k). Ветка `task/T-050-stress-scene`. Код рендерера
(`src/render/`), шейдеры, `include/mt_api/`, `research/` и продуктовые уровни не менялись;
существующие golden/SSIM не затронуты.

**Новые файлы:**
- `tests/fixtures/stress/make_stress_scene.py` — детерминированный генератор фикстуры
  (Python stdlib; ассеты в temp → `tools/mtlvl_build.py` `compile_level(asset_dir,
  synthetic_lightmaps=True)`). Опции: `--out PATH`.
- `tests/fixtures/stress/stress_scene.mtlvl` — фикстура 216 312 Б
  (`content_hash=0x40d45830720bc72f`, `source_hash=0xdc02227e3ff8e0ba`,
  SHA-256 `d881a0e42cb9549a5215a924415dbac5cf5e571b85c07cade7e4d5d4dbff5660`):
  grid-мир `[-40,-1,-95]..[40,16,25]` (6 PVS-ячеек), 207 видимых пропов 23×9
  (155× `crate_a` 588 tris + 52× `crate_b` 768 tris, 4 материала/текстуры DXT1 64²),
  12 пропов за камерой (frustum-cull), 2 статических SURF (земля 128 tris с 1 synthetic-LM
  256² + стена 64 tris) + sky. Кадр: **210 draw calls**, **131 270 треугольников**,
  7 батчей, `objects_drawn=209`, `objects_culled=12`, `overflow_cmds=0`.
- `tests/fixtures/stress/stress_scene_golden.json` — golden: метаданные/хеши фикстуры,
  камера `0,5,18,0,-6,110` (`stress_yard`), бюджеты и целевые полосы, ожидаемые stats,
  CPU `rr_ref_hash=0x2c72253a238d8da9` (640×360), замеры RX 550 (справочно).
- `tests/tooling/test_stress_scene.py` — ctest **`render_stress_scene_test`** (в
  `CMakeLists.txt` внутри `if(TARGET mt_gl_smoke)`, `SKIP_RETURN_CODE 77`, `COST 6`,
  host-only): 145 проверок в обычном прогоне (+1 strict при `--require-renderer`/`MT_GL_REQUIRE_RENDERER`) — фикстура/info, побайтовое воспроизведение генератором,
  CPU golden ×2, GL `mt_gl_smoke --bench 1` ×2 (640×360 и 1280×720): stats/бюджеты/полосы
  DC 150–230 и tris 50k–140k, лимиты ≤250/≤150k, VRAM ≤64/24/8/96 МиБ, детерминизм
  stats/hash/PNG, `--bench 60` 1280×720 (FPS ≥60 на аппаратном GL; на software FPS-гейт
  пропускается), SSIM GL vs CPU ≥0,98 / outlier ≤0,5 %, нет `.tmp`. Без GL — SKIP 77;
  strict через `--require-renderer`/`MT_GL_REQUIRE_RENDERER`. ~2,8–3,1 с в ctest.

**Фактические замеры (RX 550, NO_POST, warmup 3/glFinish, `--bench 600`, 3 прогона):**
640×360 — median 0,2311 мс/кадр (4 327,73 FPS), 1280×720 — median 0,3303 мс/кадр
(3 027,87 FPS, min 3 013,56); stats одинаковы: `draw_calls=210`, `triangles=131 270`,
`batches=7`, `state_changes=425`, `pvs_leafs=6`, `visible_leafs=6`, `objects_culled=12`,
`objects_drawn=209`, `overflow_cmds=0`, `texture_bytes=143 360`, `buffer_bytes=41 160`,
`vram_estimate_kb=2250/9000`; хеши `0xf55215b981d0b319` (640×360) /
`0xfc0f94f442049c1a` (1280×720) стабильны между прогонами; суммарная оценка VRAM 720p
9 400 520 Б ≈ 8,96 МиБ. CPU `mt_ref_render` 640×360: 133,1/116,2 мс, SSIM CPU vs GL
0,999485 (5 px outlier). Подробно — `docs/perf/render_retro.md` §19.

**Бюджеты/гейты:** DC 210 ≤250 (запас 40/16 %), tris 131 270 ≤150 000 (запас 18 730/12,5 %),
FPS 3 027,87 ≥60 (RX 550, NO_POST), текстуры 143 360 Б ≤64 МБ, геометрия 41 168 Б ≤24 МБ,
буферы 41 160 Б ≤8 МБ, VRAM оценка 8,96 МиБ ≤96 МиБ — все PASS. `state_changes=425` выше
цели research ≤120 (не гейт Stage 3, D-39). Локально: default ctest 35/35 PASS (50,4 с;
`render_golden_test` 569/0 PASS), `check_deps`/`check_flags`/`check_symbols` PASS.
Ограничения: FPS снят на RX 550 (выше класса C3) с NO_POST; стресс-сцена нагружает
draw-call/triangle путь кадра, а не объём уникальных ассетов (VRAM-бюджеты с большим
запасом); WebGL1/llvmpipe FPS-гейт не применяется (SKIP 77 без GL / software-режим).

## Рейкаст уровня T-058 (техдолг перед Stage 4, Dev-D)

**Файлы:** `src/render/rr_level.c` (точный convex-рейкаст, консервативный trimesh, кэш хвоста),
`src/render/rr_level_internal.h` (приватные поля кэша `convex_*` в `struct rr_level_gpu`),
`tests/unit/test_render_retro_level.c` (42 новые проверки: 1150 → 1200). `include/mt_api/*`,
`research/`, `tools/`, фикстура и чужие модули не менялись; ABI/заголовок не трогались.

**Что сделано (`rr_level_raycast`):**
- **box** (`type=0`): точный OBB (без изменений: обратный кватернион, slab, нормаль грани в
  world). Нормаль/сортировка ближайшего hit подтверждены тестами.
- **convex** (`type=1`): точный тест по полупространствам (плоскостям `f32[4]`, нормаль наружу,
  «внутри» `n·p + d <= 0`) — вход/выход луча (`tin/tout`), нормаль — нормаль входной плоскости,
  повёрнутая в world; origin внутри → `t = 0`, нормаль — локальная `+Z` (как у OBB), детерминизм
  и только float32. Луч переводится в локальную систему коллайдера (позиция/обратный кватернион).
- **trimesh** (`type=2`): `.mtlvl` v1 COLL **не хранит** ссылку на меш/треугольники и
  per-collider `mesh`/count (пробел канона §4.19), поэтому «доступных треугольников» в `.mtlvl`
  нет. Используется лучшая консервативная оценка — OBB по `half_extents` (не skip). В фикстуре
  `col_rock_arch` без `half_extents` (нулевые), поэтому объём вырожден; при заданных
  `half_extents` путь работает (проверено синтетической фикстурой).
- `rr_level_overlap_sphere` по-прежнему консервативный OBB по `half_extents` для всех типов
  (для box — точно; convex/trimesh — консервативно, теперь и trimesh не пропускается).

**Отклонение / пробел канона (важно):** в `.mtlvl` v1 (binary_format_mtlvl.md §4.19) 64-байтный
заголовок COLL не содержит `vertex_count`/`plane_count` для convex-хвоста, а хвост пишется
последовательно по всем convex-коллайдерам. Точная сегментация хвоста поэтому возможна только
при **одном** convex-коллайдере в уровне: тогда весь хвост — его вершины (`f32[3]*V`) и плоскости
(`f32[4]*P`). Загрузчик детерминированно восстанавливает `(V,P)` (суффикс групп `f32[4]` с
единичными нормалями + проверка «все вершины внутри всех плоскостей»), кэширует раскладку в
`rr_level_gpu` (без аллокаций в рейкасте) и использует точный тест. При >1 convex-коллайдере
(или неразбираемом хвосте) — консервативный OBB по `half_extents` (документировано, не skip).
Изменение формата/компилятора потребовало бы смены `content_hash`/golden-фикстуры и выходит за
зону T-058.

**Тесты (`tests/unit/test_render_retro_level.c`, `mtlvl_unit` 1200 проверок, 0 fail):**
- box hit (id 0, t≈7.4, поверхность metal, нормаль вверх) / miss / origin inside (`t=0`);
- convex `col_ramp` (id 4, wood): hit против эталона (`t≈3.6154`, точка `(50.5589,1.3846,-42.424)`,
  нормаль `(-0.419,0.908,0)`), ближе ground; miss; origin inside (`t=0`); round-tail вариант хвоста;
- trimesh: синтетическая фикстура с `half_extents=2` — hit (id 5, t≈3.0, нормаль вверх, ближе
  ground) и miss; на исходной фикстуре с нулевыми `half_extents` — задокументированное вырождение;
- граничные случаи: `max_t` ниже/равно/0, нулевой `dir`, отрицательный `max_t`, NaN origin/dir,
  Inf dir, NaN `max_t` — все `RR_ERR_INVALID`; сортировка ближайшего hit (convex/trimesh < ground).

**Проверки локально (Windows GCC 16.2.0, strict-FP):** `cmake`/`ninja` Release, `ctest -LE slow
-j4` — **35/35 PASS** (включая `mtlvl_unit` 1200/1200, `render_retro_ref_unit`,
`render_retro_core_unit`, `render_retro_shader_unit`); `render_golden_test` PASS и
`mt_gl_smoke_test` PASS (локальный GL доступен); `check_deps` OK (14 модулей, граф ацикличен),
`check_flags` OK (25 файлов, gcc), `check_symbols` OK (7 библиотек, 48 283 инструкции, windows;
`render_retro` 18 300).

## T-057: PVS/SURF→GRID (техдолг перед Stage 4, зона Dev-H/Dev-D, без правок `src/render/`)

**Файлы:** `tools/mtlvl_build.py`, `tools/schemas/level_schema_1_1.json`,
`tests/tooling/test_mtlvl_build.py`, `levels/bando/{bando.mtlvl,golden.json}`,
`levels/race_ring/{race_ring.mtlvl,golden.json}`,
`tests/fixtures/rr_ref/level_render_{cameras,hashes}.json`,
`tests/fixtures/stress/{stress_scene.mtlvl,stress_scene_golden.json}`,
`docs/handoff/render_retro.md`. `include/mt_api/`, `research/`, `src/render/` не менялись.

**1. Heightfield-LOS PVS без лимита 512 (детерминированно, с бюджетами).**
- `GRID_PVS_CELL_LIMIT = 512` (молчаливый all-visible выше порога) удалён.
  `pvs_mode="heightfield"` считает попарную LOS между центрами ячеек для любого
  числа ячеек в пределах бюджетов; канонический `PVSD` (RLE-пары `run_len 1..255`,
  leading padding byte `0`, `vis_offset=0` = all-ones/видит всё, симметрия,
  padding-биты нулевые) не менялся.
- Ускорение без изменения результатов: для пары ячеек кандидаты-коллайдеры
  отбираются 2D XZ-проекцией отрезка (точный супермножество-фильтр); при >16
  box/convex-коллайдерах — сеточные бакеты по ячейкам GRID и supercover DDA по
  XZ-отрезку. Проверка «линия выше всех top Y кандидатов» пропускает сэмплирование
  terrain-высоты (2 м) без изменения решения. Сверка с полным перебором на
  случайной сетке (300 пар, 28 коллайдеров) — 0 расхождений; фикстура
  `example_level.mtlvl` побайтово не изменилась (быстрее: layout 0,38 → 0,06 с).
- Явные детерминированные бюджеты компиляции: `GRID_PVS_MAX_CELLS = 8192`
  (совпадает с `RR_FRAME_MAX_VIS_BYTES * 8` рантайма) и
  `GRID_PVS_MAX_PAIRS = 2_000_000` пар LOS. Превышение → `BudgetError`
  (CLI exit 2 `MT-E-BUDGET`, выходной файл не пишется, сообщение называет число
  ячеек/пар и предлагает `cell_size_m` или `pvs_mode='none'`). `pvs_mode='none'`
  остаётся явным opt-out на любой сетке (без PVSD, все `vis_offset=0`).
  Для 576 ячеек (12×12 м на фикстуре) PVSD непустой, не all-visible; 50×50 → пара
  >2M → exit 2; 96×96 → >8192 → exit 2.
- BSP-ветка не менялась (остаётся лимит 256 листьев → all-visible и anchor-привязка
  SURF); это вне объёма T-057 (кандидат на отдельную задачу при необходимости).

**2. Привязка `SURF→GRID` по фактическому AABB `.mtmesh`.**
- При `--asset-dir` владелец SURF — ячейка GRID, содержащая центр XZ AABB
  `.mtmesh` (`aabb_min/aabb_max`, те же, что пишутся в `MESI` и использует
  рантайм; статика D-35 в world-space, `static_geometry.transform` в MESD/SURF не
  применяется), с клампом к сетке. Если AABB не помещается в ячейку владельца
  (выходит за её границы более чем на 1e-3 — та же толерантность, что у
  рантайм-проверки T-042), ячейка владельца в PVS делается взаимно видимой со
  всеми ячейками (симметрично; её битсет all-ones → `vis_offset=0`, все остальные
  получают её бит). Так консервативность для «широких» world-space поверхностей
  закодирована в самом PVS, а поверхности, целиком лежащие в одной ячейке,
  привязываются корректно и снова отсекаются PVS. Без `--asset-dir` поведение
  прежнее — anchor `transform.position` (фикстура 1.0 байт-в-байт).
- Инвариант канона «ячейки разбивают SURF» сохранён: SURF переупорядочиваются
  непрерывно по ячейкам (row-major), диапазоны не пересекаются и покрывают все
  SURF; формат `.mtlvl` v1 не менялся.
- Рантайм-консерватизм T-042 в `src/render/rr_core.c` (принудительный показ SURF
  с AABB вне ячейки) **не правился** (зона Dev-D) и остаётся работоспособным:
  для односторонних SURF он больше не срабатывает, для широких — дублирует
  уже консервативный PVS. Для T-058/T-059 (Dev-D): убрать/сузить эту проверку —
  либо полагаться на консервативный PVS компилятора, либо проверять видимость
  всех ячеек, пересекаемых mesh AABB (даст более агрессивное отсечение широких
  SURF); SSIM/golden при этом не должны измениться на текущем контенте.

**3. `pvs_compress` (схема/валидатор/канон).**
- Каноническая JSON-схема 1.0 задаёт `pvs_compress ∈ {rle, none}` только у
  `world.bsp`; канонический бинарный `PVSD` содержит только RLE-пары (сырого
  битсета нет). Компилятор поддерживает оба значения для `world.bsp` и
  `world.grid`: `none` = канонический RLE-поток с `run_len=1` на каждый байт
  (семантика «без сжатия» в рамках канона v1).
- В каноническую схему 1.1 (`tools/schemas/level_schema_1_1.json`) добавлено
  `world.grid.pvs_compress` (`enum rle|none`, default `rle`); валидатор теперь
  принимает `none`/`rle` и отклоняет иные значения `V-01` (1.0-схема не
  менялась — канон). CLI `compile` с `grid.pvs_compress=none` проверяет
  `run_len=1`.

**4. Тесты и перегенерация фикстур/уровней.**
- `tests/tooling/test_mtlvl_build.py` — **1400 проверок** (было 1309): 576 ячеек
  (>512) → непустой корректный PVSD не all-visible, RLE/симметрия/self/скрытые
  пары, детерминизм ×2, C-загрузчик; бюджеты >8192 ячеек и >2M пар → exit 2
  `MT-E-BUDGET` без файла; `pvs_mode=none` на 50×50; `grid.pvs_compress` 1.1
  валидация/компиляция/негатив V-01; AABB-привязка (anchor далеко от
  геометрии → SURF в ячейке AABB; широкий AABB → owner all-visible и виден
  всем ячейкам при сохранившемся скрытии пар; без ассетов — прежний anchor).
- `example_level.mtlvl` и `synthetic_assets.mtlvl` — **без изменений** (15816 Б,
  `content_hash=0x7a2a3b5f73850db7`; 152760 Б, SHA-256 `fd5b72be…`, `content_hash=0x24579457bc416759`).
- `levels/race_ring` (pvs_mode=none, изменился порядок SURF по AABB-ячейкам):
  `race_ring.mtlvl` 3 838 472 Б, `content_hash 0x0ff81a9e6fd400cc → 0x6b4999df9dd8cf6c`,
  SHA-256 `4188f7ce… → 32a11ca1728c21d93fcb9689e379c81f99667f0181187838fa1218aed300c6f5`,
  `source_hash` без изменений; `golden.json` обновлён; `rr_ref` golden
  `east_ring 0xece0445e90283228 → 0x10f5614c7137efc1` (остальные 6 ракурсов
  совпали; порядок отрисовки двумерных SURF изменился).
- `levels/bando` (35 ячеек heightfield; SURF по AABB + консервативный PVS для
  широких поверхностей): `bando.mtlvl` 3 365 768 → 3 365 656 Б,
  `content_hash 0x754a90ac7e24085c → 0xb4b1f0718ac0a482`, SHA-256
  `670b9c43… → 0b3b0eda1d1ab8bbe8752077372fd6c80c22c67fb7d80bd63aaf3c68d08f31f8`,
  `header_hash 0x2fa1cb1c… → 0xdfddde00d70eba9a`, `file_hash 0x678a2c16… → 0x24a994a6633eb57a`,
  `uuid`/`source_hash` без изменений; `golden.json` обновлён. Изменился порядок
  SURF (и, как следствие, прозрачности/наложения) — все 7 `rr_ref_hash` bando
  перегенерированы (`start_spawn 0x2951ac4d… → 0x3c3fc2d4…`, `site_overview
  0x36fe65dc… → 0xcec1704e…`, `hangar_a 0x078b09a3… → 0xa055c06d…`,
  `container_maze 0x23d4fafa… → 0x399269bb…`, `silo_pipe 0x62c1eb8d… → 0x5c72d2ee…`,
  `frame_crane 0xd3af4c76… → 0xb9553494…`, `arch_view 0xf9f56729… → 0x4b80f35a…`).
  `level_render_cameras/hashes` `level_content_hash` обновлены.
- `tests/fixtures/stress/stress_scene.mtlvl` (2 world-space SURF, широкая
  земля/стена): 216 312 Б (размер тот же), `content_hash 0x40d45830720bc72f →
  0x2262468b75b42dbf`, SHA-256 `d881a0e4… → a776a3edd391d5787317c85aefb52fa7dc2d8c331345f7f5896aa355341f3038`;
  `stress_scene_golden.json` обновлён (stats/CPU hash не изменились).
- `render_golden_test`: **569/0**; SSIM/пороги не менялись — race_ring mean
  0.996930 min 0.993143, bando mean 0.993400 min 0.985959, max outlier 0.004397.
  `mtool_mtlvl_1_1` — 158/0. `render_stress_scene_test` — 145/0.
  Default `ctest --test-dir C:\Temp\build-t057 -LE slow -j4` — **35/35 PASS**
  (30,85 с); slow `ctest -L slow -j2` — **2/2 PASS** (47,83 с: `level_race_ring_test_slow`
  41,82 с, `level_bando_test` 47,82 с). Сборка C-части: CMake Release/Ninja/GCC 16.2.0.

**Остатки/отклонения:** `src/render/` не менялся (рантайм-консерватизм T-042
оставлен для Dev-D, см. п.2); BSP >256 листьев по-прежнему all-visible;
`static_geometry.transform` для MESD/SURF не применяется (D-35), AABB берётся из
`.mtmesh` как есть (world-space); в 1.0-схеме `world.grid.pvs_compress` не
принимается валидатором (только API/1.1).

## Валидатор уровня T-063: тримеш-проверки V-05..V-08, V-32 round-trip, JSON Schema 2020-12

**Файлы:** `tools/mtlvl_schema.py`, `tools/mtlvl_build.py`, `tools/mtool.py`,
`tools/json_schema_2020.py` (новый), `tools/mtlvl_decode.py` (новый),
`tests/tooling/test_mtlvl_build.py`, `tests/tooling/test_mtlvl_t063.py` (новый),
`tests/tooling/test_level_race_ring.py`, `CMakeLists.txt`,
`docs/handoff/render_retro.md`. `include/mt_api/`, `research/`, `src/`, `levels/`,
формат `.mtlvl` v1 и фикстура 1.0 не менялись; зависимостей нет (stdlib Python).
Ветка `task/T-063-validator-assets-schema`; ctest-тест `mtool_mtlvl_t063`.

### 1. Полный движок JSON Schema Draft 2020-12 (`tools/json_schema_2020.py`)

- Stdlib-валидатор, используется как базовый слой V-01 перед доменными V-*/G-*/F-*:
  типы (`integer` включает `1.0`, bool не число), `const`/`enum` (JSON-равенство),
  числовые `minimum/maximum/exclusiveMinimum/exclusiveMaximum/multipleOf`, строки
  `minLength/maxLength/pattern/format` (format — assertion для совместимости с V-01:
  date/date-time/time/duration/email/hostname/ipv4/ipv6/uri/uuid/regex/json-pointer),
  массивы `prefixItems/items/contains/minContains/maxContains/uniqueItems/minItems/maxItems`,
  объекты `properties/patternProperties/additionalProperties/propertyNames/required/
  dependentRequired/dependentSchemas/minProperties/maxProperties`,
  композиция `allOf/anyOf/oneOf/not/if-then-else`, ссылки `$ref`/`$defs`/JSON Pointer/
  `$anchor`/`$id` (вложенные ресурсы), `$dynamicRef`/`$dynamicAnchor` с динамическим
  стеком, `unevaluatedProperties`/`unevaluatedItems` (отслеживание аннотаций),
  булевы схемы. Внешние `$ref` — только через `registry` (без сети/ФС); неразрешённый
  `$ref`/невалидный pattern — V-01 `schema error: ...`.
- Ограничения честно зафиксированы: ECMA-262 `pattern` исполняется Python `re`
  (JS-специфичные escape-классы не эмулируются; схемы 1.0/1.1 используют простые
  шаблоны); `format` — assertion (не annotation), как требовал прежний валидатор;
  внешние документы не загружаются автоматически; `contentEncoding/MediaType` —
  аннотации. Сообщения существующего V-01 сохранены (`missing required property`,
  `additional property ... is not allowed`, `expected type ...` и т.д.).
- Схемы `level_schema.json` (1.0) и `schemas/level_schema_1_1.json` проходят новый
  движок без изменений.

### 2. Тримеш-проверки V-05..V-08 по `.mtmesh` из `--asset-dir`

- `mtlvl_build._collect_asset_info` декодирует LOD0-треугольники/позиции/i8-нормали
  каждого `.mtmesh`, на который ссылается trimesh-коллайдер (`colliders[]`,
  `type="trimesh"`, `mesh="mesh://..."`), в `assets["collider_meshes"]`.
- При наличии полного набора ассетов (`complete=True`) проверки идут по фактической
  геометрии; без ассетов — прежние warning-пропуски `mesh data unavailable`
  (совместимость с фикстурой и тестами без `--asset-dir`). Если trimesh-коллайдер
  не имеет `mesh` — V-05 error.
  - **V-05** (замкнутость): каждое неориентированное ребро должно принадлежать ровно
    2 треугольникам; `count=1` — open edge, `count>2` — non-manifold; любое нарушение →
    error `measured=open+non_manifold, limit=0`.
  - **V-06** (вырожденные/дубли): повтор индекса вершины в треугольнике, `area < 1e-6 м²`,
    дубликат треугольника (одинаковый отсортированный набор индексов); доля `> 0.1 %` →
    error, `>0` но `≤ 0.1 %` → warning (порог канона).
  - **V-07** (нормали/ориентация): длина каждой вершиной нормали `∈ [0.99, 1.01]`
    (i8-нормали декодируются /127); число рёбер с одинаково направленными обходами
    (нарушение согласованности обхода) и отрицательный signed volume замкнутого меша
    (flipped) → error. Средний dot грань↔вершинные нормали не используется: на
    гладких многогранниках с тупыми углами он может быть отрицательным законно.
  - **V-08** (самопересечение): детерминированный sweep-and-prune по AABB + тест
    треугольника-с-треугольником (плоскости/интервалы/копланарный 2D SAT); пары с общей
    вершиной пропускаются; треугольники с нулевой площадью пропускаются (V-06).
    Бюджеты: `V08_MAX_TRIANGLES = 20000`, `V08_PAIR_BUDGET = 500000` тестов пар;
    превышение → **warning** «skipped/incomplete … NOT a pass» (не молчаливый PASS),
    найденное пересечение → error с номерами треугольников.
- Реальные уровни `race_ring`/`bando` trimesh-коллайдеров не содержат, поэтому с
  ассетами новых warning/error по V-05..V-08 не возникает (проверено тестами).

### 3. V-32: декодер `.mtlvl → JSON` и round-trip

- `tools/mtlvl_decode.py` (`decode_mtlvl(data)`): проверяет magic/version/header_size/
  flags/размеры/`header_hash`/`file_hash`/`content_hash`/таблицу секций (границы,
  16-alignment, непересечение, `elem_size`), затем декодирует все канонические секции:
  `INFO`/`STRT` → `meta`/`world`/`race`/`strings`, `MATL`, `MESI`, `TEXI`, `LMPI`,
  `SURF`, `GRID`, `PROP`, `OCTR`, `GATE`, `CKPT`, `SPWN`, `TRIG` (+ хвост плоскостей),
  `COLL` (+ размер/хеш convex-хвоста), `CBVH`, `AUDI`, `NAVG`, `BSPL`/`LEAF`/`PVSD`
  (сводка), `MESD`/`TEXD`/`LMPD` — размер и xxHash64. Декодированные строки STRT
  подставляются в sound/text-поля. Выход детерминирован (`json.dumps(sort_keys=True)`).
  `unrecoverable` перечисляет поля, которых нет в `.mtlvl` v1 (id/license/editor_hints/
  track/prefab/URI-материалов/lightmap-конфиг/разбиение convex-хвоста и т.п.) — декодер
  не выдаёт себя за lossless round-trip.
- CLI: `mtlvl_build.py decode <file.mtlvl> [-o OUT.json] [--force]` и `mtool decode ...`
  (stdout без `-o`; существующий `-o` без `--force` → exit 3; битый файл → exit 1
  `MT-E-FORMAT`; IO → 3).
- V-32 в валидаторе: `validate --full` (или явный `build_mod`) компилирует документ в
  памяти без ассетов, декодирует результат и сравнивает с **проекцией источника**:
  `source_hash` (канонический JSON), `meta` (name/description/author/mode/difficulty/
  class), `world` (bounds/fog/ambient/sky+sun), `race` (laps/time_limit/countdown/order/
  respawn/spawn_default/freestyle/counts), `materials` (class/flags/alpha_ref/tint/
  emissive/uv/program_hash; `diffuse/detail_tex` в in-memory режиме = None, т.к. TEXI
  не собирается), `meshes` (format/LOD-цепочка; счётчики/ AABB=0 без ассетов), `surfaces`
  (сортированный набор mesh/material/flags/batch; lightmap=None), `props` (по `prop_id`
  = исходному индексу), `gates`, `checkpoints`, `spawns`, `triggers` (включая plane
  tail/action_target/sound/text), `colliders` (тип/поверхность/flags/трансформ/
  half_extents/friction/restitution/prim), `audio_emitters`, `nav`, `geometry_mode`,
  `mesh_count`, `has_nav`, `texture/lightmap/tri_count=0`. Сравнение чисел — допуск
  `1e-4·max(1,|a|,|b|)` (f32-округление). Расхождение → error V-32 с путём поля.
- `validate --binary PATH` декодирует заданный `.mtlvl` и сравнивает с источником в
  asset-независимом режиме: исключены `MESD/TEXI`-зависимые поля (счётчики геометрии,
  `MATL.diffuse/detail_tex`, `SURF.lightmap_*`, `banner_tex`, header `texture_count/
  lightmap_count/tri_count`), `source_hash` проверяется всегда. Проверено на
  `levels/race_ring/race_ring.mtlvl` и `levels/bando/bando.mtlvl` — 0 находок.
- В обычном `validate` (без `--full`/`--binary`) V-32 не запускается и находок не даёт
  (вечный warning-пропуск удалён). При сбое компиляции/недекодируемом выводе
  компилятора — warning-пропуск (совместимо с `_FakeBuild` теста T-036); при явном
  `--binary` битый файл → error V-32.

### 4. Тесты и гейты T-063

- `tests/tooling/test_mtlvl_t063.py` (ctest `mtool_mtlvl_t063`, 80 проверок): полный
  набор проверок движка JSON Schema 2020-12 (включая `$dynamicRef`, `unevaluated*`,
  `$anchor`/`$id`, registry), V-32 (`--full`, `--binary`, `decode` CLI/`mtool decode`,
  детерминизм, tamper с пересчётом хешей → `$.meta.difficulty`, битый хеш, stale
  `source_hash`), V-05..V-08 (валидный замкнутый тетраэдр проходит; open→V-05,
  дубль/вырожденный→V-06, нулевые нормали/flipped→V-07, самопересечение→V-08, нет
  `mesh`→V-05, бюджеты V-08 → warning, без ассетов — прежние warning-пропуски).
- `test_mtlvl_build.py`: синтетический `.mtmesh` для trimesh-коллайдера фикстуры
  заменён замкнутым тетраэдром (ожидаемый `tri_count` = `len(mesh_refs)+3`), ожидание
  вечного V-32 warning убрано; `mtool_mtlvl` PASS. `test_mtlvl_1_1.py` PASS (158).
- `test_level_race_ring.py --mode fast`: 296/0 (разрешённые warnings только V-37/F-03;
  V-32/V-05..V-08 отсутствуют). `test_level_fast.py` (bando): 52/0.
  `test_level_bando.py`: 653/0.
- `CMakeLists.txt`: зарегистрирован `mtool_mtlvl_t063` (COST 15). C-часть не менялась.

## T-064: наполнение каталога `assets/props` (техдолг перед Stage 4, зона Dev-H)

**Файлы:** `tools/props_catalog_build.py` (новый stdlib-сборщик каталога),
`assets/props/catalog.json`, `assets/props/README.md`, `assets/props/shared/**` (16 пропов:
`prop.json`, `.mtmesh`, `.mttex`, `gen/*.gen.json`; всего 82 файла, ~392 КБ),
`tests/tooling/test_props_catalog.py`, `CMakeLists.txt` (одна строка —
`add_test(NAME props_catalog_test ...)`), `docs/handoff/render_retro.md`.
`include/mt_api/`, `research/`, `src/`, `levels/` не менялись; новых зависимостей нет.

**Формат и состав.** Каталог собран по фактическому формату `tools/props_catalog.py`
(ресёрч 01 §14, ADR-029): раскладка `assets/props/<namespace>/<category>/<id>/`
(`prop.json` `mt_prop-1.0`, `<id>.mtmesh`, `<tex>.mttex`, `gen/*.mesh.gen.json`/
`*.tex.gen.json`), индекс `catalog.json` `mt_props_catalog-1.0` (записи отсортированы по
`id`, `manifest_hash` = xxHash64 канонического JSON манифеста, `catalog_hash` =
xxHash64 канонического JSON индекса без `catalog_hash`; `catalog_hash=0x7dd5fff860859815`).
16 переиспользуемых пропов покрывают повторяющиеся объекты MVP-уровней:
4 ворот `shared/gates/{gate_square_2m,gate_arch_4m,gate_hex_2m,gate_hoop_2m}` (`gate`,
`collision=none`, `capabilities.pass_through_opening/track_gate=true`, `pass_axis=-Z`);
6 препятствий `shared/obstacles/{container_20ft,barrel,cone,barrier,crate,pallet}`
(`container`/`obstacle`, box-коллайдеры); `shared/props/{flag,banner,light_pole,pole_3m,
tree,bush}` (`flag`, `marker`, `obstacle`, `vegetation`; флаг — `default_static=false` +
`animation.kind=flag`, флаг/баннер `two_sided`). Все ассеты — процедурная генерация
`tools/mtgen` (лицензия `CC0-1.0`): текстуры 128×128 DXT1 (баннер 256×64 RGBA8),
меши LOD0..LOD2 (ворота/стойка — LOD0, `vertex_format=prop`), AABB/габариты/счётчики
вершин и LOD взяты из отчётов `gen-mesh`, хеши бинарных файлов — xxHash64 seed 0; текстовые
спеки в `files[]` — с нулевыми плейсхолдерами (presence проверяется валидатором,
целостность — по каноническому `provenance.spec_hash`), чтобы `core.autocrlf` не влиял
на хеши.

**Сборка и перегенерация.** `tools/props_catalog_build.py` пишет `gen/*.gen.json`,
двумя пакетными вызовами `mtool gen-texture`/`gen-mesh` (`--asset-dir`, `--report`)
генерирует `.mttex`/`.mtmesh`, затем собирает манифесты (проверяются
`validate_manifest` с `base_dir`) и `catalog.json` (проверяется `validate_catalog`,
загрузкой `PropsResolver`). Команда перегенерации:
`python tools/props_catalog_build.py --out assets/props --force`; два прогона в чистые
каталоги байт-в-байт идентичны (81 генерируемый файл; README в сравнение не входит).

**Тест `props_catalog_test` (`tests/tooling/test_props_catalog.py`, 992 проверки, 0 fails,
~11 с в ctest).** Проверяет: индексацию `catalog.json` (сортировка, типы, хеши,
загрузку `PropsResolver`), каждый `prop.json` (валидация схемы и файлов/размеров/хешей,
совпадение `manifest_hash` с записью индекса, id/uri/type/version), заголовки и хвостовые
xxHash64 `.mtmesh`/`.mttex`, соответствие AABB/габаритов/LOD-таблицы/`vertex_format`
манифесту, `budget`, наличие `gen/*.gen.json` и совпадение `provenance.spec_hash` с
каноническим хешем спеки, компактность (<2 МиБ); детерминизм ×2 (`props_catalog_build.py`
в два временных каталога — одинаковый набор файлов и байты) и побайтовое совпадение
закоммиченного `assets/props` со сборкой; резолв `prefab://` из `--props-dir assets/props`
(библиотека + негатив `P-01`), `mtool validate` (0 ошибок, нет `P-*`) и двойной
`mtool compile` демо-уровня 1.1 с префабами (`PROP=4`, `SURF=1`, `MATL=5`, `tri_count`
ground+префабы, `MATL.diffuse_tex` привязаны к `TEXI`, вывод байт-в-байт, `check-source`).

**Гейты T-064:** сборка Cleanroom Release/Ninja/GCC 16.2.0 — PASS; default
`ctest --test-dir C:\Temp\build-t064 -LE slow -j4` — **36/36 PASS** (50,33 с, в т.ч.
`props_catalog_test` 10,93 с); прямой прогон теста — `checks=992 fails=0`; `check_deps.py`
— OK (14 модулей, граф ацикличен); `check_flags.py` — OK (25 файлов, gcc). Уровни
`levels/race_ring`/`levels/bando` и их golden/`.mtlvl` не изменялись (inline `props[]`
сохранены; перевод уровней на `prefab://` — отдельная задача).

**Отклонения/открытые вопросы:** `.mtmesh`/`.mttex` закоммичены вместе с манифестами и
спеками (резолверу и `validate --props-dir` нужны реальные файлы в чистом checkout;
тест дополнительно сверяет их побайтово с пересборкой из специй); `static_geometry`-
префабы (`capabilities.lightmap=true`) в каталог не включались — каталог покрывает
`props[]`; коллайдер контейнера `[3.03, 1.295, 1.25]` учитывает гофру (визуальный AABB
2.5 м по Z против номинальных 2.44 м); флаг имеет `anchor.origin=custom` (offset
`[0.6,0,0]`, пивот в левом нижнем углу меша); текстуры 128×128 выбраны ради компактности
и скорости детерминированной перегенерации.

## T-059: merge/батчинг статики и state_changes (техдолг перед Stage 4, Dev-D)

**Ветка:** `task/T-059-state-changes` (от `origin/main` `ca9aeeb`; в ветку влит `origin/main`
`d4d122f` — T-060/T-063, конфликты в `rr_core.c`/`docs` разрешены с сохранением обеих сторон).
**Файлы T-059:** `src/render/rr_core.c`, `tests/unit/test_rr_core.c`,
`tests/fixtures/stress/stress_scene_golden.json`, `docs/handoff/render_retro.md`,
`docs/perf/render_retro.md`. `include/mt_api/*`, `research/`, `tools/`, `levels/`,
`tests/tooling/`, `shaders/`, `src/render/ref/rr_ref.c` в собственных изменениях T-059 не
менялись; T-060/T-063 (`rr_ref.c`, `rr_shader.*`, `shaders/`, `golden_hashes.json`,
`level_render_hashes.json`, tooling) пришли из `origin/main` merge-коммитом без откатов
(R8 `GL_LUMINANCE`, `u_horizon`, detail-вариант, `mock_saw_detail_shader` сохранены).

**Откуда брались `state_changes` (было).** `rr_stats.state_changes` по контракту заголовка —
«texture binds + matrix uploads». В `rr_core.c` инкремент был в `frame_bind_tex`, `frame_mat4`,
`frame_mat3`. Для каждого пропа (per-item) выгружались `u_mvp` (vp·model) и `u_normal` (2
state_changes на проп): стресс-сцена 207 пропов × 2 = 414 + 2 статических SURF + 8–9 текстурных
привязок = **425**. Реальные уровни: `race_ring` 97–147, `bando` 135–246. `rr_ref.c` и
`rr_cpu_api.c` `state_changes` не считают (CPU-эталон без `rr_stats`).

**Что сделано.**
- В `rr_upload_level` добавлен `merge_build_level` (аллокации только на upload; освобождение в
  `merge_release_level` при unload/переключении/ошибке/shutdown; в тике 0 аллокаций).
  Кандидаты — статические пропы (`PROP.flags` бит 0, без бита 2 `animated`, `anim_kind==0`),
  меш формата `RR_VF_PROP` (32 Б), без LOD-цепочки (`lod_next==0xFFFFFFFF`), с валидным
  GL-мешем, материал класса 1/2/3 (`PROPS`/`ALPHA_TEST`), и только если полный ключ батча
  `(pass, material_class, material_id, lightmap_page=0xFFFF, batch_group, mat_flags)` не
  совпадает с ключом какого-либо SURF (защита от смешивания `u_static` в одном батче).
  Группировка по полному ключу батча (тот же, что `frame_same_batch`), чанки делятся при
  превышении 65535 вершин (u16-индексы).
- Вершины запекаются в world-space в layout `RR_VF_PROP`: позиция `model * pos` (float32),
  нормаль — `inverse-scale * rotation` + нормализация; для пропов с чистой трансляцией
  (rotation (0,0,0,±1), scale 1 — вся стресс-сцена и большинство пропов уровней) i8-нормали
  копируются бит-в-бит. Длина нормали считается офлайн-Ньютоном без `math.h` (`check_deps`
  запрещает `math.h` в `render_retro`). На чанк создаются merged VBO (STATIC_DRAW) и
  динамический IBO (DYNAMIC_DRAW); их байты честно входят в `rr_stats.buffer_bytes`.
- В кадре `frame_build_items` по-прежнему выполняет PVS/фрустум/distance-cull и считает
  `objects_drawn/culled` для каждого пропа; видимый статический проп становится item
  `kind=2` (ссылка на чанк/инстанс). Сортировка/батчинг и порядок проходов
  WORLD→PROPS→ALPHA_TEST→SKY→TRANSPARENT и alpha-sort по `dist2` не менялись.
  `frame_emit_batch` рисует каждый чанк одним `draw_elements`: индексы видимых инстансов
  компактно собираются в порядке отсортированных item'ов в заранее выделенный `u16`-scratch;
  порядок инстансов чанка кэшируется (`last_order`, сравнение поэлементно), при неизменном
  порядке индексы не пересобираются и IBO не перезаливается; иначе `xxh64` по списку
  индексов сравнивается с прошлым и `buffer_data` выполняется только при изменении.
  Матрицы для merged-чанка: `u_mvp = vp`, `u_normal = identity`, `u_static = 0` (prop-формула
  шейдера); шейдеры не менялись.
- Матрицы: в `rr_frame_ctx` добавлен кэш матриц на программу (16 слотов): повторный
  `uniform_matrix4fv/3fv` с той же программой, uniform и матрицей не вызывается и не
  увеличивает `state_changes` (значения uniform в GL хранятся в объекте программы).
  Текстурные привязки логика не изменила.

**Замеры до/после (реальный GL, локальная машина — NVIDIA GeForce GTX 1050 Ti/PCIe/SSE2,
GL 4.6.0 NVIDIA 581.57, GLSL 4.60; `mt_gl_smoke --bench 600`, warmup 3, `RR_FLAG_NO_POST`,
hidden window/FBO, glFinish; 3 прогона после; до — 1 прогон `--bench 60` на той же машине):**

| Сцена (1280×720) | DC до→после | batches | triangles | state_changes до→после | buffer_bytes до→после |
|---|---:|---:|---:|---:|---:|
| `stress_scene` (`stress_yard`) | 210 → **7** | 7 → 7 | 131 270 → 131 270 | 425 → **11** | 41 160 → 3 730 752 |
| `race_ring/start_spawn` | 42 → **19** | 17 → 17 | 6 238 → 6 238 | 97 (док T-042) → **25** | 190 720 → 377 792 |
| `race_ring/start_gate` | 66 → **28** | 22 → 22 | 6 948 → 6 948 | 145 → **32** | 190 720 → 377 792 |
| `bando/start_spawn` | 85 → **56** | 26 → 26 | 12 380 → 12 380 | 195 (док T-042) → **42** | 834 444 → 961 284 |
| `bando/site_overview` | 56 → **31** | 24 → 24 | 11 256 → 11 256 | 135 (док T-042) → **37** | 834 444 → 961 284 |
| `bando/yard_overview` (стресс) | 110 → **64** | 28 → 28 | 13 186 → 13 186 | 246 → **43** | 834 444 → 961 284 |

`texture_bytes` и `vram_estimate_kb` (2 250 / 9 000) не изменились; `objects_drawn/culled`,
`pvs_leafs/visible_leafs`, `overflow_cmds` совпадают с прежними. Цель research ≤120 по
`state_changes` **выполнена** на стресс-сцене (11) и всех измеренных ракурсах уровней
(25–43); `buffer_bytes` вырос из-за merged VBO/IBO (стресс 3,73 МБ ≤ 8 МиБ бюджета;
суммарная оценка VRAM 720p для стресса 13,09 МБ ≈ 12,49 МиБ ≤ 96 МиБ). FPS 1280×720 после
merge: стресс median 5 901,91 (5 892,14–5 903,43; после merge T-060, до merge 5 884,74;
до T-059 2 903,76 одним прогоном), `race_ring` 8 319–10 355, `bando` 5 543–7 726 (замер
на базе `ca9aeeb`; stats/DC/tris от T-060 не меняются) — все ≥60 FPS (GTX 1050 Ti, NO_POST).

**Визуальный результат / golden (после merge с T-060).** `render_golden_test` — **569/0** с
неизменными порогами (SSIM ≥0,98 / outlier ≤0,5 %): synthetic 9 кадров mean SSIM 0,999842
min 0,999702 max outlier 0,000052; `race_ring` mean 0,997266 min 0,993514 max outlier
0,004418 (`east_ring`); `bando` mean 0,993380 min 0,985756 max outlier 0,003572 (golden
`rr_ref_hash` перегенерированы T-060, пороги не ослаблялись). `render_stress_scene_test` —
**145/0** (strict **146/0**): SSIM 0,999414, outlier 4 px; CPU
`rr_ref_hash=0xa124e2e8c51c961e` (значение T-060 из `origin/main`, сохранено в golden), PNG
691 678 Б. Попарное сравнение GL-кадров 1280×720 «до/после T-059» (на базе `ca9aeeb`, до
T-060): стресс — 17 px, max Δ 4/255; `bando/yard_overview` — 41 px, max Δ 1/255; `race_ring`
— 69 px, max Δ 47/255 на 1 пикселе силуэта (субпиксельное округление запечённых позиций и
пере-квантование i8-нормалей у 21 повёрнутого пропа); T-060 меняет картинку намеренно
(небо/горизонт, detail-вариант), его golden согласован в main.
`tests/fixtures/rr_ref/level_render_hashes.json` и `golden_hashes.json` — из T-060 (T-059 их
не менял). В `tests/fixtures/stress/stress_scene_golden.json` обновлены согласованно:
`expected_stats.draw_calls` 210→7, `expected_stats.buffer_bytes` 41160→3730752,
`budgets.target_draw_calls_min` 150→1 (per-item DC-полоса больше не применима; жёсткий лимит
≤250 и полоса tris 50k–140k не менялись), `measured_rx550` помечен как исторический
pre-T-059, добавлен `measured_t059_gtx1050ti` (перезамерен после merge T-060: DC 7,
tris 131 270, state_changes 11, buffer_bytes 3 730 752, GL-хеши 640×360
`0x18be2808452119e1` / 1280×720 `0x5d54bd84871ac112`, median FPS 6 450,32 / 5 901,91,
SSIM 0,999414, outlier 4 px). GL-хеши — справочные значения драйвера, не golden-равенство.

**Тесты (`tests/unit/test_rr_core.c`, mock-GL).** Обновлены ожидания synthetic-уровня (появился
1 merged-чанк: живых буферов 4→6, `buffer_bytes` 1680→2520, prop-draw использует merged VBO/IBO
id 5/6; LOD-тест: world LOD-меш vbo 1/ibo 2 + merged prop chunk 5/6). Добавлен
`test_frame_merged_static_props`: из фикстуры строится уровень с 3 статическими пропами
(2 в `batch_group=1`, 1 в `batch_group=2`) → 2 чанка, `draw_calls=4`, `batches=4`,
`triangles=50`, `state_changes=7` (не растёт с числом пропов); первый кадр — 2 загрузки
индексных буферов, повторный — 0; смещение камеры отсекает chunk 1 и меняет порядок chunk 0 —
1 перезагрузка, повтор — 0, возврат камеры — 1 перезагрузка (chunk 1 остаётся в кэше).
T-060-проверки и guard'ы сохранены при merge (`RR_GL_LUMINANCE` для R8, `u_horizon`/19 vec4,
detail-вариант по `detail_tex`, `test_frame_detail_variant`, `(void)mock_saw_detail_shader`).
`render_retro_core_unit`: **1192 проверки, 0 fail** (1136 на `ca9aeeb` + 43 T-059 + 13 T-060).

**Проверки локально (после merge с `origin/main`):** сборка Release/Ninja/GCC 16.2.0
(CMake 4.5.0) — OK; `ctest -LE slow -j4` — **37/37 PASS** (45,58 с; T-063 добавил
`mtool_mtlvl_t063`); точечно `render_golden_test` 569/0 (23,76 с),
`render_stress_scene_test` 145/0 (2,45 с; strict 146/0), `render_retro_core_unit` 1192/0,
`render_retro_ref_unit` 87/0; `check_deps.py` — OK (14 модулей, граф ацикличен);
`check_flags.py` — OK (25 файлов, gcc); `check_symbols.py --platform windows` — OK
(7 библиотек, 50 220 инструкций; `render_retro` 19 610, `rr_ref` 5 244). GL-контекст
доступен (GTX 1050 Ti), все GL-тесты выполнены реально, не SKIP.

**Отклонения/открытые вопросы T-059:**
- Merge выполняется в рантайме на `rr_upload_level` (компилятор/`tools/` и ADR-029 не менялись;
  compile-time merge статики в `.mtlvl` по-прежнему не реализован). Анимированные пропы
  (6 флагов на уровень, `animated`/`anim_kind≠0`), пропы с LOD-цепочкой меша и прозрачный
  класс 5 не мержатся (рисуются per-item как раньше — в текущих уровнях/стресс-сцене LOD-цепочек
  у пропов нет, анимированных флагов 6 на уровень).
- Нормали повёрнутых статических пропов при запекании пере-квантуются в i8 (ошибка ≤1/254 на
  компоненту); SSIM остаётся в порогах (худший `race_ring/east_ring` outlier 0,004397 < 0,005),
  но запас по этому ракурсу уменьшился (до 0,000404). Для чистой трансляции i8-нормали
  копируются точно.
- `buffer_bytes` увеличился (стресс 41 КБ → 3,73 МБ): merged VBO/IBO учитываются в статистике
  честно, лимит ≤8 МиБ соблюдён (запас ~2,2×). При исчерпании геометрического бюджета (24 МБ)
  merge детерминированно отключается (fallback на per-item).
- `stress_scene_golden.json`: `target_draw_calls_min` снижен 150→1, т.к. per-item draw-call
  нагрузка сцены устранена merge; жёсткий лимит ≤250 и triangle-полоса 50k–140k сохранены.
  Если нужен отдельный стресс DC-пути — потребуется новый контент/задача (вне T-059).
- Локальная GPU в этой сессии — GTX 1050 Ti (не RX 550, как в T-042/T-050); новые замеры
  подписаны фактической GPU, старые RX 550 значения оставлены как исторические. Linux/llvmpipe
  и WebGL1 в этой сессии не перемерялись (корректность на них покрывает CI job `llvmpipe-smoke`;
  тесты mock-GL не зависят от драйвера).
- `state_changes` по контракту включает и матричные загрузки, и текстурные привязки; при
  добавлении новых проходов Stage 4 (post/OSD/UI) счётчик вырастет — бюджет ≤120 проверять на
  полном кадре отдельно.

## T-060: паритет `rr_ref`/GL — `INFO.horizon_color` и detail-вариант `world_lightmap`

**Файлы (зона Dev-D + фикстуры/доки):** `shaders/src/sky.glsl`, `shaders/variants.json`,
`shaders/README.md`, `src/render/rr_core.c`, `src/render/rr_shader.h`, `src/render/rr_shader.c`,
`src/render/ref/rr_ref.c`, `tests/unit/test_rr_core.c`, `tests/unit/test_rr_ref.c`,
`tests/fixtures/rr_ref/golden_hashes.json`, `tests/fixtures/rr_ref/level_render_hashes.json`,
`tests/fixtures/stress/stress_scene_golden.json`, `docs/handoff/render_retro.md`,
`docs/perf/render_retro.md`. `include/mt_api/`, `research/`, `levels/`, `tools/` (кроме
`shader_gen.py` — не понадобился), `tests/tooling/` не менялись; `.mtlvl` v1/`content_hash`
уровней не тронуты.

**1. Небо / `INFO.horizon_color`.** Канон `INFO` хранит `zenith_color` и `horizon_color`;
ранее `sky.glsl` строил горизонт как `mix(zenith, sun_color, 0.35+0.25*haze)` и
`horizon_color` не использовал (только GL clear color). Теперь шейдер берёт
`uniform vec4 u_horizon` (rgb = `INFO.horizon_color`; FS 9 vec4 вместо 8), градиент
`mix(horizon, zenith, pow(h,0.55))`, ниже горизонта `horizon*0.55`, солнце без изменений;
`rr_core` передаёт `u_horizon` из `INFO` (`zenith.a` больше не haze), `rr_ref` считает ту же
формулу по `sky_horizon`. В `rr_shader` добавлен append-only слот `RR_UNIFORM_HORIZON`
(`u_horizon`). `shaders/variants.json` (sky `fs_uniform_vec4=9`) и `shaders/README.md`
синхронизированы; `tools/shader_gen.py` не менялся, генератор детерминирован.
Fallback `rr_ref` при обоих нулевых sky-цветах `(18,22,30)` сохранён.

**2. Detail-вариант `world_lightmap`.** Канон: `RR_DETAIL` в `world_lightmap`; на реальных
уровнях `SURF.flags=0`, но `MATL.detail_tex` заполнен компилятором T-039
(`race_ring`: 1/21 материал, `bando`: 13/27; `shared/detail_noise` R8 256² с мипами).
Вариант выбирается для world-материала (class 0) с валидным `detail_tex`
(`< texture_count`): `rr_core` ставит `RR_SHADER_MATF_DETAIL` для SURF и PROP, `rr_ref`
применяет `albedo *= detail(u0,v0)*2.0` с отдельным аналитическим LOD по мипам detail
(тот же `u_lm.y=1.0`); уровни без detail-текстур остаются на base-варианте. Попутно R8 в
GL переведён с `GL_ALPHA` на `GL_LUMINANCE` (RGB реплицируется, alpha=1) — иначе
`texture2D(u_detail,...).rgb` не совпадал с `rr_ref` (R8 → RGB=значение).

**3. Golden/SSIM (пороги 0,98/0,5 % не менялись).** Изображения изменились на всех кадрах
(небо) и на статике с detail, поэтому `rr_ref_hash` перегенерированы: 9 synthetic,
14 real-level, stress. `render_golden_test` — **569/0**: synthetic mean SSIM **0,999842**,
min **0,999701**; `race_ring` mean **0,997257**, min **0,993514** (`east_ring`), max outlier
**0,004418**; `bando` mean **0,993379**, min **0,985757** (`site_overview`), max outlier
**0,003572**. `render_stress_scene_test` — 145/0, SSIM **0,999415**, CPU
`rr_ref_hash=0xa124e2e8c51c961e`; `mt_gl_smoke_test` — 97/0. GL-хеши кадров изменились (не
golden); `rr_ref` детерминизм ×2 и PNG байт-в-байт подтверждены.

**4. Тесты/гейты.** `tests/unit/test_rr_ref.c`: + проверка горизонта вниз по
`INFO.horizon_color` (example: `horizon*0.55` = 87/81/70) и detail-вариант на патченной
синтетике (`MATL.detail_tex=0` при `SURF.flags=0` меняет пиксели/хеш) — **87 проверок**.
`tests/unit/test_rr_core.c`: mock-перехват shader source (`u_detail`), uniform `u_horizon`
(19 vec4), R8=`GL_LUMINANCE`, патченный synthetic → detail-вариант — **1149 проверок**.
`render_retro_shader_unit`, `shader_gen_test` PASS; default `ctest -LE slow -j4` —
**36/36 PASS** (50,1 с); `check_deps` OK (14), `check_flags` OK (25 gcc), `check_symbols` OK
(7 библиотек / 48 940 инструкций, windows).

**Отклонения/открытые вопросы:** `SURF.flags` bit 0 (`detail`) при отсутствии `detail_tex`
не включает вариант (шейдер сэмплировал бы несвязанную текстуру); уровни с деталями уже
покрыты через `MATL.detail_tex`, формат `.mtlvl` не менялся. Perf `--bench` не
  перезамерялся (stats/DC/tris не изменились); llvmpipe/CI-прогон после T-060 — в PR.

## T-070: post A/B + draw-list каркас `RR_PASS_UI` (Stage 4, Dev-D)

**Ветка:** `task/T-070-render-post-drawlist` (от `origin/main` `8d59bfb`, ADR-032 v0.3).
**Файлы:** `src/render/rr_core.c`, `src/render/rr_core.h`, `src/render/rr_draw.c`,
`src/render/rr_draw.h`, `src/render/rr_cpu_api.c`, `src/render/rr_shader.h`,
`src/render/rr_shader.c`, `src/render/rr_gl.h`; `shaders/src/post_distort.glsl`,
`shaders/variants.json`, `shaders/README.md`; `tests/unit/test_rr_core.c`,
`tests/unit/test_rr_post_gl.c`, `tests/tooling/test_shader_gen.py`, `CMakeLists.txt`;
`docs/handoff/render_retro.md`, `docs/perf/render_retro.md`.
`include/mt_api/*`, `research/`, `src/ui/`, `src/core/`, `src/platform/`, `tools/` (кроме
`tools/shader_gen.py` не менялся) и `src/render/ref/rr_ref.c` не менялись.

**1. Два fullscreen-прохода в GL-пути `rr_render_frame` (T-070).**
- **Pass A (`post_distort`)** читает scene-текстуру `color[0]` и пишет в FBO `post`
  (`color[1]`), viewport `0,0,rt_w,rt_h`:
  - LUT 256×1 R8 (`GL_LUMINANCE`, LINEAR/CLAMP) — обратная радиальная дисторсия
    Brown–Conrady `r_d = r_u(1 + k1 r_u² + k2 r_u⁴)` методом Ньютона (6 итераций,
    ровно как в `camera_shaders.md`/`post_distort.glsl`); строится лениво при первом
    включённом посте и перестраивается при изменении `rr_camera.lens_k1/lens_k2`
    (одна `tex_image2d` 256×1; неизменённые k1/k2 повторно не загружаются);
  - CA (`u_lens.x = chroma_shift_px/width` при `MT_POSTF_CA`, 0 без него; вариант
    `no_ca` для `LOW`), виньетка линзы (`LOW 0`, `MED 0.20`, `HIGH 0.30`);
  - при `f->analog != NULL` — аналоговый канал по `mt_analog_params` и флагам
    `MT_POSTF_*` (0/1-uniforms `u_feat*`, GLSL 1.20 без bitwise): sync jitter/tear/roll
    (`sync_jitter`,`tear`,`roll_lines_s`, phase от `time_s`), chroma bleed (3-tap
    blur, 0.25/0.5/0.25), ringing (`1.5·ringing·(y−y_blur)`), детерминированный шум
    (`noise`, `noise_seed` в hash пикселя; seed/time_s без wall-clock),
    ghost (`ghost`, `ghost_offset_px`), снег (`snow`, шов 1.5 %), аналоговая
    виньетка (`vignette`), грязь (`dirt`, процедурные пятна), насыщенность
    (`saturation`), AGC (`agc_gain`, мягкий клип `1−pow(1−c,1/g)`), interlace
    (`interlace`, 50 Гц фаза от `time_s`); `u_anim` несёт `width,height,time_s,noise_seed`;
  - `analog == NULL` или `mt_analog_clean` → все `u_feat*` = 0, `u_sig/u_ghost=0`,
    `saturation=1`, `agc_gain=1`: «чистый» аналог (шум/снег/хрома/ghost не применяются),
    линза/CA/виньетка и grade-проход остаются; результат детерминирован.
  - `MT_POSTF_MOTION_BLUR/ROLLING_SHUT/FREEZE` в T-070 не реализованы (freeze-кадр и
    rolling shutter — вне среза; флаги игнорируются, не влияют на кадр).
- **Pass B (`post_grade`)** читает `color[1]` и пишет в **default framebuffer** (0),
  viewport — `f->viewport` в координатах RT, пропорционально отображённый в backbuffer:
  - вариант `base` только для `HIGH` (скан-линии `intensity=0.15`, период 2 px, `time_s`),
    иначе `no_scan` (`RR_NO_SCANLINES`);
  - нейтральный grade: `lift=(0,0,0,1)`, `gamma=(1,1,1,1)`, `gain=(1,1,1,1)`
    (насыщенность применяется в Pass A), dither 8×8 Bayer (`LUMINANCE`, REPEAT/NEAREST,
    `1/255`); OSD-композит выключен (`u_osd_params=0`, `u_osd` = белая 1×1 заглушка),
    параметры/uniforms зарезервированы для T-071.
- Ресурсы пост-прохода (LUT, dither, белая 1×1) создаются **лениво** при первом кадре
  с постом и удаляются в `rr_shutdown`: путь `RR_FLAG_NO_POST` не порождает ни одного
  дополнительного GL-вызова/объекта/программы (init-поток, event stream, stats прежние).
- **`RR_FLAG_NO_POST`:** оба прохода обходятся до любых пост-GL-вызовов; `analog` и
  `lens_k1/k2` игнорируются; `rr_capture` читает scene FBO, как раньше. Golden/SSIM/
  stats NO_POST не изменились (см. тесты ниже). `f->analog` с не-конечными полями
  отклоняется `frame_validate` (`RR_ERR_INVALID`, без GL-вызовов).

**2. Present-путь и capture.** При включённом посте финальный композит Pass B попадает
в default framebuffer (до `mt_gl_swap`). `rr_capture` после post-кадра читает default
framebuffer в области presented-rect (`g_frame_vp = present_vp`), а при `NO_POST` —
прежний scene FBO. Ограничение: default framebuffer контекста должен быть не меньше
`f->viewport`, отображённого в backbuffer (в `mt_platform` скрытое Win32-окно создаётся
по внешнему размеру, клиентская область меньше; T-075/`mt_app` должен передавать
фактический размер backbuffer; headless EGL/GLX pbuffer в `mt_platform` — 1×1, поэтому
capture-after-post проверяется реальным GL только на Windows, а на не-Windows shader-
путь компилируется/исполняется без readback).

**3. Draw-list каркас (T-070).**
- `src/render/rr_draw.c/.h`: статическая арена `RR_MAX_DRAW_CMDS=4096` + текстовая
  `RR_MAX_TEXT_BYTES=32768` + стабильная merge-sort временная (0 heap-аллокаций);
  один открытый список; `rr_draw_list_begin` разрешён для `RR_PASS_UI` и `RR_PASS_DEBUG`
  (scene-проходы → `NULL`/ошибка; повторный begin при открытом списке → `NULL`).
- `rr_draw_list_push` валидирует `struct_size==sizeof(rr_draw_cmd)`, `kind` 0..3,
  конечность `rect[4]`/`uv[4]`/`transform[16]`, `material` (0 или живой публичный
  `rr_upload_texture` id) и диапазон `text_offset/text_len` в текстовой арене;
  копирует команду. Переполнение команд/текста: команда/текст отбрасываются,
  `rr_stats.overflow_cmds++`, push возвращает `RR_ERR_BUDGET`, push текста — 0 + ошибка;
  кадр не падает. `rr_draw_list_text` копирует UTF-8 и возвращает offset (0 при ошибке;
  пустая строка — текущий offset).
- `rr_draw_list_end` закрывает список и стабильно сортирует по `layer` (по возрастанию,
  порядок push внутри равных `layer` сохраняется). `rr_shutdown` сбрасывает арену.
  Открытый (не завершённый) список кадром игнорируется (безопасно).
- Рендер в `rr_render_frame` при `RR_FLAG_UI` и готовом списке — после grade/OSD:
  - цель: default framebuffer (с постом) или scene FBO (при `NO_POST`);
    координаты — viewport, origin top-left; `ui_quad` solid (`RR_UNLIT`) для `material=0`
    и textured для `material!=0` (неизвестный/освобождённый id → белая заглушка);
  - `RR_CMD_QUAD` — 2 треугольника, `RR_CMD_LINE` — `GL_LINES` (2 вершины, добавлен
    `RR_GL_LINES`), цвет распаковывается как `0xAABBGGRR` (байты R,G,B,A), straight
    alpha blend (`SRC_ALPHA/ONE_MINUS_SRC_ALPHA`), depth test/write и cull выключены;
  - `RR_CMD_TEXT` — до T-071 (шрифт/атлас, публичного сеттера в замороженном
    `render_retro.h` нет) документированный fallback: моноширинные прямоугольники
    `0.6·h × h` на каждый non-space UTF-8 codepoint (батч до 64 ячеек на draw),
    цвет команды; `RR_CMD_GLYPH` без загруженного OSD-атласа — безопасный no-op
    (OSD-атлас/композит — T-071); `\n` переносит строку, `\r`/пробелы сдвигают курсор;
  - `draw_calls`/`triangles`/`batches`/`state_changes` учитывают UI-проход (строка —
    draw_call без треугольников; texture bind — state_changes). После UI состояние
    восстанавливается (blend off, depth test/write on, cull back).
- OSD (`RR_FLAG_OSD`, `rr_osd_*`, debug-линии) остаются заглушками T-071/следующих
  срезов; `RR_FLAG_DEBUG/WIREFRAME/VSYNC/OSD` по-прежнему принимаются без изменения
  сцены.

**4. Шейдеры/генератор.** `post_distort.glsl` расширен аналоговыми uniforms/функциями/
ветками (в `variants.json`: `fs_uniform_vec4 2→10`, `fs_tex 4→7`, `fs_alu 20→68`;
`fs_samplers=2`, вариант `no_ca` работает через `#ifdef RR_NO_CA`). Число программ/
вариантов/блобов не изменилось: **12 / 25 / 50**, 18 bindings; детерминизм двух прогонов
генератора сохранён; manifest 11002 Б (`sha256 afc00de6…d78ba`). `test_shader_gen.py`
обновлён честной parity-проверкой: `osd_glyph.glsl` остаётся байт-в-байт с research,
`post_distort.glsl` сверяется с research после обратной подстановки документированных
T-070 правок (как T-042 для `world_lightmap`/`alpha_test`); проверки не ослаблены
(**769 checks, 0 fail**, glslangValidator локально отсутствует — структурные проверки +
реальный GL-компилятор NVIDIA ниже).

**5. Тесты/гейты (локально Windows, NVIDIA GTX 1050 Ti, GL 4.6 compatibility, GLSL 120).**
- `render_retro_core_unit` (mock-GL): добавлены `test_draw_list_api` (жизненный цикл,
  scene-pass reject, один открытый список, валидация, material/color/границы, overflow
  команд/текста + `overflow_cmds`, стабильная сортировка по layer, TEXT/GLYPH) и
  `test_frame_post_analog_ui` (NO_POST без пост-вызовов/ресурсов/программ и с прежними
  stats; 2 fullscreen-прохода/5 draw_calls/12 state_changes; ленивые 2 программы+3
  текстуры один раз; детерминированный event stream; перестройка LUT только при смене
  k1/k2 (256×1); маппинг всех `u_sig/u_ghost/u_look/u_disp/u_feat*/u_anim`, seed;
  clean analog == NULL; UI QUAD solid/textured + LINE + TEXT + GLYPH, viewport, stats,
  открытый список игнорируется, NO_POST+UI в scene FBO; capture после post читает
  default FBO (0), после NO_POST — scene FBO; shutdown освобождает ресурсы) —
  **1325 проверок, 0 fail** (прежние 1192 сохранены; `test_make_frame` теперь явно
  добавляет `RR_FLAG_NO_POST` для старых scene-only тестов, `fd.flags=0` заменён на
  `RR_FLAG_NO_POST`).
- `render_retro_post_gl_test` (новый real-GL, `tests/unit/test_rr_post_gl.c`): NO_POST
  бит-в-бит детерминирован и игнорирует `analog`/`lens_k1/k2`; clean post детерминирован;
  lens k1/k2 меняет пиксели; clean analog params == `analog==NULL`; analog детерминирован
  и `noise_seed` меняет пиксели; UI-список (QUAD/LINE/TEXT/GLYPH) меняет кадр и
  учитывается в статистике; UI под NO_POST; `mt_gl_swap`; захват после post из default
  framebuffer — **42 проверки, 0 fail** (~0.4 с). На не-Windows pbuffer — пост-шейдеры
  исполняются, capture-проверки пропускаются (INFO).
- `shader_gen_test` **769/0**; `render_retro_ref_unit` **87/0**; `mtlvl_unit`,
  `render_retro_shader_unit` PASS; `mt_gl_smoke_test` PASS; `render_golden_test`
  **569/0** (SSIM/пороги не менялись); `render_stress_scene_test` PASS; default
  `ctest -LE slow -j4` — 41/41 PASS (43,5 с, включая `render_retro_post_gl_test`); `check_deps` OK (14), `check_flags` OK
  (28 файлов, gcc), `check_symbols --platform windows` OK (8 библиотек / 57 612
  инструкций, `render_retro` 22 167).

**Ограничения/открытые вопросы T-070:**
- CPU `rr_ref` постобработку и UI не реализует (T-070 не требовалась; NO_POST golden/
  SSIM сохранены; T-072 использует GL-путь). `rr_ref` не менялся.
- `RR_CMD_GLYPH` без OSD-атласа — no-op; `RR_CMD_TEXT` — fallback-прямоугольники до
  T-071 (шрифт/OSD-атлас/2 режима OSD, `rr_osd_*`).
- `MT_POSTF_MOTION_BLUR/ROLLING_SHUT/FREEZE` не реализованы во shader (флаги
  игнорируются); freeze-удержание кадра — вне T-070.
- Capture-after-post читает default framebuffer; в headless EGL/GLX pbuffer 1×1 и в
  скрытом Win32-окне `mt_platform` (внешний размер < клиентского) нужно передавать
  фактический backbuffer/клиентский размер (T-075). На реальных уровнях/`--bench`
  пост-путь не замерялся; полный кадр с постом — не измерен (см. perf §22).
- `f->analog` валидируется только на конечность; значения мягко клампятся при
  формировании uniform (0..1, AGC 0.2..4, ghost/CA ≤64 px) — документировано в коде.
- Draw-list: одна глобальная арена (не per-pass concurrently); `RR_PASS_DEBUG`
  принимается `begin`, но кадром рисуется только `RR_PASS_UI` (debug — будущий срез).
- `state_changes` с постом/UI растёт (2 прохода + texture binds; NO_POST остаётся 7 на
  синтетике), бюджет полного кадра ≤120 проверять в T-072/перф-замерах.

## T-071: OSD-композит, 2 режима, атлас и `rr_osd_*` (Stage 4, Dev-D)

**Ветка:** `task/T-071-osd-composite` (от `origin/main` `c32ffa2`, render_retro v0.4,
ADR-033 `RR_FLAG_OSD_READABLE`, `RR_API_VERSION 0x0220`; `main` с T-077 `db0cd96` влит
merge-коммитом, пересечений с зоной T-071 нет).
**Файлы:** `src/render/rr_core.c`, `src/render/rr_cpu_api.c`, `shaders/src/osd_glyph.glsl`,
`shaders/README.md`, `tests/tooling/test_shader_gen.py`, `tests/unit/test_rr_core.c`,
`tests/unit/test_rr_post_gl.c`, `docs/handoff/render_retro.md`, `docs/perf/render_retro.md`.
`include/mt_api/*`, `research/`, `src/fc_sitl/`, `tools/gen_osd_font.py`, `CMakeLists.txt`
(новых тестовых целей нет) и `src/render/ref/rr_ref.c` не менялись.

### 1. `rr_osd_*`: шрифт, атлас, VBO, состояние (`src/render/rr_core.c`)

- Стабы `rr_osd_*` удалены из `rr_cpu_api.c`; реализация перенесена в `rr_core.c`
  (нужен доступ к `g_gl`, `g_initialized`, `g_rt`). Всё состояние статическое: аллокаций
  в `rr_osd_upload` и `rr_render_frame` нет (atlas 128 КиБ, статический буфер вершин на
  максимум 1060 квадов = HD 53×20, снимок `fc_osd_frame`).
- `rr_osd_set_font(mcm, len)`: валидация `mcm != NULL && len == RR_OSD_MCM_BYTES (13824)`
  → `RR_ERR_INVALID` до проверки состояния; при неинициализированном рендерере с верной
  длиной → `RR_ERR_STATE` (прежний контракт стаба сохранён). Шрифт — 256 блоков по 54 Б
  (18 строк × 3 Б, MSB-first, пиксель 0 — старшие 2 бита первого байта строки).
  - _Отклонение/канон (ADR-033):_ декодер MAX7456: `00`=фон/чёрный (0), `10`=белый (2),
    `01`/`11`=прозрачный (1/3). 2-битный код кладётся в R8/GL_ALPHA как `code * 85`
    (0/85/170/255); «серый» код 3 не рисуется.
  - Атлас 256×512, 16×16 ячеек 16×32, глиф 12×18 в `(2,7)`, поля/заполнение — код 1
    (transparent, 85). Загрузка `GL_ALPHA`/`GL_ALPHA`/`UNSIGNED_BYTE`, `NEAREST`
    (MIN/MAG), `CLAMP_TO_EDGE`, без мипмапов (level 0). Текстура создаётся один раз
    и переиспользуется при повторном `set_font` / регенерируется после `rr_shutdown`.
- `rr_osd_set_mode(SD/HD)`: только размер сетки 30×16 / 53×20 (невалидный режим →
  `RR_ERR_INVALID`; при неинициализированном рендерере → `RR_ERR_STATE`);
  режим композитинга ортогонален (бит 7 флага кадра).
- `rr_osd_set_layout(x,y,cell_w,cell_h)`: невалидные (NaN/Inf, `cell<=0`, >1e5) игнорируются
  с ошибкой в `rr_last_error`. Логическое поле координат — канонное ROI **720×576**
  (`MT_FPV_RASTER_W/H`), отображается на viewport шейдерной орто-матрицей; по умолчанию
  сетка заполняет ROI (`cell_w=720/cols`, `cell_h=576/rows`), границы ячеек снапаются
  к целым пикселям (`floor(x + 0.5)`).
- `rr_osd_set_palette(fg,bg,outline)`: упаковка как в draw-list `0xAABBGGRR`; дефолты
  канона `fg=#F2F5FA a=1.0`, `bg=#0B0E14 a≈0.9`, `outline=#9AA7BD a≈0.7`.
  `outline_rgba` принимается/хранится как резерв, но не применяется (код 3 прозрачен).
- `rr_osd_set_invert(1)` и `FC_OSD_FLAG_INVERT` во флагах загруженного кадра инвертируют
  палитру `0↔2` (XOR; прозрачные коды не меняются). `rr_osd_set_enabled` по умолчанию 1;
  `0` отключает композит (без GL-работы/статистики).
- `rr_osd_upload(frame)`: NULL/неинициализированный рендерер → 0; при смене `frame->seq`
  (или первого кадра) копирует снимок `fc_osd_frame` в статическое состояние и перестраивает
  VBO; при том же `seq` VBO не трогается (кроме смены шрифта/режима/layout — они ставят
  `vbo_dirty`). Возвращает потреблённый `seq`. Без загруженного шрифта/атласа — безопасно,
  без GL-вызова и без отрисовки.
  - Генерация квадов: только безопасная зона 80% (`inner=cols*4/5`, `offset=(cols-inner)/2`;
    для SD это канон cols 3..26, rows 2..13; для HD — cols 5..46, rows 2..17). Пробелы
    (`0x20`) и пустой код (`0x00`) не эмитятся; глифы с `FC_OSD_ATTR_BLINK` в фазе
    `blink_phase != 0` не эмитятся (2 Гц; `seq` должен меняться как в `fc_sitl`).
  - Атрибуты: `font = attr & 3` (0 base, 1 bold, 2/3 inverse), `inv_attr = attr bit7`
    (канон research §4; `fc_sitl.h` требует bit7=0, толерантно читается как per-glyph
    invert). Батчи группируются по ключу `(font, inv_attr)` — максимум 8, порядок ключей
    детерминированный (0..7), внутри батча — row-major; типично 1 батч = 1 draw call.
    `font=2/3` рендерятся как палитровая инверсия (упрощение «контурного» font=2
    задокументировано); `font=1` bold — 1-тексельная горизонтальная дилатация маски в
    шейдере. Вершина: `a_pos vec2` (ROI px), `a_uv vec2`, `a_col vec4` (8 float, stride 32 Б).
  - VBO создаётся лениво (`gen_buffers`), заполняется `buffer_data` (`DYNAMIC_DRAW`),
    размер = `quads * 6 * 8 * 4` Б. Один VBO на все батчи.
  - _Ограничение HD:_ `fc_osd_frame` в замороженном `fc_sitl.h` имеет массивы 30×16;
    сетка HD 53×20 строится геометрически, но ячейки вне 30×16 читаются как пустые.
    Полный HD-буфер — отдельное решение/изменение контракта (T-078+).
- `rr_shutdown`/`rr_init` освобождают/сбрасывают атлас, VBO, состояние (шрифт, палитра,
  layout, enabled, загруженный кадр). `rr_osd_set_font`/`set_mode` требуют инициализации.

### 2. Композитинг в `rr_render_frame` (ADR-033)

- `RR_FLAG_OSD_READABLE` (`1u<<7`) добавлен в `RR_FRAME_FLAGS_KNOWN`; неизвестные биты
  (например, `1u<<8`) по-прежнему → `RR_ERR_INVALID` без GL-вызовов. Без `RR_FLAG_OSD`
  новый бит — no-op (проверено event stream/пиксели).
- Условие отрисовки: `RR_FLAG_OSD` + `desc.osd != NULL` + `rr_osd_set_enabled(1)` +
  загруженный шрифт/атлас + был `rr_osd_upload` (VBO/снимок). Иначе — no-op без
  изменения stats/GL-потока (NO_POST golden сохранены).
- **«Реалистичный» (бит 7 сброшен):** после Pass A (`post_distort`) и до Pass B
  (`post_grade`) OSD рисуется в **FBO post (`color[1]`)** — источник/texture-цель, которую
  сэмплит Pass B; Pass B применяет к OSD свои эффекты (грейд/display/dither, скан-линии
  на HIGH). Уточнение формулировки ADR-033 «в цель прохода B»: рисовать в default
  framebuffer до полноэкранного Pass B бессмысленно (он был бы перезаписан), поэтому
  выбрана общая сцена: OSD → FBO post → Pass B → backbuffer. При `RR_FLAG_NO_POST` —
  после сценовых проходов в scene FBO (без пост-эффектов).
- **«Читаемый» (`RR_FLAG_OSD_READABLE`):** после Pass B в default framebuffer (viewport
  present-области) до `RR_PASS_UI`; при `RR_FLAG_NO_POST` — в scene FBO (viewport кадра)
  до `RR_PASS_UI`. Аналоговые/грейдовые/сканлайновые эффекты к OSD не применяются.
- `rr_capture` (`RR_FLAG_CAPTURE`) читает тот же target, что и раньше (default FBO после
  post, scene FBO при NO_POST), поэтому OSD автоматически попадает в захват согласно
  выбранному размещению (проверено real-GL попиксельно).
- Статистика: OSD добавляет `draw_calls` = число непустых батчей (1..8), `triangles` =
  `2 * глифов`, `batches` = числу батчей; `state_changes` растёт на bind атласа (обычно +1);
  лимит ≤250 draw calls кадра соблюдается (полная SD safe-area сетка 288 глифов = 1 draw
  call, 576 треугольников; synthetic-кадр NO_POST = 4 draw calls). `gpu_ms_osd`/`cpu_ms_osd`
  детерминированно = 0.0f: в детерминированном пути нет wall-clock/GPU timer queries
  (как `cpu_ms`/`gpu_ms`); поля сбрасываются/пишутся в stats-блоке.
- Draw-list (`RR_PASS_UI`):
  - `RR_CMD_GLYPH`: при загруженном атласе рисует глиф `(color >> 8) & 0xFF` в `rect`
    (viewport px) через `osd_glyph` (client arrays, 6 вершин, 1 draw call на команду);
    без атласа — безопасный no-op (как в T-070). Тининг/альфа цветом не применяются
    (палитра OSD), документировано.
  - `RR_CMD_TEXT`: при загруженном атласе каждый non-space UTF-8 codepoint `<=0xFF`
    рендерится глифом атласа (иначе `?`), `cell_w = cell_h*2/3`, батч до 64 ячеек на
    draw call, цвет команды — tint вершины; `\n`/`\r`/пробелы как прежде. Без атласа —
    прежний fallback-прямоугольников T-070 (пиксели/статистика T-070 не изменились).
- GL-состояние после OSD восстанавливается (blend off, depth test/write on, cull back);
  после Pass B/UI атрибуты и VBO перепривязываются существующим кодом.

### 3. Шейдер `osd_glyph` и генератор

- `shaders/src/osd_glyph.glsl`: vertex-стадия и uniform-бюджет (VS 1 vec4, FS 4 vec4 +
  1 sampler, 3 varying) как в research; фрагмент обновлён под T-071 (parity-правка
  документирована в `test_shader_gen.py`, проверки не ослаблены): чтение
  `texture2D(u_atlas, v_uv).a` (GL_ALPHA), три `step()` → код 0..3; канон
  `is_bg = 1-step(0.5,k)`, `is_fg = step(1.5,k)-step(2.5,k)`, иное — `discard`;
  `u_opts.x` меняет местами `u_fg/u_bg` (включая alpha); `u_opts.y=1` — bold-дилатация;
  `a_col` — tint/alpha. `u_ortho` — фиксированная орто 720×576 → clip.
- Число программ/вариантов/блобов не изменилось: **12 / 25 / 50**, 18 bindings;
  `variants.json` не менялся. `shader_manifest.json` — 11 002 Б, SHA-256
  `7948bb4900b806f3c3d213f053cc27a8e2c897a6042aa21c42228721c666787e` (изменился из-за
  текста `osd_glyph.glsl`); детерминизм генератора сохранён.

### 4. Тесты и гейты (локально Windows, Radeon RX550/550 Series, GL 4.6 compatibility)

- `render_retro_core_unit` (mock-GL): добавлен `test_frame_osd_composite` — валидация
  `rr_osd_*` до/после init, текстура 256×512 `GL_ALPHA`/`NEAREST`/`CLAMP`/без мипмапов,
  первые байты атласа (padding 85 и канон `code*85` в строке 7 с offset (2,7)),
  `seq`/VBO rebuild, safe area 80% (cols 3..26/rows 2..13 и HD cols 5..46/rows 2..17),
  раскладка draw calls/triangles/batches по 8 батчам `(font,invert)`, палитра/invert/
  `FC_OSD_FLAG_INVERT`/blink 2 Гц/HD, размещение NO_POST/realistic/readable, no-op
  `RR_FLAG_OSD_READABLE` без `RR_FLAG_OSD`, `desc.osd==NULL`, disabled, детерминизм
  event stream, `rr_capture` NO_POST, UI `RR_CMD_GLYPH`/`RR_CMD_TEXT` через атлас,
  полная safe-area сетка (288 глифов → 1 draw call, ≤250) — **1461 проверка, 0 fail**
  (было 1325; прежние проверки сохранены; тест unknown-flag переведён на бит 8).
- `render_retro_post_gl_test` (real GL, Windows 320×240 synthetic): добавлены 64 проверки —
  NO_POST OSD бит-в-бит, игнорирует analog/lens; попадания канон-декодера в пиксели
  (код 1/3 = сцена, код 0 = фон с alpha blend, код 2 = белый fg); realistic/readable
  различаются под post, readable не зависит от analog в непрозрачной области; readable
  без `RR_FLAG_OSD` — no-op; палитра/invert/`FC_OSD_FLAG_INVERT`/blink; UI GLYPH/TEXT
  через атлас; stats ≤250 и нулевые timing-поля — **106 проверок, 0 fail** (было 42).
- `shader_gen_test` **780/0** (было 769; parity-структурная проверка osd_glyph).
- `render_golden_test` **569/0** (golden/SSIM/пороги не менялись; 23,0 с);
  `render_stress_scene_test` **145/0** (strict `--require-renderer Radeon` — **146/0**,
  3,0 с); `render_retro_ref_unit` PASS (87/0); `mt_gl_smoke_test` PASS.
- Default `ctest -LE slow -j4` — **42/42 PASS** (66,8 с; после вливания `main` T-077
  с `mtool_osd_mcm_test`; до merge было 41/41; своих новых целей CMake нет, расширены
  существующие); `ctest -L slow -j2` — **2/2 PASS**. WASM (`emcc 24.0.0`,
  `cmake/toolchains/emscripten.cmake`): сборка OK, `ctest -LE slow -j4` — **33/33 PASS**
  (`render_retro_core_unit` 802/0, `shader_gen_test` 780/0, `mtool_osd_mcm_test` 52/0).
  `check_deps.py` OK (14 модулей); `check_flags.py` OK (28 файлов, gcc);
  `check_symbols.py --platform windows` OK (8 библиотек, 59 918 инструкций,
  `render_retro` 24 578).

### Ограничения/открытые вопросы T-071

- CPU `rr_ref` OSD не композитит (как и post/UI T-070): NO_POST-паритет и golden
  сохранены, `rr_ref` не менялся; паритет CPU/GL для OSD — при необходимости отдельной
  задачей (T-072 использует GL-путь).
- HD-сетка 53×20 строится, но `fc_osd_frame` (замороженный v1.46 API) хранит только
  30×16 ячеек: HD-контент вне 30×16 пуст (см. выше); `font_rev`/загрузка глифов из
  Configurator (T-078) пока не отслеживается — атлас обновляется только `rr_osd_set_font`.
- `outline_rgba` не применяется; font=2 (контурный) реализован как палитровая инверсия;
  attr bit7 читается как invert толерантно, хотя `fc_sitl.h` требует 0; `RR_CMD_GLYPH`
  не использует `color` кроме индекса глифа; `RR_CMD_TEXT` вне Latin-1 → `?`.
- `cpu_ms_osd`/`gpu_ms_osd` = 0.0f (нет timer queries в детерминированном пути);
  `state_changes`/FPS полного кадра с OSD на реальных уровнях не измерялись.
- На не-Windows `test_rr_post_gl` OSD-секция не выполняется (ранний выход из-за
  1×1 headless pbuffer, как и в T-070); реальный GL-прогон — Windows/Radeon RX550.

## T-078: контракт `font_rev` → `rr_osd_set_font` и обновление атласа

**Состояние (T-078):** интеграция загрузки OSD-шрифтов из Configurator/`fc_sitl`
с рендерером проверена без изменения публичного `render_retro.h`/`include/mt_api/*`
и без изменения самого рендерера: `rr_osd_set_font` уже перестраивает атлас и ставит
`vbo_dirty`, а `rr_osd_upload` перестраивает VBO даже при неизменном `frame->seq`.
Добавлены тесты на смену шрифта при том же `seq`.

**Контракт для хоста (T-075):**
1. Хост хранит последнее значение `font_rev`, увиденное в `fc_osd_get(c)` /
   `out.osd` (поле `fc_osd_frame.font_rev`), и при его изменении (а также при первом
   кадре/после `fc_reset`) получает компактный шрифт `fc_osd_font(c, &size)`
   (`size == FC_OSD_FONT_BYTES == 13824`, 256×54, канон MAX7456) и вызывает
   `rr_osd_set_font(font, size)`.
2. `rr_osd_set_font` декодирует шрифт в атлас 256×512 (`GL_ALPHA`, `NEAREST`,
   `CLAMP_TO_EDGE`), загружает/переиспользует текстуру атласа и выставляет
   `vbo_dirty = 1`.
3. Перед `rr_render_frame` хост вызывает `rr_osd_upload(frame)` (как и раньше).
   При том же `frame->seq` и `vbo_dirty` (после `rr_osd_set_font`, смены режима или
   layout) `rr_osd_upload` перестраивает VBO; при неизменных шрифте/режиме/layout и
   том же `seq` VBO не трогается. Для одной смены шрифта достаточно
   `rr_osd_set_font` + `rr_osd_upload` с тем же `frame`.
4. `font_rev` не входит в `fc_state_hash` (детерминизм R1–R15/M8); MSP-трафик
   `MSP_OSD_CHAR_WRITE` также вне хеша. `rr_osd_set_font` — единственная точка
   обновления атласа; отдельного API для `font_rev` в `render_retro.h` нет.

**Тесты (T-078):**
- `tests/unit/test_rr_core.c` (`render_retro_core_unit`, mock-GL, **1470 проверок**):
  смена шрифта при том же `seq` 21 — `rr_osd_set_font` переиспользует ту же текстуру
  атласа и обновляет её текселы (`row7_sample`), повторный `rr_osd_upload` с тем же
  `seq` перестраивает VBO (`EV_BUFFER_DATA`), кадр рисуется обновлённым атласом
  (`draw_calls/triangles/batches`, привязка атласа).
- `tests/unit/test_rr_post_gl.c` (`render_retro_post_gl_test`, real GL, **116
  проверок**): при том же `ofr.seq=3` после `rr_osd_set_font` с глифом 3 «всё белое»
  пиксели кадра меняются (ранее прозрачный пиксель становится белым foreground),
  результат детерминирован; после восстановления шрифта прежние проверки блинка
  сохранены.
- Регрессия: `render_golden_test` **569/0**, `render_retro_post_gl_test` 116/0,
  `render_retro_core_unit` 1470/0, `render_retro_shader_unit` PASS; default
  `ctest -LE slow -j4` 43/43 (новый `mtool_upload_osd_font_test`), slow 2/2.

**Ограничения:** HD-сетка 53×20 по-прежнему ограничена замороженным
`fc_osd_frame` 30×16; `rr_ref` OSD не композитит (как T-071); `outline_rgba` не
применяется.

## T-072: генератор тестовых PNG — аналог, SNR, OSD и помехи (Stage 4, Dev-D/H)

**Ветка:** `task/T-072-test-frames-png` (от `main` `2d163f1`).
**Файлы:** `tools/mt_test_frames.c` (новый CLI), `tests/tooling/test_test_frames.py`
(новый ctest `mt_test_frames_test`, 259 проверок / 260 в strict-режиме),
`CMakeLists.txt` (цель `mt_test_frames` в `if(NOT EMSCRIPTEN)` и регистрация
теста рядом с `mt_gl_smoke_test`), `docs/handoff/render_retro.md`,
`docs/perf/render_retro.md`. `include/mt_api/*`, `src/`, `shaders/`, `research/`,
`docs/STATUS.md`, `docs/ORCHESTRATOR_LOG.md` не менялись; `rr_ref`/`mt_ref_render`
не задействованы.

### 1. Инструмент `mt_test_frames`

Реальный GL-путь `render_retro` (как `mt_gl_smoke`): скрытое окно `mt_platform`
с внешним размером `W+80 × H+80` (клиентская область ≥ `W×H` для
capture-after-post), `mt_gl_create` (GL 2.1), `rr_gl_api_load`,
`rr__core_bind_gl`, `rr_init` (GLSL 120, `RR_QUALITY_MEDIUM`, `internal_scale_pct
= 100`), `rr_level_load`/`rr_upload_level`, `rr_render_frame` с
`RR_FLAG_CAPTURE` (пост A/B всегда включены; OSD — `RR_FLAG_OSD`, режим
«читаемый» — `+ RR_FLAG_OSD_READABLE`), `rr_capture` (RGBA8). CPU `rr_ref`
post/OSD не умеет (T-070/T-071) и не используется. Ссылки: `render_retro`,
`mt_platform`, `rr_ref` (только `rr_ref_hash`), `camera` (линк/аналог/профили),
`core_math`, `mt_deterministic`; шрифт `fc_osd_font_data.c` компилируется в
таргет инструмента (без линковки `fc_sitl`, 13 824 Б).

Камеры — встроенная таблица из `tests/fixtures/rr_ref/level_render_cameras.json`
(14 ракурсов: 7 `race_ring` + 7 `bando`, спека `x,y,z,yaw,pitch[,fov]`, fov по
умолчанию 120°). Уровни — `<level-dir>/levels/<level>/<level>.mtlvl`
(`--level-dir`, по умолчанию текущий каталог). `--list-cameras` печатает таблицу
без GL (`CAMERAS total=14`, строки `LEVEL ...` / `CAMERA <level> <name> <spec>`).

```text
mt_test_frames --out <dir> [--level race_ring|bando|all] [--camera <name|all>]
  [--level-dir <repo-root>] [--width W] [--height H]        # 640x360 default; 1920x1080 ok
  [--profile clean|low|medium|high] [--analog] [--snr <dB>] # -150..100; -130 = full snow
  [--noise-seed <0..1>] [--frame-index <N>]
  [--osd|--no-osd] [--osd-readable]
  [--camera-profile P1|P2|P3|P3_169|P4|P4_169|P5|none]     # default P1
  [--report <file.json>] [--force] [--list-cameras] [--help]
```

- **Имена файлов:** `<out>/<level>__<camera>__<camprof>_<profile>[_snrN][_osd|
  _osd_readable|_noosd][_f<N>][_ns<seed>].png`, например
  `race_ring__start_spawn__P1_medium_snr18_osd.png`. Предсказуемо и уникально
  для уровня/камеры/варианта.
- **PNG:** собственный stdlib-энкодер (zlib stored blocks + CRC32/Adler32; как в
  `mt_gl_smoke`/`mt_ref_render`), 8-bit RGB, filter 0, только `IHDR/IDAT/IEND`,
  без `tIME`/текстовых чанков; запись атомарная (`*.tmp` + `rename`). Хэши:
  `rr_hash` (`rr_ref_hash` по RGBA) и `png_fnv1a64` (FNV-1a64 файла) в stdout и
  отчёте.
- **Коды возврата:** `0` успех; `1` аргументы/формат/рендер (`MT-E-ARG`,
  `MT-E-FORMAT`, `MT-E-RENDER`, `MT-E-INTERNAL`); `2` нет GL 2.1
  (`MT-E-GL-UNAVAILABLE`, тест → SKIP 77); `3` IO (`MT-E-IO-NOTFOUND`,
  `MT-E-IO-EXISTS` без `--force`, `MT-E-IO-WRITE`); `4` внутренняя.
  Предпроверка существующих PNG/отчёта и наличия `.mtlvl` идёт до создания
  окна/GL; выходной каталог создаётся после `rr_init` (рекурсивно).
- **`--report`:** детерминированный JSON (LF, без timestamp/абсолютных путей):
  `format_version=1`, `tool`, `width/height`, `profile`, `snr_db`, `osd`,
  `osd_readable`, `camera_profile`, `frame_index`, `time_s=1.0`,
  `analog_source`, `frames[]` (`level/camera/spec/file/width/height/bytes/
  rr_ref_hash/png_fnv1a64/noise_seed/analog{...flags}`). Два прогона побайтово
  равны.

### 2. Аналог/SNR (детерминированно через `camera.h`)

- `--profile clean` (по умолчанию) → `mt_analog_clean` (все эффекты 0,
  `flags=0`, `saturation=1`, `agc_gain=1`).
- `--analog` → `profile=medium`, `snr=28 дБ` (если `--profile` не задан явно);
  `--snr <dB>` тоже включает analog (profile `medium`), если `--profile` не
  задан; явный `--profile clean` главнее. `--profile low/medium/high` маскирует
  `analog.flags` маской `mt_post_feature_mask(MT_POST_LOW/MEDIUM/HIGH)`.
- Построение: `mt_link_eval` с фиксированным `mt_link_desc` (5800 МГц, 27 дБм,
  2/2 dBi, cable 0.5, NF 4, BW 8 МГц, multipath 0) между точкой спавна уровня
  (SPWN, kind 0; OQ-1: пилот = спавн) и той же точкой (distance 0), `sim_time_s=0`;
  затем `link.snr_db = --snr` (флаг `MT_LINKF_OVER_RANGE` по порогу 6 дБ);
  `mt_analog_defaults` + `mt_analog_from_link` с фиксированными
  caller-owned `agc_state=1.0`, `freeze_state=0.0`, `dt_s=1/60` → полностью
  детерминировано для статичного кадра.
- `noise_seed` — детерминированный 24-битный хэш от (`level`, `camera`, биты
  `snr`, `frame-index`, `profile`) в `[0,1)`; `--noise-seed` (0..1) переопределяет
  его явно. `time_s` в кадре фиксирован `=1.0`, `time_of_day=12.0`,
  `states=NULL/state_count=0`, `alpha=0`. Никаких wall-clock/`rand()`/`getenv()` в
  кадре.
- Проверенные крайние SNR (см. тест и отчёт): `40 дБ` — `noise=snow=chroma=
  ringing=ghost=sync=tear=0`, `saturation=1`, флаги без
  NOISE/SNOW/CHROMA/RINGING/SYNC/GHOST/FREEZE (константы аналогового вида
  `CA 0.8 px`, `dirt 0.2`, `vignette 0.35`, `interlace 0.25` остаются по
  контракту `camera.h`/T-069 и ограничиваются маской профиля: `low` при 18 дБ
  оставляет NOISE|VIGNETTE); `18 дБ` — `noise=0.8`, `chroma=1.0`,
  `ringing=0.79`, `sync=0.5714`, `saturation=0.15`, снега нет; `-130 дБ` —
  `noise=1`, `snow=1`, `sync=1`, флаги NOISE|SNOW|SYNC|…, кадр — яркий «снег»
  (mean≈103, std≈58, unique>100, не чёрный и не вырожденный).

### 3. OSD (T-077 шрифт, T-071 композит)

- Включён по умолчанию (`--osd`), `--no-osd` не загружает шрифт/не вызывает
  `rr_osd_upload` и не выставляет `RR_FLAG_OSD`/`osd`-указатель.
- При `--osd`: `rr_osd_set_font(fc_osd_font_builtin, 13824)` +
  `rr_osd_set_mode(RR_OSD_SD)` + `rr_osd_set_layout(0,0,24,36)` +
  палитра канона (`fg #F2F5FA`, `bg #0B0E14` α 0.9, `outline` резерв) +
  `rr_osd_set_enabled(1)`; перед каждым кадром `rr_osd_upload(&frame)` с
  инкрементным `seq`.
- Кадр `fc_osd_frame` 30×16, `mode=MAX7456`, `blink_phase=0`, `flags=0`: в
  80 % safe area (строки 2..13, колонки 3..26) — `AIR` (attr
  `FC_OSD_ATTR_BLINK|font=1` — жирный банк, blink-фаза 0 = видим), `22.2V`,
  `00:23`, `RSSI 99`, имя камеры (верхний регистр, строка 12) и
  `T-072 <LEVEL> SNR <n>` (строка 13). ASCII из встроенного шрифта T-077.
- Режимы: по умолчанию «реалистичный» (OSD после post A в FBO post → проходит
  post B); `--osd-readable` — `RR_FLAG_OSD_READABLE` (OSD после post B в
  default framebuffer, без эффектов B). В PNG: OSD on/off различаются только в
  safe area (bbox ≈ x 64..532, y 45..314 при 640×360; 23 396 px), realistic vs
  readable различаются в области OSD (997 px при medium/18 дБ).

### 4. Камера/профиль

- `rr_camera` строится из спеки камеры как в `mt_gl_smoke` (view/proj,
  `fov_deg` из спеки, near 0.05, far 400, `cam_tilt_deg=0`).
- `--camera-profile` (по умолчанию **P1**, Caddx Ratel 2) берёт из
  `camera_profiles.h` только `lens_k1/k2` (P1: −0.015/0.004; `P3_169`/`P4_169` —
  16:9-варианты; `none`/`neutral` → 0/0). FOV всегда остаётся из спеки
  камеры, чтобы 14 ракурсов совпадали с фикстурой; профиль пишется в отчёт и
  имя файла (`P1`, …).

### 5. Тесты и гейты (локально Windows GCC 16.2.0, Radeon RX550, GL 4.6.0)

- `tests/tooling/test_test_frames.py` (**259 проверок, 0 fail**, ~8,9–11,8 с;
  strict `--require-renderer Radeon` — **260/0**): `--help`/`--list-cameras`
  (14 камер = фикстура), 21 негативный CLI/IO-кейс до GL, первый рендер с
  GL_VENDOR/RENDERER/VERSION/GLSL и `GL_VERSION≥2.1`, PNG-структура
  (`IHDR/IDAT/IEND`, без текста), stdout FRAME/OK и согласованность
  `--report` (включая analog-параметры), побайтовый детерминизм PNG+JSON,
  OSD on/off (bbox в safe area), clean vs SNR 18, `--profile low` маска,
  `--analog` дефолты, SNR 40/18/−130 (аналоговые пороги, статистика «снега»,
  попарная различимость), `--noise-seed`, readable vs realistic, 1920×1080,
  `--level all` (2 уровня/2 файла), защита от перезаписи (exit 3 / `--force`),
  отсутствие `*.tmp`. Без GL (exit 2) тест возвращает 77 (SKIP); при
  `MT_GL_REQUIRE_RENDERER`/`--require-renderer` SKIP запрещён и проверяется
  подстрока рендерера.
- `ctest -LE slow -j4` (default cleanroom): **44/44 PASS** (72,8 с; было 43/43,
  добавлен `mt_test_frames_test`); stub: цель и тест — **259/0**;
  `ctest -L slow -j2`: **2/2 PASS** (45,4 с); `render_golden_test` **569/0**
  (golden/SSIM не менялись); `render_stress_scene_test` **PASS**;
  `check_deps.py` OK (14 модулей); `check_flags.py` OK (29 файлов, gcc —
  включает `fc_osd_font_data.c` в таргете инструмента); `check_symbols.py`
  OK (8 библиотек, 59 918 инструкций, windows).
- Демо-прогон (реальный GL): 640×360 — 691 678 Б, `draw_calls=23/triangles=
  6340` (clean+OSD); 1920×1080 (bando) — 6 222 418 Б, `draw_calls=60/
  triangles=12 474` (medium/SNR 22+OSD); `--level all --camera start_spawn`
  рендерит `race_ring` и `bando` двумя файлами.

### 6. Ограничения и открытые вопросы T-072

- Полный кадр с постом читается из default framebuffer: на Windows скрытое окно
  берётся с запасом `+80 px` по каждой стороне; на не-Windows headless pbuffer
  `mt_platform` — 1×1, поэтому `rr_capture` после поста там не работает (та же
  причина, что в `test_rr_post_gl`); инструмент/тест в таком окружении не
  заявляют успех — тест SKIP 77 только при exit 2 (нет GL).
- Времена в `docs/perf/render_retro.md` §24 — end-to-end CLI (загрузка уровня,
  upload, рендер, capture, PNG/отчёт), а не GPU-only бюджет игрового цикла;
  отдельный замер `rr_render_frame` с постом/OSD в цикле — на T-075 (окно/`mt_app`).
- Пиксельные golden не хранятся (различия GL-драйверов в младших битах);
  проверяются детерминизм в пределах платформы, структурные/пороговые свойства и
  платформо-независимые analog-параметры в отчёте.
- OSD — SD 30×16; HD 53×20 ограничен замороженным `fc_osd_frame` (как T-071).
  `rr_osd_set_palette`/`invert`/`blink` задействованы детерминированно
  (blink_phase=0). Связь с T-075: хост окна может использовать те же кадры
  (`--report`/PNG) как эталонные для OSD-композита и аналогового канала при
  подключении ввода/меню; `mt_test_frames` — CLI-стенд, не часть `mt_app`.
- `--snr` в статичном кадре задаётся явно (OQ-1: позиция пилота = спавн);
  реальный расчёт SNR по дистанции/окклюзии — задача интеграции (T-075).

## T-081: 3-проходный пайплайн оптика → OSD → VTX → грейд/display (Stage 4, Dev-D, ADR-035)

**Ветка:** `task/T-081-osd-vtx-three-pass` (от `main` `318b459`, `RR_API_VERSION 0x0240` v0.6;
`include/mt_api/*` не менялись).
**Файлы:** `src/render/rr_core.c`, `src/render/rr_shader.h` (комментарии), `shaders/src/post_optics.glsl`
(новый), `shaders/src/post_vtx.glsl` (новый), `shaders/src/post_distort.glsl` (удалён — разделён),
`shaders/variants.json`, `shaders/README.md`, `tools/shader_gen.py` (define-бит
`RR_POST_VTX_CLEAN = 1<<11`), `tools/mt_test_frames.c` (комментарии/help), `tests/unit/test_rr_core.c`,
`tests/unit/test_rr_post_gl.c`, `tests/unit/test_rr_shader.c` (счётчики каталога 13/27/54),
`tests/tooling/test_shader_gen.py`, `tests/tooling/test_test_frames.py`, `docs/handoff/render_retro.md`,
`docs/perf/render_retro.md`. `research/`, `include/mt_api/`, `docs/STATUS.md`, `docs/ORCHESTRATOR_LOG.md`,
зоны T-080/T-082 и `rr_ref` не менялись; motion blur/rolling shutter (T-083) не реализованы
(`motion_x/motion_y/roll_shear/roll_shift_y` игнорируются, как и раньше).

### 1. Три полноэкранных прохода (`rr_render_frame`, при сброшенном `RR_FLAG_NO_POST`)

| Проход | Программа (вариант) | Чтение → запись | Что применяется |
|---|---|---|---|
| Pass 1 | `post_optics` (`base`/`no_ca` для LOW) | scene `color[0]` → FBO `post` (postA, `color[1]`) | радиальная дисторсия по LUT `lens_k1/lens_k2` (256×1), CA (`MT_POSTF_CA`/`chroma_shift_px`; `no_ca` для LOW), линзовая виньетка (`LOW 0`, `MEDIUM 0.20`, `HIGH 0.30`), border falloff |
| OSD «реалистичный» | `osd_glyph` | в FBO postA после Pass 1 и до Pass 2 | не искажается оптикой; получает Pass 2 (VTX) и Pass 3 (grade/display) |
| Pass 2 | `post_vtx` (`base`; `clean` при `analog == NULL`/clean) | postA `color[1]` → FBO postB (`g_post_tex_b`) | только аналоговый канал: `noise`, `snow`, `chroma_bleed`, `ringing`, `ghost`, `sync_jitter`, `tear`, `roll_lines_s`, `dirt`, `agc_gain`, `interlace`, `saturation`, аналоговая `vignette`. `clean` (`RR_POST_VTX_CLEAN`) — идентичная копия; снег/шум покрывают OSD вплоть до полного перекрытия при SNR −130 дБ |
| Pass 3 | `post_grade` (`base` для HIGH, `no_scan` иначе) | postB `g_post_tex_b` → default framebuffer (presented rect) | lift/gamma/gain (нейтрально), скан-линии только HIGH, dither 8×8 Bayer; `u_osd_params=0` (OSD в grade не композитится) |
| OSD «читаемый» | `osd_glyph` (`RR_FLAG_OSD_READABLE`) | после Pass 3 в default framebuffer (при `RR_FLAG_NO_POST` — в scene FBO) до `RR_PASS_UI` | чистый overlay: не получает ни оптику, ни VTX, ни grade/скан-линии |

- **Ресурсы/FBO:** postA — существующий `g_rt.fbo.post`/`tex.color[1]`; postB — ленивый
  `g_post_fbo_b`/`g_post_tex_b` (RGBA8 размера RT, LINEAR/CLAMP), создаётся при первом кадре с
  постом в `post_ensure_target_b`, пересоздаётся при `rr_resize`/`rr_set_quality` (`replace_rt`
  вызывает `destroy_post_target_b`), удаляется в `rr_shutdown` (`destroy_post_resources`).
  LUT/dither/белая 1×1 — как T-070. Аллокаций в кадре нет.
- **`RR_FLAG_NO_POST`:** все три прохода (и создание post-ресурсов/программ) обходятся
  бит-в-бит как в T-070; OSD (оба режима) рисуется в scene FBO до UI; `render_golden_test`
  569/0 и `render_stress_scene_test` 145/0 (strict 146/0) не менялись.
- **Capture:** после post `rr_capture` читает default framebuffer (presented rect) как раньше,
  при NO_POST — scene FBO; OSD попадает в capture по своему размещению.
- **Статистика:** post-кадр = 3 fullscreen draw calls (6 draw calls/32 треугольника/6 batches
  на synthetic-сцене против 3 scene), `state_changes` 13 (было 12: Pass 2 добавляет bind postA
  на unit 0, Pass 3 — bind postB/white/dither); `gpu_ms_*`/`cpu_ms_*` остаются 0.0f
  (детерминированный путь без timer queries/wall-clock). `vram_estimate_kb` по-прежнему
  оценивает базовый RT (2×RGBA8+D16 = 10 Б/пиксель; ленивый postB +4 Б/пиксель в арифметическую
  оценку не входит — это же значение зафиксировано golden stress-тестом; см. perf §25).
- **Отличия от ADR-033/T-070:** раньше «реалистичный» OSD рисовался после единственного
  прохода `post_distort` и получал только grade/display; по ADR-035 он перенесён в postA
  между оптикой и VTX и получает шум/снег/синхру/chroma/ringing/ghost (но не дисторсию линзы).
  `post_distort` (оптика+аналог в одном шейдере) разделён на `post_optics` и `post_vtx`;
  `post_grade` сохранил роль прохода 3 и теперь сэмплит postB. «Читаемый» режим не изменился
  по смыслу (после Pass 3, чистый overlay).

### 2. Шейдеры и генератор

- `shaders/src/post_optics.glsl`: vertex-стадия и fragment-оптика совпадают с research
  `post_distort.glsl` после документированных T-081 правок (`#ifdef RR_NO_CA` и `clamp(c0)`
  на выходе); аналоговых токенов нет. `shaders/src/post_vtx.glsl`: vertex-стадия та же,
  fragment — документированный аналоговый канал T-070 (без LUT/линзы/CA/линзовой виньетки),
  плюс вариант `clean` (`RR_POST_VTX_CLEAN` — нейтральная копия). `post_grade.glsl` не менялся.
- `variants.json`/`shader_gen.py`: программ **13**, вариантов **27**, блобов/заголовков **54**
  (было 12/25/50); material bindings — 18; добавлен define-бит `RR_POST_VTX_CLEAN` (1<<11).
  `post_optics`: `base`/`no_ca`; `post_vtx`: `base`/`clean`; `used_by` — `RR_POST_1/2/3`.
  Генератор детерминирован (два прогона байт-в-байт): 54 заголовка суммарно 765 992 Б,
  `shader_manifest.json` 11 841 Б (SHA-256
  `e24cd59be2411596fbbd3b81805bcb20573ff22c9eee5203330c966a425e53b5`), `shader_catalog.h/.c` —
  3 688 / 17 595 Б.
- `test_shader_gen.py` (**878/0**, было 780): честная parity-проверка T-081 — `post_optics`
  фрагмент после обратной подстановки `RR_NO_CA`/`clamp` равен research-фрагменту
  `post_distort` (T-079 нормализация mojibake сохранена), `post_vtx` проверяется по полному
  набору аналоговых веток/токенов и отсутствию оптических; `osd_glyph`/`world_lightmap`/
  `alpha_test` проверки не ослаблены; счётчики 13/27/54 обновлены.

### 3. Тесты и гейты (локально Windows GCC 16.2.0 Release/Ninja, Radeon RX550/550 Series, GL 4.6.0)

- `render_retro_core_unit` (mock-GL): **1477/0** (было 1461) — 3 fullscreen-прохода
  (`draw_calls=6`, `triangles=32`, `batches=6`, `state_changes=13`), порядок и цели
  `scene → postA → postB → default`, создание postB (gen_textures×2, tex_image2d×4,
  gen_framebuffers×1, tex×10, programs×6: optics/base, vtx/clean, grade/no_scan),
  NO_POST без пост-вызовов/ресурсов, «реалистичный» OSD в том же FBO, что оптика, между
  Pass 1 и Pass 2, «читаемый» — после Pass 3 в default FBO, `analog == NULL` и clean analog
  дают одинаковый GL-поток через `post_vtx/clean`, аналоговый кадр лениво компилирует
  `post_vtx/base` (programs 7); `rr_shutdown` освобождает postB.
- `render_retro_post_gl_test` (real GL, 320×240 synthetic): **133/0** (было 116) — 3 прохода
  по stats, оптика не искажает «реалистичный» OSD (bbox/покрытие белого глифа совпадает с
  чистым readable при `lens_k1=0.35,k2=0.12`), сильный VTX (`noise=1,snow=1`) покрывает
  «реалистичный» OSD (0 чистых fg-пикселей, среднее отклонение >20), «читаемый» остаётся
  чистым (36/36 fg-пикселей, mean ≤1), readable vs realistic различаются; NO_POST бит-в-бит
  и прежние проверки сохранены.
- `render_retro_shader_unit`: **1746/0** (каталог 13/27/54, варианты `post_optics/no_ca`,
  `post_vtx/clean`).
- `mt_test_frames_test`: **280/0** (было 259; strict 281/0): при SNR −130 «реалистичный» OSD
  полностью перекрыт снегом (PNG совпадает с `--no-osd` побайтово), `--osd-readable` сохраняет
  чистые fg-пиксели (>3000) и отличается от no-osd только в safe area, readable/realistic
  различаются; прежние проверки OSD/SNR/порогов не ослаблены. `--osd-readable` vs `--osd`
  различаются на всех режимах (clean/medium/18 дБ/−130 дБ).
- `shader_gen_test` **878/0**; `render_golden_test` **569/0** (golden/SSIM/пороги не менялись);
  `render_stress_scene_test` **145/0** (strict `--require-renderer Radeon` — **146/0**);
  default `ctest -LE slow -j4` — **45/45 PASS** (71,6 с); `ctest -L slow -j2` — **2/2 PASS**
  (49,3 с); `check_deps.py` OK (14 модулей), `check_flags.py` OK (29 файлов, gcc),
  `check_symbols.py --platform windows` OK (8 библиотек, 60 004 инструкции, `render_retro`
  24 664).

### 4. Ограничения/открытые вопросы T-081

- `MT_POSTF_MOTION_BLUR/ROLLING_SHUT/FREEZE` не реализованы (T-083/отдельное решение);
  поля `motion_x/motion_y/roll_shear/roll_shift_y` в `rr_frame_desc` игнорируются.
- CPU `rr_ref` пост/OSD не реализует (как T-070/T-071); NO_POST golden/SSIM сохранены.
- `vram_estimate_kb` не включает ленивый full-res postB (+4 Б/пиксель: 900 КиБ при 640×360,
  3 600 КиБ при 1280×720, 7,9 МиБ при 1920×1080); оценка оставлена прежней, чтобы не менять
  golden stress-теста. При необходимости учесть — отдельным решением с обновлением golden.
- На не-Windows headless pbuffer (1×1) capture-after-post по-прежнему не проверяется;
  реальный GL-прогон — Windows/Radeon RX550.
- Производительность 3 проходов измерена на RX550 (см. perf §25): 1280×720 clean 0,55 мс
  (1815 FPS), analog 1,08 мс (927 FPS) на synthetic-сцене; целевой класс 8600 GT не измерялся,
  полный бюджет игры — на T-075.

## T-083: motion blur и rolling shutter (Stage 4, Module Owner render_retro, ADR-036)

**Ветка:** `task/T-083-motion-blur-rolling-shutter` (от `main` `ed6f531`, `RR_API_VERSION 0x0240` v0.6;
`include/mt_api/*` не менялись — поля `motion_x/motion_y/roll_shear/roll_shift_y` уже в конце
`rr_frame_desc`).
**Файлы:** `src/render/rr_core.c`, `src/render/rr_shader.h`, `src/render/rr_shader.c`,
`shaders/src/world_lightmap.glsl`, `shaders/src/prop_vertexlit.glsl`, `shaders/src/alpha_test.glsl`,
`shaders/src/sprite_gate.glsl`, `shaders/src/particle.glsl`, `shaders/src/decal.glsl`,
`shaders/src/post_optics.glsl`, `shaders/variants.json`, `shaders/README.md`,
`tools/shader_gen.py` (define-бит `RR_MOTION = 1<<12`), `tools/mt_test_frames.c`,
`tests/unit/test_rr_core.c`, `tests/unit/test_rr_post_gl.c`, `tests/unit/test_rr_shader.c`,
`tests/tooling/test_shader_gen.py`, `tests/tooling/test_test_frames.py`,
`docs/handoff/render_retro.md`, `docs/perf/render_retro.md`. `research/`, `include/mt_api/`,
`docs/STATUS.md`, `docs/ORCHESTRATOR_LOG.md`, `src/app/`, `src/fc_sitl/`, `presets/` и
`src/render/ref/` не менялись; `MT_POSTF_FREEZE` не реализовывался (PO не выбрал).

### 1. Контракт и валидация

- Поля `rr_frame_desc.motion_x/motion_y/roll_shear/roll_shift_y` (append-only v0.6, ADR-036)
  читаются `rr_render_frame`; `struct_size`/раскладка не меняются.
- `frame_validate`: все четыре поля проверяются на конечность (`core_f32_finite`) всегда
  (независимо от флагов/`analog`/`NO_POST`); NaN/Inf → `RR_ERR_INVALID` с текстом
  `motion/rolling shutter parameters are non-finite` до любых GL-вызовов.
- При формировании uniform значения мягко клампятся в `[-1, 1]` (`frame_clamp_unit`):
  NDC-вектор motion и коэффициенты roll. Нулевые поля, `analog == NULL`, сброшенные флаги
  и `RR_FLAG_NO_POST` не меняют GL-поток и пиксели относительно T-081 (golden/SSIM не менялись).

### 2. Rolling shutter (`MT_POSTF_ROLLING_SHUT`, бит 12)

- Активен при `analog != NULL`, установленном флаге, ненулевом `(roll_shear, roll_shift_y)` и
  сброшенном `RR_FLAG_NO_POST`.
- Применяется **в вершинных шейдерах сцены** (`world_lightmap`, `prop_vertexlit`, `alpha_test`,
  `sprite_gate`, `particle`, `decal` — все проходы геометрии/пропсов/прозрачных) до Pass 1:
  `clip.x += u_roll.x * clip.y; clip.y += u_roll.y * clip.w;` — алгебраически то же, что
  `ndc.x += roll_shear * ndc.y; ndc.y += roll_shift_y` (CLIP-эквивалент без деления на `w`,
  2 multiply-add на вершину; канон `camera_shaders.md` §6). Uniform `u_roll = (shear, shift, 0, 0)`
  (1 vec4 в VS этих 6 программ; бюджет VS +1 vec4).
- **OSD** (рисуется в screen-space после Pass 1) и **UI** (`ui_quad`/`osd_glyph`/`debug_line`)
  не искажаются; **sky** (fullscreen-квад фона, `sky.glsl`) не шерится — фон на бесконечности,
  промах фона не влияет на геометрию уровня/пропсов.
- Upload-кэш `g_roll_cache` (до 16 программ в `rr_core.c`, сбрасывается в `rr_init`/`rr_shutdown`):
  при неактивном roll `u_roll` не загружается вообще, если ранее не был ненулевым; после
  активного кадра один раз загружается `(0,0,0,0)` (в т.ч. на первом NO_POST-кадре), чтобы не
  осталось «залипшего» shear. Поэтому серия кадров с нулями даёт прежний event stream, а
  переход active → inactive корректен и детерминирован.

### 3. Motion blur (`MT_POSTF_MOTION_BLUR`, бит 11)

- Активен при `analog != NULL`, установленном флаге, ненулевом `(motion_x, motion_y)` и
  сброшенном `RR_FLAG_NO_POST`; применяется **в Pass 1 `post_optics`** до вжигания OSD.
- В `post_optics` добавлены варианты `motion` (`RR_MOTION`) для MEDIUM/HIGH и
  `no_ca_motion` (`RR_NO_CA`+`RR_MOTION`) для LOW; неактивный путь использует прежние
  `base`/`no_ca` без uniform-вызова `u_motion` (GL-поток T-081 бит-в-бит).
- Шейдер: `uniform vec4 u_motion` (xy — NDC-вектор за экспозицию); константный цикл 4 тапа
  `t = i/3.0 - 0.5` (`-0.5, -1/6, 1/6, 0.5`), смещение сэмпла
  `muv = u_motion.xy * 0.5` (NDC [-1,1] → UV [0,1] по обеим осям; `+Y NDC` соответствует
  `+V` scene-FBO), `acc += texture2D(u_scene, uv + muv * t).rgb`, без `textureLod`;
  `c0 = mix(c0, acc * 0.25, clamp(length(u_motion.xy) * 80.0, 0.0, 0.7))` (канон §6).
  Тапы идут после линзовой дисторсии/CA и до виньетки; OSD вжигается после Pass 1 и остаётся
  резким. Стоимость: +4 чтения scene-текстуры на пиксель (FS tex 4→8 у motion-варианта с CA;
  для `no_ca_motion` 2→6), 1 дополнительный vec4 uniform (FS vec4 2→3), ALU ~+16.
- Тест real-GL подтверждает направленность: motion по X сильнее снижает горизонтальные
  перепады, по Y — вертикальные; OSD bbox/белый глиф не меняются под motion+roll.

### 4. `mt_test_frames`

- CLI: `--motion-x <N>`, `--motion-y <N>`, `--roll-shear <N>`, `--roll-shift-y <N>` —
  конечные числа в `[-1, 1]` (иначе `MT-E-ARG`); значения пишутся в `rr_frame_desc`, при
  ненулевых значениях в `analog.flags` добавляются соответствующие `MT_POSTF_MOTION_BLUR`/
  `MT_POSTF_ROLLING_SHUT` (в т.ч. для `--profile clean`/LOW/MEDIUM). `--help` обновлён.
- Имя файла при заданных/ненулевых параметрах получает суффиксы `_mx<N>_my<N>` и/или
  `_rs<N>_ry<N>` (точка → `p`, напр. `_mx0p2_my0`); отчёт `--report` содержит
  `motion_x/motion_y/roll_shear/roll_shift_y` (6 знаков), `analog.flags` — фактические биты.
  Без новых флагов имена/отчёт/пиксели прежние.

### 5. Шейдеры и генератор

- `variants.json`/`shader_gen.py`/`shaders/README.md`: `post_optics` имеет 4 варианта
  (`base`, `no_ca`, `motion`, `no_ca_motion`); программ **13**, вариантов **29**, блобов/заголовков
  **58** (было 13/27/54); material bindings 18; добавлен define-бит `RR_MOTION = 1<<12`;
  `fs_tex`/`fs_alu`/`fs_uniform_vec4` обновлены; у 6 scene-программ `vs_uniform_vec4` +1
  (`u_roll`) и `vs_alu` +2. Генератор детерминирован: 58 заголовков 878 474 Б,
  `shader_manifest.json` 12 787 Б (SHA-256
  `dc5ef3e7247992f04cf3d904aceda939be7347005efe5c2346de132489808015`), `shader_catalog.h/.c` —
  3 729 / 18 802 Б.
- `test_shader_gen.py`: parity-правки T-083 для `post_optics` (обратная подстановка
  `#ifdef RR_MOTION`/4 тапа), `world_lightmap`/`alpha_test` (обратная подстановка `u_roll`/
  clip-преобразования и строк бюджета); проверки наличия `u_roll`/clip в 6 scene-исходниках
  и отсутствия в sky/osd/ui/debug; счётчики 13/29/58 обновлены — **966/0**.

### 6. Тесты и гейты (Windows GCC 16.2.0 Release/Ninja, Radeon RX550/550 Series, GL 4.6.0)

- `render_retro_core_unit`: **1549/0** (было 1477) — валидация NaN/Inf `motion_x/motion_y/
  roll_shear/roll_shift_y` без GL-вызовов; нули/`analog == NULL`/флаг 0/нулевой вектор → прежний
  event stream/stats; motion-вариант компилируется лениво (7 программ), shader source содержит
  4 тапа (`muv = u_motion`), `u_motion` clamp `[-1,1]`; `u_roll` уходит в scene-шейдеры,
  clamp `[-1,1]`, не переотправляется при том же значении, очищается нулём при deactivate;
  NO_POST игнорирует оба эффекта (event stream/статистика 3/26/3/7 совпадают).
- `render_retro_post_gl_test`: **173/0** (было 133) — motion X/Y меняют пиксели и снижают
  перепады вдоль/поперёк (направленность), детерминизм; rolling shear/vertical shift меняют
  геометрию; OSD (realistic поверх Pass 1) сохраняет bbox/белый глиф/регион под motion+roll;
  флаги с нулями, `analog == NULL`, флаг 0 и NO_POST — бит-в-бит как раньше.
- `render_retro_shader_unit`: **1856/0** (каталог 13/29/58, варианты `post_optics/motion`,
  `post_optics/no_ca_motion`, имена `u_roll`/`u_motion`).
- `mt_test_frames_test`: **325/0** (было 280; strict с `--require-renderer Radeon` — 326/0) —
  motion/roll меняют `rr_hash`/PNG, имена файлов и отчёт отражают параметры/flags, нули не
  меняют кадр, детерминизм PNG/отчёта между двумя прогонами, негативные кейсы диапазона/NaN.
- `shader_gen_test` **966/0**; `render_golden_test` **569/0**; `render_stress_scene_test`
  **145/0** (strict 146/0); default `ctest -LE slow -j4` — **46/46 PASS**; `ctest -L slow -j2`
  — **2/2 PASS**; `check_deps.py` OK (14 модулей); `check_flags.py` OK (30 файлов, gcc);
  `check_symbols.py --platform windows` OK (9 библиотек, 62 181 инструкция, `render_retro`
  24 981); `python scripts/check_mojibake.py` OK (538 файлов).

### 7. Ограничения и открытые вопросы T-083

- `MT_POSTF_FREEZE` не реализуется (вне объёма, решение PO); бит игнорируется.
- CPU `rr_ref` motion blur/rolling shutter не реализует (NO_POST-паритет/golden сохранены).
- Motion blur — глобальный экранный сдвиг без velocity buffer/параллакса (осознанное упрощение
  канона §6); порог/сила смаза — формула `clamp(length(u_motion)*80, 0, 0.7)` без калибровки
  по реальным угловым скоростям (передаёт камера/интеграция; ADR-036 открытый вопрос).
- Rolling shutter — VS-shear без построчного времени считывания (канон §6); sky-фон не
  искажается; OSD/UI не затрагиваются.
- Целевой класс 8600 GT не измерялся; замеры стоимости — perf §26 (RX 550, synthetic).

## T-105: guarded pragma в `post_update_lut` (сборка clang-cl 23)

**Факт:** T-105 (P0, Queue 1; разблокирует T-095). В `src/render/rr_core.c` перед внешним
циклом `for (i = 0; i < 256; i++)` в `post_update_lut` добавлены
`#if defined(__clang__)` / `#pragma clang loop vectorize(disable) interleave(disable)` / `#endif`.
Поведение LUT не меняется: цикл холодный (пересчёт только при смене `k1`/`k2`), `/O2` и
strict-FP-флаги (`cmake/DeterminismFlags.cmake`, `/FI mt_fp_strict.h`) не менялись,
`compile_commands.json` не затронут. Guard обязателен: GCC (`-Wall -Wextra -Werror`) и MSVC
(`/W4 /WX`) не должны видеть неизвестную clang-pragma.

**Причина:** clang-cl 23.1.3 при `/O2` и отключённой FP-контракции (`/clang:-ffp-contract=off`
и `#pragma STDC FP_CONTRACT OFF` из `mt_fp_strict.h`) зависает в `loop-vectorize` на внешнем
цикле `post_update_lut` (256×6 итераций Ньютона); без pragma `/O2` не завершался за 30 с.
Pragma отключает векторизацию/интерливинг только этого холодного цикла; `/O2` и strict-FP
сохранены (см. `docs/current_research/07_build_speedup/report.md` §4.1, §3.1, P0-2, Q2).

**Проверки локально (только компиляция TU `rr_core.c`, temp-каталог, без сборки SDL/BF):**
- clang-cl 23.1.3 `/O2 /W4 /WX` + strict-FP → PASS, **0,79 с**, obj 199 208 Б;
- clang-cl 19.1.7 `/O2 /W4 /WX` + strict-FP → PASS, **0,88 с**, obj 199 022 Б;
- GCC 16.2.0 `-O2 -Wall -Wextra -Werror` + strict-FP → PASS, **2,10 с** (включая старт),
  obj 120 463 Б;
- MSVC cl 14.32 `/O2 /W4 /WX /fp:strict` → PASS, **1,15 с** (включая vcvars64), obj 279 833 Б.
Полный `ctest -LE slow`/slow, golden/SSIM, `det_*`, `check_flags`, clang-cl 20.1.8 и сборка
`betaflight-desktop` — на PR CI (оба workflow). Полная пересборка локально не выполнялась.

## T-095 (HR-002-2a/2d/2f): OSD 30×16, multipath/motion blur, UV вывесок

**Статус:** T-095 (2026-12-20), ветка `fix/T-095-osd-render-levels`; main `a848f5a` (T-092/T-093/T-104…T-108) смержен в ветку. `include/mt_api/*`, `research/`, `docs/STATUS.md`, `docs/ORCHESTRATOR_LOG.md` не менялись.

- **2a OSD (HR-002-2a):** `osd_rebuild_vbo()` (`src/render/rr_core.c`) рисует полную сетку 30×16 (SD) / 53×20 (HD) вместо прежней обрезки по 80 % safe area (`cols 3..26`, `rows 2..13`). Крайние ячейки реального Betaflight OSD (предупреждения/телеметрия/баннеры) больше не теряются; cleanroom-контент, размещённый в центре, не изменился. Тесты: `test_rr_core.c` (крайние ячейки эмитят квады, полный канвас 480 глифов, HD 3 глифа), `test_rr_post_gl.c` (real-GL: ячейки (0,0) и (15,29) рисуются в углах кадра).
- **2d motion blur / multipath (HR-002-2d):** в `mt_link_eval()` фаза multipath зависит только от геометрии (`phi = 2*pi*delta_d/lambda`; удалён член `+2*sim_time_s`, дававший периодические ghost/fade при неподвижном дроне). В `mt_analog_from_link()` `ghost_offset_px` приведён к каноническим ~3.46 px (`0.25 мкс * 13.85 px/мкс`) вместо до 24 px. В `mt_cam_build_view()` motion blur включается только при `|omega_perp| > 0.15 рад/с` (канон) и масштабируется реальной угловой скоростью. Тесты `test_camera.c`, `test_video_link.c`: независимость ghost/fade от `sim_time_s`, зависимость от изменения геометрии (высоты), порог motion blur, offset 3.46 px.
- **2f UV вывесок (HR-002-2f):** вертикальные label-квады (`gen_quad` xy/yz, `gen_banner`, banner/plate/arrow в `gen_gate`, `tools/mtgen/meshbase.py`) получили `v=0` на верхней кромке (row 0 текстуры = top). Надписи BANDO/RING отображаются прямо. Перегенерированы `levels/bando/bando.mtlvl` + `golden.json`, `levels/race_ring/race_ring.mtlvl` + `golden.json`, `tests/fixtures/rr_ref/level_render_{cameras,hashes}.json`, `assets/props/{catalog.json,shared/props/banner/{banner.mtmesh,prop.json}}`. Тесты `test_gen_mesh.py`: top v=0/bottom v=1 для quad xy и banner cloth. Визуальная проверка `mt_ref_render`: до/после RING и BANDO; новый кадр = вертикальный флип старого в области вывески (residual 0.13/0.10 против 8.22/10.17), RING после лучше совпадает с исходной текстурой (IoU 0.595 против 0.35).
- **Тесты/гейты (локально, clang-cl 20.1.8):** cleanroom preset `windows-clangcl-cleanroom` — `ctest -LE slow -j4`: **55/55 PASS** (включая `render_golden_test`, `mt_app_gl_smoke`, `mt_app_e2e`, `render_retro_post_gl_test`, `level_race_ring_test`, `level_bando_fast`, `props_catalog_test`, `camera_unit`, `video_link_unit`, `render_retro_core_unit`); betaflight preset `windows-clangcl` — `ctest -LE "slow|level" -j4`: **61/61 PASS** (включая `fc_sitl_bf_*`, `det_hover_bf`, `mt_app_gl_smoke`, `mt_app_e2e`). Гейты cleanroom: `check_deps` OK (14), `check_flags` OK (30, clang-cl), `check_symbols --platform windows` OK (9 библиотек, 72 314 инструкций, `render_retro` 27 628), `check_mojibake` OK (645 файлов); betaflight: `check_flags` OK (140, clang-cl), `check_symbols` OK (10 библиотек, 143 017 инструкций). Подробные замеры ускорения — `docs/perf/render_retro.md` §28.
- **Ограничение канона:** 80 % safe-area больше не применяется при композитинге OSD (требование PO HR-002-2a: реальный OSD Betaflight должен помещаться полностью); UI/гаражная зона не затронуты.
- **Локальная особенность:** CMake 4.5.1 при preset без `CMAKE_CXX_COMPILER` выбирал `clang++` как CXX и падал на mixed frontend; локально preset запускался с `CXX=clang-cl` в окружении (файлы preset/CI не менялись).

## Что отложено (следующие срезы)

- POST A/B и UI draw-list каркас **закрыты в T-070**; OSD-композит (2 режима), `rr_osd_*`,
  `RR_CMD_GLYPH`/`RR_CMD_TEXT` через атлас **закрыты в T-071**; 3-проходный пайплайн
  оптика → OSD → VTX → грейд/display **закрыт в T-081** (ADR-035, см. раздел выше);
  motion blur/rolling shutter **закрыты в T-083** (ADR-036, см. раздел выше);
  остаются debug-проводка, частицы/декали, ветер/two-sided cull и флаги
  `DEBUG/WIREFRAME/VSYNC` (Stage 4 / T-075+);
  `lightmap_rect`, `tint/uv_scale/uv_offset`
  и emissive для реальных уровней закрыты в T-042; интеграция
  `rr_shader_use_material/uniform_loc` доведена в T-031, алиасы `a_ca/a_uv/a_col` закрыты в
  T-037 (алиас-биндинги в `rr_shader.c`).
- Linux EGL/GLX + llvmpipe smoke **закрыт в T-047** (CI job `llvmpipe-smoke`, см. раздел выше);
  WebGL1-таблица/браузерный smoke (Stage 5); полный кадр Stage 4 (post/OSD/UI) и эталон
  8600 GT не измерялись; `state_changes ≤120` (runtime merge статики) **закрыт в T-059**
  (стресс 11, уровни 25–43; см. раздел T-059).
- Паритет `rr_ref`/GL: `INFO.horizon_color` в шейдере и detail-вариант `world_lightmap`
  **закрыты в T-060**; мипы и вершинный туман выровнены в T-042.
- `mtbake`: потоки/`--jobs` с фиксированным слиянием, полный hero-флаг поверхности/полный
  `hero_share` в отчёте, реальная производительность на большой сцене (интеграция
  `mtool bake-lightmaps`/`bake-level` и `mtlvl_build --lightmap-dir` — T-039).
- `SURF→GRID`/PVS для >512 ячеек, AABB-привязка SURF и `pvs_compress` в схеме 1.1
  **закрыты в T-057** (см. раздел T-057; рантайм-консерватизм T-042 для однo-ячеечных SURF
  больше не срабатывает); остаётся BSP-лимит 256 листьев (all-visible при превышении) и
  рантайм-проверка для широких многo-ячеечных SURF.
- Проверки валидатора V-05..V-08 по `.mtmesh`, V-32 round-trip и полный движок JSON
  Schema 2020-12 **закрыты в T-063**; V-23/V-24/V-27/V-28/V-29/V-41 и V-26 по реальным
  ассетам закрыты в T-039; V-09/V-10/V-25/V-31 закрыты; V-13…V-19 зарезервированы
  каноном. Остатки V-37: mesh-дубликаты по вершинам для trimesh по-прежнему не
  проверяются (сравниваются только box/convex; V-37-предупреждение сохраняется).
- `rr_level_raycast` для convex/trimesh-геометрии **закрыт в T-058** (convex — точный тест по
  плоскостям/вершинам для единственного convex-коллайдера; trimesh — консервативный OBB по
  `half_extents`, т.к. `.mtlvl` v1 COLL не хранит ссылку на меш; см. раздел «Рейкаст уровня T-058»).
- Уровни MVP `race_ring`/`bando` и генераторы `mtool gen-*` **выполнены** (T-040/T-041/T-044;
  RESEARCH-01 закрыт). Каталог `assets/props` наполнен в T-064 (16 пропов); уровни пока
  используют inline `props[]` — перевод на `prefab://` в бэклог Stage 4+.

## Следующий шаг

Stage 3 принят по рендеру реальных уровней (T-042); Linux EGL/GLX + Mesa llvmpipe smoke
закрыт в T-047 (CI job `llvmpipe-smoke`, §18 perf-дока); T-057 (PVS/SURF→GRID),
T-058 (`rr_level_raycast` convex/trimesh), T-059 (merge статики/state_changes),
T-060 (паритет `horizon_color`/detail), T-063 (V-05..V-08, V-32, JSON Schema 2020-12) и
T-064 (каталог `assets/props`) выполнены.
Stage 4: T-069 (camera), T-070 (post A/B + draw-list каркас), T-071 (OSD-композит/режимы,
атлас и `rr_osd_*`), T-072 (тестовые PNG), T-081 (3-проходный пайплайн оптика→OSD→VTX→грейд,
ADR-035) и T-083 (motion blur/rolling shutter, ADR-036) выполнены; следующий — T-075 (окно).
Остатки: WebGL1-совместимость (Stage 5); полный кадр Stage 4 (OSD/UI-шрифт/частицы) и
perf-бюджет с постобработкой; ограничения канона COLL (per-collider convex-хвост >1
коллайдера и ссылка на меш для trimesh отсутствуют в формате v1); BSP-лимит 256 листьев;
V-37 mesh-дубликаты trimesh; перевод уровней на каталог `prefab://` (бэклог).
## T-115: управляемость постобработки и compile-time специализация пост-шейдеров

**Статус:** T-115 (2026-12-20), ветка `task/T-115-postproc-toggle-shaders`. Зона: `shaders/`,
`tools/shader_gen.py`, `src/render/rr_core.*`, `tests/unit/test_rr_*`, `tests/tooling/test_shader_gen.py`,
`docs/handoff/render_retro.md`, `docs/perf/render_retro.md`. `include/mt_api/*`, `research/`,
`src/app/mt_app.c`, `src/platform/mt_window_sdl.*`, `src/ui/*`, `docs/STATUS.md` не менялись.

### Внутренний API управления постобработкой (`src/render/rr_core.h`)

Не публичный контракт (`include/mt_api/` заморожен). Структура и сеттеры/геттеры:

- `rr__post_controls { uint32_t struct_size; uint8_t enabled; uint8_t reserved[3];
  uint32_t passes; uint32_t effects; }`;
- `rr_status rr__core_post_controls_set(const rr__post_controls*)`,
  `rr_status rr__core_post_controls_get(rr__post_controls*)`,
  `void rr__core_post_controls_reset(void)`;
- валидация: NULL, неверный `struct_size`, `enabled > 1`, ненулевые `reserved`, неизвестные биты
  `passes`/`effects` → `RR_ERR_INVALID`, текущее состояние не меняется; успешный вызов очищает ошибку;
- значения по умолчанию: `enabled=1`, `passes=RR__POST_PASS_ALL` (optics|vtx|grade),
  `effects=RR__POST_FX_ALL` (AGC|CRT|vignette|dither|saturation|CA) — поведение и uniform-поток
  дефолтного кадра сохранены (сменился только выбранный вариант шейдеров, см. ниже).
  `rr_shutdown()` сбрасывает контролы к дефолтам.

Семантика:

- **Мастер-выключатель / пустой `passes`**: `enabled=0` или `passes=0` — точный fast-path
  `RR_FLAG_NO_POST`: три полноэкранных прохода не выполняются, пост-ресурсы не создаются, OSD/UI
  рисуются в scene-FBO, capture читает scene-FBO. `RR_FLAG_NO_POST` во фрейме всегда перекрывает
  контролы. Для дефолтного кадра GL-поток и статистика не изменены (mock-тест сравнивает потоки
  событий).
- **Переключатели проходов**: отключённый проход пропускается, оставшаяся цепочка
  `scene → (optics) → (vtx) → (grade) → default framebuffer` переподключается; последний включённый
  проход рисует напрямую в default framebuffer в presented viewport (`frame_compute_present_vp`,
  та же арифметика, что у grade). Источник следующего прохода: scene (color[0]) при выключенном
  optics, postA (color[1]) после optics, postB при vtx перед grade. `postB` создаётся только когда
  включены и vtx, и grade; LUT обновляется только при включённом optics.
- **OSD burn-in (не READABLE)**: рисуется в текущий промежуточный таргет перед следующим включённым
  проходом — postA после optics, иначе scene (если optics выключен), чтобы vtx/grade применили свои
  эффекты; если включён только optics, burn-in рисуется в default framebuffer после optics.
  `RR_FLAG_OSD_READABLE` и UI при активной пост-цепочке всегда рисуются после неё в default
  framebuffer. Capture при активной цепочке читает default framebuffer.
- **Переключатели эффектов**: `RR__POST_FX_AGC` — ветка AGC в `post_vtx` (снимается флаг
  `u_feat3.z`, выбор варианта исключает AGC); `RR__POST_FX_CRT` — scanlines/CRT в `post_grade`
  (интенсивность 0 + вариант без scanlines); `RR__POST_FX_VIGNETTE` — линзовая виньетка
  `post_optics` (`u_lens.y=0`) и аналоговая виньетка `post_vtx` (`u_feat2.w=0`); `RR__POST_FX_DITHER`
  — dither в `post_grade` (вариант без dither + сила 0); `RR__POST_FX_SATURATION` — аналоговая
  насыщенность `post_vtx` (принудительно 1, выбор допускает специализацию); `RR__POST_FX_CA` —
  radial CA в `post_optics` (`ca_scale=0`, выбор `no_ca*`). Дефолт сохраняет dither и номинальный вид.

### Compile-time варианты (матрица)

- `post_optics` (без изменений исходника; исправлен выбор на CPU): `no_ca`/`no_ca_motion`
  выбираются, когда CA фактически неактивен (флаг, качество ≠ LOW, ненулевой `chroma_shift_px`,
  переключатель CA); `base`/`motion` — только при активном CA. На MEDIUM с выключенным CA больше
  не берётся 3-выборочный `base` (RESEARCH-09 §4.4/§10). Результат при `ca_scale=0` эквивалентен.
- `post_vtx`: к `base` и `clean` добавлены `vignette`, `vignette_interlace`, `vignette_interlace_agc`
  (defines `RR_POST_VTX_VIGNETTE`, `RR_POST_VTX_INTERLACE`, `RR_POST_VTX_AGC`). Специализированная
  ветка компилирует только выбранные эффекты без runtime-ветвлений и сохраняет порядок/формулы base
  (vignette → AGC → interlace). medium@40 дБ (vignette+interlace, AGC gain=1) выбирает
  `vignette_interlace`; AGC-вариант — только при `|gain−1| ≥ 1e-4` и включённом FX_AGC; при
  saturation≠1 или прочих флагах (chroma/ringing/ghost/noise/snow/sync/dirt) — fallback `base`;
  нулевые флаги и sat=1 — `clean`.
- `post_grade`: 8 вариантов = {identity, base} × {scanlines, no_scan} × {dither, no_dither}.
  `RR_GRADE_IDENTITY` убирает `pow`/lift/gamma/gain/contrast/saturation, сохраняя OSD-композит,
  scanlines и dither (каждый отключается своим define/переключателем); `RR_NO_DITHER` убирает выборку
  dither-текстуры. Ядро сейчас всегда передаёт identity-параметры grade, поэтому дефолт выбирает
  `identity_no_scan` (MEDIUM/LOW, dither включён) или `identity` (HIGH, scanlines+dither); `base`/
  `no_scan`/`no_dither`/`no_scan_no_dither` остаются fallback для не-identity параметров.
  Селекторы (`rr__core_post_select_*_variant`, `rr__core_post_effective_vtx_flags`) вынесены в
  `rr_core.h` и покрыты unit-тестами.
- Каталог: 13 программ / 38 вариантов × 2 диалекта = 76 блобов; в `tools/shader_gen.py`
  `DEFINE_BITS` добавлены биты 13…17 (`RR_POST_VTX_VIGNETTE`, `RR_POST_VTX_INTERLACE`,
  `RR_POST_VTX_AGC`, `RR_GRADE_IDENTITY`, `RR_NO_DITHER`). `shaders/README.md` обновлён.

### Тесты и проверки (локально, clang-cl 20.1.8, headless `MT_ENABLE_SDL=OFF`)

- `test_rr_core` (mock-GL, `render_retro_core_unit`): **1745 проверок, 0 FAIL** — контролы
  (дефолты/валидация/атомарность/reset при shutdown), матрица селекторов, fast-path master off и
  `passes=0` бит-в-бит равны `NO_POST` (поток событий), дефолтный выбор `no_ca`/`clean`/
  `identity_no_scan` с dither, medium@40 дБ → `vignette_interlace`, gain≠1 → `_agc`, эффекты
  AGC/VIGNETTE/SATURATION/CA/CRT/DITHER, все частичные комбинации проходов (FBO-цепочка,
  отсутствие лишних проходов/postB/униформ), OSD burn-in/readable и UI/capture при частичных
  проходах.
- `test_rr_shader` (`render_retro_shader_unit`): **2342 проверки, 0 FAIL** (38 вариантов/76 блобов,
  новые варианты в каталоге).
- `test_shader_gen.py` (`shader_gen_test`): **1199 проверок, 0 FAIL** — 13/38/76, новые define-биты,
  специализированные preprocessed-варианты (base-ветки вырезаны, OSD/dither/scanlines guards),
  glslangValidator на машине отсутствует (структурная проверка).
- `test_rr_post_gl` (`render_retro_post_gl_test`, реальный GL на локальной NVIDIA GeForce 9600 GT,
  драйвер 21.21.13.4201): **227 проверок, 0 FAIL** — компиляция/рендер новых вариантов на реальном
  GLSL-драйвере, master off/`passes=0` бит-в-бит равны `NO_POST`, частичные цепочки
  (`optics+grade`, `optics+vtx`, только `optics`) дают пиксельно идентичный результат полной
  цепочке при clean-VTX/выключенном dither, OSD burn-in без grade идентичен, переключатели
  dither/AGC/vignette меняют пиксели детерминированно. Это проверка корректности/контракта, **не**
  замер производительности.
- Прочие `render_retro_*` unit-тесты и `check_deps/check_flags/check_symbols` — см. отчёт PR.

### Отклонения и ограничения

- Фактический замер FPS/мс на 9600 GT в T-115 не проводился (ожидаемый эффект и команды — в
  `docs/perf/render_retro.md`); приёмка — T-122.
- `post_grade` в ядре по-прежнему получает константные identity-параметры (публичного API для
  lift/gamma/gain нет); fallback-ветки `base/no_dither/...` проверены селекторами и каталогом, но
  не реальным рендером с не-identity параметрами.
- Специализация `vignette_interlace` при AGC gain=1 отбрасывает identity-AGC (как в прототипе
  RESEARCH-09); отличие от `base` только для пикселей у 1.0 из-за клампа `0.999` в AGC (≤1 LSB).
- При выключенном `post_grade` последний активный проход рисует прямо в default framebuffer:
  `post_vtx` использует `u_anim` в разрешении внутреннего RT (как и раньше), а OSD burn-in при
  единственном `post_optics` рисуется в default framebuffer (без промежуточного RT).
- Публичный контракт `include/mt_api/*`, UI/настройки (`T-114`), масштаб/окно (`T-117`) не
  затрагивались.

## T-116: visibility prep contrast+presharp при 25–40 % (source-res, до апскейла)

**Статус:** T-116 (2026-12-20), ветка `task/T-116-visibility-contrast-presharp`. Зона:
`shaders/src/post_*.glsl`, `shaders/variants.json`, `tools/shader_gen.py`, `src/render/rr_core.c/.h`,
`src/app/mt_app.c` (CLI/сводка/PROFILE), `tests/unit/test_rr_*`, `tests/tooling/test_shader_gen.py`,
`tests/tooling/test_mt_app.py`, `docs/handoff/{render_retro,mt_app}.md`, `docs/perf/render_retro.md`.
`include/mt_api/*`, `research/`, `src/ui/*`, `src/platform/mt_window_sdl.*`, `docs/STATUS.md`,
`docs/ORCHESTRATOR_LOG.md` не менялись.

### Внутренний API (`src/render/rr_core.h/.c`)

Не публичный контракт (`include/mt_api/` заморожен), отдельно от `rr__post_controls` T-115:

- `rr__visibility_controls { uint32_t struct_size; uint8_t enabled; uint8_t reserved[3];
  float contrast_strength; float presharp_strength; }`;
- `rr_status rr__core_visibility_controls_set/get`, `void rr__core_visibility_controls_reset`,
  `uint32_t rr__core_visibility_effective_fx(void)`;
- дефолт/`reset`: `enabled=0`, `contrast_strength=1.5`, `presharp_strength=1.0` — выключено,
  текущее поведение/default-кадр бит-в-бит сохранены (новый вариант шейдера не выбирается,
  `u_vis` не передаётся);
- валидация: NULL, неверный `struct_size`, `enabled>1`, ненулевые `reserved`, NaN/Inf силы →
  `RR_ERR_INVALID`, состояние не меняется; конечные силы клампятся в `[0, 2]`; нулевая сила
  отключает соответствующий эффект; `rr_shutdown()` сбрасывает к дефолтам;
- **область действия:** prep эффективен только при `25 <= internal_scale_pct < 100` (downscaled
  внутренний RT). На native `100%` и SSAA `>100%` — no-op даже при `enabled=1` (native не
  ломается). Если `post_optics` выключен (нет source-res прохода до OSD burn-in) — prep неактивен;
  `NO_POST`/выключенный master пост-обработки его также обходит.
- **биты эффектов:** `RR__VIS_FX_CONTRAST (1<<0)`, `RR__VIS_FX_PRESHARP (1<<1)`; `effective_fx`
  вычисляется из `enabled`, ненулевых сил и масштаба.

### Место в цепочке и compile-time варианты

Выбран **`post_optics`**, а не `post_vtx`: он выполняется на внутреннем RT **до** OSD burn-in
(в `postA`) и **до** bilinear-апскейла в `post_grade`; OSD (burn-in и readable) и UI рисуются
после prep и не затрагиваются, лишний полноэкранный проход не добавляется. Перенос в `post_vtx`
затрагивал бы уже вожжённый OSD, а в `post_grade` — работал бы на 1080p (противоречит §13).
Prep применяется к `c0` после линзы/CA/motion и до виньетки/border falloff:

- `RR_VIS_PRESHARP` — 5-tap unsharp (центр + 4 соседа по `u_vis.zw = 1/RT size`):
  `c0 += (c0 − 0.25·sum4) · 0.5·presharp_strength`;
- `RR_VIS_CONTRAST` — контраст вокруг 0.5: `c0 = (c0 − 0.5)·(1 + 0.08·contrast_strength) + 0.5`
  (strength 1.5 → ×1.12, как в RESEARCH-09 §13); saturation не добавлялась (не обязательна по PO).

`post_optics` variants: 4 базовых (`base`/`no_ca`/`motion`/`no_ca_motion`) × 4 режима
(`off`/`contrast`/`presharp`/`contrast_presharp`) = 16, всего каталог **13 программ / 50 вариантов
/ 100 блобов**. Новые define-биты `RR_VIS_CONTRAST (1<<18)`, `RR_VIS_PRESHARP (1<<19)`.
CPU-селектор `rr__core_post_select_optics_variant_vis(...)` (и обёртка T-115 без vis), в шейдере
нет runtime-веток visibility. Uniform `u_vis (x=contrast, y=presharp, z/w=1/RT)` добавлен в
`rr_shader.h` (`RR_UNIFORM_VIS`, append-only) и передаётся только при активном prep.

### CLI `mt_app` и сводка

- `--visibility off|contrast|presharp|contrast_presharp` (по умолчанию `off`);
- `--visibility-strength <0..2>` — сила для выбранного режима (для `contrast_presharp` — обе силы;
  дефолт combo: contrast 1.5 / presharp 1.0); отдельные
  `--visibility-contrast-strength <0..2>` / `--visibility-presharp-strength <0..2>` переопределяют;
- неверные значения/пропуск аргумента → exit 1 `MT-E-ARG`; опции независимы от
  `--window-mode`/`--internal-scale` T-117; в `--headless` валидируются и отражаются в сводке;
- сводка `mt_app: OK`: `visibility=`, `visibility_strength=` (contrast для combo/contrast,
  presharp для presharp, 0 для off), `visibility_contrast_strength=`,
  `visibility_presharp_strength=`; `mt_app: PROFILE` дополнен `visibility=`, `visibility_strength=`
  и (для замеров T-122) `median_ms=`, `p95_ms=` (выборка интервалов кадров до 8192, мкс-точность);
  `--visibility` передаётся в `rr__core_visibility_controls_set` после `rr_init`.

### Тесты и проверки

- `render_retro_core_unit`: **1811 проверок, 0 FAIL** — API (дефолты/валидация/NaN/Inf/клампы/
  reset при shutdown), матрица селектора 4×2×4, эффективные биты, отсутствие лишнего прохода
  (6 draw calls), загрузка `u_vis` со значениями/texel, off/disabled/zero/100%/optics-off без
  нового варианта и без `u_vis`.
- `render_retro_shader_unit`: **2983 проверки, 0 FAIL** (13/50/100, новые варианты, `u_vis`).
- `shader_gen_test`: **1493 проверки, 0 FAIL** — 13/50/100, define-биты 18/19, parity
  `post_optics` с research + задокументированные T-081/T-083/T-116 правки; preprocessed-варианты
  содержат только выбранный prep (нет runtime-веток); `glslangValidator` отсутствует.
- `render_retro_post_gl_test` (реальный GL, GeForce 9600 GT): **286 проверок, 0 FAIL** — prep на
  внутреннем RT 25% (80×60→320×240): off/disabled/zero бит-в-бит, contrast повышает luma-разброс,
  presharp повышает edge energy, combo детерминирован и отличается от обоих, draw calls не растут;
  пиксели burn-in OSD, readable OSD и UI не изменяются prep.
- `mt_app_smoke` (headless): **104 проверки PASS**, `mt_app_gl_smoke` PASS (SDL),
  `mt_app_e2e`: **175 проверок PASS**; `check_deps` OK (14), `check_flags` OK (30, clang-cl),
  `check_symbols` OK (9 библиотек, 73 195 инструкций), `check_mojibake` OK (659 файлов).

### Отклонения/ограничения

- Saturation prep не реализована (PO: не обязательна); contrast/presharp — раздельные силы.
- Prep живёт только в `post_optics`: при выключенном optics или native/SSAA — no-op; в Custom
  UI (T-114) это следует отразить (prep доступен при включённом optics и масштабе <100%).
- 5-tap presharp дороже contrast (4 доп. выборки на внутреннем RT): по замерам T-116 combo
  добавляет ~+0.6…+0.8 мс mean к off на 25% race_ring и ~+0.9 мс на bando (см.
  `docs/perf/render_retro.md` §30); честная рекомендация для T-114/T-122 — combo включаема по PO,
  contrast-only дешевле; стабильных 60+ с p95 ≤16,7 мс на 9600 GT 1080p замеры не подтверждают
  (mean race_ring 25% ~60–63 FPS, p95 ~22 мс; bando mean ~48–50 FPS).
- Публичный контракт `include/mt_api/*`, UI/настройки T-114, окно/масштаб T-117 не менялись.

## T-118: финальный 1080p-композит (fused clean VTX, RR_GRADE_NO_OSD, glBlitFramebuffer)

**Статус:** T-118 (2026-12-20), ветка `task/T-118-final-1080p-composite` (от `main` `9b02e5e`,
включает T-115/T-116/T-117). Зона: `shaders/src/post_*.glsl`, `shaders/variants.json`,
`shaders/README.md`, `tools/shader_gen.py`, `src/render/rr_core.c/.h`, `src/render/rr_gl.h`,
`src/render/rr_gl_loader.c/.h`, `tests/unit/test_rr_*`, `tests/tooling/test_shader_gen.py`,
`docs/handoff/render_retro.md`, `docs/perf/render_retro.md`. `include/mt_api/*`, `research/`,
`src/app/*`, `src/platform/*`, `src/ui/*`, `sky.glsl`/`world_lightmap.glsl`, `docs/STATUS.md`
не менялись.

### Что сделано

- **Новая программа `post_final`** (4 варианта: `clean_no_scan_no_dither`,
  `clean_no_scan_dither`, `clean_scan_no_dither`, `clean_scan_dither`) — fused-проход
  `post_vtx/clean + identity post_grade` в 1080p без `postB` и runtime-ветвлений; scanlines
  (`HIGH`) и dither — compile-time; dither по `v_uv` с фазой viewport (`u_dither_params.yz =
  viewport/8`, `u_osd_params.yz = origin/8`), clamp убран (RGBA8 FB клампит сам).
  Эффекты VTX (`vignette`/`interlace`/`AGC`) в 1080p не встраиваются: на 9600 GT их расчёт в
  1080p-шейдере дороже внутреннего RT-прохода на +3…+7 мс (см. `docs/perf/render_retro.md`
  §31); для них сохранена цепочка `post_vtx (480×270) -> postB -> post_grade`.
- **`post_grade` +8 вариантов `RR_GRADE_NO_OSD`** (`no_osd`, `no_scan_no_osd`,
  `no_dither_no_osd`, `no_scan_no_dither_no_osd`, `identity_no_osd`,
  `identity_no_scan_no_osd`, `identity_no_dither_no_osd`,
  `identity_no_scan_no_dither_no_osd`): ядро всегда передаёт `u_osd_params.x = 0`, поэтому
  runtime-ветка OSD-композита из горячего 1080p-шейдера убрана (старые T-115-варианты
  сохранены для публичного селектора/fallback); в no-OSD dither — по `v_uv`/viewport, clamp
  убран. `tools/shader_gen.py`: define-бит `RR_GRADE_NO_OSD = 1<<20`; каталог **14 программ /
  62 варианта / 124 блоба**.
- **Опциональный `glBlitFramebuffer`**: в `rr_gl_api` добавлено append-поле
  `blit_framebuffer` (может быть NULL; `rr__core_bind_gl` его не требует), `rr_gl_loader`
  грузит `glBlitFramebuffer` или `glBlitFramebufferEXT`. При чистом апскейле (clean VTX /
  identity grade, scanlines+dither off) 1080p draw заменяется одним blit'ом RT -> presented
  viewport (`COLOR_BUFFER_BIT`, `GL_LINEAR`). Контексты без blit (WebGL1/GL2.1 без EXT)
  используют двухпроходную цепочку с no-OSD grade (пиксельно эквивалентна).
- **Внутренний API (`rr_core.h`):** `rr__core_post_select_grade_variant_ex(identity, scanlines,
  dither, osd_composite)` (старый `rr__core_post_select_grade_variant` = `ex(...,1)`, поведение
  сохранено), `rr__core_post_select_final_variant(vtx_variant, scanlines, dither)` (возвращает
  вариант только для `"clean"`, иначе NULL), тестовый хук
  `rr__core_post_legacy_final_set/get` (0 = fused/blit policy, 1 = принудительная legacy-цепочка
  `post_vtx -> postB -> post_grade`; сбрасывается в `rr_init`/`rr_shutdown`). `rr__post_controls`
  и `rr__visibility_controls` не менялись.
- **Политика выбора:** fused/blit включаются при наличии `blit_framebuffer` в таблице GL и
  `legacy_final == 0`; clean VTX + dither/scanlines -> `post_final`; чистый апскейл (выключены
  dither/CRT) -> blit; эффектные VTX и `post_vtx/base` -> `post_vtx -> postB -> post_grade`
  (grade всегда no-OSD). NO_POST fast-path, порядок `scene -> optics -> OSD burn-in -> vtx ->
  grade`, T-115 переключатели/частичные проходы, T-116 visibility prep в `post_optics` до
  OSD/апскейла, readable OSD/UI после post, детерминизм и strict-FP сохранены. Пиксельные
  сравнения baseline vs ветка для default `snr` 25 % (320×240 и 1920×1080) — `max|ΔRGB| = 0`;
  blit vs shader upscale — ≤1 LSB; fused/OSD/visibility bit-exact в `test_rr_post_gl`.

### Проверки (локально, clang-cl 20.1.8 + lld-link, cleanroom, SDL, 9600 GT)

- `shader_gen_test` (ctest, python): PASS (1790 проверок; 14 программ / 62 варианта / 124
  заголовка; `glslangValidator` отсутствует — структурная проверка).
- `render_retro_core_unit` (ctest): PASS (1873 проверки; новые тесты T-118: селекторы
  grade_ex/final, mock-GL с blit: fused/blit/partial/legacy/HIGH/сброс хука).
- `render_retro_shader_unit` (ctest): PASS (3625 проверок; 62 варианта / 124 блоба).
- `render_retro_post_gl_test` (ctest, реальный GL на 9600 GT): PASS (353 проверки;
  legacy vs fused/blit пиксельные сравнения, partial toggles, OSD burn-in/readable,
  visibility prep, HIGH scanlines).
- `render_golden_test` (ctest): PASS (пороги/SSIM не менялись).
- `check_deps.py --root .` → OK (14 модулей); `check_flags.py --compile-commands <build>` → OK
  (30 файлов, clang-cl); `check_symbols.py --build-dir <build> --platform windows` → OK
  (9 библиотек, 73 804 инструкции); `check_mojibake.py --root .` → OK (659 файлов).
- Замеры 9600 GT 1920×1080 25 % borderless (`snr` 3 пары, `stage4`/`stage4-bando` r1,
  visibility contrast_presharp) — `docs/perf/render_retro.md` §31: default `snr` mean
  16,75–17,17 → 15,00–15,18 мс (−1,6…−2,0 мс), FPS 58,0–59,4 → 65,6–66,4; p95 20,8–21,4 мс
  (>16,7 — стабильные 60+ не заявляются). Логи — в temp, не в репо.

### Отклонения/ограничения

- Ожидание RESEARCH-09 P0.4 −5…−10 мс на default-конфиге не подтверждено: после T-115 grade
  уже identity, а dither-on оставляет один 1080p shader-pass (~5 мс); фактический выигрыш на
  default `snr` 25 % — ~−1,8 мс. Аппаратный blit (dither/CRT off) убирает 1080p draw и даст
  эффект в пресетах T-114/T-122.
- Fused-эффекты VTX на 1080p и аналитический Bayer dither отклонены по замерам (медленнее на
  9600 GT); `post_final` покрывает только clean VTX.
- Blit/fused зависят от наличия `glBlitFramebuffer` (GL 3.0 / EXT_framebuffer_blit); на
  WebGL1/GL2.1 без расширения — legacy-цепочка с `RR_GRADE_NO_OSD` (визуально эквивалентна,
  1080p-проход shader остаётся).
- p95 на 9600 GT 1080p 25 % остаётся >16,7 мс (стартовые/фоновые спайки); окончательная
  приёмка 60+ и чистый стенд — T-122. T-114 (пресеты/Custom) и T-122 не входят в T-118.

## T-120: сцена/небо/world-шейдеры (GeForce 9600 GT, P1.6)

**Статус:** T-120 (2026-12-20), ветка `task/T-120-sky-world-shaders` (от `main` 9b02e5e +
merge `main` `c36718d`/T-118). Зона: `shaders/src/{sky,world_lightmap,alpha_test}.glsl`, `shaders/variants.json`,
`shaders/README.md`, `tests/tooling/test_shader_gen.py`, `docs/handoff/render_retro.md`,
`docs/perf/render_retro.md`. Пост-шейдеры (`post_*`), `src/render/rr_core.c`, `include/mt_api/*`,
`src/app/*`, `src/platform/*`, `src/ui/*`, `research/`, `docs/STATUS.md`/журнал не менялись.
T-120 не менял пост-шейдеры/`rr_core.c` (изменения `post_final`/`RR_GRADE_NO_OSD`/`rr_core.*`
пришли merge из T-118); своих вариантов/define-битов T-120 не добавляет; после merge каталог —
**14 программ / 62 варианта / 124 блоба**.

### Изменения шейдеров

- `sky.glsl`: `mix(horizon, zenith, pow(h,0.55))` → `mix(horizon, zenith, sqrt(h))` (h^0.5;
  максимальная ошибка веса 0.035, ≤5/255 неба; визуально/SSIM-проверено); `pow(sd,256)` и
  `pow(sd,8)` → общее repeated squaring (`s2..s8..s256`, 8 умножений); ветка `dir.y < 0`
  оставлена (branchless `step/mix` на 9600 GT дал +2,4 мс); облачный `if` и две шумовые
  выборки остались только в `base`-варианте, который рантайм не выбирает
  (`rr_render_frame` → `sky_no_clouds`), поэтому в горячем кадре шумовых выборок нет.
- `world_lightmap.glsl`: `u_lm_rect` (атлас лайтмапа) и `u_lm.x` (overbright) перенесены в VS:
  `v_uv1` уже в rect; `v_light = vec4(ambient*intensity*ca, ca*overbright)`; во фрагменте нет
  remap UV лайтмапа, overbright-умножения и runtime-ветвлений. `RR_FOG_EXP2` — compile-time
  ветка в VS. Число varying'ов сохранено 4: `v_uv_det` (5-й varying) на 9600 GT оказался
  медленнее на bando, поэтому detail-UV по-прежнему `v_uv0 * u_lm.y` во фрагменте.
  Uniform-бюджет: VS 10 vec4, FS 3 vec4 + 3 сэмплера (документировано в `variants.json`/README).
- `alpha_test.glsl`: `RR_FOG_EXP2` — compile-time ветка в VS; alpha-test enable (`step`) и
  двусторонняя нормаль (`gl_FrontFacing ? 1 : -1`) без runtime-ветвлений; `discard` сохранён.
- `tests/tooling/test_shader_gen.py`: в `parity_edits` добавлены обратимые T-120-правки для
  `world_lightmap`/`alpha_test`, чтобы parity с research (T-042/T-083) оставалась проверяемой.

### Замеры и приёмка (подробно — `docs/perf/render_retro.md` §32)

- Scene-only A/B (`mt_gl_smoke --bench 200`, 1920×1080, NO_POST, реальный GL 9600 GT):
  **−0,42…−1,26 мс** по 5 камерам (`race_ring`/`bando`, −2,2…−7,4 %); в низконагрузочной
  серии `race_ring/start_spawn` 18,624→17,531 мс и `bando/hangar_a` 17,298→16,410 мс.
- Полный кадр `mt_app` 1920×1080, 200 кадров, окно, vsync 0:
  - **100 % RT:** `race_ring` mean 57,961→56,842 мс (17,17→17,51 FPS, −1,12 мс/−1,9 %),
    `bando` (`stage4-bando`) mean 59,694→58,697 мс (16,67→16,95 FPS, −1,0 мс/−1,7 %);
  - **25 % RT:** разницы нет в пределах шума (медианы 23,5–23,6 мс race / 28,2–28,5 мс bando;
    savings сцены масштабируется ×1/16 и ниже шума; отдельные спайки — фон рабочего стола/T-118).
  - 60+ FPS не заявляются; приёмка — T-122.
- Golden/SSIM (пороги не менялись): `render_golden_test` **569/569 PASS** — synthetic mean
  SSIM 0,999479 / min 0,999320 / max outlier 0,000052; `race_ring` mean 0,997256 / min 0,993841
  / max outlier 0,004323; `bando` mean 0,994861 / min 0,989795 / max outlier 0,003542.
- Тесты/гейты (после merge с T-118): `shader_gen_test` 1801/0 (14/62/124),
  `render_retro_shader_unit` 3625/0, `render_retro_core_unit` 1873/0,
  `render_retro_post_gl_test` PASS (реальный GL), `mt_gl_smoke_test` PASS (реальный GL),
  `render_golden_test` 569/569 PASS, `check_deps` OK (14), `check_flags` OK (30, clang-cl),
  `check_symbols` OK (9 библиотек, 73 804 инструкции), `check_mojibake` OK (664),
  `git diff --check` OK.

### Отклонения/ограничения

- `pow(h,0.55)` заменён на `sqrt(h)` (приближение; ошибка градиента неба ≤5/255), а не
  polynomial-аппроксимацию: на 9600 GT polynomial оказался медленнее `pow`, `sqrt` — быстрее;
  golden/SSIM и outlier-пороги пройдены без ослабления.
- Шум облаков (`sky` base с двумя выборками) в рантайме не используется (`sky_no_clouds`);
  сам `base`-вариант сохранён и компилируется, его визуал не менялся.
- Микрооптимизации пост-шейдеров/композита и внутренний масштаб — зоны T-115/T-116/T-118/T-123;
  T-120 даёт резерв сцены для 40–50 %/native, но не решает 60 FPS на 9600 GT сам по себе.

## T-119: батчинг UI и меню ≤250 DC (Dev-D/Dev-E)

**Статус:** T-119 (2026-12-21), ветка `task/T-119-ui-batching` (от `deepseek`).
**Зона:** `src/render/rr_core.c`, `tests/unit/test_rr_core.c`, `tests/unit/test_rr_post_gl.c`,
`docs/perf/render_retro.md`, `docs/handoff/render_retro.md`. `include/mt_api/*`, `src/ui/*`,
`shaders/*`, `src/app/*`, `research/` не менялись; новых зависимостей/бинарников нет.

### Реализация

- `frame_emit_ui` (`rr_core.c`): UI draw-list рисуется через общий статический staging-поток
  (2048 квадов / 8192 вершин, interleaved 9 float x,y,z,u,v,r,g,b,a; ~424 КиБ BSS, без heap) +
  один статический uint16 IBO (паттерн `0,1,2,0,2,3` на квад, абсолютные индексы). Один
  `glBufferData(DYNAMIC_DRAW)` на поток; state-run батчи (`ui_quad` solid/textured + GL-текстура +
  примитив triangles/lines) выводятся `glDrawElements` с offset в IBO или `glDrawArrays(GL_LINES,
  first, count)`. Painter order сохраняется; OSD-путь (`RR_CMD_GLYPH`/OSD-атлас) по-прежнему
  сбрасывает поток и работает с клиентскими массивами. VBO/IBO ленивые, удаляются в
  `rr_shutdown`, сбрасываются в `rr_init`. `include/mt_api/render_retro.h` не менялся.
- Пиксельная идентичность: PNG до/после на 9600 GT (1280×720, performance, курсор вне окна)
  побайтово совпали для MAIN/LEVELS/SETTINGS/FLIGHT (SHA-256 в `docs/perf/render_retro.md` §33.2);
  hover-подсветка LEVELS зависит от реального курсора мыши (302 px) — не батчинг.
- Замеры (9600 GT, 1280×720, окно, vsync 0, race_ring preset 5): DC меню **508→66**, LEVELS
  159→54, SETTINGS 665→54, FLIGHT 98→29, `stage4` 506→64; UI-батчей меню 40 (было ~482 draw).
  CPU `frame_emit_ui` median 46,5 мкс / p95 77 мкс (QPC temp). A/B вклад UI-прохода: 1280×720
  Δ ~5–8 мс, 640×360 Δ ~2–4 мс — остаток fill-rate полноэкранного alpha-оверлея (пиксели
  сохранены); цель <2–3 мс выполнена по CPU/на 640×360, на 1280×720 на 9600 GT — нет.
- Тесты/гейты: `render_retro_core_unit` 4001/0 (новый `test_ui_batching` на mock GL: state-run,
  layout вершин/индексов, painter order, переполнение 2048→1, шрифтовые страйки, cleanup);
  `render_retro_post_gl_test` 429/0 (real GL: 66 квадов → 1 draw call, порядок перекрытия,
  пиксели, детерминизм); `render_retro_shader_unit` 3625/0; `ui_layer_unit` 938/0;
  `render_golden_test` 569/569; `mt_app_smoke`/`mt_app_gl_smoke`/`mt_app_e2e` PASS;
  `ctest -LE slow -j4` 59/59; `check_deps` OK (14), `check_flags` OK (30, gcc),
  `check_symbols` OK (9, 64 793, windows), `check_mojibake` OK (673).

### Ограничения/открытые вопросы

- Меню ≤250 DC достигнуто с большим запасом; время меню на 9600 GT в парных прогонах шумное
  (дрейф стенда), строгое <2–3 мс для UI-прохода в 1280×720 не доказано из-за полноэкранного
  alpha-оверлея при сохранении пиксельной идентичности (нужна отдельная задача по оверлею/UI).
- Поток ограничен 2048 квадами/4096 батчами; при превышении — автоматический сброс и повторный
  upload (меню/настройки укладываются в один upload).

## T-148 (2026-12-22): приватный `rr_render_ui_only` для меню (mt_app)

- В `src/render/rr_core.c/.h` (private, не `include/mt_api/`) добавлен
  `mt_status rr_render_ui_only(const rr_frame_desc* f)`: проверяет `struct_size`,
  инициализацию/привязку GL/непустой backbuffer, допускает только
  `RR_FLAG_VSYNC|RR_FLAG_UI|RR_FLAG_CAPTURE`; очищает default framebuffer фоном
  (0.02,0.04,0.047) и рисует только `RR_PASS_UI` (через существующий `frame_emit_ui`),
  без level/sky/post/OSD и без `glDraw*` сцены. Ставит `g_frame_vp` на весь backbuffer и
  `g_capture_source_post=1`, поэтому `RR_FLAG_CAPTURE`/`rr_capture` работают для скриншота
  меню. В `g_stats` попадают только UI draw calls/triangles, а
  `objects_drawn/pvs_leafs/visible_leafs/objects_culled=0`. `rr_render_frame`, его
  валидация и golden/NO_POST-пути не менялись.
- Тест: `tests/unit/test_rr_core.c::test_render_ui_only_t148` (mock GL, без загруженного
  уровня: clear-only и UI-квад → 1 draw/2 треугольника в default FBO 320×240, 0
  scene-объектов, отклонение scene/OSD-флагов, `RR_ERR_STATE` после shutdown).
