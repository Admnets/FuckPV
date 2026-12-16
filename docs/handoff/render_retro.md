# handoff: render_retro — Stage 3: `.mtlvl` (T-009), шейдеры (T-020), `mtool preview` (T-021)

**Состояние:** реализованы (а) детерминированный компилятор/валидатор JSON→`.mtlvl` в
`tools/mtlvl_build.py` (stdlib Python, без внешних зависимостей), (б) CPU-загрузчик/валидатор
`.mtlvl` в модуле `render_retro` (`src/render/`, C17, без GL/окна/glad/SDL) по замороженному
`include/mt_api/render_retro.h` (v0.2) и канону
`research/05_graphics_levels/binary_format_mtlvl.md` (v1, LE), (в) офлайн-конвейер шейдеров
`shaders/` + `tools/shader_gen.py` (T-020, 12 программ, 25 вариантов × 2 диалекта = 50
заголовков) и (г) детерминированное PNG-превью уровня без GPU `tools/mtool.py preview`
(T-021, `--renderer map`/`auto`, `--mode map|top`). GL-рендерер
(`rr_init`/компиляция и кэш шейдеров/`rr_render_frame`), `rr_ref`/`mt_ref_render`,
полные ассеты/лайтмапы и проверки V-05…V-21/G6/G8/G9 — следующие срезы (T-022+).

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
Хеши примера: `source_hash=0xe60c85054bfe1557`, `content_hash=0xe5294f8db7436ff4`.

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
set_stats_enabled`, `rr_debug_*`, `rr_capture`. `rr_ref_*` **не экспортируются** — отдельная
библиотека `rr_ref` (`src/render/ref`, вне этого среза).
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
box — точный OBB (обратный кватернион, slab), convex — консервативный OBB по `half_extents`
(полная выпуклая геометрия — T-010+), trimesh пропускается. Нет попадания → `RR_ERR_INVALID`
с текстом в `rr_last_error()`.

### Тесты

- `mtlvl_unit` (`tests/unit/test_render_retro_level.c`): загрузка фикстуры, golden-хеши
  (`content_hash=0xe5294f8db7436ff4`, `source_hash=0xe60c85054bfe1557`), поля `rr_level_info`,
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
  (11128 байт, `content_hash=0xe5294f8db7436ff4`, `source_hash=0xe60c85054bfe1557`).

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

**Тесты (`tests/tooling/test_shader_gen.py`, ctest `shader_gen_test`):** 742 проверки —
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

## Что отложено (T-023+)

- `rr_ref` (CPU-растеризатор, `src/render/ref`) и его golden-тесты; `mt_ref_render` и
  `mtool preview --renderer ref`; GL-рендерер: `rr_init`,
  загрузка/компиляция/кэш сгенерированных шейдеров (`rr_shader.c`), текстуры/меши GPU,
  `rr_upload_level`, `rr_render_frame`, OSD/UI/пост.
- Реальные ассеты: `.mtmesh`/текстуры/лайтмапы → секции MESD/TEXI/TEXD/LMPI/LMPD, BSP/PVS для
  `geometry_mode=bsp`, рекурсивные OCTR/BSPL/LEAF/PVSD, привязка SURF к ячейкам GRID, lightmap
  bake (`mtbake`).
- Оставшиеся проверки валидатора (нужны ассеты/текстуры): V-05…V-10, V-13…V-19, V-23…V-29,
  V-31/V-32, V-41; полный движок JSON Schema 2020-12 (сейчас — подмножество под `level_schema.json`).
- `rr_level_raycast` для convex/trimesh-геометрии (сейчас OBB-приближение/skip).
- Уровни MVP `race_ring`/`bando` (`levels/`), генераторы `mtool gen-*` — **on hold: отдельный
  ресерч** (не запускать до результатов; шаблоны research/09 не утверждены и содержат расхождения
  с MVP).

## Следующий шаг

`rr_ref`/`mt_ref_render` (CPU-растеризатор и `mtool preview --renderer ref --camera ...` с
честным рендером вместо `MT-E-TOOL-MISSING`), GL-путь `render_retro`: загрузка
`shader_manifest.json`/сгенерированных заголовков и компиляция/кэш 12 программ (25 вариантов)
под `rr_shader_dialect` (`GLSL120`/`ES100`), затем `rr_init`/upload уровня/`rr_render_frame`/
`rr_capture`, загрузка реальных мешей/текстур/лайтмапов в `.mtlvl` (MESD/TEXD/LMPD), затем
уровни `race_ring`/`bando` и оставшиеся проверки валидатора в CI (следующие срезы Stage 3).
