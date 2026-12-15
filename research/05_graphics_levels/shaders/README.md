# shaders/ — набор программ render_retro

Один источник GLSL на все платформы. `tools/shader_gen` (Agent 01, отчёт §5.1) подставляет
`#version 120` либо `#version 100` + блок `precision`, раскрывает `//#include`, считает
FNV-1a64 от нормализованного текста и пишет `build/gen/shaders/<name>.<dialect>.<hash>.h`.
Источник обязан оставаться в общем подмножестве GLSL 1.20 / GLSL ES 1.00.

Две стадии в одном файле разделяются строкой-маркером `//#stage fragment`
(`stage_split_marker` в `variants.json`). До маркера — vertex, после — fragment.

## 1. Состав

| # | Программа | Проход | Назначение | VS vec4 | FS vec4 | FS tex | FS ALU | Статус |
|---|---|---|---:|---:|---:|---:|---|
| 1 | `world_lightmap` | WORLD | BSP/сетка, diffuse × (lightmap + ambient) × CAO | 6 | 4 | 3 | 26 | **исходник** |
| 2 | `prop_vertexlit` | PROPS | статические/динамические пропы, vertex light + 1 направленный | 9 | 5 | 1 | 18 | спека |
| 3 | `alpha_test` | ALPHA_TEST | листва, баннеры, сетки: discard, две стороны, ветер | 8 | 5 | 1 | 24 | **исходник** |
| 4 | `sky` | SKY | fullscreen-квад: градиент, солнце, процедурные облака | 1 | 8 | 2 | 48 | спека |
| 5 | `sprite_gate` | TRANSPARENT | билборды: номера ворот, маркеры КП, диски пропеллеров | 6 | 4 | 1 | 14 | спека |
| 6 | `particle` | TRANSPARENT | конфетти, пыль, брызги (CPU-симуляция, 4 верт/частицу) | 4 | 3 | 1 | 10 | спека |
| 7 | `decal` | WORLD (после opaque) | blob-тень дрона, проецируемая тень ворот | 3 | 3 | 1 | 12 | спека |
| 8 | `osd_glyph` | OSD | глифы 12×18 из R8-атласа 256×512 | 1 | 4 | 1 | 9 | **исходник** |
| 9 | `ui_quad` | UI | меню/гараж: текст и панели через `rr_draw_list` | 1 | 3 | 1 | 6 | спека |
| 10 | `post_distort` | POST A | линза (Brown-Conrady через LUT 256×1), хроматическая аберрация, виньетка | 0 | 2 | 4 | 20 | **исходник** |
| 11 | `post_grade` | POST B | lift/gamma/gain, насыщенность, dither 16 бит, скан-линии, композит OSD | 1 | 9 | 3 | 34 | спека |
| 12 | `debug_line` | DEBUG | линии/боксы коллайдеров и коридоров ворот | 1 | 1 | 0 | 3 | спека |

Всего 25 линкуемых программ (12 базовых × варианты), ×2 диалекта = 50 бинарных блобов.
Компиляция всех на 8600 GT — 180–350 мс на старте, поэтому кэш обязателен
(`shaders.cache` рядом с конфигом; ключ — hash из манифеста).

Бюджет выведен из минимума WebGL1: `MAX_FRAGMENT_UNIFORM_VECTORS = 16`,
`MAX_VARYING_VECTORS = 8`, `MAX_VERTEX_ATTRIBS = 8`, `MAX_TEXTURE_IMAGE_UNITS = 8`.
Ни одна программа не выходит за 9 vec4 во fragment и 6 varying — запас 1.7× по юниформам.

## 2. Атрибуты и раскладка вершин

Индексы фиксированы и привязываются `glBindAttribLocation` до линковки, чтобы один
`glVertexAttribPointer`-набор работал на всех программах.

| Индекс | Имя | Тип | Формат вершины |
|---:|---|---|---|
| 0 | `a_pos` | vec3 f32 | все |
| 1 | `a_nrm` | vec3 i8 normalized | `RR_VF_WORLD`, `RR_VF_PROP` |
| 2 | `a_uv0` | vec2 f32 | `RR_VF_WORLD`, `RR_VF_PROP`, `RR_VF_SPRITE` |
| 3 | `a_uv1` | vec2 f32 | `RR_VF_WORLD` (lightmap) |
| 4 | `a_color` | vec4 u8 normalized | `RR_VF_PROP` |

`RR_VF_WORLD` = 32 B: `pos` 12, `nrm` 4 (3 + 1 pad), `uv0` 8, `uv1` 8.
`RR_VF_PROP` = 32 B: `pos` 12, `nrm` 4, `color` 4, `uv0` 8, pad 4.
`RR_VF_SPRITE` = 20 B: `pos` 12, `uv` 8.

Полуфлоаты сознательно не используются: `OES_vertex_half_float` есть не везде, а выигрыш
4 байта на вершину не оправдывает ветку совместимости.

## 3. Состояние по проходам

| Проход | Blend | Depth test | Depth write | Cull | Порядок |
|---|---|---|---|---|---|
| WORLD | off | LEQUAL | on | back | material → lightmap page, front-to-back |
| PROPS | off | LEQUAL | on | back | material, front-to-back |
| ALPHA_TEST | off (discard) | LEQUAL | on | none | по кластерам, front-to-back |
| SKY | off | LEQUAL | off | none | последним в opaque-фазе, `z = w` |
| TRANSPARENT | SRC_ALPHA / ONE_MINUS_SRC_ALPHA | LEQUAL | off | none | back-to-front по центру |
| PARTICLE | SRC_ALPHA / ONE (additive) | LEQUAL | off | none | без сортировки |
| DECAL | SRC_ALPHA / ONE_MINUS_SRC_ALPHA | LEQUAL | off | none | после opaque, polygon offset −1 |
| OSD | SRC_ALPHA / ONE_MINUS_SRC_ALPHA | off | off | none | в отдельный RT |
| UI | SRC_ALPHA / ONE_MINUS_SRC_ALPHA | off | off | none | painter order (`layer`) |
| POST A/B | off | off | off | none | fullscreen |

Небо рисуется **последним** среди opaque: при `z = w` и `depthFunc(LEQUAL)` оно закрывает
только незанятые пиксели. Это экономит 25–40 % fill на открытых сценах (см. `perf_budget.md`).

## 4. Ограничения GL 2.1 / ES 1.00 и как они сняты

| Ограничение | Решение |
|---|---|
| Нет `textureLod` | LOD bias через `texture2D(t, uv, bias)` — только desktop; на web bias не используется, LOD задаётся мип-уровнем текстуры |
| Нет VAO в core 2.1 | `ARB_vertex_array_object` если есть (8600 GT: есть), иначе `glVertexAttribPointer` на каждый draw; кэш последнего набора атрибутов |
| Нет integer-арифметики | все индексы и сравнения — float; `step`/`mix` вместо ветвлений там, где это дешевле |
| Нет MRT | один color attachment; OSD и UI — отдельные проходы, не G-buffer |
| `gl_FragDepth` дорог | не пишется нигде; decal — polygon offset |
| `discard` ломает early-Z | alpha-test идёт после opaque и сортируется front-to-back, чтобы максимум пикселей отсекся до вызова шейдера |
| `MAX_FRAGMENT_UNIFORM_VECTORS = 16` | максимум 9 vec4 (post_grade), остальное — константы и атрибуты |
| Нет `precision` в GLSL 1.20 | блок `precision` только под `#ifdef MT_WEBGL` |
| `sin/exp` в шейдере | разрешены (это не симуляция); детерминизм кадра не требуется |
| Динамические циклы запрещены в ES | циклов в шейдерах нет вообще |

## 5. Материалы → программы

`rr_material_class` в `.mtlvl` — это прямой индекс программы:

| `rr_material_class` | Программа | Вариант по флагам материала |
|---|---|---|
| 0 `RR_MAT_WORLD_LIGHTMAP` | `world_lightmap` | `two_sided`→cull off; `detail`→`RR_DETAIL` |
| 1 `RR_MAT_PROP_VERTEXLIT` | `prop_vertexlit` | `emissive`→`RR_EMISSIVE` |
| 2 `RR_MAT_ALPHA_TEST` | `alpha_test` | `wind`→`RR_WIND`, `two_sided`→`RR_TWOSIDED` |
| 3 `RR_MAT_EMISSIVE` | `prop_vertexlit` (`RR_EMISSIVE`) | без освещения, `u_emissive` в overbright |
| 4 `RR_MAT_SKY` | `sky` | `clouds=false`→`RR_NO_CLOUDS` |
| 5 `RR_MAT_SPRITE` | `sprite_gate` | `additive`→`RR_ADDITIVE` |
| 6 `RR_MAT_PARTICLE` | `particle` | `additive`/alpha |
| 7 `RR_MAT_DECAL` | `decal` | `cutout`→`RR_CUTOUT` |

## 6. Что важно не потерять при генерации

1. `#version` и `precision` добавляет генератор; в исходнике их нет (кроме web-блока).
2. Порядок `uniform`-ов не влияет на ABI, но имена фиксированы — рендерер кэширует
   `glGetUniformLocation` по имени и падает с `RR_ERR_GL` при `-1` в debug-сборке.
3. Любая правка текста шейдера меняет hash → инвалидирует кэш. Правки только через PR.
4. `glslangValidator` проверяет ветку 120, ANGLE (headless Chrome) — ветку 100; обе
   обязательны в CI (Agent 08).
