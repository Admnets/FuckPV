# render_retro — производительность и бюджеты

**Статус на 2026-12-16:** Stage 3, срезы 1–12 (T-026, T-027, T-028, T-029, T-030). Реализованы CPU-путь `.mtlvl` без GL
(T-009), офлайн-генератор шейдеров `tools/shader_gen.py` (T-020), детерминированное PNG-превью
`tools/mtool.py preview` (T-021, `map`/`top` без GPU; T-026 добавил `--renderer ref`),
расширенный валидатор уровня (T-022), рантайм шейдеров `rr_shader.c` с C-каталогом и mock-GL
тестом (T-023), GL-ядро слой 1 `rr_core.c` (T-024: жизненный цикл, caps, RT/FBO, качество,
stats, интеграция `rr_shader_init`; только mock-GL), эталонный CPU-растеризатор `rr_ref`
(`src/render/ref/rr_ref.c`) + `mt_ref_render` CLI (T-026, без GL/SDL; PNG собственным
энкодером), `BSPL`/`LEAF`/`PVSD` (`geometry_mode=bsp`, T-027), upload текстур/мешей/уровня
через `rr_gl_api` (T-028, mock-GL), рекурсивный `OCTR`/`SURF→GRID`/LOD (T-030) и C11 `mtbake`
(T-029: `.mtbs`, BVH, прямой свет/небо/AO, dilate, skyline, RGB565). Реальный GL-рендерер
(`rr_init` с реальным GL-контекстом/загрузчиком, компиляция шейдеров реальным драйвером,
`rr_render_frame`, `rr_capture`) ещё не реализован — GPU/FPS/draw-call бюджеты и SSIM `rr_ref`
против GPU/реальных уровней ниже **PENDING** до следующих срезов Stage 3/4; время mock-GL,
генератора, CPU-эталона и `mtbake` на synthetic-сцене не является замером реальной
GPU-компиляции/кадра.

## 1. Шейдерный генератор (T-020, offline)

Машина: Windows x64, GCC 16.2.0 (w64devkit), CMake 4.5.1, Ninja 1.13.2; Python 3.13.3 в
PATH (генератор также проверен Python 3.15.2 — манифест совпадает побайтно). Только
stdlib, без внешних зависимостей.

Команда: `python tools/shader_gen.py --out <dir>` (вход — `shaders/`: 12 программ,
25 вариантов, 50 заголовков + C-каталог `shader_catalog.h/.c` + `shader_manifest.json`).
T-023: генератор 1.1 добавляет каталог (18 material-bindings, 50 блобов); заголовки и поля
`variants[]` манифеста не изменились, поэтому SHA манифеста изменился только из-за строки
`generator`.

| Метрика | Значение |
|---|---:|
| Время генерации (3 прогона, Python 3.13.3) | 344,8 / 355,5 / 370,1 мс |
| Заголовков | 50 (`.glsl120` ×25, `.es100` ×25) |
| Суммарный размер `.h` | 618 068 Б (~604 КБ) |
| Суммарный payload блобов (без NUL) | 94 121 Б |
| `shader_manifest.json` | 11 002 Б, SHA-256 `33a9a6fba7636adf2cf9609b49f84a27d69235cdda0888bcb11072cb96e9ea01` (T-023) |
| `shader_catalog.h` / `shader_catalog.c` | 3 639 Б / 16 464 Б; SHA-256 `5f53c0d7…581af9` / `bd477583…27cef` |
| Самый крупный `.h` | `world_lightmap_detail.es100.b029fd99a6f3c3ae.h` — 19 436 Б |
| Самый маленький `.h` | `debug_line_base.glsl120.bf5a39e40707d041.h` — 4 727 Б |
| Детерминизм | два прогона `cmp` байт-в-байт: 53 файла (50 заголовков + каталог + манифест) равны |
| `shader_gen_test` | 757 проверок (742 в T-020 + каталог), 0 FAIL; ~2,7–3,2 с в ctest |

Заголовки — артефакты сборки (`build/gen/shaders/`), в репозиторий не коммитятся.
Валидация GLSL на этой машине только структурная: `glslangValidator` в PATH отсутствует,
GL/ANGLE/llvmpipe не установлены; тест честно печатает INFO и пропускает компиляцию.
При наличии `glslangValidator` тест автоматически компилирует все 25 вариантов GLSL 120.

## 2. GPU/кадр (PENDING, GL-срез ещё не реализован)

Целевые бюджеты из `research/05_graphics_levels/shaders/README.md` и
`research/01_engine_stack/report.md` §5.6 сохраняются: ≤250 draw calls, ≤150k tris, два
fullscreen-прохода постобработки, 60+ FPS на GPU класса GeForce 8600 GT (GPU 2012+
сопоставимой производительности), VRAM текстур ≤64 МБ. Замеры `rr_render_frame`/GPU и
SSIM `rr_ref` будут заполнены, когда появятся GL-контекст, компиляция/кэш шейдеров,
ресурсы уровня и `rr_ref`; сейчас все эти пункты — PENDING.

## 3. CPU-загрузчик `.mtlvl` (T-009)

Функциональные проверки и бюджеты загрузки — в `tests/unit/test_render_retro_level.c`
(ctest `mtlvl_unit`); отдельных wall-clock замеров `render_retro` в этом срезе не делалось
(GL/уровневые ассеты — следующие срезы). Бюджеты `rr_level_load` (CPU, без GL, без
аллокаций в валидации) сохраняются по `docs/handoff/render_retro.md`.

## 4. `mtool preview` (T-021, offline, без GPU)

Машина: Windows 10 x64, Intel Core i5-7500 (4 ядра, 3,4 ГГц); Python 3.13.3 (zlib 1.3.1);
только stdlib. Замер — subprocess `python tools/mtool.py preview ...` (3 прогона, wall-clock
включая запуск интерпретатора), выводы в `build/`/tmp, PNG в репозиторий не коммитятся.
Вход — `tests/fixtures/mtlvl/example_level.{json,mtlvl}`, 640×360, все overlay по умолчанию.

| Вариант | Время (3 прогона), мс | Размер PNG, Б | PNG SHA-256 (на этой машине) |
|---|---:|---:|---|
| JSON, `map` | 200,2 / 176,1 / 174,5 | 8 172 | `19221f0ac0477da9…` |
| JSON, `top` | 343,7 / 313,9 / 360,6 | 9 393 | `6f647765bab3e4cc…` |
| `.mtlvl`, `map` | 171,4 / 162,4 / 151,5 | 7 806 | `09a2fa50fb734494b1…` |
| `.mtlvl`, `top` | 305,6 / 308,2 / 354,0 | 8 999 | `aecfdf213fd2321c…` |

- Детерминизм: два прогона на одной машине — PNG байт-в-байт равны; `map`/`top` и
  переключение любого overlay меняют PNG. Golden зафиксирован по SHA-256 распакованных
  пикселей `example_level.json` map 640×360: `a21dd861439a70b2…dbb906c` (не зависит от
  версии zlib: Python 3.13/zlib 1.3.1 даёт 8 172 Б, Python 3.15/zlib-ng — 8 174 Б при
  идентичных пикселях; поэтому в `mtool_preview_test` байтовое равенство проверяется между
  двумя прогонами на одной машине, а golden — по пикселям).
- `mtool_preview_test`: 129 проверок, 0 FAIL; ~6 с в ctest (включая 7+ прогонов overlay,
  `top`, негативные кейсы и фикстуры). `mtool.py` не импортирует time/random/сеть/внешние
  пакеты (проверяется AST-тестом).
- GPU/FPS/draw-call бюджеты и SSIM `rr_ref` — по-прежнему **PENDING**: `map`/`top` — это
  CPU-схема без GL, её время не является замером рендера кадра.

## 5. Рантайм шейдеров T-023 (mock-GL, без реального GL)

Машина: Windows 10 x64, Intel Core i5-7500 (4 ядра, 3,4 ГГц), Windows GCC 16.2.0 (w64devkit),
strict-FP, Release; mock-GL таблица `rr_gl_api` в тесте подменяет все GL-вызовы (никакой
GL-библиотеки/контекста нет). Замер — прямой запуск `test_rr_shader.exe` (5 прогонов,
wall-clock, включая старт процесса): **13,6 / 9,5 / 7,1 / 9,9 / 7,0 мс**; в ctest
`render_retro_shader_unit` ~0,2 с.

Что реально измерено:
- 1624 проверки, 0 FAIL; в тесте выполняются 2×25 полных mock-«компиляций» программ
  (50 программ, 100 стадий VS/FS: create_shader → shader_source → compile → статус → link →
  delete shader) для обоих диалектов, плюс точечные сценарии ошибок/кэша/последовательностей;
- инициализация `rr_shader_init` не делает GL-вызовов (только копирование и валидация таблицы),
  кэш — фиксированный массив на 64 записи без `malloc`; разбиение блобов и сравнение
  сгенерированного текста идут на CPU и для 50 блобов занимают доли миллисекунды.

**Честное ограничение:** реальный GL/GLSL-компилятор (драйвер GL 2.1, ANGLE/WebGL1,
`glslangValidator`) на машине не запускался; mock-«компиляция» — это только вызовы указателей
из таблицы и запись/сверка строк, а не парсинг GLSL. Стоимость `glCompileShader`/`glLinkProgram`
12–25 программ на реальном GPU, а также GPU/FPS/draw-call бюджеты и SSIM `rr_ref` остаются
**PENDING** до GL-ядра/следующих срезов Stage 3 и не подменяются этими числами.

## 6. GL-ядро T-024 (mock-GL, без реального GL)

Машина: Windows 10 x64, Intel Core i5-7500 (4 ядра, 3,4 ГГц), Windows GCC 16.2.0 (w64devkit),
strict-FP, Release; Python 3.15.2 для CMake-генерации каталога. Таблица `rr_gl_api`
подменяется полным mock-GL в `tests/unit/test_rr_core.c` (никакой GL-библиотеки/контекста/окна
нет). Замер — прямой запуск `test_rr_core.exe` (5 прогонов, wall-clock, включая старт процесса):
**35,9 / 13,1 / 12,9 / 16,6 / 8,3 мс** (первый — холодный); в ctest `render_retro_core_unit`
~0,01 с (cleanroom), ~0,06 с (stub), ~0,08 с (WASM/Node).

Что реально измерено/проверено:
- **402 проверки, 0 FAIL**; happy-path `rr_init` выполняет ровно **55 mock-GL вызовов**
  (`get_string`×4, `get_integer`×7, `pixel_storei`×1, `gen_textures`×1, `bind_texture`×4,
  `tex_image2d`×3, `tex_parameteri`×12, `gen_framebuffers`×1, `bind_framebuffer`×4,
  `framebuffer_texture2d`×3, `check_framebuffer_status`×2, `get_error`×1, state-reset×13);
  последовательность и счётчики совпадают между двумя прогонами.
- В `rr_core.c` нет аллокаций памяти, нет `double`/libm/`time`/`rand` (проверяется
  `check_symbols.py`: `render_retro` на Windows — 7371 инструкция, на WASM — 18685, нарушений
  нет); caps/RT/FBO/состояние — целочисленная логика и вызовы указателей таблицы. Шейдеры в
  `rr_init` не компилируются (только `rr_shader_init` — копирование таблицы/валидация, без GL).
- Оценка VRAM в `rr_stats.vram_estimate_kb` — арифметическая
  (`ceil(w*h*10/1024)`, 2×RGBA8 + D16), **не** замер GPU: для 1280×720 = 9000 КБ, 640×360 =
  2250 КБ; `rr_resize`/`rr_set_quality` пересчитывают её при пересоздании RT.

**Честное ограничение:** реальный GL-контекст, драйвер/ANGLE/llvmpipe, `glad`/WebGL1-загрузчик
и окно на машине не запускались; mock-FBO/текстуры — это записи в массивах мока, а не выделение
GPU-памяти, а `check_framebuffer_status`/`get_error` возвращают заранее заданные значения.
Стоимость `rr_init` ~3–6 мс (компиляция 12 программ + RT на GPU), время `rr_resize`/
`rr_set_quality` на реальном драйвере, GPU/FPS/draw-call бюджеты и SSIM `rr_ref` остаются
**PENDING** до реального GL-загрузчика/следующих срезов Stage 3 и не подменяются mock-числами.

## 7. CPU-растеризатор `rr_ref` и `mt_ref_render` (T-026, без GL)

Машина: Windows 10 x64, Intel Core i5-7500 (4 ядра, 3,4 ГГц), Windows GCC 16.2.0 (w64devkit),
strict-FP, Release; Python 3.15.2 для ctest-драйверов. Вход — синтетическая фикстура
`tests/fixtures/rr_ref/synthetic_assets.mtlvl` (152 760 Б: 2 меша/48 вершин/24 треугольника,
2 текстуры (RGBA8 + DXT1), 1 RGB565-лайтмап 256×256, 1 SURF + 1 PROP); камера `preview`
(спавн), 640×360. Замер — subprocess `mt_ref_render.exe` (5 прогонов, wall-clock включая
запуск процесса и запись PNG), вывод в `C:\Temp`, PNG в репозиторий не коммитится.

| Метрика | Значение |
|---|---:|
| `mt_ref_render` 640×360, 5 прогонов | 32,4 (холодный) / 25,0 / 23,7 / 24,6 / 25,2 мс |
| Размер PNG (640×360, RGB8, zlib stored) | 691 678 Б |
| SHA-256 PNG (эта машина) | `2926efc33c9a9d7f3fab74ddc3a1e40cef3f2bf594cc75f1f3364a9f090634d5` |
| `rr_ref_hash` кадра 640×360 (формат 0, stride 2560) | `0xf5400af466a682e4` |
| `test_rr_ref.exe` (73 проверки, включая рендеры 160×90) | ~12,6 мс на прогон |
| Память `rr_ref` (create) | `rr_ref` + `uint16_t[3 686 400]` ≈ 7,4 МБ (макс. кадр 2560×1440) |

- Детерминизм: два прогона `mt_ref_render` дают байт-в-байт одинаковый PNG и одинаковый
  `hash=0x…` в stdout; `rr_ref_render` дважды и на двух экземплярах `rr_ref` даёт одинаковые
  пиксели/хеш; смена камеры/сцены/формата меняет `rr_ref_hash`; padding в stride-строках на
  хеш не влияет, но входит заголовок хеша (`format,width,height,stride`).
- PNG без `tIME`/текстовых чанков, только `IHDR/IDAT/IEND`, 8-bit RGB, filter 0, zlib stored
  blocks — **без сжатия**, поэтому размер ≈ `(W*3+1)*H + ~15` Б; это не оптимизированный
  энкодер, а детерминированный stdlib-вход для тестов/превью.
- Тесты/гейты: cleanroom `ctest` 25/25, stub 24/24, WASM 24/24; `check_deps`/`check_flags`/
  `check_symbols` PASS (Windows `rr_ref` 3 433 инструкции, WASM 6 113, double/FMA/libm нет).
- **Что не проверено:** SSIM `rr_ref` против реального GPU/llvmpipe и реальных уровней
  `race_ring`/`bando` (уровни on hold, GPU-рендер ещё не реализован), golden-кадры 9 ракурсов
  (не фиксировались — хеш зависит от геометрии/ассетов фикстуры), производительность на
  больших уровнях (≤150k tris, 1280×720/720p) не мерилась; время 24–25 мс — это CPU-эталон
  на маленькой фикстуре, а не бюджет кадра 60 FPS. Backface culling, билинейная/мип-фильтрация,
  DXT5/ETC1/ASTC, прозрачные проходы, OSD/UI/пост — не реализованы (см. handoff).

## 8. BSP/PVS компилятора `.mtlvl` (T-027, offline, без GPU)

Отдельных wall-clock замеров компиляции/загрузки не делалось. Synthetic bsp-уровень
(`geometry_mode=bsp`: осевое рекурсивное деление `world.bounds`, `BSPL`/`LEAF`/`PVSD`,
консервативный PVS по центрам листьев) компилируется детерминированно (два прогона побайтово
равны): SHA-256 `071785b04d5c04f408be08c039feaa2c648a56ae741f424497f8a82610431339`,
`bsp=63`, `leaves=32`, `pvs_bytes=64`. На момент T-027 grid-фикстура не изменилась (11128 Б,
`content_hash 0xe5294f8db7436ff4`); в T-030 она обновлена до 15816 Б
(`content_hash=0x7a2a3b5f73850db7`, см. §11). PVS для >256 листьев становится all-visible, чтобы
ограничить время офлайн-компиляции; это не бюджет кадра. Время/память компилятора и загрузчика
на больших уровнях (до 4096 листьев) не измерялись; CPU-загрузчик — без аллокаций в валидации,
как T-025.

## 9. GL upload T-028 (mock-GL, без реального GL)

Отдельных wall-clock замеров нет: загрузка проверяется mock-GL-таблицей `rr_gl_api`, реальный
GPU-драйвер и контекст отсутствуют. `render_retro_core_unit` — **842 проверки** (upload
текстур/мешей/уровня, форматы/мипы/row_pitch, бюджеты и ошибки, release/shutdown; комбинированный
main — cleanroom 26/26, stub 25/25). Бюджеты рендерера: 64 МБ текстур, 24 МБ геометрии, 2048
текстур / 4096 мешей / 16 лайтмапов / ≤60000 вершин (условные лимиты, не замер GPU). Стоимость
реального upload и время кадра остаются **PENDING** до T-031/T-032.

## 10. `mtbake` T-029 (offline, synthetic-сцена)

Машина: Windows x64, GCC 16.2.0 (w64devkit), strict-FP, Release; тест `mtbake_core_test` —
**131 проверка**, ctest **~0,8–1,3 с** (synthetic `.mtbs`: 2 поверхности/чарта, BVH из 10
треугольников; два прогона побайтово; det/бюджет/форматы/страница 512²). Замер сделан только
на synthetic-сцене среза 1 (`bounce=0`, однопоточный режим); реальные сцены, `bounce>0`/hero,
`--jobs`-потоки и `--bench` на большой сцене не измерялись. В combined main `mtbake_core_test`
PASS; цель host-only (не собирается в Emscripten).

## 11. OCTR/GRID/LOD T-030 (offline, без GPU)

Отдельных wall-clock замеров нет. После T-030 `example_level.mtlvl` — 15816 Б, 17 секций,
`content_hash=0x7a2a3b5f73850db7`, `source_hash=0xe60c85054bfe1557`; `synthetic_assets.mtlvl` —
152760 Б, SHA-256 `fd5b72be4056ee930d56d2dfecb9f2115138ad2ab4b4a2797aa842ee7f2e5bab`,
`content_hash=0x24579457bc416759`. Тесты: `mtool_mtlvl` 1254 проверки, `mtlvl_unit` 1150;
combined cleanroom 26/26, stub 25/25. Время/память компилятора на больших OCTR/GRID-уровнях и
PVS для >512 ячеек (all-visible) не измерялись; это offline-инструмент, не бюджет кадра.

## 12. `rr_render_frame`/`rr_capture` T-031 (mock-GL, без реального GL)

Отдельных wall-clock замеров нет: кадр строится mock-таблицей `rr_gl_api` (63 поля), GPU-драйвер
и реальный контекст не участвуют. `render_retro_core_unit` — **1132 проверки** (PVS/GRID +
frustum/distance cull, LOD, батчинг, проходы WORLD/PROPS/ALPHA_TEST/SKY/TRANSPARENT,
uniforms/attribs/draw, stats, capture RGBA8/RGB8/stride/ошибки, детерминизм последовательности
mock-вызовов). Combined cleanroom 27/27, stub 26/26. Стоимость реального кадра, FPS, VRAM и
SSIM `rr_ref` остаются **PENDING** до реального GL/llvmpipe.

## 13. Реальный GL smoke T-032 (Windows RX 550)

Локальный `mt_gl_smoke` на Windows x64, скрытое окно WGL: `GL_VENDOR=ATI Technologies Inc.`,
`GL_RENDERER=Radeon RX550/550 Series`, `GL_VERSION=4.6.0 Compatibility Profile Context
25.8.1.250617`, `GLSL=4.60`. synthetic-уровень, кадр 640×360: `draw_calls=3`, `triangles=26`,
`batches=3`, `state_changes=7`, `pvs_leafs=4`, `visible_leafs=4`, `objects_culled=0`,
`objects_drawn=2`, `overflow_cmds=0`, `hash=0x1d820dbba7be50b6`, PNG **691 678 Б**.
`mt_gl_smoke_test` — **62 проверки**; combined cleanroom 27/27, stub 26/26, WASM 24/24.
**Честное ограничение:** это smoke корректности, а не перф-замер: FPS/VRAM и SSIM не снимались;
Linux EGL/GLX и llvmpipe не запускались (нет Linux/llvmpipe в среде), WebGL1 — только
компиляционная заглушка. Бюджеты ≤250 draw calls, ≤150k tris, 60 FPS, VRAM ≤64 МБ — **PENDING**.

## 14. `mtbake` bounce/hero T-033 (offline, synthetic-сцена)

Машина: Windows x64, GCC 16.2.0 (w64devkit), strict-FP, Release; `mtbake_core_test` —
**171 проверка**, ctest **~2,1 с** (synthetic `.mtbs`: 2 поверхности/чарта, тесты bounce=0/1/2,
hero/`--no-hero`, детерминизм, бюджеты/коды). `--jobs` остаётся однопоточным, байты от jobs не
зависят. Combined cleanroom 27/27, stub 26/26. Реальная большая сцена, потоки и `--bench` на
ней не измерялись; это offline-инструмент, не бюджет кадра.
