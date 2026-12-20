# shaders/ — набор программ render_retro

Один источник GLSL на все платформы. Генератор `tools/shader_gen.py` (Python 3.11+, только
стандартная библиотека) читает `variants.json`, раскрывает `//#include`, выполняет
мини-препроцессор, подставляет `#version 120` (desktop) либо `#version 100` + блок `precision`
(WebGL1), считает FNV-1a64 и пишет заголовки в `build/gen/shaders/`. Исходник обязан оставаться
в общем подмножестве GLSL 1.20 / GLSL ES 1.00.

Две стадии в одном файле разделяются строкой-маркером `//#stage fragment`
(`stage_split_marker` в `variants.json`). До маркера — vertex, после — fragment.

## 1. Состав

| # | Программа | Проход | Назначение | VS vec4 | FS vec4 | FS tex | FS ALU | Статус |
|---|---|---|---|---:|---:|---:|---:|---|
| 1 | `world_lightmap` | WORLD | BSP/сетка, diffuse × (lightmap + ambient) × CAO; `u_roll` (T-083); T-120: rect LM/overbright в VS | 10 | 3 | 3 | 26 | исходник (референс) |
| 2 | `prop_vertexlit` | PROPS | статические/динамические пропы, vertex light + 1 направленный; `u_roll` (T-083) | 10 | 5 | 1 | 18 | исходник |
| 3 | `alpha_test` | ALPHA_TEST | листва, баннеры, сетки: discard, две стороны, ветер; `u_roll` (T-083) | 9 | 5 | 1 | 24 | исходник (референс) |
| 4 | `sky` | SKY | fullscreen-квад: градиент zenith→horizon (INFO), солнце, процедурные облака; T-120: `sqrt(h)` и repeated-squaring солнца | 1 | 9 | 2 | 48 | исходник |
| 5 | `sprite_gate` | TRANSPARENT | билборды: номера ворот, маркеры КП, диски пропеллеров; `u_roll` (T-083) | 7 | 4 | 1 | 14 | исходник |
| 6 | `particle` | TRANSPARENT | конфетти, пыль, брызги (CPU-симуляция, 4 верт/частицу); `u_roll` (T-083) | 5 | 3 | 1 | 10 | исходник |
| 7 | `decal` | WORLD (после opaque) | blob-тень дрона, проецируемая тень ворот; `u_roll` (T-083) | 4 | 3 | 1 | 12 | исходник |
| 8 | `osd_glyph` | OSD | глифы 12×18 из атласа 256×512 (`GL_ALPHA`/R8), канон MAX7456 (0=bg, 1/3=transparent, 2=fg), палитра/инверсия/bold | 1 | 4 | 1 | 9 | расширен T-071 (parity-правка референса) |
| 9 | `ui_quad` | UI | меню/гараж: текст и панели через `rr_draw_list` | 1 | 3 | 1 | 6 | исходник |
| 10 | `post_optics` | POST 1 (оптика) | линза (Brown-Conrady через LUT 256×1), хроматическая аберрация (`RR_NO_CA` для LOW), motion blur 4 тапа (`RR_MOTION`, T-083/ADR-036), visibility prep на внутреннем RT до OSD burn-in (`RR_VIS_CONTRAST`/`RR_VIS_PRESHARP`, T-116), линзовая виньетка и border falloff; сцена → FBO postA | 0 | 4 | 2 | 36 | выделен в T-081 (ADR-035) из `post_distort` (parity с research); motion-варианты в T-083; T-116 visibility |
| 11 | `post_vtx` | POST 2 (VTX) | аналоговый канал T-070/T-081 (sync/tear/roll, chroma/ringing, шум, ghost, снег, виньетка, грязь, насыщенность, AGC, interlace); вариант `clean` (`RR_POST_VTX_CLEAN`) — нейтральная копия при `analog == NULL`; T-115 compile-time варианты `vignette` (`RR_POST_VTX_VIGNETTE`), `vignette_interlace` (+`RR_POST_VTX_INTERLACE`, medium@40 дБ без тождественного AGC) и `vignette_interlace_agc` (+`RR_POST_VTX_AGC`, gain≠1); `base` — fallback для остальных комбинаций; postA (с вожжённым OSD) → FBO postB | 0 | 8 | 1 | 64 | выделен в T-081 (ADR-035) из `post_distort`; T-115 специализации |
| 12 | `post_grade` | POST 3 (грейд) | lift/gamma/gain, насыщенность, dither 16 бит, скан-линии (HIGH), композит OSD (зарезервировано); T-115 `RR_GRADE_IDENTITY` (без `pow`/насыщенности при identity-параметрах, OSD/скан-линии/dither сохраняются) и `RR_NO_DITHER`; T-118 `RR_GRADE_NO_OSD` (без runtime-ветки OSD-композита, dither по `v_uv` от viewport, clamp убран — framebuffer RGBA8 клампит сам); `base` — fallback для не-identity; postB/postA/scene → default framebuffer | 1 | 9 | 3 | 34 | исходник; T-115/T-118 специализации |
| 13 | `post_final` | POST FINAL (T-118) | fused-проход `post_vtx/clean` + identity `post_grade` в 1080p (без postB): `u_scene`, scanlines (`HIGH`, `RR_NO_SCANLINES`), dither по `v_uv` (`RR_NO_DITHER`), без runtime-ветвлений; только для clean VTX (эффекты vignette/interlace/AGC остаются в `post_vtx` на внутреннем RT); при scanlines+dither off заменяется аппаратным `glBlitFramebuffer` | 0 | 6 | 2 | 22 | T-118 |
| 14 | `debug_line` | DEBUG | линии/боксы коллайдеров и коридоров ворот | 1 | 1 | 0 | 3 | исходник |

Всего 62 линкуемых программы (14 базовых × варианты), ×2 диалекта = 124 `char[]`-блоба.
Три референсных исходника (`world_lightmap.glsl`, `alpha_test.glsl`, `osd_glyph.glsl`)
перенесены из `research/05_graphics_levels/shaders/src/`; `post_distort.glsl` в T-070 был
расширен аналоговыми правками, а в T-081 (ADR-035) разделён на `post_optics.glsl` (оптика;
фрагмент совпадает с research-фрагментом после документированных правок `RR_NO_CA`/clamp) и
`post_vtx.glsl` (аналоговый канал T-070, без линзы). `world_lightmap.glsl` и `alpha_test.glsl`
в T-042 дополнены паритетными правками для реальных уровней, `osd_glyph.glsl` в T-071 —
каноническим декодером MAX7456 и палитрой/инверсией/bold при сохранении vertex-стадии
research (см. `tests/tooling/test_shader_gen.py` и `docs/handoff/render_retro.md`):
`u_tint`/`u_uv`/`u_lm_rect` (материал и rect лайтмапа), `u_normal` и недостающие объявления
`u_sun`/`u_sun_color` во fragment-стадии `alpha_test`; в `post_vtx` — `u_sig`/`u_ghost`/`u_look`/
`u_disp`/`u_feat`/`u_feat2`/`u_feat3`/`u_anim` и аналоговые ветки; в `osd_glyph` фрагмент
читает `.a` атласа `GL_ALPHA`, декодирует `0=bg, 1/3=transparent, 2=fg`, переключает
`u_opts.x` (инверсия `0↔2`) и `u_opts.y` (font 1 bold = 1-texel dilation).
`variants.json` — копия канона из research; в T-060 у `sky` поднят `fs_uniform_vec4` до 9
(добавлен `u_horizon` из `INFO.horizon_color`), в T-070 у `post_distort` — до 10; в T-081
`post_optics` — 4 vec4 + 2 сэмплера (motion/visibility-варианты; base/no_ca — 2 vec4), `post_vtx` — 8 vec4 + 1 сэмплер (оба в пределах 16 vec4
минимума WebGL1), `post_grade` — 7 vec4 + 3 сэмплера. Число программ/вариантов изменилось
в T-081: 13/27/54 (было 12/25/50); в T-083 добавлены motion-варианты `post_optics`
и `u_roll` в VS сцены: 13/29/58; в T-115 добавлены compile-time пост-варианты `post_vtx`
(+3) и `post_grade` (+6): 13/38/76; в T-116 добавлены visibility-варианты `post_optics`
(+12): 13/50/100; в T-118 добавлены `post_grade` no-OSD (+8) и программа `post_final`
(+4): **14/62/124**.

Матрица T-115/T-116 (компактная): `post_optics` — 4 базовых (`base`/`no_ca`/`motion`/
`no_ca_motion`) × 4 visibility-режима (`off`/`contrast`/`presharp`/`contrast_presharp`,
defines `RR_VIS_CONTRAST`/`RR_VIS_PRESHARP`; CA и visibility выбираются на CPU по
фактической активности: флаг, качество ≠ LOW, ненулевой сдвиг, переключатель CA); `post_vtx` — `base`, `clean`, `vignette`, `vignette_interlace`,
`vignette_interlace_agc` (vignette→AGC→interlace в том же порядке/формулах, что в base;
identity-AGC при |gain−1|<1e-4 отбрасывается, sat=1 требуется для специализаций);
`post_grade` — 2×2×2×2: {identity, base} × {scanlines, no_scan} × {dither, no_dither} ×
{OSD-композит, no-OSD} (`identity`, `identity_no_scan`, `identity_no_dither`,
`identity_no_scan_no_dither`, `base`, `no_scan`, `no_dither`, `no_scan_no_dither` —
T-115 с runtime OSD-веткой; `*_no_osd`/`no_osd`/`no_scan_no_osd`/`no_dither_no_osd`/
`no_scan_no_dither_no_osd` — T-118 `RR_GRADE_NO_OSD`; ядро всегда берёт no-OSD и
кладёт начало/размер viewport в `u_osd_params.yz`/`u_dither_params.yz`).
`post_final` — `clean` × {scanlines, no_scan} × {dither, no_dither} (`clean_no_scan_no_dither`,
`clean_no_scan_dither`, `clean_scan_no_dither`, `clean_scan_dither`); только clean VTX,
эффекты не встраиваются (на 9600 GT 1080p-эффекты дороже внутреннего RT на +3…+7 мс).
`identity` не удаляет OSD-композит, скан-линии и dither; dither/CRT отключаются только
переключателями `RR__POST_FX_*`.

**T-120 (сцена/небо/world-шейдеры, своих новых вариантов/битов нет; после merge с T-118 каталог — 14 программ / 62 варианта / 124 блоба):**
- `sky.glsl`: `pow(h,0.55)` заменён на `sqrt(h)` (h^0.5; максимальная ошибка веса
  градиента 0.035, ≤5/255 по цвету неба; SSIM/outlier golden не ослаблены), `pow(sd,256)` и
  `pow(sd,8)` — общим repeated squaring (8 умножений, `sd^8` переиспользуется); ветка
  `dir.y < 0` сохранена (branchless `step/mix` на 9600 GT оказался ~2.5 мс медленнее).
  Шумовые выборки облаков — только в `base`; рантайм (`rr_render_frame`) всегда выбирает
  compile-time `sky_no_clouds`, поэтому в горячем кадре их нет.
- `world_lightmap.glsl`: маппинг `u_lm_rect` в атлас лайтмапа и множитель overbright
  (`u_lm.x`) перенесены в вершинную стадию (`v_uv1` уже в rect, `v_light.a = ca*overbright`);
  во фрагменте остались только 3 выборки текстур (diffuse/lightmap/detail), без remap
  UV лайтмапа и без runtime-ветвлений; `RR_FOG_EXP2` стал compile-time веткой в VS (как у
  `prop_vertexlit`). Varyings остались 4 (лишний `v_uv_det` на 9600 GT оказался медленнее).
- `alpha_test.glsl`: `RR_FOG_EXP2` — compile-time ветка в VS; включение alpha-test и
  двусторонность без runtime-ветвлений (`step`/тернарный select), `discard` сохранён.
- A/B на GeForce 9600 GT 1920×1080 (NO_POST scene bench): сцена −0.6…−1.1 мс
  (5–7 %), полный кадр — см. `docs/perf/render_retro.md` §31.

Бюджет выведен из минимума WebGL1: `MAX_FRAGMENT_UNIFORM_VECTORS = 16`,
`MAX_VARYING_VECTORS = 8`, `MAX_VERTEX_ATTRIBS = 8`, `MAX_TEXTURE_IMAGE_UNITS = 8`.
Таблица `VS vec4`/`FS vec4` — целевые оценки из `variants.json`; фактические объявления
в исходниках: FS не выходит за 10 vec4 (`post_vtx` — 8 vec4 + 1 сэмплер, `post_optics` — до 4 vec4 +
2 сэмплера, `post_grade` — 7 vec4 + 3 сэмплера, `post_final` — 6 vec4 + 2 сэмплера);
`decal` (VS: `u_mvp` + `u_decal` = 5 vec4) и `debug_line` (VS: `u_view_proj` = 4 vec4)
превышают целевые 3/1 vec4 на 1–3 vec4 (далеко от лимита 128); `sky` — `mat4 u_inv_vp`
+ 5 vec4 (`u_cam_pos`, `u_sun`, `u_sun_color`, `u_zenith`, `u_horizon`) = 9 vec4 (T-060:
горизонт берётся из `INFO.horizon_color`, как и в `rr_ref`). Это отмечено в handoff как
отклонение среза.

## 2. Атрибуты и раскладка вершин

Индексы фиксированы и привязываются `glBindAttribLocation` до линковки, чтобы один
`glVertexAttribPointer`-набор работал на всех программах.

| Индекс | Имя | Тип | Формат вершины |
|---:|---|---|---|
| 0 | `a_pos` | vec3 f32 (vec2 для fullscreen/UI/OSD) | все |
| 1 | `a_nrm` | vec3 i8 normalized | `RR_VF_WORLD`, `RR_VF_PROP` |
| 2 | `a_uv0` | vec2 f32 | `RR_VF_WORLD`, `RR_VF_PROP`, `RR_VF_SPRITE` |
| 3 | `a_uv1` | vec2 f32 | `RR_VF_WORLD` (lightmap) |
| 4 | `a_color` | vec4 u8 normalized | `RR_VF_PROP` |

`RR_VF_WORLD` = 32 B: `pos` 12, `nrm` 4 (3 + 1 pad), `uv0` 8, `uv1` 8.
`RR_VF_PROP` = 32 B: `pos` 12, `nrm` 4, `color` 4, `uv0` 8, pad 4.
`RR_VF_SPRITE` = 20 B: `pos` 12, `uv` 8.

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
только незанятые пиксели.

## 4. Ограничения GL 2.1 / ES 1.00 и как они сняты

| Ограничение | Решение |
|---|---|
| Нет `textureLod` | LOD bias через `texture2D(t, uv, bias)` — только desktop; на web bias не используется |
| Нет VAO в core 2.1 | `ARB_vertex_array_object` если есть, иначе `glVertexAttribPointer` на каждый draw |
| Нет integer-арифметики | все индексы и сравнения — float; `step`/`mix` вместо ветвлений |
| Нет MRT | один color attachment; OSD и UI — отдельные проходы |
| `gl_FragDepth` дорог | не пишется нигде; decal — polygon offset |
| `discard` ломает early-Z | alpha-test идёт после opaque и сортируется front-to-back |
| `MAX_FRAGMENT_UNIFORM_VECTORS = 16` | максимум 8 vec4 (`post_vtx`, +1 сэмплер = 9/16), `post_optics` до 4 vec4 + 2 сэмплера = 6/16, `post_grade` 7 vec4 + 3 сэмплера = 10/16; остальное — константы и атрибуты |
| Нет `precision` в GLSL 1.20 | блок `precision` только в web-ветке префикса (и в референсных web-блоках) |
| `sin/exp` в шейдере | разрешены (детерминизм кадра не требуется) |
| Динамические циклы запрещены в ES | циклов нет; в `post_optics` motion-варианта (`RR_MOTION`) — только константный цикл 4 тапа (допустим в GLSL ES 1.00) |

## 5. Материалы → программы

`rr_material_class` в `.mtlvl` — прямой индекс программы:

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

## 6. Атрибуты и униформы (новые программы)

| Программа | Атрибуты | Униформы VS | Униформы FS | Варианты (defines) |
|---|---|---|---|---|
| `prop_vertexlit` | `a_pos`, `a_nrm`, `a_uv0`, `a_color` | `u_mvp`, `u_normal`, `u_fog` | `u_albedo`, `u_sun`, `u_sun_color`, `u_ambient`, `u_emissive` (`RR_EMISSIVE`), `u_fog_color` | `base`, `RR_EMISSIVE`, `RR_FOG_EXP2` |
| `sky` | `a_pos` (vec2) | — | `u_inv_vp`, `u_cam_pos`, `u_sun`, `u_sun_color`, `u_zenith`, `u_horizon`, `u_noise` (кроме `RR_NO_CLOUDS`) | `base`, `RR_NO_CLOUDS` |
| `sprite_gate` | `a_pos`, `a_uv0` | `u_mvp`, `u_color`, `u_fade` | `u_atlas`, `u_tint`, `u_params` | `base`, `RR_ADDITIVE` |
| `particle` | `a_pos`, `a_uv0`, `a_color` | `u_mvp` | `u_particle`, `u_tint`, `u_params` | `alpha`, `RR_ADDITIVE` |
| `decal` | `a_pos`, `a_uv0` | `u_mvp`, `u_decal` | `u_mask`, `u_color`, `u_params` | `blob`, `RR_CUTOUT` |
| `ui_quad` | `a_pos`, `a_uv0`, `a_color` | `u_ortho` | `u_tex` (кроме `RR_UNLIT`), `u_tint`, `u_params` | `RR_UNLIT` (solid), `textured` |
| `world_lightmap` | `a_pos`, `a_nrm`, `a_uv0`, `a_uv1`, `a_ca` | `u_mvp`, `u_fog`, `u_ambient`, `u_uv`, `u_roll`, `u_lm`, `u_lm_rect` (T-120) | `u_diffuse`, `u_lightmap`, `u_detail` (`RR_DETAIL`), `u_lm` (`RR_DETAIL`), `u_fog_color`, `u_tint` | `base`, `RR_DETAIL`, `RR_FOG_EXP2` |
| `prop_vertexlit` | `a_pos`, `a_nrm`, `a_uv0`, `a_color` | `u_mvp`, `u_normal`, `u_fog`, `u_roll` | `u_albedo`, `u_sun`, `u_sun_color`, `u_ambient`, `u_emissive` (`RR_EMISSIVE`), `u_fog_color`, `u_tint`, `u_static` | `base`, `RR_EMISSIVE`, `RR_FOG_EXP2` |
| `alpha_test` | `a_pos`, `a_nrm`, `a_uv0`, `a_color` | `u_mvp`, `u_normal`, `u_wind`, `u_time`, `u_fog`, `u_sun`, `u_sun_color`, `u_roll` | `u_albedo`, `u_alpha`, `u_fog_color`, `u_ambient`, `u_sun`, `u_sun_color`, `u_tint` | `base`, `RR_WIND`, `RR_WIND`+`RR_FOG_EXP2` |
| `sprite_gate` | `a_pos`, `a_uv0` | `u_mvp`, `u_color`, `u_fade`, `u_roll` | `u_atlas`, `u_tint`, `u_params` | `base`, `RR_ADDITIVE` |
| `particle` | `a_pos`, `a_uv0`, `a_color` | `u_mvp`, `u_roll` | `u_particle`, `u_tint`, `u_params` | `alpha`, `RR_ADDITIVE` |
| `decal` | `a_pos`, `a_uv0` | `u_mvp`, `u_decal`, `u_roll` | `u_mask`, `u_color`, `u_params` | `blob`, `RR_CUTOUT` |
| `post_optics` | `a_pos` (vec2) | — | `u_scene`, `u_lens_lut`, `u_lens`, `u_aspect`, `u_motion` (`RR_MOTION`), `u_vis` (`RR_VIS_*`) | `base`, `RR_NO_CA`, `motion` (`RR_MOTION`), `no_ca_motion`; T-116: +12 вариантов `contrast`/`presharp`/`contrast_presharp` × {CA/no_ca} × {motion/no_motion} |
| `post_vtx` | `a_pos` (vec2) | — | `u_scene`, `u_sig`, `u_ghost`, `u_look`, `u_disp`, `u_feat`, `u_feat2`, `u_feat3`, `u_anim` | `base`, `RR_POST_VTX_CLEAN`, `vignette` (`RR_POST_VTX_VIGNETTE`), `vignette_interlace` (+`RR_POST_VTX_INTERLACE`), `vignette_interlace_agc` (+`RR_POST_VTX_AGC`) |
| `post_grade` | `a_pos` (vec2) | — | `u_scene`, `u_osd`, `u_dither`, `u_lift`, `u_gamma`, `u_gain`, `u_scan`, `u_osd_params`, `u_dither_params` | T-115: `base`, `no_scan`, `no_dither` (`RR_NO_DITHER`), `no_scan_no_dither`, `identity` (`RR_GRADE_IDENTITY`), `identity_no_scan`, `identity_no_dither`, `identity_no_scan_no_dither`; T-118: +8 `*_no_osd`/`no_osd` (`RR_GRADE_NO_OSD`) |
| `post_final` | `a_pos` (vec2) | — | `u_scene`, `u_dither`, `u_dither_params`, `u_osd_params` (dither), `u_scan` (scanlines) | `clean_no_scan_no_dither`, `clean_no_scan_dither`, `clean_scan_no_dither`, `clean_scan_dither` |
| `debug_line` | `a_pos`, `a_color` | `u_view_proj` | `u_color` | `base` |

Имена униформов референсных/выделенных программ (`world_lightmap`, `alpha_test`,
`osd_glyph`, `post_optics`, `post_vtx`) — в комментариях заголовков исходников; в T-042 к
`world_lightmap` добавлены `u_uv`, `u_tint`, `u_lm_rect`, к `alpha_test` — `u_normal`, `u_sun`,
`u_sun_color`, `u_tint`. К `prop_vertexlit` добавлены `u_tint` и `u_static` (ветка статики
world-формата). В T-070/T-081 `post_vtx` получил `u_sig` (noise/snow/chroma_bleed/ringing),
`u_ghost` (ghost/offset_px/sync_jitter/tear), `u_look` (saturation/vignette/ca_px/dirt),
`u_disp` (roll_lines_s/agc_gain/interlace), `u_feat`/`u_feat2`/`u_feat3` (0/1-флаги `MT_POSTF_*`)
и `u_anim` (width/height/time_s/noise_seed); `post_optics` — `u_scene`, `u_lens_lut`, `u_lens`,
`u_aspect`, в T-116 — `u_vis` (contrast/presharp и texel внутреннего RT). В T-071 `osd_glyph` использует `u_atlas` (`.a`, GL_ALPHA), `u_fg`/`u_bg` (палитра с
alpha), `u_opts` (`x` инверсия, `y` font) и `u_ortho` (маппинг логического ROI 720×576 на
viewport).

## 7. Генератор `tools/shader_gen.py`

```text
python tools/shader_gen.py [--shaders shaders] [--out build/gen/shaders]
                           [--manifest build/gen/shaders/shader_manifest.json]
```

Коды возврата: `0` — успех, `1` — ошибка (нет файла, битый JSON, выход `#include` за
`shaders/src`, ошибка препроцессора, запрещённая конструкция, ошибка записи). При ошибке
заголовки не пишутся: сначала формируются все выходы в памяти, затем запись.

Шаги для каждого варианта и диалекта:
1. `//#include "..."` раскрывается рекурсивно (путь относительно включающего файла, только
   внутри `shaders/src/`; `..`, абсолютные пути, `\` и циклы запрещены; `#pragma once`
   пропускает повторное включение).
2. Текст нормализуется: BOM удаляется, CRLF/CR → LF.
3. Мини-препроцессор: `#define` (object-like), `#undef`, `#ifdef`/`#ifndef`/`#if`/`#elif`/
   `#else`/`#endif`, `#error`, `#pragma once`. В `#if` допустимы только `defined(X)`, целые
   литералы, `!`, `&&`, `||`, `==`, `!=` и скобки. `//#include` внутри неактивной ветки
   пропускается.
4. Выход: desktop — `#version 120\n#define MT_DESKTOP 1\n` + тело; web — `#version 100\n
   #define MT_WEBGL 1\n` + блок `precision` из research §5.1 + тело.
5. FNV-1a64 считается по UTF-8 байтам: `dialect=<d>\n` + отсортированные строки
   `define=<name>\n` + `---\n` + итоговый текст. Хеш — 16 hex-символов.
6. Заголовок `build/gen/shaders/<program>_<variant>.<dialect>.<hash>.h` содержит
   `static const char rr_shader_<program>_<variant>_<dialect>_src[] = { ... , 0x00 };`
   (NUL-terminated). Stage-маркер сохраняется в теле: рендерер делит блоб по нему и
   компилирует стадии отдельно, подставляя тот же префикс (`#version`/`#define`/`precision`)
   к fragment-части (в одном массиве лежит общий префикс + обе стадии).
7. `build/gen/shaders/shader_manifest.json`: `format_version` (1), `generator`
   (`tools/shader_gen.py 1.1`), `variants[]` → `name`, `program`, `variant`, `defines`,
   `dialects.glsl120|es100` → `{file, hash}`. Файлы и JSON детерминированы (два прогона
   байт-в-байт); сгенерированные заголовки — артефакт сборки, в репозиторий не коммитятся.
8. `build/gen/shaders/shader_catalog.h` + `shader_catalog.c` (T-023): метаданные 14 программ,
   62 вариантов × 2 диалекта (124 блоба с длиной, hash/hash64 и NUL-terminated `source`),
   префиксы диалектов (`prefix`, `prefix_length`) и таблица material bindings (18 правил:
   `material_class` 0…7 → вариант по `flags_mask/flags_value`; биты 0…5 — канонические
   `MATL.flags`, биты 8…12 — внутренние селекторы `detail`, `wind`, `no_clouds`, `cutout`,
   `fog_exp2`). `shader_catalog.c` включает все 124 заголовка; рантайм `src/render/rr_shader.c`
   делит блоб по `//#stage fragment` и компилирует стадии через таблицу GL-функций.
   В T-083 добавлен define-бит `RR_MOTION` (`1<<12`), в T-115 — биты `RR_POST_VTX_VIGNETTE`
   (`1<<13`), `RR_POST_VTX_INTERLACE` (`1<<14`), `RR_POST_VTX_AGC` (`1<<15`),
   `RR_GRADE_IDENTITY` (`1<<16`), `RR_NO_DITHER` (`1<<17`), в T-116 — `RR_VIS_CONTRAST`
   (`1<<18`), `RR_VIS_PRESHARP` (`1<<19`), в T-118 — `RR_GRADE_NO_OSD` (`1<<20`); число
   блобов — 124 (14 программ/62 варианта).

Запрещённые конструкции (проверяются по коду без комментариев, ошибка с файлом/строкой):
`in`/`out`, `texture(`, `textureLod(`, `texture2DLod(`, `textureCubeLod(`, `layout(`,
`gl_FragData`, `gl_FragDepth`, производные `dFdx`/`dFdy`/`fwidth`, `uint`, `uvec*`,
конструкторы `ivec*`.

## 8. Что важно не потерять при генерации

1. `#version` и `precision` добавляет генератор; в исходнике их нет (кроме референсного
   web-блока в 4 перенесённых файлах).
2. Порядок `uniform`-ов не влияет на ABI, но имена фиксированы — рендерер кэширует
   `glGetUniformLocation` по имени и падает с `RR_ERR_GL` при `-1` в debug-сборке.
3. Любая правка текста шейдера меняет hash → инвалидирует кэш. Правки только через PR.
4. Валидация: `tests/tooling/test_shader_gen.py` (ctest `shader_gen_test`) проверяет
   структуру, препроцессор, запреты и детерминизм; при наличии `glslangValidator` в PATH
   дополнительно компилирует ветку GLSL 120. На машине без `glslangValidator`/ANGLE
   (GL/библиотек нет) валидация только структурная — проверка ANGLE/WebGL1 в CI позже.
