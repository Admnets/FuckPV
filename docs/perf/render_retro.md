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

## 15. Перф-замеры T-035: реальный GL (Windows RX 550) и CPU `rr_ref` 720p

**Статус:** T-035, Stage 3 срез 17. Измерение сделано на реальном GL-контексте через
`mt_gl_smoke --bench N`; числа ниже — фактические wall-clock замеры, не оценки и не
симуляция. Рендерер, шейдеры, `include/mt_api/` и `research/` не менялись.

### 15.1 Методика `--bench N`

`mt_gl_smoke` (C17, без новых зависимостей) после одной загрузки уровня (`rr_level_load`),
создания скрытого окна WGL и GL-контекста, `rr_gl_api_load`, `rr__core_bind_gl`, `rr_init`
(GLSL 120, `RR_QUALITY_MEDIUM`) и `rr_upload_level`:
1. выполняет 3 прогревочных кадра `rr_render_frame` с `RR_FLAG_NO_POST` (без `RR_FLAG_CAPTURE`);
2. синхронизирует GPU `glFinish` (указатель берётся через приватный хук платформы
   `mt__platform_gl_proc("glFinish")`, без GL-заголовков в рендерере);
3. запускает таймер (`QueryPerformanceCounter` на Windows, `clock_gettime(CLOCK_MONOTONIC)`
   на POSIX), рендерит N кадров с `RR_FLAG_NO_POST`; только последний кадр выставляет
   `RR_FLAG_CAPTURE` (флаг не влияет на отрисовку, только разрешает `rr_capture`);
4. снова вызывает `glFinish`, останавливает таймер и считает `total_ms`, `ms_per_frame`,
   `fps`;
5. **вне замера** один раз вызывает `rr_get_stats`, `rr_capture`, `rr_ref_hash` и пишет PNG
   (собственный stdlib-энкодер) — чтение пикселей и запись PNG в FPS не входят;
6. печатает строку `mt_gl_smoke: BENCH frames=… warmup=3 width=… height=… total_ms=…
   ms_per_frame=… fps=… draw_calls=… triangles=… batches=… state_changes=… pvs_leafs=…
   visible_leafs=… objects_culled=… objects_drawn=… overflow_cmds=… texture_bytes=…
   buffer_bytes=… vram_estimate_kb=… hash=0x… out=… bytes=…`.

Без `--bench` поведение и stdout прежние (`mt_gl_smoke: OK …`), PNG/хеш не меняются.
Время — wall-clock; синхронизация `glFinish` включаена в замер, поэтому это время
завершения GPU-работы кадров, а не только CPU-отправки команд. `mt_gl_swap` в цикле
`--bench` не вызывается (кадр рисуется в FBO, скрытое окно не презентовалось), поэтому
vsync/композитор в замер не входят. В кадре `--bench` нет постобработки (`NO_POST`),
OSD, UI, частиц и draw-list — это ограничение текущего среза Stage 3 (D-30), а не
полный кадр игры.

### 15.2 Железо и контекст

- ОС: Windows 10 Домашняя x64, build 19045; CPU: Intel Core i5-7500 @ 3,40 ГГц (4 ядра).
- GPU: `GL_VENDOR=ATI Technologies Inc.`, `GL_RENDERER=Radeon RX550/550 Series`,
  `GL_VERSION=4.6.0 Compatibility Profile Context 25.8.1.250617`, `GLSL=4.60`
  (драйвер Windows 31.0.21923.11000). Контекст — compatibility GL 4.6, но рендерер
  использует диалект `RR_SHADER_GLSL120` и путь GL 2.1.
- Сборка: Windows GCC 16.2.0 (w64devkit), CMake 4.5.1, Ninja, Release, strict-FP;
  Python 3.15.2 для ctest-драйвера.
- Вход: `tests/fixtures/rr_ref/synthetic_assets.mtlvl` (152 760 Б: 2 меша/48 вершин/
  24 треугольника, 2 текстуры, 1 лайтмап 256×256, 1 SURF + 1 PROP), камера `preview`,
  `N=600`, warmup 3, 3 прогона на каждое разрешение. PNG и временные файлы в репозиторий
  не коммитились (каталог `C:\Temp`).

### 15.3 Фактические замеры GPU-кадра

| Разрешение | Прогон | total_ms | ms/кадр | FPS | draw_calls | triangles | batches | state_changes | texture_bytes | buffer_bytes | vram_estimate_kb | hash |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---|
| 640×360 | 1 | 73,619 | 0,1227 | 8 150,09 | 3 | 26 | 3 | 7 | 149 504 | 1 680 | 2 250 | `0x1d820dbba7be50b6` |
| 640×360 | 2 | 60,787 | 0,1013 | 9 870,52 | 3 | 26 | 3 | 7 | 149 504 | 1 680 | 2 250 | `0x1d820dbba7be50b6` |
| 640×360 | 3 | 61,699 | 0,1028 | 9 724,68 | 3 | 26 | 3 | 7 | 149 504 | 1 680 | 2 250 | `0x1d820dbba7be50b6` |
| 1280×720 | 1 | 142,767 | 0,2379 | 4 202,67 | 3 | 26 | 3 | 7 | 149 504 | 1 680 | 9 000 | `0xef10df284c30fd1d` |
| 1280×720 | 2 | 141,814 | 0,2364 | 4 230,88 | 3 | 26 | 3 | 7 | 149 504 | 1 680 | 9 000 | `0xef10df284c30fd1d` |
| 1280×720 | 3 | 145,264 | 0,2421 | 4 130,42 | 3 | 26 | 3 | 7 | 149 504 | 1 680 | 9 000 | `0xef10df284c30fd1d` |

Дополнительные поля stats одинаковы во всех прогонах: `pvs_leafs=4`, `visible_leafs=4`,
`objects_culled=0`, `objects_drawn=2`, `overflow_cmds=0`. Размер PNG: 691 678 Б
(640×360) и 2 765 798 Б (1280×720); PNG детерминированы (два прогона `--bench`
байт-в-байт равны, PNG `--bench` совпадает с PNG обычного однокадрового smoke при той же
камере/разрешении и `hash=0x1d820dbba7be50b6` для 640×360). `texture_bytes` включает
текстуры и лайтмапы уровня, `buffer_bytes` — геометрию VBO/IBO; `vram_estimate_kb` —
арифметическая оценка render target (2×RGBA8 + D16), а не замер драйвера. Суммарная
оценка VRAM для 1280×720: 149 504 + 1 680 + 9 216 000 = **9 367 184 Б ≈ 8,93 МиБ**.

### 15.4 Трактовка бюджетов Stage 3 и вердикт

Канонические бюджеты (`research/CONSTRAINTS.md` §2 и `research/05_graphics_levels/perf_budget.md`
§2–3, §7–8): кадр 1280×720, 60 FPS (≤16,67 мс) на GPU класса GeForce 8600 GT (C3,
GPU 2012+ сопоставимой производительности — `docs/PRODUCT_DECISIONS.md` B3):
- draw calls ≤ 250 (цель 120; p99 ≤ 250 — красная линия >250);
- треугольников ≤ 150 000 в кадре, ≤ 400 000 в уровне;
- VRAM: **текстуры ≤ 64 МБ** (V-27; «VRAM ≤64 МБ» в постановке трактуется как этот
  канонический лимит текстур), геометрия ≤ 24 МБ, буферы ≤ 8 МБ; суммарная оценка VRAM по
  V-41 — ≤ 96 МБ;
- state changes ≤ 120 (p99; красная линия >150), fullscreen-проходов постобработки ≤ 3,
  overdraw ≤ 2,5×, CPU-часть кадра ≤ 3,0 мс (цель 1,5).

Соответствие фактических замеров (1280×720, synthetic-сцена):

| Бюджет | Лимит | Факт | Вердикт |
|---|---:|---:|---|
| draw calls | ≤250 | 3 | PASS |
| треугольники в кадре | ≤150 000 | 26 | PASS |
| FPS при 1280×720 | ≥60 (≤16,67 мс) | 4 130–4 231 FPS (0,236–0,242 мс/кадр) | PASS (для измеренной сцены) |
| текстуры / лайтмапы | ≤64 МБ | 149 504 Б (0,14 МиБ) | PASS |
| геометрия / buffer_bytes | ≤24 МБ / ≤8 МБ | 1 680 Б | PASS |
| суммарная оценка VRAM | ≤96 МБ (V-41) | ~8,93 МиБ | PASS |
| state changes | ≤120 (p99) | 7 | PASS |
| постобработка (fullscreen-проходы) | ≤3 | 0 (NO_POST / заглушка Stage 3) | не проверялось |

**Вердикт: PASS для измеренной synthetic-сцены; для полного бюджета Stage 3 — частично
(не доказан).** Причина: единственный доступный уровень — синтетическая фикстура
(26 треугольников, 3 draw calls), реальные уровни `race_ring`/`bando` и наполненные сцены
A/B/C (92k–142k треугольников, 131–193 draw calls) не созданы (приостановлены до
отдельного ресерча), постобработка/OSD/UI/частицы в текущем срезе — заглушки (D-30), а
физический GeForce 8600 GT в среде отсутствует. Поэтому 60 FPS на целевых сценах и
референсном железе C3 по-прежнему не подтверждён; бюджеты не ослаблялись. Узкое место
на измеренной сцене — CPU-отправка/драйвер (3 draw calls), а не заполнение экрана
(рост 640×360 → 1280×720 в ~2,3 раза по времени при одинаковых 3 draw calls соответствует
зависимости от пиксельной/драйверной работы на крошечной геометрии). Локальный запуск
`mt_gl_smoke`/ctest вне GL-контекста не даёт перф-чисел: без GL инструмент выходит с
кодом 2, а `mt_gl_smoke_test` возвращает CTest SKIP (77).

### 15.5 CPU-эталон `rr_ref` 1280×720

`mt_ref_render` допускает 1280×720 (`MT_REF_MAX_PIXELS=3 686 400` ≥ 921 600,
`MT_REF_MAX_DIM=4096`), поэтому ограничения по разрешению нет. Замер — subprocess
`mt_ref_render.exe` на той же synthetic-фикстуре, камера `preview`, wall-clock включая
запуск процесса, загрузку уровня, CPU-растеризацию и запись PNG (zlib stored blocks):

| Разрешение | 5 прогонов, wall-clock мс | Медиана, мс | PNG, Б | `rr_ref_hash` |
|---|---|---:|---:|---|
| 1280×720 | 60,3 / 58,0 / 61,7 / 57,0 / 55,4 | 58,0 | 2 765 798 | `0x0b89b9df8b969cdf` |
| 640×360 | 26,0 / 28,5 / 27,6 / 27,6 / 25,6 | 27,6 | 691 678 | `0xf5400af466a682e4` |

**Оговорка:** это CPU-эталон для golden/сравнения, а не бюджет кадра 60 FPS и не
GPU-путь; ~58 мс wall-clock на 720p (включая процесс и PNG) — фактическое время
однократного запуска CLI на маленькой фикстуре, без разбиения на рендер/PNG/старт.
Реальные уровни ≤150k треугольников на `rr_ref` не мерились; `rr_ref` в поставку не
входит.

### 15.6 Тесты и CI

- `mt_gl_smoke_test`: **97 проверок** (было 62; +35) — разбор `--bench`, валидация N
  (`0`, отрицательное, `abc`, `>1 000 000`, отсутствие значения → exit 1), тайминги >0,
  совпадение stats/hash/draw_calls/triangles/batches с обычным кадром, PNG `--bench`
  байт-в-байт равен обычному кадру и детерминирован между прогонами, независимость
  stats/hash/PNG от N, поддержка 640×360 и 1280×720, отсутствие регрессии default-вывода.
  На машине без GL/GL <2.1 тест печатает SKIP и возвращает 77 (замеры не выполняются).
- Cleanroom `ctest` **27/27**, stub `ctest` **26/26**; `check_deps` OK (14 модулей),
  `check_flags` OK (25 файлов), `check_symbols` OK (7 библиотек, 45 775 инструкций).
- Оговорка для CI: runner'ы без GL-контекста (в т.ч. Linux/llvmpipe не запускался) не
  измеряют FPS/VRAM и пропускают GL-smoke; perf-числа §15.3–15.4 сняты только на
  Windows RX 550 и не являются CI-гейтом.
## 16. Golden-ракурсы `rr_ref` T-034 и SSIM против GL

Машина: Windows 10 x64, Intel Core i5-7500, GCC 16.2.0 (w64devkit), strict-FP, Release;
Python 3.13.3/3.15.2; реальный GL на RX 550 (GL 4.6.0 Compatibility Profile, `GLSL 4.60`).
Фикстура — `tests/fixtures/rr_ref/synthetic_assets.mtlvl` (`content_hash=0x24579457bc416759`,
152 760 Б), кадры 640×360; PNG-эталоны в репозиторий **не** коммитятся — CPU-кадр
генерируется `mt_ref_render` на лету.

**Файлы:** `tests/fixtures/rr_ref/golden_cameras.json`, `tests/fixtures/rr_ref/golden_hashes.json`,
`tools/mt_ssim.py`, `tests/tooling/test_render_golden.py`, `CMakeLists.txt` (ctest
`render_golden_test`, host-only, `SKIP_RETURN_CODE 77`). `tools/mt_gl_smoke.c` в T-034 не
менялся (изменён в T-035 `--bench`): CLI уже принимает тот же числовой формат
`x,y,z,yaw,pitch[,fov]` (градусы, yaw 0 → −Z), что и `mt_ref_render`; проверено на всех 9
ракурсах. `golden_cameras.json` не менялся после T-037; `golden_hashes.json` **перегенерирован**
в T-060 (небо берёт `INFO.horizon_color`, detail-вариант `world_lightmap` по `MATL.detail_tex`);
каждый из 9 хешей снят двумя прогонами `mt_ref_render` — хеши и PNG байт-в-байт совпали, все 9
хешей различны. Предыдущая перегенерация — T-037 (каноническое небо, билинейная фильтрация,
culling, алиас `a_ca`/D-22).

### Формат JSON

- `golden_cameras.json`: `format_version=1`, `level` (относительный путь к `.mtlvl`),
  `level_content_hash`, `width=640`, `height=360`, `cameras[]` — 9 объектов
  `{name, spec, description}`; `spec` — строка `x,y,z,yaw,pitch[,fov]` (метры/градусы,
  `fov` горизонтальный, по умолчанию 120). Все 9 ракурсов — разные стороны/высоты вокруг
  synthetic-сцены (коробка `sg_box` 4×2×4 м в (0,1,0), проп `prop_crate` в (0,2.8,0)).
- `golden_hashes.json`: `format_version=1`, `tool="mt_ref_render"`,
  `hash_algorithm="rr_ref_hash"`, `level`, `level_content_hash`, `width`, `height`,
  `hashes[]` — 9 объектов `{name, spec, rr_ref_hash}`; `rr_ref_hash` — 64-битный hex
  `0x<16>` из stdout `mt_ref_render` (xxHash64 seed 0 по каноническому LE-заголовку
  `(format,width,height,stride)` и RGB8-пикселям). Каждый хеш снят двумя прогонами:
  хеши и PNG байт-в-байт совпали; все 9 хешей различны. Для GL-сравнения (`mt_gl_smoke`)
  считается SSIM по luma, `rr_ref_hash` GPU-кадра с CPU-эталоном не сравнивается.

| Ракурс | spec (`x,y,z,yaw,pitch,fov`) | `rr_ref_hash` (после T-060) | GL hash (GTX 1050 Ti, T-060) | SSIM (luma) | outlier `|ΔY|>8/255` |
|---|---|---|---:|---:|---:|
| `front_spawn` | `0,1.5,7,0.000,-0.818,120` | `0xa832ebec7f1b5922` | `0xa2a17477f7ee9b9c` | 0,999853 | 0 % (0 px) |
| `front_high` | `0,5,6,0.000,-32.347,100` | `0x005f1d87717d6dcb` | `0x8584a8521c4208d8` | 0,999871 | 0 % (0 px) |
| `right_side` | `6,2,0.5,-85.236,-6.632,90` | `0x8889ba4d9f9642c6` | `0x89a547488ac23c42` | 0,999839 | 0 % (0 px) |
| `left_side` | `-6,2.5,0.5,85.236,-11.272,90` | `0x9279bec3dcfe8ae4` | `0x382f5eabcb53a982` | 0,999813 | 0,0052 % (12 px) |
| `back` | `0,2,-7,180.000,-6.520,110` | `0xecfcfa6f829b2871` | `0x85abc4efb484b8bc` | 0,999847 | 0 % (0 px) |
| `corner_left_low` | `-4.5,1.2,4.5,45.000,0.900,100` | `0xd783cc07d45b418a` | `0x2a64b60020feb265` | 0,999838 | 0 % (0 px) |
| `corner_right_high` | `4.5,4.5,-4.5,-135.000,-27.409,100` | `0x03ecbf788701f476` | `0xb3092ae21ae64618` | 0,999875 | 0 % (0 px) |
| `top_down` | `0,9,2,0.000,-75.964,110` | `0x07ea9ac0346c85e2` | `0x4762f819911fc507` | 0,999942 | 0 % (0 px) |
| `prop_close` | `2.5,3.4,2.5,-45.000,-15.793,80` | `0xd0b65d0deacbe612` | `0xe0d392858307067d` | 0,999701 | 0,0013 % (3 px) |

Сводка (фактически, `render_golden_test` после T-060): средний SSIM по 9 кадрам **0,999842**,
минимум **0,999701** (`prop_close`), максимум outlier по камере **0,000052** (12 px, `left_side`),
агрегатный outlier **0,000007** (15 px из 2 073 600 = 9×230 400); порог канона — SSIM ≥ 0,98 и
outlier ≤ 0,5 % — **выполнен** (569/569 проверок, 0 FAIL; до T-060 было 248/248 — тест вырос с
добавлением реальных уровней в T-042). Все 9 GL-кадров имеют `draw_calls=3`,
`triangles=26`, `batches=3`, `pvs_leafs=4`, `visible_leafs=4`, `objects_culled=0`,
`objects_drawn=2`, `overflow_cmds=0`, PNG 691 678 Б; GL-кадр детерминирован (два прогона
байт-в-байт равны). CPU-кадры: PNG 691 678 Б, непустые (не чёрные), детерминированы (два прогона
байт-в-байт равны и совпали с `golden_hashes.json`). Остаточные пиксели (12 px на `left_side`,
3 px на `prop_close`) — край силуэта пропа: различие правил заполнения/субпиксельного
растеризатора CPU и GPU, не систематическая ошибка.

**История:** до T-037 (первый прогон T-034 на RX 550) GL-паритет отсутствовал: средний SSIM
0,846479, минимум 0,716657 (`prop_close`), outlier 69,7–91,3 %; причинами были чёрная статика
(`a_ca` не привязан, D-22), небо `rr_ref` vs `sky.glsl`, nearest-фильтрация и отсутствие culling
в `rr_ref`. T-037 (PR #39) выровнял рендереры без ослабления порога 0,98 и без подгонки эталона
под GPU; T-034-гейт после перегенерации хешей проходит.

**Реализация `tools/mt_ssim.py` (stdlib):** RGB8 PNG только non-interlaced 8-bit RGB,
все фильтры строк 0–4, проверка CRC/размеров/IEND; luma
`Y = 0.299R + 0.587G + 0.114B`; SSIM по формуле канона `report.md §5` с
`C1=(0.01·255)²=6,5025`, `C2=(0.03·255)²=58,5225`; **интерпретация канона: непересекающиеся
окна 8×8** (популяционные моменты, деление на 64, без гауссова веса), среднее по окнам кадра и
среднее по кадрам; outlier — доля пикселей с `|ΔY|>8` (строго) по всем кадрам. CLI:
`--ref/--test` (можно парами, для нескольких кадров), `--threshold` (0,98), `--max-outlier`
(0,005), `--json`; коды 0 (проходит), 1 (ниже порога/выше outlier), 2 (аргументы/IO/формат).
**Замечание по канону:** `report.md §5` задаёт формулу, 8×8 и C1/C2, но не задаёт
перекрытие/вес окна; выбраны непересекающиеся окна 8×8, это задокументировано в docstring
инструмента и здесь.

**Замеры времени (эта машина, после T-037):** `mt_ref_render` 640×360, 5 прогонов —
49,4 / 45,1 / 48,7 / 48,3 / 52,2 мс (билинейное сэмплирование/culling); `mt_ssim` на кадр
640×360 — 185,2–215,6 мс in-process, 308–598 мс subprocess (включая старт Python);
`render_golden_test` — **248 проверок, 0 FAIL, ~11,1 с** в ctest (cleanroom). `render_golden_test`
зарегистрирован host-only; без GL-контекста (`mt_gl_smoke` rc=2) драйвер возвращает 77 (SKIP) —
путь проверен подставным GL-инструментом (CI без GL получает SKIP 77).

**Проверки T-034 (актуально):** cleanroom `ctest` **28/28 PASS**, stub `ctest` **27/27 PASS**
(включая `render_golden_test`); `check_deps` OK (14 модулей), `check_flags` OK (25 файлов),
`check_symbols` OK (7 библиотек / 46 754 инструкции cleanroom, 45 243 stub). WASM (Emscripten 7.0.5, Node 24.19.0): сборка OK, `ctest` **24/24 PASS**
(host-only `render_golden_test` в WASM не регистрируется).

## 17. T-042: реальные уровни `race_ring` / `bando` — SSIM, bench NO_POST, бюджеты

**Статус:** T-042, Stage 3, ветка `task/T-042-level-render-acceptance`.
**Стенд:** Windows 10 x64, Intel Core i5-7500, GCC 16.2.0 (w64devkit), Release, strict-FP;
Python 3.13.3/3.15.2; реальный GL: `GL_VENDOR=ATI Technologies Inc.`,
`GL_RENDERER=Radeon RX550/550 Series`, `GL_VERSION=4.6.0 Compatibility Profile Context
25.8.1.250617`, `GLSL=4.60` (рендерер использует диалект GLSL 120 / путь GL 2.1).
**Уровни:** `levels/race_ring/race_ring.mtlvl` (3 838 472 Б, 5 776 tris, 16 текстур,
1 LM 512², `content_hash=0x0ff81a9e6fd400cc`) и `levels/bando/bando.mtlvl` (3 365 768 Б,
11 842 tris, 17 текстур, 1 LM 512², `content_hash=0x754a90ac7e24085c`). Сами уровни и
`research/` не изменялись.

### 17.1 Определения сцен

`research/05_graphics_levels/perf_budget.md` §3 задаёт три сцены: A — бандо-локация (BSP,
интерьер+двор), B — гоночная трасса (grid, 6 ворот), C — фристайл-спот (grid, плотные
пропы). В MVP (`docs/PRODUCT_DECISIONS.md`) два уровня, поэтому честно зафиксированы:
`bando` — аналог сцены A (grid-вал, двор/контейнеры/ангар/силос/кран), `race_ring` — аналог
сцены B (grid-арена, 6 ворот). Отдельного уровня для сцены C (плотный фристайл-спот) нет;
как стресс-ракурс с максимумом видимых draw calls/треугольников на реальном контенте
дополнительно измерен `bando` `yard_overview` (`10,26,45,0.000,-40.000,110`), а «худший» из
golden-ракурсов каждого уровня выбран по максимуму draw calls/triangles.

### 17.2 Золотые кадры `rr_ref` и SSIM против реального GL

Фикстуры: `tests/fixtures/rr_ref/level_render_cameras.json` (7 ракурсов `race_ring` +
7 ракурсов `bando`, числовые `spec` `x,y,z,yaw,pitch[,fov]`, 640×360) и
`tests/fixtures/rr_ref/level_render_hashes.json` (по одному `rr_ref_hash` на ракурс; каждый
хеш снят двумя прогонами `mt_ref_render`, PNG и хеши байт-в-байт совпали, все 14 хешей
различны). PNG-эталоны в репозиторий не коммитятся — CPU-кадр рендерится на лету.
`tests/tooling/test_render_golden.py` (ctest `render_golden_test`, host-only,
`SKIP_RETURN_CODE 77`) проверяет: fixture-схему; детерминизм `rr_ref` ×2 на каждом ракурсе;
совпадение `rr_ref_hash` с golden; непустой кадр; негативные CLI/format-ошибки на реальных
уровнях (плохая камера/неизвестный аргумент → 1, отсутствующий файл → 3, обрезанный
`.mtlvl` → 1 `MT-E-FORMAT`); реальный GL-кадр (`mt_gl_smoke`) и SSIM/outlier через
`tools/mt_ssim.py` по каждому ракурсу с **неизменёнными** порогами SSIM ≥ 0,98 и
outlier ≤ 0,5 %.

| Уровень / ракурс | spec (`x,y,z,yaw,pitch,fov`) | `rr_ref_hash` (после T-060) | SSIM (luma) | outlier `|ΔY|>8/255` |
|---|---|---|---:|---:|
| `race_ring/start_spawn` | `10.331,1.2,54.105,59.420,0.000,120` | `0xaf7a30b3b2738153` | 0,998620 | 0,0321 % (74 px) |
| `race_ring/start_gate` | `0,4.0,62,0.000,-4.000,110` | `0xeb9aa0dfea13f3b7` | 0,998795 | 0,0221 % (51 px) |
| `race_ring/arena_overview` | `0,28,20,0.000,-55.000,110` | `0x231c70d130b86d6e` | 0,995405 | 0,0716 % (165 px) |
| `race_ring/gate_01_west` | `-22,4,30,-70.000,-4.400,110` | `0x340a74fd54f5b7fc` | 0,998765 | 0,0174 % (40 px) |
| `race_ring/warehouse_corner` | `14,6,16,-41.200,-8.000,100` | `0x7bce1ae48190562f` | 0,997130 | 0,0304 % (70 px) |
| `race_ring/tower_gate_03` | `20,10,-18,-47.000,-7.900,110` | `0xedbe8b7274efc233` | 0,998571 | 0,0169 % (39 px) |
| `race_ring/east_ring` | `60,30,0,-90.000,-35.000,110` | `0xaec49ab5104bc9f0` | 0,993514 | 0,4418 % (1018 px) |
| `bando/start_spawn` | `14,1.6,34,0.000,0.000,120` | `0xd1c5d61181fd6555` | 0,992740 | 0,2218 % (511 px) |
| `bando/site_overview` | `20,20,30,30.000,-30.000,110` | `0x56262cd5b5eca58b` | 0,985757 | 0,3398 % (783 px) |
| `bando/hangar_a` | `0,8,-5,-64.600,-3.900,110` | `0x1fa750a308f04039` | 0,997845 | 0,0247 % (57 px) |
| `bando/container_maze` | `-10,5,26,-25.500,-4.900,110` | `0xb4a4594138a47895` | 0,997160 | 0,3572 % (823 px) |
| `bando/silo_pipe` | `5,8,0,-14.000,5.000,110` | `0x1c4cd81ed2b29abf` | 0,993006 | 0,1137 % (262 px) |
| `bando/frame_crane` | `20,12,30,68.200,-8.800,110` | `0xbe89edfb5bae5f39` | 0,991748 | 0,1727 % (398 px) |
| `bando/arch_view` | `-25,4,18,77.000,-2.000,100` | `0x3e3c59698ac35805` | 0,995399 | 0,0512 % (118 px) |

Сводка (`render_golden_test` после T-060): `race_ring` — mean SSIM **0,997257**, min **0,993514**
(`east_ring`), max outlier **0,004418** (1018 px); `bando` — mean SSIM **0,993379**, min
**0,985757** (`site_overview`), max outlier **0,003572** (823 px). Все 14 ракурсов проходят
порог SSIM ≥ 0,98 и outlier ≤ 0,005; тест: `checks=569 fails=0`, **23,8 с** отдельно
(65,5 с под параллельной нагрузкой default-набора). Остаточные пиксели — 1-px расхождения
силуэтов/тонких рёбер (субпиксельные правила растеризации CPU/GPU) и мип-переходы на
дальних объектах; систематической ошибки освещения/текстур нет.

**Исправления паритета T-042 (без подгонки эталона под GPU, порог не ослаблялся):**
- `shaders/src/alpha_test.glsl` — в fragment-стадии не были объявлены `u_sun`/`u_sun_color`
  (реальный GL не компилировал программу на уровнях с alpha-test пропами); добавлены
  объявления, `u_tint`, нормаль через `u_normal` (world-space поворот пропа).
- `shaders/src/world_lightmap.glsl` — добавлены `u_uv` (uv_scale/offset статики),
  `u_tint`, `u_lm_rect` (маппинг `SURF.lightmap_rect` в страницу LM); detail/база
  сохраняют формулу.
- `shaders/src/prop_vertexlit.glsl` — `u_tint`, `u_static` (ветка статики
  `RR_VF_WORLD` с `ca` в `a_color.x`: `tint * (sun*ndl + ambient)*ca` вместо проповой
  формулы с vertex color).
- `src/render/rr_ref.c` — класс материала и emissive-класс 3 (tint*emissive), коэффициент
  солнца 0.35 для alpha_test, вершинные нормали (интерполяция + поворот/масштаб пропа +
  flip на backface для two-sided alpha_test), вершинный туман с клампом на вершинах (как в
  шейдерах), сэмплирование мип-цепи с аналитическим экранным LOD (трилинейно для
  `LINEAR_MIPMAP_LINEAR`, nearest-mip для nearest). Synthetic golden T-034 не изменился.
- `src/render/rr_core.c`, `rr_shader.{h,c}` — новые uniform-слоты (`u_uv`, `u_lm_rect`,
  `u_static`), emissive uniform `(1,1,1,emissive)`, `u_normal` для class 2 и identity для
  статики, **консервативный PVS**: SURF с мешем, выходящим за AABB своей ячейки/листа
  (world-space статика D-35 с единым якорем), не отсекается PVS (иначе в `bando` сцена
  могла пропадать целиком при камерах вне видимости ячейки (0,0,0)). Мипмаппинг GL
  оставлен включённым (`LINEAR_MIPMAP_LINEAR`), а не отключён под эталон.

### 17.3 Перф-замеры `mt_gl_smoke --bench` (NO_POST, RX 550)

Методика — как в T-035 §15.1: `--bench 600`, warmup 3 кадра, `RR_FLAG_NO_POST`, скрытое
окно/FBO без swap/vsync, `glFinish` включён в замер, `rr_capture`/PNG — вне замера; 3
прогона на каждую пару сцена×разрешение. Хеши кадров одинаковы во всех 3 прогонах.

| Сцена (уровень/ракурс) | Разрешение | total_ms (3 прогона) | мс/кадр (median) | FPS (median) | FPS min–max |
|---|---|---:|---:|---:|---:|
| `race_ring/start_spawn` (`spawn`, типичный) | 640×360 | 70,099 / 66,089 / 69,507 | 0,1158 | 8 632,26 | 8 559–9 079 |
| `race_ring/start_spawn` | 1280×720 | 132,498 / 136,713 / 134,151 | 0,2236 | 4 472,58 | 4 389–4 528 |
| `race_ring/start_gate` (худший из golden: 66 DC / 6 948 tris) | 640×360 | 71,324 / 72,338 / 77,026 | 0,1206 | 8 294,43 | 7 790–8 412 |
| `race_ring/start_gate` | 1280×720 | 139,690 / 143,284 / 141,614 | 0,2360 | 4 236,87 | 4 188–4 295 |
| `bando/start_spawn` (`spawn`, худший из golden: 85 DC / 12 380 tris) | 640×360 | 89,144 / 91,064 / 89,099 | 0,1486 | 6 730,67 | 6 589–6 734 |
| `bando/start_spawn` | 1280×720 | 140,823 / 134,332 / 134,026 | 0,2239 | 4 466,56 | 4 261–4 477 |
| `bando/site_overview` (overview, 56 DC / 11 256 tris) | 640×360 | 79,349 / 77,904 / 74,130 | 0,1298 | 7 701,75 | 7 562–8 094 |
| `bando/site_overview` | 1280×720 | 135,238 / 133,575 / 139,135 | 0,2254 | 4 436,62 | 4 312–4 492 |
| `bando/yard_overview` (стресс-ракурс, 110 DC / 13 186 tris) | 640×360 | 112,619 / 99,806 / 117,740 | 0,1877 | 5 327,69 | 5 096–6 012 |
| `bando/yard_overview` | 1280×720 | 133,750 / 140,069 / 138,667 | 0,2311 | 4 326,90 | 4 284–4 486 |

| Сцена/ракурс | draw_calls | triangles | batches | state_changes | objects drawn/culled | texture_bytes | buffer_bytes | vram_estimate_kb (640×360 / 1280×720) | hash 640×360 / 1280×720 |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---|
| `race_ring/start_spawn` | 42 | 6 238 | 17 | 97 | 41 / 36 | 3 626 485 | 190 720 | 2 250 / 9 000 | `0xe49aa2fe05d98d25` / `0x06c81824f4529645` |
| `race_ring/start_gate` | 66 | 6 948 | 22 | 147 | 65 / 12 | 3 626 485 | 190 720 | 2 250 / 9 000 | `0x71707461530bc027` / `0x5a5260956115dc02` |
| `bando/start_spawn` | 85 | 12 380 | 26 | 195 | 84 / 27 | 2 490 545 | 834 444 | 2 250 / 9 000 | `0x4eb3ff1a2b84da72` / `0xe2ec10b9ec7df584` |
| `bando/site_overview` | 56 | 11 256 | 24 | 135 | 55 / 56 | 2 490 545 | 834 444 | 2 250 / 9 000 | `0x97250b174af4e4f3` / `0x50d37a82e260238d` |
| `bando/yard_overview` (стресс) | 110 | 13 186 | 28 | 246 | 109 / 2 | 2 490 545 | 834 444 | 2 250 / 9 000 | `0xaaa3d7f1f5d0cec2` / `0x8c71784cea63453f` |

`texture_bytes` включает текстуры и лайтмап уровня; `buffer_bytes` — VBO/IBO геометрии;
`vram_estimate_kb` — арифметическая оценка render target (2×RGBA8 + D16: 2 250 КБ при
640×360, 9 000 КБ при 1280×720), не замер драйвера. В `--bench` нет постобработки
(`NO_POST`), OSD/UI/частиц (ограничение Stage 3, D-30).

### 17.4 Сверка с бюджетами Stage 3 (реальные сцены)

| Бюджет | Лимит | Факт (максимум по измеренным сценам) | Вердикт |
|---|---|---|---:|
| draw calls в кадре | ≤ 250 | 110 (`bando/yard_overview`, стресс); 85 (`bando/start_spawn`); 66 (`race_ring/start_gate`) | **PASS** |
| треугольники в кадре | ≤ 150 000 | 13 186 (`bando/yard_overview`); 12 380 (`bando/start_spawn`); 6 948 (`race_ring/start_gate`) | **PASS** |
| текстуры/лайтмапы в VRAM | ≤ 64 МБ | 3 626 485 Б (3,46 МиБ) `race_ring`; 2 490 545 Б (2,38 МиБ) `bando` | **PASS** |
| геометрия / буферы | ≤ 24 МБ / ≤ 8 МБ | 834 444 Б буферов (`bando`); 190 720 Б (`race_ring`) | **PASS** |
| суммарная оценка VRAM (1280×720, tex+buf+RT) | ≤ 96 МБ (V-41) | 13 033 205 Б ≈ 12,43 МиБ (`race_ring`); 12 540 989 Б ≈ 11,96 МиБ (`bando`) | **PASS** |
| FPS при 1280×720 | ≥ 60 FPS (≤ 16,67 мс) | min median **4 236,87 FPS** (0,2360 мс, `race_ring/start_gate`); `bando` 4 436–4 467; стресс 4 327 | **PASS** (RX 550, NO_POST) |
| лайтмапы | ≤ 8 страниц | 1 страница 512² RGB565 на уровень (golden.json) | **PASS** |
| state changes (цель research §3) | ≤ 120 (p99) | 97–246 (рост из-за per-item MVP/текстур без merge статики, D-30) | **не входит в гейты T-042; превышение зафиксировано** |

**Ограничения/оговорки:** FPS сняты на Windows RX 550 (GPU класса выше эталона C3), с
`NO_POST` и без OSD/UI/постобработки; полный игровой кадр Stage 4 и эталон 8600 GT не
проверялись. FPS — wall-clock-величина и зависит от нагрузки машины: повторный замер
(AUDIT-007a A-010) дал 3 636/3 002 FPS на `race_ring/start_gate` и `bando/yard_overview` при
совпавших stats/хешах; для гейта опираться на запас к бюджету 60 FPS и на детерминированные
`draw_calls`/`triangles`/`state_changes`/хеши, а не на единичное FPS-число. На CI без GPU
GL-тесты (`render_golden_test`, `mt_gl_smoke_test`) корректно получают SKIP 77; локально
GL-путь проверен на реальном контексте. Linux EGL/GLX + llvmpipe — **закрыто в T-047, см. §18**.

## 18. T-047: Linux EGL/GLX + Mesa llvmpipe smoke (headless)

**Статус:** T-047, Stage 3, ветка `task/T-047-llvmpipe-smoke`; закрывает exit-критерий Stage 3
«llvmpipe smoke» (находка A-001 обоих аудиторов AUDIT-007a/007b, MAJOR). Локальной
Linux/llvmpipe-среды нет (WSL без дистрибутива, Docker отсутствует), поэтому прогон выполнен
новым job'ом `llvmpipe-smoke` в GitHub Actions (`ubuntu-latest`): CI run
[49991134097](https://github.com/kotik-1337/FuckPV/actions/runs/49991134097) — **success**,
job `llvmpipe-smoke`
([154094795894](https://github.com/kotik-1337/FuckPV/actions/runs/49991134097/job/154094795894)) —
**success за 50 с** (06:20:41Z → 06:21:31Z).

### 18.1 Среда и GL-контекст

- Runner: GitHub Actions `ubuntu-latest` (runner image `ubuntu-26.04`, версия `20261129.15.1`).
- Пакеты Mesa/DRI: `libegl-mesa0 26.2.4-1ubuntu1~26.04.1`, `libgl1-mesa-dri
  26.2.4-1ubuntu1~26.04.1`, `libglx-mesa0 26.2.4-1ubuntu1~26.04.1`, `libegl1 1.7.0-3`,
  `libgl1 1.7.0-3`, `mesa-utils 9.0.0-2build1`, `xvfb 2:21.1.22-1ubuntu1.3`; software DRI
  `/usr/lib/x86_64-linux-gnu/dri/swrast_dri.so -> libdril_dri.so`.
- Сборка: default cleanroom, gcc (Ubuntu 26.04 apt), CMake/Ninja, Release, Python 3.12.16;
  цели `mt_gl_smoke` и `mt_ref_render`.
- Контекст (probe-шаг, **EGL surfaceless без X-сервера**: `xvfb-run` в probe/bench не
  использовался; ctest-шаг запускался под `xvfb-run -a`):
  ```text
  GL_VENDOR=Mesa
  GL_RENDERER=llvmpipe (LLVM 22.1.2, 256 bits)
  GL_VERSION=4.6 (Compatibility Profile) Mesa 26.2.4-1ubuntu1~26.04.1
  GLSL=4.60
  ```
- Окружение: `LIBGL_ALWAYS_SOFTWARE=1`, `GALLIUM_DRIVER=llvmpipe`; для ctest —
  `MT_GL_REQUIRE_RENDERER=llvmpipe` (strict-режим `tests/tooling/test_mt_gl_smoke.py`:
  отсутствие GL → FAIL вместо SKIP 77 + проверка подстроки в `GL_RENDERER`).

### 18.2 Дефект Linux-пути и исправление (`src/platform/mt_platform.c`)

Реальный дефект выявлен прогоном без X-сервера (job run `49990530441`, шаг bench):
`mt_gl_smoke` завершался `MT-E-GL-UNAVAILABLE: mt_gl_create failed (no EGL/GLX OpenGL context
available (libEGL/libGL/X11))` — surfaceless-контекст не поднимался, хотя под `xvfb-run` GL
работал. Причина: `try_egl` получал платформенный дисплей только через
`dlsym(libEGL, "eglGetPlatformDisplayEXT")`; glvnd-`libEGL` (`libegl1 1.7.0`) экспортирует
core-символ EGL 1.5 `eglGetPlatformDisplay`, а EXT-символ — не как прямой экспорт, поэтому
surfaceless-кандидат не добавлялся, оставался только `eglGetDisplay(NULL)`, который без
`DISPLAY` не инициализируется. Исправление (минимальное, в зоне T-047): резолвить core
`eglGetPlatformDisplay` (EGL 1.5) и EXT-вариант (dlsym или `eglGetProcAddress`), пробовать оба
surfaceless-дисплея (`EGL_PLATFORM_SURFACELESS_MESA = 0x31DD`) до `eglGetDisplay(NULL)`;
`displays[]` расширен до 3 кандидатов. После исправления surfaceless-проба и bench работают
без X-сервера, GLX/X11 остаётся fallback-веткой.

### 18.3 Smoke (проба и статистика)

Probe (EGL surfaceless, без X): synthetic-фикстура, 640×360, камера `preview`:
```text
mt_gl_smoke: OK level=tests/fixtures/rr_ref/synthetic_assets.mtlvl width=640 height=360
draw_calls=3 triangles=26 batches=3 state_changes=7 pvs_leafs=4 visible_leafs=4
objects_culled=0 objects_drawn=2 overflow_cmds=0 hash=0x619775204626036f
out=gl_llvmpipe_out/smoke_640x360.png bytes=691678
```
Статистика совпадает с Windows RX 550 (`draw_calls=3`, `triangles=26`, `batches=3`,
`state_changes=7`, PNG 691 678 Б); `hash` кадра llvmpipe отличается от DX-драйвера
(`0x619775204626036f` против `0x1d820dbba7be50b6`) — различие правил растеризации
software/GPU, `render_golden_test` сравнивает GL-кадр с CPU `rr_ref` по SSIM, а не по GL-хешу.

### 18.4 Тесты и SSIM на llvmpipe

Шаг ctest (`xvfb-run -a`, `MT_GL_REQUIRE_RENDERER=llvmpipe`, ctest 4.x на Ubuntu 26.04):

| Тест | Результат | Проверок | Время |
|---|---|---:|---:|
| `mt_gl_smoke_test` | **Passed** (не SKIP) | 98 / 0 fails (97 базовых + strict renderer) | 0,64 с |
| `render_golden_test` | **Passed** (не SKIP) | 569 / 0 fails | 10,44 с |
| `ctest -R '^(mt_gl_smoke_test\|render_golden_test)$' -V` | 100% passed out of 2 | — | 11,12 с |

Пороги **не менялись**: SSIM ≥ 0,98, outlier (|ΔY|>8/255) ≤ 0,5 % (0,005).
Сводка из лога:
```text
INFO: render golden comparison: frames=9 mean_ssim=0.999992 min_ssim=0.999969 max_outlier=0.000043 threshold=0.98 max_outlier_limit=0.005
INFO: level race_ring comparison: frames=7 mean_ssim=0.998454 min_ssim=0.996357 max_outlier=0.000690
INFO: level bando comparison: frames=7 mean_ssim=0.993512 min_ssim=0.984758 max_outlier=0.004019
INFO: real-level golden comparison: frames=14 levels=2 min_ssim=0.984758 max_outlier=0.004019 threshold=0.98 max_outlier_limit=0.005
```

Synthetic golden (9 ракурсов, GL llvmpipe vs CPU `rr_ref`, 640×360):

| Ракурс | SSIM | outlier |
|---|---:|---:|
| `front_spawn` | 0,999999 | 0,000000 |
| `front_high` | 0,999996 | 0,000000 |
| `right_side` | 0,999989 | 0,000004 |
| `left_side` | 0,999981 | 0,000043 |
| `back` | 0,999998 | 0,000000 |
| `corner_left_low` | 0,999997 | 0,000000 |
| `corner_right_high` | 0,999997 | 0,000000 |
| `top_down` | 0,999999 | 0,000000 |
| `prop_close` | 0,999969 | 0,000000 |

Реальные уровни (14 ракурсов, GL llvmpipe vs CPU `rr_ref`, 640×360):

| Уровень / ракурс | SSIM | outlier (px) |
|---|---:|---:|
| `race_ring/start_spawn` | 0,999220 | 0,000278 (64) |
| `race_ring/start_gate` | 0,999312 | 0,000221 (51) |
| `race_ring/arena_overview` | 0,996357 | 0,000690 (159) |
| `race_ring/gate_01_west` | 0,999324 | 0,000174 (40) |
| `race_ring/warehouse_corner` | 0,997885 | 0,000291 (67) |
| `race_ring/tower_gate_03` | 0,999070 | 0,000156 (36) |
| `race_ring/east_ring` | 0,998010 | 0,000404 (93) |
| `bando/start_spawn` | 0,993337 | 0,002188 (504) |
| `bando/site_overview` | 0,984758 | 0,004019 (926) |
| `bando/hangar_a` | 0,997732 | 0,000321 (74) |
| `bando/container_maze` | 0,999299 | 0,000087 (20) |
| `bando/silo_pipe` | 0,992015 | 0,001272 (293) |
| `bando/frame_crane` | 0,991439 | 0,001827 (421) |
| `bando/arch_view` | 0,996003 | 0,000477 (110) |

Итог: все 23 GL-кадра (9 synthetic + 14 реальных) проходят порог; минимум SSIM **0,984758**
(`bando/site_overview`), максимум outlier **0,004019** (926 px) — на уровне значений RX 550
(0,984230 / 0,004023), порог не ослаблялся, эталоны не подгонялись.

### 18.5 `--bench` на llvmpipe (EGL surfaceless, без X)

Методика §15.1 (`RR_FLAG_NO_POST`, warmup 3, `glFinish`, без swap/vsync, `rr_capture`/PNG вне
замера); N намеренно небольшие — это смоук-замеры software-растеризатора, а не бюджет 60 FPS
на GPU (`bando/yard_overview` — стресс-ракурс 110 DC / 13 186 tris):

| Сцена / ракурс | Разрешение | N | total_ms | мс/кадр | FPS | DC | tris | batches | state_changes | texture_bytes | buffer_bytes | vram_kb | hash |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---|
| synthetic `preview` | 640×360 | 30 | 23,592 | 0,7864 | 1 271,62 | 3 | 26 | 3 | 7 | 149 504 | 1 680 | 2 250 | `0x619775204626036f` |
| synthetic `preview` | 1280×720 | 10 | 30,411 | 3,0411 | 328,82 | 3 | 26 | 3 | 7 | 149 504 | 1 680 | 9 000 | `0x69f2f2ec47833164` |
| `race_ring/start_spawn` | 640×360 | 5 | 15,819 | 3,1638 | 316,07 | 42 | 6 238 | 17 | 95 | 3 626 485 | 190 720 | 2 250 | `0xa4741729e328b735` |
| `bando/yard_overview` (стресс) | 1280×720 | 3 | 35,896 | 11,9655 | 83,57 | 110 | 13 186 | 28 | 246 | 2 490 545 | 834 444 | 9 000 | `0x31b50735a4c2e8b7` |

Оговорки: llvmpipe — CPU-растеризатор, его FPS (83,57 на 720p стресс-ракурсе) не является
замером целевого GPU и не заменяет perf-бюджет Stage 3 на RX 550 (§17.3–17.4); GL-хеши
llvmpipe не совпадают с RX 550 (разные правила растеризации/фильтрации), SSIM против CPU
`rr_ref` при этом в пороге; `state_changes` `race_ring/start_spawn` 95 против 97 на RX 550
(порядок равных ключей сортировки батчей между платформами; не гейт).

### 18.6 Прогоны job'а `llvmpipe-smoke` (история отладки CI)

| Run | Итог | Причина |
|---|---|---|
| `49988710619` | fail | первый прогон: GL-путь и оба теста прошли на llvmpipe, но grep искал `^GL_RENDERER` в `ctest -V`-логе (строки с префиксом `23: `) |
| `49989251930` | fail | grep `GL_RENDERER` в ctest-логе: успешные тесты не печатают GL-строки; добавлена проверка фаз golden (`frames=9`/`frames=14`) и strict-режим |
| `49989918370` | fail | ctest CMake 4 печатает «100% tests passed out of 2» без «, 0 tests failed» — регулярка расширена |
| `49990530441` | fail | шаг bench без Xvfb: выявлен дефект Linux surfaceless-пути (см. §18.2) |
| `49991134097` | **success** | после исправления `mt_platform.c`: probe/bench surfaceless без X, ctest под `xvfb-run -a`, job 50 с; артефакт `llvmpipe-smoke-logs` (`gl_llvmpipe_probe.log`, `gl_llvmpipe_ctest.log`, `gl_llvmpipe_bench.log`) |

Локально (Windows, свежая сборка `C:\Temp\fpv-build-t047`): `ctest -LE slow -j 4` — 34/34 PASS
(85,69 с); `check_deps` OK (14), `check_flags` OK (25), `check_symbols` OK (7 библиотек/47 876
инструкций); `test_mt_gl_smoke.py` без strict-режима на RX 550 работает как прежде.

## 19. T-050: синтетическая стресс-сцена C (плотные пропы) — бюджеты Stage 3 вблизи лимитов

**Статус:** T-050, Stage 3, ветка `task/T-050-stress-scene`; закрывает AUDIT-007a A-004
(MINOR: сцена C / стресс-сцена далеко от лимитов: `bando/yard_overview` — 110 DC / 13 186 tris).
Исходники рендерера (`src/render/`), шейдеры, `include/mt_api/`, `research/`, продуктовые
уровни `levels/race_ring` и `levels/bando` (их содержимое и golden) не менялись; существующие
golden/SSIM (synthetic 9 ракурсов и real 14 ракурсов) сохранены и проходят.

**Стенд:** Windows 10 x64, Intel Core i5-7500 @ 3,40 ГГц (4 ядра), Windows GCC 16.2.0
(w64devkit), CMake 4.5.1, Release, strict-FP; Python 3.13.3/3.15.2. Реальный GL:
`GL_VENDOR=ATI Technologies Inc.`, `GL_RENDERER=Radeon RX550/550 Series`,
`GL_VERSION=4.6.0 Compatibility Profile Context 25.8.1.250617`, `GLSL=4.60` (рендерер
использует диалект `RR_SHADER_GLSL120` / путь GL 2.1). Сборка/тесты — `C:\Temp\fpv-build-t050`.

### 19.1 Сцена и выбор параметров

- **Фикстура:** `tests/fixtures/stress/stress_scene.mtlvl` (216 312 Б) генерируется
  детерминированно скриптом `tests/fixtures/stress/make_stress_scene.py` (Python stdlib,
  без новых зависимостей; ассеты `.mtmesh`/`.mttex` собираются во временном каталоге и
  компилируются `tools/mtlvl_build.py` → `compile_level(..., asset_dir, synthetic_lightmaps=True)`).
  Golden/метаданные — `tests/fixtures/stress/stress_scene_golden.json`.
- **Аналог сцены C** (`research/05_graphics_levels/perf_budget.md` §3, `report.md` §7:
  «фристайл-спот, grid, плотные пропы»): мир `[-40,-1,-95]..[40,16,25]`, `geometry_mode=grid`,
  ячейка 40 м (6 ячеек; PVS видит все 6 — `pvs_leafs=6`, `visible_leafs=6`), туман
  `start=60 м / end=300 м` (видимые пропы не отсекаются по дистанции).
- **207 видимых пропов** в сетке 23×9 перед камерой (`x=-22..22` шаг 2 м,
  `z=-24..-72` шаг 6 м): 155 инстансов `crate_a` (подразделённый бокс 7×7×7 = 588 tris,
  384 вершины) + 52 инстанса `crate_b` (8×8×8 = 768 tris, 486 вершин), 4 материала/текстуры
  (DXT1 64×64). Ещё 12 пропов стоят за камерой (`z=+22.5`) и отсекаются фрустумом
  (`objects_culled=12`).
- **2 статических SURF:** земля 128 tris (вариант `lightmap`, 1 синтетическая страница
  RGB565 256²) и задняя стена 64 tris (`vertexlit`); плюс проход неба (1 DC / 2 tris).
- **Итог кадра:** 207 prop-DC + 2 static-DC + sky = **210 draw calls**; треугольников
  155·588 + 52·768 + 128 + 64 + 2 = **131 270**; 7 батчей (world + 4 prop-материала + wall +
  sky); `objects_drawn=209`, `overflow_cmds=0`.
- **Почему такие параметры:** цель — DC ~150–230 (лимит ≤250) и tris ~50–140k (лимит ≤150k)
  с реальным запасом. 210 DC = 84 % лимита (запас 40, 16 %), 131 270 tris = 87,5 % лимита
  (запас 18 730, 12,5 %). Пропы инстансируются из двух компактных мешей (уникальных
  треугольников в уровне 1 548; `geometry_bytes=41 168`, `buffer_bytes=41 160`) и 6 небольших
  текстур (`texture_bytes=143 360` с лайтмапом) — фикстура весит 216 КБ и грузится мгновенно;
  нагрузка кадра — 210 отдельных draw-вызовов и 131k треугольников на кадр (draw-call/vertex
  путь), а не объём уникальной геометрии. 12 отсечённых пропов и 6 PVS-ячеек проверяют
  culling; 4 материала пропов дают 7 батчей; `state_changes=425` (на проп MVP+normal
  матрицы; цель research ≤120 не входит в гейты Stage 3, D-39, остаётся открытой).
- **Камера стресс-ракурса `stress_yard`:** `0,5,18,0,-6,110` (`x,y,z,yaw,pitch,fov`:
  позиция (0, 5, 18), yaw 0 → −Z, pitch −6°, горизонтальный FOV 110°) — видит все 207 пропов,
  землю, стену и небо.

### 19.2 Детерминизм и golden

- Генератор детерминирован: два прогона байт-в-байт равны; SHA-256 фикстуры
  `d881a0e42cb9549a5215a924415dbac5cf5e571b85c07cade7e4d5d4dbff5660`, размер 216 312 Б;
  `content_hash=0x40d45830720bc72f`, `source_hash=0xdc02227e3ff8e0ba`, `level_id=0x02ff00c9`;
  4 меша, 6 текстур, 1 лайтмап, `tri_count=1548`; `geometry_bytes=41 168`,
  `texture_bytes` payload 12 288, `lightmap_bytes=131 072`; JSON-документ сцены проходит
  `level_schema_1_1.json` с 0 ошибок (без ассетов — только warning-пропуски, как у `bando`).
- **CPU golden** (`mt_ref_render`, 640×360, камера `stress_yard`, перегенерирован в T-060):
  `rr_ref_hash=0xa124e2e8c51c961e`, PNG 691 678 Б; два прогона дают одинаковый хеш и
  байт-в-байт одинаковый PNG; wall-clock (до T-060) 133,1 / 116,2 мс (включая запуск процесса,
  загрузку уровня, растеризацию и PNG). CPU vs GL (640×360, T-060): **SSIM 0,999415**,
  outlier 4 px из 230 400 (0,0017 %) — пороги 0,98 / 0,5 % не менялись.
- Stats рендерера (draw_calls, triangles, batches, pvs/visible leafs, objects drawn/culled,
  overflow, texture_bytes, buffer_bytes, vram_estimate_kb) и PNG при повторных прогонах
  совпадают; GL-хеш кадра стабилен на одной машине (`0xf55215b981d0b319` для 640×360,
  `0xfc0f94f442049c1a` для 1280×720 — снимок до T-060; после T-060 GL-хеши изменились из-за
  `INFO.horizon_color` и detail-варианта, см. §20), но не является кросс-платформенным golden
  (как и в T-042/T-047); `state_changes` тоже фиксируется по повторам на машине, а не по golden.

### 19.3 Фактические замеры GPU `mt_gl_smoke --bench 600` (RX 550, NO_POST)

Методика §15.1: `--bench 600`, warmup 3 кадра, `RR_FLAG_NO_POST`, скрытое окно WGL/FBO без
swap/vsync, `glFinish` включён в таймер, `rr_capture`/PNG — вне замера; 3 прогона на каждое
разрешение, камера `stress_yard`, фикстура `tests/fixtures/stress/stress_scene.mtlvl`.

| Разрешение | total_ms (3 прогона) | мс/кадр (median) | FPS (median) | FPS min–max |
|---|---|---:|---:|---:|
| 640×360 | 136,892 / 138,641 / 141,141 | 0,2311 | 4 327,73 | 4 251,07–4 383,02 |
| 1280×720 | 198,159 / 193,317 / 199,100 | 0,3303 | 3 027,87 | 3 013,56–3 103,71 |

Stats одинаковы во всех 3 прогонах и на обоих разрешениях: `draw_calls=210`,
`triangles=131 270`, `batches=7`, `state_changes=425`, `pvs_leafs=6`, `visible_leafs=6`,
`objects_culled=12`, `objects_drawn=209`, `overflow_cmds=0`, `texture_bytes=143 360`,
`buffer_bytes=41 160`; `vram_estimate_kb` = 2 250 (640×360) / 9 000 (1280×720) — арифметическая
оценка 2×RGBA8 + D16, не замер драйвера. Хеши: `0xf55215b981d0b319` (640×360) и
`0xfc0f94f442049c1a` (1280×720), одинаковы во всех прогонах; PNG 691 678 Б и 2 765 798 Б
(байт-в-байт совпадают между повторами и с однокадровым PNG `--bench`, проверяется тестом).
Суммарная оценка VRAM для 1280×720: 143 360 + 41 160 + 9 216 000 = **9 400 520 Б ≈ 8,96 МиБ**.

### 19.4 Сверка с бюджетами Stage 3

| Бюджет | Лимит | Факт (`stress_scene`, 1280×720, NO_POST) | Запас | Вердикт |
|---|---:|---:|---:|---|
| draw calls в кадре | ≤250 | **210** | 40 (16 %) | **PASS** (цель 150–230 выполнена) |
| треугольники в кадре | ≤150 000 | **131 270** | 18 730 (12,5 %) | **PASS** (цель 50k–140k выполнена) |
| FPS при 1280×720 | ≥60 (≤16,67 мс) | median **3 027,87** (0,3303 мс/кадр), min 3 013,56 | >50× | **PASS** (RX 550, NO_POST) |
| текстуры/лайтмапы | ≤64 МБ | 143 360 Б (0,14 МиБ) | >400× | **PASS** |
| геометрия / буферы | ≤24 МБ / ≤8 МБ | 41 168 Б / 41 160 Б | >190× | **PASS** |
| суммарная оценка VRAM (tex+buf+RT) | ≤96 МБ (V-41) | 9 400 520 Б ≈ 8,96 МиБ | ~10× | **PASS** |
| state changes (цель research §3) | ≤120 (p99) | 425 (MVP+normal на проп) | — | не входит в гейты Stage 3 (D-39); зафиксировано |

**Оговорки:** FPS — wall-clock величина на RX 550 (GPU класса выше целевого C3) с `NO_POST`,
без OSD/UI/постобработки (Stage 4), зависит от нагрузки машины (AUDIT-007a A-010); для гейта
используется запас к 60 FPS и детерминированные stats/хеши. Стресс-фикстура искусственно
нагружает draw-call/треугольный путь кадра (207 инстансов пропов), при этом уникальная
геометрия/текстуры малы: VRAM-бюджеты подтверждены с большим запасом, но не «у предела»;
`state_changes` остаётся выше цели research (как и на реальных уровнях, D-39).

### 19.5 Регрессионный тест и гейты

- Новый ctest **`render_stress_scene_test`** (`tests/tooling/test_stress_scene.py`,
  host-only, регистрируется в `CMakeLists.txt` только при наличии `mt_ref_render` и
  `mt_gl_smoke`; `SKIP_RETURN_CODE 77`, `COST 6`): **145 проверок в обычном прогоне (+1 strict при `--require-renderer`/`MT_GL_REQUIRE_RENDERER`), 0 FAIL**, ~2,8–3,1 с в
  ctest локально. Проверяет: целостность фикстуры (размер/SHA-256 и `mtlvl_build.py info
  --json`: hashes/счётчики/`tri_count`/`geometry_bytes`), побайтовое воспроизведение
  генератором, CPU golden ×2 (`mt_ref_render`: хеш, PNG байт-в-байт, непустой кадр),
  реальный GL `mt_gl_smoke --bench 1` ×2 на 640×360 и ×2 на 1280×720 (stats/бюджеты/
  полосы 150–230 DC и 50k–140k tris, лимиты DC/tris/VRAM, детерминизм stats/hash/PNG),
  `--bench 60` на 1280×720 (warmup 3, NO_POST; stats/hash совпадают с однокадровым кадром,
  PNG совпадает; FPS ≥ 60 на аппаратном рендерере; на software-растеризаторе вроде llvmpipe
  FPS-гейт не применяется — stats/детерминизм проверяются, N=3), SSIM GL vs CPU (≥0,98 /
  outlier ≤0,5 %), отсутствие `.tmp`. Без GL возвращает 77 (SKIP), поддерживает strict-режим
  `--require-renderer`/`MT_GL_REQUIRE_RENDERER`.
- Локально (свежая сборка `C:\Temp\fpv-build-t050`, cleanroom GCC 16.2.0):
  `ctest -LE slow -j 4` — **35/35 PASS, 50,4 с** (в бюджете ≤60–90 с; `render_golden_test`
  50,34 с, `mt_gl_smoke_test` 13,63 с, `render_stress_scene_test` 3,09 с — все существующие
  render/level-тесты PASS); `check_deps` OK (14 модулей), `check_flags` OK (25 файлов, gcc),
  `check_symbols` OK (7 библиотек, 47 876 инструкций, платформа windows). Новых меток `slow`
  нет; slow-набор не менялся.
- CI (PR): 7 проверок — см. отчёт задачи/PR (локальные гейты выше; на job'ах без GL новый
  тест корректно получает SKIP 77, как `mt_gl_smoke_test`/`render_golden_test`).

## 20. T-060: паритет `rr_ref`/GL — `INFO.horizon_color` и detail-вариант `world_lightmap`

**Статус:** T-060, Stage 3 tech-debt (ветка `task/T-060-ref-gl-parity`).
**Стенд:** Windows 10 x64, GCC 16.2.0 (w64devkit), Release, strict-FP; Python 3.13.5;
реальный GL: `GL_VENDOR=NVIDIA Corporation`, `GL_RENDERER=NVIDIA GeForce GTX 1050 Ti/PCIe/SSE2`,
`GL_VERSION=4.6.0 NVIDIA 581.57`, `GLSL=4.60` (диалект `RR_SHADER_GLSL120`). Это не RX 550 из
§16–§19 — GL-хеши и SSIM ниже сняты на этой машине; пороги те же (SSIM ≥ 0,98, outlier ≤ 0,5 %).

### 20.1 Что изменено

- **Небо:** `shaders/src/sky.glsl` теперь берёт горизонт из `INFO.horizon_color`
  (`uniform vec4 u_horizon`, FS 9 vec4 вместо 8; `variants.json`/`shaders/README.md`
  обновлены). Формула `mix(zenith, sun_color, ...)` удалена; градиент
  `mix(horizon, zenith, pow(h, 0.55))`, ниже горизонта `horizon*0.55`, солнце без изменений.
  `src/render/rr_core.c` передаёт `u_horizon` из `INFO` (clear color остаётся horizon);
  `src/render/ref/rr_ref.c` считает ту же формулу с `sky_horizon` (ранее также игнорировал
  `horizon_color`). `rr_shader` получил uniform-слот `RR_UNIFORM_HORIZON` (`u_horizon`).
- **Detail-вариант:** канон `world_lightmap` имеет `RR_DETAIL`; на реальных уровнях
  `SURF.flags=0`, но `MATL.detail_tex` заполнен (`race_ring`: 1 из 21 материала,
  `bando`: 13 из 27; текстура `shared/detail_noise` R8 256²). Выбор варианта: world-материал
  (class 0) с валидным `detail_tex` (`< texture_count`). `rr_core` выставляет
  `RR_SHADER_MATF_DETAIL` (SURF и PROP), `rr_ref` применяет ту же формулу
  `albedo *= detail(u0,v0)*2.0` с отдельным аналитическим LOD по мипам detail-текстуры;
  `u_lm.y` (detail tiling) = 1.0 в обоих путях.
- **R8 → LUMINANCE:** GL-загрузка формата 7 (R8) переведена с `GL_ALPHA` на `GL_LUMINANCE`
  (канал реплицируется в RGB, alpha=1), чтобы `texture2D(...).rgb` detail-текстуры и `.r`
  масок совпадали с `rr_ref` (R8 → RGB = значение, alpha 255).
- Уровни и их `.mtlvl`/`content_hash` не менялись; `levels/` и `tests/tooling/` не
  редактировались.

### 20.2 Golden/SSIM после изменений (пороги не менялись)

Изображения реально изменились (небо на всех кадрах, detail на 2+44 статических SURF),
поэтому перегенерированы `rr_ref_hash` и SSIM/outlier (файлы
`tests/fixtures/rr_ref/golden_hashes.json`, `level_render_hashes.json`,
`tests/fixtures/stress/stress_scene_golden.json`; хеши и PNG сняты дважды, совпали):

- synthetic 9 ракурсов: mean SSIM **0,999842**, min **0,999701** (`prop_close`),
  max outlier **0,000052** (12 px, `left_side`);
- `race_ring` 7 ракурсов: mean **0,997257**, min **0,993514** (`east_ring`),
  max outlier **0,004418** (1018 px);
- `bando` 7 ракурсов: mean **0,993379**, min **0,985757** (`site_overview`),
  max outlier **0,003572** (823 px);
- стресс-сцена `stress_scene`: CPU `rr_ref_hash=0xa124e2e8c51c961e`, SSIM CPU vs GL
  **0,999415**, outlier 4 px; stats/DC/tris не изменились на момент T-060 (210 DC / 131 270 tris /
  425 state changes; после merge T-059 см. §21), GL-хеши кадров изменились (не golden).
- `render_golden_test`: **569 проверок, 0 fails**; `render_stress_scene_test`: 145/0;
  `mt_gl_smoke_test`: 97/0. Новые `rr_ref_hash` — в таблицах §16/§17 и §19.
- Unit-тесты: `render_retro_ref_unit` **87 проверок** (добавлены горизонт по
  `INFO.horizon_color` и detail-вариант `rr_ref`), `render_retro_core_unit` **1149 проверок**
  (добавлены выбор detail-варианта по `MATL.detail_tex`, uniform `u_horizon`, R8=LUMINANCE),
  `render_retro_shader_unit` и `shader_gen_test` PASS; default `ctest -LE slow -j4` —
  **36/36 PASS** (50,1 с); `check_deps` OK (14), `check_flags` OK (25 gcc),
  `check_symbols` OK (7 библиотек, 48 940 инструкций, windows).
- Перф-замеры `--bench` (FPS) в T-060 не перезамерялись; stats/DC/tris детерминированы и не
  изменились. LLVMpipe/CI после T-060 не запускались (ожидается в CI PR).

## 21. T-059: runtime merge статики — state_changes/DC/tris до и после

**Статус:** T-059, техдолг перед Stage 4, ветка `task/T-059-state-changes` (от `origin/main`
`ca9aeeb`; ветка смержена с `origin/main` `d4d122f` — T-060/T-063, конфликты разрешены с
сохранением обеих сторон). Цель research §3/§7.2 (`perf_budget.md`: `state_changes` p50 ≤80,
p99 ≤120) — снизить `state_changes` (по контракту `rr_stats` = texture binds + matrix
uploads); до T-059: 97–246 на реальных уровнях и 425 на стресс-сцене (per-item
`u_mvp`+`u_normal` на каждый проп, D-30/D-39). Собственные изменения T-059:
`src/render/rr_core.c`, `tests/unit/test_rr_core.c`,
`tests/fixtures/stress/stress_scene_golden.json`, `docs/handoff/render_retro.md`,
`docs/perf/render_retro.md`; `include/mt_api/`, `research/`, `tools/`, `levels/`,
`tests/tooling/`, `shaders/`, `src/render/ref/rr_ref.c` в T-059 не менялись (T-060/T-063
пришли из `origin/main` merge-коммитом).

**Стенд:** Windows 10 x64, Intel Core i5-7500 @ 3,40 ГГц, GCC 16.2.0, CMake 4.5.0, Ninja,
Release strict-FP. Реальный GL в этой сессии:
`GL_VENDOR=NVIDIA Corporation`, `GL_RENDERER=NVIDIA GeForce GTX 1050 Ti/PCIe/SSE2`,
`GL_VERSION=4.6.0 NVIDIA 581.57`, `GLSL=4.60` (рендерер использует `RR_SHADER_GLSL120`).
Это не RX 550 из §17–19: замеры ниже подписаны фактической GPU; старые RX 550 числа
остаются в §17–19 как исторические. Методика §15.1: `mt_gl_smoke --bench 600`, warmup 3,
`RR_FLAG_NO_POST`, скрытое окно/FBO, `glFinish`, capture/PNG вне замера; «до» — 1 прогон
`--bench 60` на той же машине до изменений, «после» — 3 прогона на конфигурацию
(1280×720; стресс дополнительно 640×360).

### 21.1 Что изменилось в счётчиках

- `merge_build_level` на `rr_upload_level`: статические пропы (static, не animated, `anim_kind=0`,
  меш `RR_VF_PROP` без LOD-цепочки, материал класса 1/2/3, ключ батча не пересекается с SURF)
  запекаются в world-space вершинные буферы, сгруппированные по полному ключу батча
  `(pass, material_class, material_id, lightmap_page, batch_group, mat_flags)`; чанк ≤65 535
  вершин. На чанк — merged VBO (STATIC_DRAW) + динамический IBO (DYNAMIC_DRAW); merged VBO/IBO
  входят в `buffer_bytes`.
- В кадре статические пропы по-прежнему проходят per-prop PVS/фрустум/distance-cull
  (`objects_drawn/culled` не изменились), но рисуются одним `draw_elements` на чанк:
  индексы видимых инстансов собираются в порядке отсортированных item'ов (порядок проходов и
  alpha-sort сохранены), порядок инстансов кэшируется на уровне (`last_order`), IBO
  перезаливается только при изменении порядка/хеша индексов (повторный кадр — 0 загрузок).
- Матрицы: per-program кэш (16 слотов) — повторный `u_mvp`/`u_normal` с той же программой и
  матрицей не выгружается; для merged-чанков `u_mvp=vp`, `u_normal=identity`, `u_static=0`.
  Текстурные привязки не менялись.

### 21.2 Замеры до/после (1280×720, NO_POST)

| Сцена / ракурс | draw_calls до → после | batches | triangles до = после | state_changes до → после | buffer_bytes до → после | FPS до → после (median) |
|---|---:|---:|---:|---:|---:|---:|
| `stress_scene` (`stress_yard`) | 210 → **7** | 7 | 131 270 | 425 → **11** | 41 160 → 3 730 752 | 2 903,76 → **5 901,91** |
| `race_ring/start_spawn` | 42 → **19** | 17 | 6 238 | 97* → **25** | 190 720 → 377 792 | — (до) → **10 041,07** |
| `race_ring/start_gate` | 66 → **28** | 22 | 6 948 | 145 → **32** | 190 720 → 377 792 | 6 490,13 → **8 319,50** |
| `bando/start_spawn` | 85 → **56** | 26 | 12 380 | 195* → **42** | 834 444 → 961 284 | — (до) → **6 238,96** |
| `bando/site_overview` | 56 → **31** | 24 | 11 256 | 135* → **37** | 834 444 → 961 284 | — (до) → **7 653,73** |
| `bando/yard_overview` (стресс) | 110 → **64** | 28 | 13 186 | 246 → **43** | 834 444 → 961 284 | 4 420,15 → **5 698,69** |

\* значения «до» для start_spawn/site_overview — из §17.3 (RX 550; `state_changes` там же
97/195/135); «до» на GTX 1050 Ti измерены для stress (425), race_ring/start_gate (145) и
bando/yard_overview (246) — совпадают. `texture_bytes` не изменились: stress 143 360,
race_ring 3 626 485, bando 2 490 545; `vram_estimate_kb=9 000` (1280×720) и
`pvs_leafs/visible_leafs/objects_culled/objects_drawn/overflow_cmds` совпадают с прежними
(например, stress: 6/6, culled 12, drawn 209). `batches` не изменились (группировка батчей
та же; внутри батча пропы схлопнуты в один draw на чанк).

Стресс-сцена после merge с T-060 (перезамерено на объединённой ветке), 640×360: 3 прогона
`--bench 600` — `total_ms` 104,493 / 93,019 / 86,208, мс/кадр 0,1742 / 0,1550 / 0,1437,
FPS 5 742,00 / 6 450,32 / 6 959,88 (median **6 450,32**); `vram_estimate_kb=2 250`;
PNG 691 678 Б; хеш `0x18be2808452119e1`. 1280×720: `total_ms` 101,831 / 101,662 / 101,636,
мс/кадр 0,1697 / 0,1694 / 0,1694, FPS 5 892,14 / 5 901,91 / 5 903,43 (median **5 901,91**),
PNG 2 765 798 Б, хеш `0x5d54bd84871ac112`. Все прогоны дают одинаковые stats/hash/PNG;
stats/DC/tris/state_changes от T-060 не изменились (DC 7, tris 131 270, batches 7,
state_changes 11, buffer_bytes 3 730 752).

### 21.3 Сверка с бюджетами Stage 3 (стресс, 1280×720, NO_POST)

| Бюджет | Лимит | Факт до | Факт после | Вердикт |
|---|---:|---:|---:|---|
| draw calls | ≤250 | 210 | **7** | PASS |
| треугольники в кадре | ≤150 000 | 131 270 | **131 270** | PASS (полоса 50k–140k) |
| FPS | ≥60 | 2 903,76 | **5 901,91** | PASS (GTX 1050 Ti, NO_POST; после merge T-060) |
| текстуры/лайтмапы | ≤64 МБ | 143 360 Б | 143 360 Б | PASS |
| буферы | ≤8 МБ | 41 160 Б | **3 730 752 Б** | PASS (merged VBO/IBO учтены; запас ~2,2×) |
| геометрия уровня | ≤24 МБ | 41 168 Б | 41 168 Б | PASS |
| суммарная оценка VRAM (tex+buf+RT) | ≤96 МБ | 9 400 520 Б (8,96 МиБ) | **13 090 112 Б (12,49 МиБ)** | PASS |
| state changes (цель research) | ≤120 (p99) | 425 | **11** | **PASS (цель достигнута)** |

На реальных уровнях `state_changes` после merge: 25 (`race_ring/start_spawn`), 32
(`race_ring/start_gate`), 42 (`bando/start_spawn`), 37 (`bando/site_overview`), 43
(`bando/yard_overview`) — все ≤120. FPS на уровнях (1280×720, 3 прогона): `race_ring`
8 319–10 355, `bando` 5 543–7 726 — все ≥60.

### 21.4 Визуальная корректность и golden

- После merge с T-060 (golden `rr_ref_hash` перегенерированы T-060, пороги не менялись):
  `render_golden_test` — **569 проверок, 0 FAIL**: synthetic 9 кадров mean 0,999842 /
  min 0,999702 / max outlier 0,000052; `race_ring` mean 0,997266 / min 0,993514 /
  max outlier 0,004418 (`east_ring`); `bando` mean 0,993380 / min 0,985756 /
  max outlier 0,003572.
- `render_stress_scene_test`: **145/0** (strict **146/0**), SSIM 0,999414, outlier 4 px;
  CPU `rr_ref_hash=0xa124e2e8c51c961e` (значение T-060 из `origin/main`, сохранено), PNG
  691 678 Б. `tests/fixtures/rr_ref/level_render_hashes.json` и
  `golden_hashes.json` — из T-060 (main), T-059 их не менял.
- Попарное сравнение GL-кадров 1280×720 «до/после T-059» (на базе `ca9aeeb`, до T-060,
  попиксельно): stress — 17 отличающихся пикселей, max Δ 4/255; `bando/yard_overview` —
  41 px, max Δ 1/255; `race_ring` — 69 px, max Δ 47/255 на 1 пикселе силуэта
  (субпиксельное округление запечённых позиций; у повёрнутых пропов нормали
  пере-квантуются в i8, для чистой трансляции — бит-в-бит). T-060 меняет картинку
  намеренно (небо/горизонт и detail-вариант), его golden согласован в main.
- `stress_scene_golden.json` согласован: `expected_stats.draw_calls` 210→7,
  `expected_stats.buffer_bytes` 41160→3730752, `budgets.target_draw_calls_min` 150→1
  (per-item DC-полоса снята; жёсткий ≤250 и triangle-band сохранены), `cpu_reference`
  `rr_ref_hash=0xa124e2e8c51c961e` (T-060), `measured_rx550` помечен историческим,
  добавлен `measured_t059_gtx1050ti` (перезамерен после merge T-060: GL-хеши 640×360
  `0x18be2808452119e1` / 1280×720 `0x5d54bd84871ac112`, median FPS 6 450,32 / 5 901,91,
  SSIM 0,999414, outlier 4 px).

### 21.5 Тесты и гейты

- `render_retro_core_unit`: **1192 проверки, 0 FAIL** (1136 на `ca9aeeb` + 43 T-059 +
  13 T-060; T-060-проверки `RR_GL_LUMINANCE`, `u_horizon`, detail-вариант и
  `(void)mock_saw_detail_shader` сохранены). Добавлен `test_frame_merged_static_props`
  (3 статических пропа → 2 чанка; `draw_calls=4`, `batches=4`, `triangles=50`,
  `state_changes=7`; кэш порядка: 2 загрузки IBO в первом кадре, 0 в повторе, 1 при смене
  видимости/порядка, 0 в повторе, 1 при возврате камеры). Обновлены ожидания
  synthetic-фикстуры (merged-чанк: 6 живых буферов, `buffer_bytes=2520`, merged VBO/IBO
  id 5/6; LOD-тест — world LOD vbo1/ibo2 + merged chunk vbo5/ibo6).
  `render_retro_ref_unit`: **87/0** (T-060).
- Сборка Release/Ninja/GCC 16.2.0: OK. `ctest -LE slow -j4`: **37/37 PASS** (45,58 с;
  T-063 добавил `mtool_mtlvl_t063`). Точечно: `render_golden_test` 569/0 (23,76 с),
  `render_stress_scene_test` 145/0 (2,45 с; strict 146/0), `render_retro_core_unit`
  1192/0 (0,01 с), `render_retro_ref_unit` 87/0 (0,02 с).
  `check_deps.py` OK (14 модулей, граф ацикличен); `check_flags.py` OK (25 файлов, gcc);
  `check_symbols.py --platform windows` OK (7 библиотек, 50 220 инструкций; `render_retro`
  19 610, `rr_ref` 5 244). GL-контекст локально доступен — GL-тесты выполнены реально
  (не SKIP).
- Оговорки: Linux/llvmpipe и WebGL1 в этой сессии не перемерялись; `state_changes`
  считается как texture binds + matrix uploads (после Stage 4 с post/OSD/UI счётчик вырастет —
  бюджет ≤120 проверять на полном кадре отдельно); `buffer_bytes` вырос за счёт merged
  буферов и учитывается в бюджете ≤8 МБ; при превышении 24 МБ геометрии merge отключается
  (fallback на per-item).

## 22. T-070: post A/B и draw-list каркас (Stage 4, Dev-D)

**Статус:** T-070. Изменены `src/render/rr_core.c`, `rr_draw.c/.h`, `rr_shader.*`,
`rr_gl.h`, `shaders/src/post_distort.glsl`, `shaders/variants.json`,
`shaders/README.md`, тесты. Полный кадр с постом/UI на реальных уровнях и `--bench`
**не измерялся**; ниже — только фактические замеры генератора/тестов и честная
пометка границ.

### 22.1 Шейдеры/генератор

- Число программ/вариантов/блобов не изменилось: **12 программ, 25 вариантов,
  50 заголовков + `shader_catalog.h/.c` + `shader_manifest.json`** (18 material
  bindings). `post_distort.glsl` расширен аналоговыми uniforms/ветками (FS 10 vec4 +
  2 сэмплера = 12 из 16 минимума WebGL1; `variants.json`: `fs_uniform_vec4=10`,
  `fs_tex=7`, `fs_alu=68`); два диалекта (GLSL 120 / ES 100) собираются из одного
  источника, запрещённые конструкции не используются.
- `shader_gen.py` (1.1) не менялся; один прогон на этой машине — **328,9 мс**
  (Python 3.13.5, stdlib), 53 выходных файла, суммарный размер `.h` **768 067 Б**,
  `shader_manifest.json` **11 002 Б**, SHA-256 `afc00de6d14f1b70b224558a2533e49ab391ca75f122b3c7e0392b53860d78ba`
  (изменился из-за текста `post_distort.glsl`); детерминизм двух прогонов сохранён —
  `shader_gen_test` проверяет байтовое равенство (**769 проверок,
  0 fail**, ~1,7 с в ctest; `glslangValidator` локально отсутствует — структурные
  проверки, реальная компиляция GLSL 120 ниже).
- `post_distort.glsl` сверяется с research-эталоном после обратной подстановки
  документированных T-070 правок (parity-edit в `test_shader_gen.py`), `osd_glyph`
  остаётся байт-в-байт; проверки не ослаблены.

### 22.2 Проходы/GL-путь и замеры тестов

- **Pass A** `post_distort` (scene `color[0]` → FBO `post`/`color[1]`) + **Pass B**
  `post_grade` (`color[1]` → default framebuffer): 2 fullscreen-квада = 2 draw calls,
  4 треугольника, 2 batches; пост-текстуры (LUT 256×1, dither 8×8, белая 1×1) —
  <1 КБ VRAM, создаются лениво при первом кадре с постом (в `vram_estimate_kb` не
  входят; оценка `rt_vram_kb` по-прежнему 2×RGBA8 + D16). NO_POST обходит оба прохода
  и не создаёт пост-ресурсы/программы — event stream и stats прежние.
- **Mock-GL:** `render_retro_core_unit` — **1325 проверок, 0 fail** (~0,02 с):
  добавлены draw-list API (4096 команд/32768 Б текста, overflow, stable sort) и
  post/analog/UI/capture (post даёт draw_calls 5, triangles 30, batches 5,
  state_changes 12 на synthetic-сцене; UI: QUAD solid/textured + LINE + TEXT
  добавляют 4 draw calls / 8 треугольников / 1 state_change; capture после post
  читает default FBO, после NO_POST — scene FBO). Прежние 1192 проверки сохранены.
- **Реальный GL (локально Windows, NVIDIA GeForce GTX 1050 Ti, GL 4.6.0
  compatibility, GLSL 120):** новый `render_retro_post_gl_test` (`tests/unit/
  test_rr_post_gl.c`, 320×240 synthetic) — **42 проверки, 0 fail, ~0,38 с**: NO_POST
  бит-в-бит детерминирован и игнорирует analog/lens; clean post детерминирован;
  `lens_k1/k2` меняет пиксели; clean analog == NULL; analog детерминирован и
  `noise_seed` меняет пиксели; UI-список (QUAD/LINE/TEXT/GLYPH) меняет кадр и stats;
  UI под NO_POST; `mt_gl_swap`; capture после post из default framebuffer.
  `render_golden_test` — **569/0** (~22,6 с) с неизменными golden/порогами SSIM
  0,98/0,5 %; `render_stress_scene_test` — PASS (~2,6 с); `mt_gl_smoke_test` — PASS.
- **Честное ограничение:** времена `rr_render_frame` с постом (Pass A/B), FPS/GPU-
  бюджеты полного кадра, `state_changes ≤120` на полном кадре и стоимость 720p с
  аналоговыми эффектами **не измерялись** (нужен `--bench` с постом — `mt_gl_smoke`
  в T-070 не менялся, он рендерит `RR_FLAG_NO_POST`). `mt_gl_smoke --bench` и
  `docs/perf/render_retro.md` §15–21 относятся к NO_POST и не подменяются этими
  числами. На Linux/llvmpipe real-GL capture-after-post не проверялся: headless
  pbuffer в `mt_platform` — 1×1; на не-Windows `test_rr_post_gl` компилирует и
  исполняет пост-шейдеры без readback. В скрытом Win32-окне `mt_platform` внешний
  размер окна больше клиентской области: для present/capture-after-post нужен
  backbuffer не меньше `f->viewport` (T-075/`mt_app`). CPU `rr_ref` пост/UI не
  реализует (NO_POST эталон не менялся).

## 23. T-071: OSD-композит — 2 режима, атлас и `rr_osd_*` (Stage 4, Dev-D)

**Статус:** T-071. Изменены `src/render/rr_core.c`, `rr_cpu_api.c`,
`shaders/src/osd_glyph.glsl`, `shaders/README.md`, `test_shader_gen.py`,
`tests/unit/test_rr_core.c`, `tests/unit/test_rr_post_gl.c`, docs. Новых программ/вариантов
нет: **12 / 25 / 50**; `variants.json` не менялся. Manifest
`shader_manifest.json` — 11 002 Б, SHA-256
`7948bb4900b806f3c3d213f053cc27a8e2c897a6042aa21c42228721c666787e`.

### 23.1 Память и геометрия

- VRAM: атлас шрифта 256×512 R8/`GL_ALPHA` = **131 072 Б (128 КиБ)**, без мипмапов;
  одна текстура на рендерер (создаётся в `rr_osd_set_font`, удаляется в `rr_shutdown`).
- CPU/статика (без heap): `atlas_data` 128 КиБ, буфер вершин на максимум 1060 квадов
  (HD 53×20) = 1060·6·8·4 = **203 520 Б**, снимок `fc_osd_frame` (~1 КиБ), 8 дескрипторов
  батчей. Активный VBO-размер: 1 глиф = 192 Б; 2 глифа = 384 Б; полная SD safe-area
  (24×12 = 288 глифов) = **55 296 Б**.
- Вершина 8 float (32 Б): `a_pos vec2` (ROI 720×576 px), `a_uv vec2`, `a_col vec4`;
  6 вершин/2 треугольника на глиф; один VBO на все батчи.

### 23.2 Draw calls/батчи и статистика (mock-GL, synthetic, 320×240)

- Типичная сетка одного стиля = **1 батч = 1 draw call**; группировка по `(font,invert)`
  даёт не более **8 батчей** (в тесте 8 разных ключей → 8 draw calls, 16 треугольников
  OSD; `draw_calls` кадра 3 сцены + 8 = 11). Полная SD safe-area (288 глифов) — 1 draw
  call, 576 треугольников, кадр NO_POST = 4 draw calls (≤250).
- NO_POST без `RR_FLAG_OSD` не изменился: 3 draw calls / 26 треугольников / 3 батча /
  7 state_changes, event stream прежний. Кадр с OSD NO_POST: +1 draw call, +2
  треугольника, +1 state_change (bind атласа). Реалистичный режим: scene 3 + post A 1 +
  OSD 1 + post B 1 = 6 draw calls / 32 треугольника; читаемый — те же 6 draw calls в
  порядке scene → A → B → OSD.
- `gpu_ms_osd`/`cpu_ms_osd` детерминированно **0.0f** (в детерминированном пути нет
  wall-clock/GPU timer queries; поля пишутся в stats-блоке).

### 23.3 Замеры тестов (Windows, GCC 16.2.0 Release/Ninja, Radeon RX550)

- `render_retro_core_unit` (mock-GL): **1461 проверка, 0 fail** (~0,04 с в ctest; было
  1325, добавлено 136 проверок OSD).
- `render_retro_post_gl_test` (real GL, 320×240): **106 проверок, 0 fail**, ~1,7–3,1 с
  (было 42, +64 проверки OSD: NO_POST бит-в-бит, пиксельный канон-декодер, режимы post,
  независимость readable от analog, палитра/invert/blink, UI GLYPH/TEXT, capture).
- `shader_gen_test`: **780/0** (~3,9 с ctest; было 769).
- `render_golden_test`: **569/0** (23,0 с; golden/SSIM/пороги не менялись);
  `render_stress_scene_test`: **145/0** (3,0 с; strict `--require-renderer Radeon` —
  **146/0**, renderer `Radeon RX550/550 Series`, 7 draw calls / 131 270 tris / 7 batches /
  11 state_changes); `mt_gl_smoke_test` PASS; `render_retro_ref_unit` 87/0.
- Default `ctest -LE slow -j4`: **42/42 PASS** (66,8 с после вливания `main` T-077
  с `mtool_osd_mcm_test`; до merge 41/41); `ctest -L slow -j2`: **2/2 PASS**.
  WASM (`emcc 24.0.0`): сборка OK, `ctest -LE slow -j4` — **33/33 PASS**
  (`render_retro_core_unit` 802/0). `check_deps.py` OK (14); `check_flags.py` OK
  (28 файлов, gcc); `check_symbols.py --platform windows` OK (8 библиотек, 59 918
  инструкций, `render_retro` 24 578).

### 23.4 Честные ограничения

- GPU/FPS-замеры OSD на реальных уровнях 720p и `--bench` не выполнялись: измерены
  только бюджет draw calls/памяти и real-GL корректность на 320×240 synthetic.
  Оценка канона (≤8 батчей, ~0,1–0,15 мс GPU на 8600 GT для 120 глифов) не проверена
  на физическом 8600 GT.
- `state_changes` полного кадра Stage 4 (сцена+post+OSD+UI) и лимит ≤120 на реальных
  уровнях отдельно не пересчитывались (NO_POST-стресс остался 11); OSD добавляет bind
  атласа (+1) и не создаёт fullscreen-проходов.
- Linux/llvmpipe и WebGL1 для OSD не перепроверялись: на не-Windows `test_rr_post_gl`
  пропускает capture-секцию (1×1 pbuffer), shader-путь компилируется/исполняется, но
  реальные пиксели OSD не читаются.
- CPU `rr_ref` OSD не композитит (паритет NO_POST сохранён); `gpu_ms_osd`/`cpu_ms_osd`
  не являются аппаратными замерами (0.0f).

## 24. T-072: генератор тестовых PNG `mt_test_frames` — полный кадр с постом/OSD

**Статус:** T-072 (реальный GL, Windows, GCC 16.2.0 Release, Radeon RX550/550
Series, GL 4.6.0 Compatibility, GLSL 4.60). Измерения — end-to-end время CLI
от запуска процесса до записи PNG (включая инициализацию GL/шейдеров,
`rr_level_load`/`rr_upload_level`, `rr_render_frame` с постом A/B + OSD,
`rr_capture` RGBA8, собственный stored-block PNG-энкодер и чтение файла для
FNV-1a64). Это не GPU-only бюджет игрового цикла и не замена замеру T-075.

Команда (одна камера 640×360, medium, SNR 18 дБ, OSD):

```text
mt_test_frames --level race_ring --camera start_spawn --width 640 --height 360 \
  --profile medium --snr 18 --osd --level-dir <repo> --out <dir>
```

| Сценарий | Время (мин–макс, 3 прогона) | Кадры/файл | PNG | draw_calls / tris |
|---|---|---|---|---|
| 640×360, 1 камера | 0,345–0,440 с | 1 | 691 678 Б | 23 / 6 340 |
| 640×360, все 7 камер `race_ring` | 0,850–0,921 с | 7 | по 691 678 Б | 23 / 6 340 (clean) |
| 1920×1080, 1 камера `bando` | 0,566–0,627 с | 1 | 6 222 418 Б | 60 / 12 474 |
| 1920×1080, все 7 камер `bando` | 2,394 с (min из 2) | 7 | по 6 222 418 Б | 60 / 12 474 |

Маргинальная стоимость кадра (разность «7 камер − 1 камера» / 6, включая
render+capture+PNG+FNV, без загрузки уровня/upload/init): **≈84 мс** для
640×360 и **≈305 мс** для 1920×1080; основная доля — синхронный `glReadPixels`
(`rr_capture` стеллит пайплайн, test/CI-only путь) и несжатый stored-block PNG
(6,2 МБ для 1080p, без zlib-зависимости). GPU-время `rr_render_frame`
отдельно не измерялось: детерминированный путь отдаёт `gpu_ms=0` (нет timer
queries). Бюджет кадра по draw calls/треугольникам соблюдён с запасом:
23–60 draw calls (≤250) и 6 340–12 474 треугольников (≤150 000).

Тест `mt_test_frames_test` (259 проверок, strict `--require-renderer Radeon` —
260): **8,9–11,8 с**; default `ctest -LE slow -j4` — **44/44 PASS** (72,8 с);
`ctest -L slow -j2` — **2/2 PASS** (45,4 с); `render_golden_test` **569/0**
(golden/SSIM не менялись); `render_stress_scene_test` **PASS**;
`check_deps.py` OK (14); `check_flags.py` OK (29 файлов, gcc);
`check_symbols.py` OK (8 библиотек, 59 918 инструкций).

Ограничение: на не-Windows headless pbuffer `mt_platform` имеет размер 1×1,
поэтому capture-after-post (default framebuffer) там не проверяется — те же
ограничения, что у `test_rr_post_gl` (T-070/T-071). Времена включают
однократную загрузку 3,8 МБ `.mtlvl` и upload уровня, что для 1 кадра
доминирует в 640×360 (0,345 с).

## 25. T-081: стоимость 3 проходов (оптика → OSD → VTX → грейд) на RX 550

**Статус:** T-081 (ADR-035). Реальный GL, Windows 10 x64, Intel Core i5-7500,
GCC 16.2.0 (w64devkit), Release/Ninja, `GL_RENDERER=Radeon RX550/550 Series`,
GL 4.6.0 Compatibility. Стенд — временная копия `mt_gl_smoke --bench N` (в
репозиторий не коммитилась): скрытое окно WGL, `rr_init` (GLSL 120, MEDIUM,
100 % scale), вход `tests/fixtures/rr_ref/synthetic_assets.mtlvl` (2 меша,
26 треугольников), камера `preview`, `N=600`, warmup 3, `glFinish` до/после
цикла, 3 прогона на конфигурацию; захват/PNG вне замера. Режимы:
`no_post` (`RR_FLAG_NO_POST`, 0 пост-проходов), `clean` (3 прохода, `analog == NULL`,
Pass 2 — вариант `post_vtx/clean`, нейтральная копия), `analog` (3 прохода,
Pass 2 — `post_vtx/base`, все аналоговые ветки: noise/snow/chroma/ringing/
ghost/sync/vignette/dirt/interlace/AGC/saturation).

| Разрешение | Режим | ms/кадр (3 прогона, медиана) | FPS (медиана) | draw_calls | state_changes |
|---|---|---:|---:|---:|---:|
| 640×360 | `no_post` | 0,0919 (0,0867–0,0976) | 10 877 | 3 | 7 |
| 640×360 | `clean` | 0,2210 (0,2191–0,2231) | 4 524 | 6 | 13 |
| 640×360 | `analog` | 0,3498 (0,3482–0,3762) | 2 859 | 6 | 13 |
| 1280×720 | `no_post` | 0,2075 (0,2040–0,2170) | 4 819 | 3 | 7 |
| 1280×720 | `clean` | 0,5510 (0,5497–0,5520) | 1 815 | 6 | 13 |
| 1280×720 | `analog` | 1,0790 (1,0547–1,3512) | 927 | 6 | 13 |
| 1920×1080 | `no_post` | 0,4188 (0,4103–0,4225) | 2 388 | 3 | 7 |
| 1920×1080 | `clean` | 1,0959 (1,0944–1,1018) | 913 | 6 | 13 |
| 1920×1080 | `analog` | 2,2418 (2,2416–2,2454) | 446 | 6 | 13 |

- **Дополнительные стоимости** (медианы, разность с `no_post`): 3 прохода с
  нейтральным Pass 2 (`clean`) — +0,129 мс (640×360), +0,344 мс (1280×720),
  +0,677 мс (1920×1080); полный аналоговый Pass 2 (`analog` − `clean`) —
  +0,129 мс, +0,528 мс, +1,146 мс соответственно. Pass 2 с `analog == NULL`
  действительно нейтральная копия (вариант `post_vtx/clean`, без веток) — это
  минимальная стоимость VTX-прохода; включение веток даёт примерно удвоение
  стоимости VTX на 720p/1080p.
- **Бюджет:** канонический лимит 60 FPS ≥16,67 мс на 1280×720 (GPU класса
  GeForce 8600 GT). Измеренный полный кадр с 3 проходами и полным аналогом на
  1280×720 — **1,08 мс (927 FPS)** на RX 550; запас к 16,67 мс >15×.
  Сцена — synthetic (26 tris), поэтому числа характеризуют в основном
  fill-rate пост-проходов; реальные уровни `race_ring`/`bando`/stress с
  геометрией добавляют вклад сцены (см. §17/§19/§21). На физическом 8600 GT
  замер не выполнялся — бюджет целевого железа остаётся **частично
  подтверждённым** (оценка по RX 550 и одинаковая структура 3 fullscreen-
  квадов; `draw_calls=6`, `state_changes=13` — в пределах ≤250/≤120).
- **VRAM:** ленивый postB target (RGBA8) — 900 КиБ (640×360), 3 600 КиБ
  (1280×720), 7,9 МиБ (1920×1080); выделяется при первом кадре с постом и
  пересоздаётся при resize/quality. `rr_stats.vram_estimate_kb` по-прежнему
  считает базовый RT (2×RGBA8+D16 = 10 Б/пиксель: 2250/9000/20250 КБ) и не
  включает postB, чтобы не менять golden stress-теста; фактическое суммарное
  потребление RT с постом — 14 Б/пиксель.
- **Оговорки:** `gpu_ms_post`/`gpu_ms_osd` в `rr_stats` по-прежнему 0.0f
  (детерминированный путь без timer queries); время выше — wall-clock с
  `glFinish`, как в §15. Замеры OSD-прохода отдельно не выделялись; OSD в
  `mt_test_frames` даёт +1–2 draw calls (батчи по `(font,invert)`), что
  видно в `draw_calls=24` (readable+OSD, race_ring 640×360) против 22 без OSD.
- **Тесты T-081 (эта машина):** `render_retro_core_unit` 1477/0,
  `render_retro_post_gl_test` 133/0, `render_retro_shader_unit` 1746/0,
  `shader_gen_test` 878/0, `mt_test_frames_test` 280/0 (strict 281/0),
  `render_golden_test` 569/0, `render_stress_scene_test` 145/0 (strict 146/0);
  default `ctest -LE slow -j4` 45/45 PASS; `ctest -L slow -j2` 2/2 PASS;
  `check_deps.py` OK (14), `check_flags.py` OK (29 файлов, gcc),
  `check_symbols.py --platform windows` OK (8 библиотек, 60 004 инструкции,
  `render_retro` 24 664). Генератор: 13 программ/27 вариантов/54 заголовка,
  детерминизм двух прогонов подтверждён; manifest 11 841 Б, SHA-256
  `e24cd59be2411596fbbd3b81805bcb20573ff22c9eee5203330c966a425e53b5`.

## 26. T-083: стоимость motion blur (4 тапа в Pass 1) и rolling shutter (VS-shear)

**Статус:** T-083 (ADR-036). Реальный GL, Windows 10 x64, Intel Core i5-7500,
GCC 16.2.0 (w64devkit), Release/Ninja, `GL_RENDERER=Radeon RX550/550 Series`,
GL 4.6.0 Compatibility (`GLSL=4.60`). Стенд — временная копия `mt_gl_smoke --bench`
(scratch, в репозиторий не коммитилась): скрытое окно WGL, `rr_init` (GLSL 120,
MEDIUM, 100 % scale), вход `tests/fixtures/rr_ref/synthetic_assets.mtlvl`
(2 меша, 26 треугольников), камера `preview`, `N=600`, warmup 3, `glFinish`
до/после цикла, 3 прогона на конфигурацию, 1280×720; захват/PNG вне замера.
Режимы: `no_post` (`RR_FLAG_NO_POST`), `clean` (3 прохода, `analog == NULL`),
`motion` (3 прохода, `analog.flags = MT_POSTF_MOTION_BLUR`, `motion_x = 0.2`,
вариант `post_optics/motion`), `roll` (3 прохода, `analog.flags =
MT_POSTF_ROLLING_SHUT`, `roll_shear = 0.25`, `u_roll` в VS сцены).

| Режим | ms/кадр (3 прогона) | Медиана, ms | FPS (медиана) | draw_calls | state_changes | rr_hash |
|---|---|---:|---:|---:|---:|---|
| `no_post` | 0,2802 / 0,2366 / 0,2542 | 0,2542 | 3 934 | 3 | 7 | `0xb43c7bc30f6848c9` |
| `clean` | 0,5468 / 0,5696 / 0,5622 | 0,5622 | 1 779 | 6 | 13 | `0xec93521608374566` |
| `motion` | 0,6957 / 0,7051 / 0,7057 | 0,7051 | 1 418 | 6 | 13 | `0xf251c3e881b1a9ca` |
| `roll` | 0,6136 / 0,5988 / 0,5809 | 0,5988 | 1 670 | 6 | 13 | `0x57bcbb8be86c5cb2` |

- **Motion blur (Pass 1, `post_optics/motion`):** +0,143 мс к `clean` на 1280×720
  (+25,4 %) — 4 константных тапа `texture2D(u_scene, uv + muv*t)` (доп. 4
  scene-выборки на пиксель в motion-варианте; FS tex 4→8 у `motion`, 2→6 у
  `no_ca_motion`), 1 доп. vec4 uniform (FS vec4 2→3), ~+16 ALU FS; бюджет
  WebGL1 `MAX_FRAGMENT_UNIFORM_VECTORS=16` не нарушен. На 8600 GT не измерялось;
  по канону §6 это ~3–4 доп. текстурных чтения на пиксель (оценка не измерялась).
- **Rolling shutter (VS сцены):** +0,037 мс к `clean` (+6,5 %) на synthetic-сцене
  (26 треугольников) — вклад в основном шум/стоимость uniform-загрузки; сам shear —
  2 multiply-add на вершину (`clip.x += u_roll.x*clip.y`, `clip.y += u_roll.y*clip.w`)
  в 6 VS; на стресс-сцене (131 270 треугольников) это ~786 тыс. ALU-операций/кадр
  (2 ALU × 3 вершины × ~131k), что при 12 GALU/s класса 8600 GT <0,1 мс/кадр
  (оценка, не замер). `draw_calls`/`state_changes` не меняются (6/13); при
  нулевых полях/флагах uniform `u_roll` не загружается вовсе (GL-поток T-081).
- **Хеши:** каждый режим детерминирован между 3 прогонами; `motion` и `roll`
  меняют кадр относительно `clean` (разные `rr_hash`). Время `no_post` на
  этой машине немного выше §25 (0,25 против 0,21 мс) — разброс стенда/машины;
  сравнение `motion`/`roll` корректно относительно `clean` того же прогона.
- **Генератор/бюджеты T-083:** 13 программ / 29 вариантов / 58 заголовков,
  детерминизм двух прогонов подтверждён; 58 заголовков 878 474 Б,
  `shader_manifest.json` 12 787 Б (SHA-256
  `dc5ef3e7247992f04cf3d904aceda939be7347005efe5c2346de132489808015`),
  `shader_catalog.h/.c` — 3 729 / 18 802 Б; define-бит `RR_MOTION = 1<<12`.
- **Тесты T-083 (эта машина):** `render_retro_core_unit` 1549/0,
  `render_retro_post_gl_test` 173/0, `render_retro_shader_unit` 1856/0,
  `shader_gen_test` 966/0, `mt_test_frames_test` 325/0 (strict 326/0),
  `render_golden_test` 569/0, `render_stress_scene_test` 145/0 (strict 146/0);
  default `ctest -LE slow -j4` 46/46 PASS; `ctest -L slow -j2` 2/2 PASS;
  `check_deps.py` OK (14), `check_flags.py` OK (30 файлов, gcc),
  `check_symbols.py --platform windows` OK (9 библиотек, 62 181 инструкция,
  `render_retro` 24 981), `python scripts/check_mojibake.py` OK (538 файлов).

## 27. T-105: guarded pragma `post_update_lut` — время компиляции clang-cl 23

**Статус:** T-105 (P0, Queue 1; разблокирует T-095), ветка
`fix/T-105-post-update-lut-pragma`. В `src/render/rr_core.c` перед циклом 256 в
`post_update_lut` добавлены `#if defined(__clang__)` + `#pragma clang loop
vectorize(disable) interleave(disable)` + `#endif`. Причина: clang-cl 23.1.3 при `/O2` и
strict-FP (`/FI mt_fp_strict.h`, `/clang:-ffp-contract=off`) зависал в `loop-vectorize`
на этом цикле (>30 с); guard не даёт GCC/MSVC увидеть clang-pragma.

| Компилятор | Флаги | Время TU `rr_core.c` | Результат |
|---|---|---:|---|
| clang-cl 23.1.3 | `/O2 /W4 /WX` + strict-FP | 0,79 с | PASS, obj 199 208 Б |
| clang-cl 19.1.7 | `/O2 /W4 /WX` + strict-FP | 0,88 с | PASS, obj 199 022 Б |
| GCC 16.2.0 | `-O2 -Wall -Wextra -Werror` + strict-FP | 2,10 с (вкл. старт) | PASS, obj 120 463 Б |
| MSVC cl 14.32 | `/O2 /W4 /WX /fp:strict` | 1,15 с (вкл. vcvars64) | PASS, obj 279 833 Б |

Цикл холодный (LUT пересчитывается только при смене `k1`/`k2`), поэтому влияние на FPS
ожидается нулевым; отдельный bench и полный `ctest`/golden/SSIM/`det_*`/clang-cl 20.1.8 —
на PR CI (локально только компиляция TU в temp-каталоге, без сборки SDL/BF).

## 28. T-095: завершение и проверка новых правил сборки (clang-cl 20.1.8, T-104…T-108)

**Статус:** T-095 (2026-12-20), ветка `fix/T-095-osd-render-levels`, merge main `a848f5a` (T-092/T-093/T-104…T-108). Локальная машина: Windows 10 x64, Ryzen 5 3600 (6C/12T), CMake 4.5.1, Ninja, Python 3.12/miniconda; **clang-cl 20.1.8 + lld-link 20.1.8** (официальный `LLVM-20.1.8-win64.exe` распакован в temp `C:\Users\Kot\AppData\Local\Temp\gigatool\llvm-20.1.8`; системный LLVM 23.1.3 не использовался). В окружении `vcvars64.bat` (VS2022 Professional); для preset локально добавлен `CXX=clang-cl` (CMake 4.5.1 иначе выбирает `clang++` для CXX).

### 28.1 Сравнение cleanroom: MinGW GCC T-095 WIP vs clang-cl 20.1.8 preset

| Сборка | Компилятор / preset | Configure | Build tasks | Build CPU sum | Build wall span | ctest `-LE slow` |
|---|---|---:|---:|---:|---:|---:|
| `build-t095-clean2` (T-095 WIP, до merge) | GCC 16.2.0 MinGW, cleanroom, SDL ON | Configuring done **63,9 с** | 416 | **227,5 с** | **57,54 с** (по `.ninja_log`) | 53/53 PASS, 62,42 с |
| `build/windows-clangcl-cleanroom` (T-095 final) | clang-cl 20.1.8, preset `windows-clangcl-cleanroom`, SDL ON | Configuring done **14,8 с** (wall 15,72 с) | 420 (уник. в `.ninja_log`) | **156,16 с** | **12,19 с** span (wall 12,85 с) | **55/55 PASS**, 59,26 с |

- Configure: **14,8 с против 63,9 с** (~4,3× быстрее); Build CPU: **156,16 с против 227,5 с** (~1,46× меньше, при большем числе целей: добавлены T-092/T-106 тесты); Build wall: **12,19 с против 57,54 с** (~4,7× быстрее).
- Тесты: 55/55 PASS (включая `render_golden_test`, `mt_app_gl_smoke`, `mt_app_e2e`, `level_race_ring_test`, `level_bando_fast`, `props_catalog_test`, все `det_*`); рост числа тестов 53→55 — новые T-092/T-106, не регрессия.
- Гейты cleanroom: `check_deps: OK (14 модулей)`; `check_flags: OK (30 детерминированных файлов, clang-cl: 30)`; `check_symbols: OK (9 библиотек, 72 314 инструкций, render_retro 27 628)`; `check_mojibake: OK (645 файлов)`; `compile_commands.json` содержит `/O2` и strict-FP-флаги для `rr_core.c` (guard pragma T-105 присутствует в коде).

### 28.2 Betaflight preset `windows-clangcl` (clang-cl 20.1.8, T-106/T-107)

| Операция | Результат |
|---|---|
| Первый configure (`cmake --preset windows-clangcl`) | wall **20,33 с** (Configuring done 19,3 с; `prepare_betaflight` скопировал bf-src и применил 23 патча, stamp записан) |
| Сборка (`cmake --build --preset windows-clangcl`) | **559** уникальных записей `.ninja_log`, CPU sum **176,13 с**, wall span **13,65 с** (wall 14,3 с); `rr_core.c` собран с `/O2` без зависания; SDL3 собиралась в этом же каталоге |
| Повторный configure | wall **2,09 с** (Configuring done 1,2 с; `bf-src: up to date`, stamp совпал, prepare пропущен) |
| Повторный build | wall **0,93 с**, `ninja: no work to do`, 0 BF-объектов пересобрано |
| `ctest -LE "slow|level" -j4` | **61/61 PASS**, 53,34 с (включая `fc_sitl_bf_*` 8 тестов, `det_hover_bf`, `mt_app_gl_smoke`, `mt_app_e2e`) |
| Гейты betaflight | `check_deps: OK (14)`; `check_flags: OK (140, clang-cl)`; `check_symbols: OK (10 библиотек, 143 017 инструкций, fc_sitl_bf 71 020)`; `check_mojibake: OK (645)` |

- Сравнение с прошлыми проблемами: `build-t095-bf` на clang-cl 23.1.3 зависал на `rr_core.c` при `/O2` (T-103: 539 записей/86,9 с CPU/23,3 с wall до зависания, `rr_core.c.obj` отсутствовал); T-093 использовал fallback 19.1.7; T-091-bf требовал ручной подмены `/O2`→`/O1`. Новый прогон на 20.1.8 + guard pragma T-105 + идемпотентный `prepare_betaflight` T-106: полная сборка и 61/61 тестов PASS, повторный configure/build не пересобирает BF/SDL-объекты.
- Ограничение: локальный замер выполнен на официальном LLVM 20.1.8, распакованном в temp; в CI версия 20.1.8 проверяется workflow `windows-clangcl-cleanroom` и `betaflight-windows`.
## 29. T-115: переключаемая постобработка и compile-time специализация шейдеров

**Статус:** T-115 (2026-12-20), ветка `task/T-115-postproc-toggle-shaders`. Основание:
RESEARCH-09 (`docs/current_research/09_9600gt_perf/report.md` §4.4, §10 P0, §13, §14), ответы PO
2026-12-20. Изменения — только графика/производительность: внутренние контролы постобработки
(`rr__post_controls` в `src/render/rr_core.h/.c`), compile-time варианты `post_optics`/`post_vtx`/
`post_grade`, тесты и каталог 13/38/76.

### Ожидаемый эффект на GeForce 9600 GT (1920×1080; по RESEARCH-09, НЕ измерялся в T-115)

| Оптимизация | Ожидание по RESEARCH-09 | Примечание |
|---|---|---|
| `post_optics` выбор `no_ca`/`no_ca_motion` при неактивном CA | ~−1…−2 мс (оценка) | MEDIUM с выключенным CA больше не берёт 3-выборочный `base` |
| `post_vtx` compile-time `vignette_interlace` (medium@40 дБ, без identity AGC) | ~−18,9 мс (прототип: 97,4→78,5 мс) | с AGC-веткой при gain≠1 — ~−11 мс (`vignette_interlace_agc`); clean/fallback как раньше |
| `post_grade` `identity` без `pow`/saturation (dither/OSD сохранены) | ~−13,8 мс (прототип: 97,5→83,7 мс) | без dither (переключатель) — до −15,8 мс; scanlines отдельным define |
| **Суммарно (ожидание)** | **−11…−25 мс на кадр 1080p** | зависит от профиля/сцены; фактический замер — T-122 |

Фактических замеров FPS/мс на 9600 GT в этой задаче нет: локально проверены только корректность
(mock-GL unit, `shader_gen_test`, реальный GL `render_retro_post_gl_test` — 227 проверок PASS на
NVIDIA GeForce 9600 GT, драйвер 21.21.13.4201), но не тайминги. Приведённые выше значения —
оценка по RESEARCH-09, не результат замера T-115; подтверждение — в T-122.

### Команды для T-122 (приёмка на чистом стенде, 1920×1080)

```powershell
# сборка cleanroom (clang-cl 20.1.8, vcvars64) и прогоны stage4/race_ring, stage4-bando, snr
.\output\latest-build\cleanroom\mt_app.exe --scenario stage4 --frames 140 --width 1920 --height 1080 --vsync 0 --no-save
.\output\latest-build\cleanroom\mt_app.exe --scenario stage4-bando --frames 140 --width 1920 --height 1080 --vsync 0 --no-save
.\output\latest-build\cleanroom\mt_app.exe --scenario snr --frames 200 --width 1920 --height 1080 --vsync 0 --no-save

# при необходимости — безрамочный/полноэкранный режим и переключатели постобработки из настроек
# (T-117/T-114): сравнить дефолт (все проходы/эффекты), выключенный master/NO_POST,
# medium@40 дБ и пресеты Performance/Competitive; повторить ≥3 прогона на одной точке нагрева.
```

Методика и целевые бюджеты — RESEARCH-09 §7/§10 (avg/median/p95/p99, min/max, DC/tris/VRAM,
цель 60+ FPS и p95 ≤16,7 мс, скриншоты/SSIM для вариантов и пресетов).

### Локальные проверки T-115 (корректность, clang-cl 20.1.8)

- `shader_gen_test`: PASS (1199 проверок; 13 программ / 38 вариантов / 76 заголовков; `glslangValidator`
  отсутствует — структурная проверка).
- `render_retro_core_unit` (`test_rr_core`): PASS (1745 проверок; контролы, fast-path = NO_POST
  бит-в-бит, матрица вариантов, частичные проходы, OSD/UI/capture).
- `render_retro_shader_unit`: PASS (2342 проверки; 38 вариантов/76 блобов).
- `render_retro_post_gl_test`: PASS (227 проверок; реальный GL на локальной 9600 GT: компиляция
  новых вариантов, пиксельные сравнения частичных цепочек и переключателей; это не perf-замер).

## 30. T-116: visibility prep contrast+presharp — локальные замеры 9600 GT 1920×1080

**Статус:** T-116 (2026-12-20), ветка `task/T-116-visibility-contrast-presharp` (от `main` `cb15f0f`,
включает T-115 и T-117). Реализованы `rr__visibility_controls` (contrast/presharp 0..2), compile-time
варианты `post_optics` (4 базовых × 4 visibility = 16; каталог 13/50/100) и CLI `mt_app`
`--visibility/--visibility-strength/...`. Prep применяется в `post_optics` на внутреннем RT до
OSD burn-in и до bilinear-апскейла; OSD/UI не затрагиваются. `mt_app: PROFILE` дополнен
`median_ms`/`p95_ms`.

**Стенд:** Windows 10 x64, AMD Ryzen 5 3600, NVIDIA GeForce 9600 GT (драйвер 21.21.13.4201,
`GL_RENDERER=GeForce 9600 GT/PCIe/SSE2`, OpenGL 3.3.0, GLSL 3.30 NVIDIA via Cg compiler),
рабочий стол 1920×1080, clang-cl 20.1.8 + lld-link 20.1.8, Release/Ninja, `MT_ENABLE_SDL=ON`
(SDL3 3.4.22 submodule), `MT_FC_BACKEND=cleanroom`, build-каталог вне репозитория. Команда:

```powershell
mt_app.exe --scenario <snr|stage4|stage4-bando> --frames <200|140> --width 1920 --height 1080 `
  --vsync 0 --no-save --profile --window-mode <borderless|window> --internal-scale <25|30|40> `
  --visibility <off|contrast|presharp|contrast_presharp>
```

HID synthetic, пресеты по умолчанию (`snr`/`stage4` — race_ring + `drone_5_freestyle.json`,
`stage4-bando` — bando + `drone_3_cinewhoop.json`), OSD SD, SNR 40 дБ. `mean/median/p95/max` —
по 199/139 интервалам кадров `PROFILE` (включают стартовые спайки 96–122 мс), `fps`/`frame_ms` —
сводка `mt_app: OK` (200/140 кадров). Логи — в temp (`t116_logs/`), в репозиторий не входят.
Прогоны последовательные, один стенд; разброс между повторами ±0,1–0,2 мс mean.

### 30.1 `snr` (race_ring/5"), 25 %, borderless и окно

| Режим окна | visibility (силы) | Прогон | mean, мс | median, мс | p95, мс | max, мс | FPS (OK) |
|---|---|---|---:|---:|---:|---:|---:|
| borderless | off | 1 | 15,663 | 14,508 | 21,739 | 106,719 | 63,54 |
| borderless | off | 2 | 15,737 | 14,486 | 21,722 | 106,807 | 63,24 |
| borderless | contrast (1,5) | 1 | 15,875 | 14,645 | 21,879 | 106,468 | 62,71 |
| borderless | contrast (1,5) | 2 | 15,884 | 14,663 | 21,790 | 106,731 | 62,65 |
| borderless | presharp (1,0) | 1 | 16,265 | 15,027 | 22,227 | 107,839 | 61,20 |
| borderless | presharp (1,0) | 2 | 16,247 | 15,008 | 22,430 | 108,310 | 61,25 |
| borderless | contrast_presharp (1,5/1,0) | 1 | 16,477 | 15,251 | 22,480 | 107,227 | 60,42 |
| borderless | contrast_presharp (1,5/1,0) | 2 | 16,350 | 15,232 | 22,448 | 106,759 | 60,85 |
| window | off | 1 | 15,626 | 15,387 | 22,274 | 96,536 | 63,69 |
| window | off | 2 | 15,763 | 15,454 | 22,294 | 106,915 | 63,10 |
| window | contrast (1,5) | 1 | 15,934 | 14,713 | 22,321 | 107,131 | 62,50 |
| window | contrast (1,5) | 2 | 15,782 | 15,548 | 22,259 | 107,614 | 63,06 |
| window | contrast_presharp (1,5/1,0) | 1 | 16,502 | 16,204 | 22,650 | 106,411 | 60,31 |
| window | contrast_presharp (1,5/1,0) | 2 | 16,513 | 16,158 | 22,675 | 107,095 | 60,27 |

### 30.2 `snr`, 30 % и 40 %, borderless (по 1 прогону)

| Масштаб | visibility | mean, мс | median, мс | p95, мс | max, мс | FPS (OK) |
|---|---|---:|---:|---:|---:|---:|
| 30 % | off | 16,996 | 17,074 | 23,225 | 111,059 | 58,52 |
| 30 % | contrast (1,5) | 17,211 | 17,176 | 23,448 | 109,071 | 57,86 |
| 30 % | contrast_presharp (1,5/1,0) | 18,006 | 16,833 | 24,624 | 105,709 | 55,12 |
| 40 % | off | 20,187 | 19,065 | 29,409 | 116,416 | 49,33 |
| 40 % | contrast (1,5) | 20,572 | 21,481 | 26,610 | 121,920 | 48,41 |
| 40 % | contrast_presharp (1,5/1,0) | 21,873 | 22,760 | 28,283 | 119,991 | 45,53 |

### 30.3 `stage4` и `stage4-bando`, 140 кадров, 25 %, borderless

| Сцена | visibility | mean, мс | median, мс | p95, мс | max, мс | FPS (OK) |
|---|---|---:|---:|---:|---:|---:|
| stage4 (race_ring, с меню) | off | 18,297 | 15,415 | 29,430 | 106,588 | 54,20 |
| stage4 | contrast (1,5) | 18,677 | 15,604 | 29,524 | 107,387 | 53,10 |
| stage4 | contrast_presharp (1,5/1,0) | 19,249 | 16,218 | 30,139 | 108,894 | 51,55 |
| stage4-bando | off | 19,966 | 21,009 | 33,312 | 97,583 | 49,70 |
| stage4-bando | contrast (1,5) | 20,055 | 19,689 | 30,218 | 96,151 | 49,48 |
| stage4-bando | contrast_presharp (1,5/1,0) | 20,851 | 21,650 | 34,886 | 99,676 | 47,59 |

### 30.4 Выводы и компромисс для T-114/T-122

- **Стоимость prep на 25 %:** contrast добавляет ~+0,2 мс mean к off (race_ring 15,66→15,88 мс;
  window 15,70→15,86; stage4-bando +0,1–0,2 мс), presharp ~+0,55 мс, combo contrast+presharp —
  **+0,6…+0,8 мс mean** (race_ring 15,66→16,41 мс; bando 19,97→20,85 мс; +0,9 мс). p95 растёт
  умеренно (+0,1…+1,5 мс); порядок соответствует RESEARCH-09 §13 (presharp дороже contrast).
- **60+ FPS:** на 9600 GT 1920×1080 25 % race_ring (snr, borderless и окно) mean держится
  ~60,3–63,7 FPS даже с combo, но **p95 ~22 мс > 16,7 мс** и единичные стартовые спайки 96–108 мс;
  это не стабильные 60+ по p95. 30 % — mean ~55–58,5 FPS, 40 % — ~45,5–49,3 FPS. bando (stage4,
  с меню) mean ~47,6–49,7 FPS; полётная часть не выделялась. **Заявлять стабильные 60+ по этим
  замерам нельзя**; окончательная приёмка/чистый стенд и ≥3 повторов — T-122.
- **Window vs borderless:** на текущем оптимизированном рендере 25 % разница в пределах шума
  (window 15,63–16,51 мс, borderless 15,66–16,48 мс); снижения present-налога относительно окна
  в этой сессии не видно (аналогично T-117). Не маскировать: для 60+ на 1080p нужны дальнейшие
  P0/P1-оптимизации (T-118/T-119/T-120/T-121) и чистый стенд.
- **Рекомендация T-114/T-122:** PO-комбинация `contrast_presharp` (1,5/1,0) реализована и
  включаема; contrast-only дешевле на ~+0,4–0,6 мс и может быть разумным Custom/запасным
  вариантом, если T-122 покажет просадку bando. Prep включать только для 25–50 % (в коде — 25–99 %),
  на native/SSAA он автоматически no-op.
- Это замеры корректности/эффекта T-116, а не финальная перф-приёмка: логи в temp, скриншоты/SSIM
  и человеческая оценка читаемости — T-122.

## 31. T-118: финальный 1080p-композит — fused clean / NO_OSD / blit, замеры 9600 GT

**Статус:** T-118 (2026-12-20), ветка `task/T-118-final-1080p-composite` (от `main` `9b02e5e`).
Основание: RESEARCH-09 §10 P0.4, решения PO 2026-12-20. Зона: `shaders/src/post_*.glsl`,
`shaders/variants.json`, `shaders/README.md`, `tools/shader_gen.py`, `src/render/rr_core.c/.h`,
`src/render/rr_gl.h`, `src/render/rr_gl_loader.c/.h`, `tests/unit/test_rr_*`,
`tests/tooling/test_shader_gen.py`, `docs/handoff/render_retro.md`, `docs/perf/render_retro.md`.

### Что выбрано по результатам анализа/замеров

1. **`post_final` — fused-проход только для clean VTX + identity grade** (4 варианта
   `clean {no_scan|scan} {no_dither|dither}`): убирает `post_vtx/clean -> postB` и лишний
   промежуточный RT; 1080p-проход без runtime-ветвлений, dither по `v_uv` (viewport/8 +
   origin/8), scanlines (`HIGH`) и dither — compile-time. Эффекты (`vignette`/`interlace`/`AGC`)
   **не встраиваются**: замеры на 9600 GT показали, что их расчёт в 1080p-шейдере дороже
   внутреннего RT-прохода на +3 мс (vignette) и +4 мс (interlace) — для них сохранена цепочка
   `post_vtx (480×270) -> postB -> post_grade`.
2. **`RR_GRADE_NO_OSD`** (8 вариантов `post_grade`): ядро всегда передаёт `u_osd_params.x = 0`,
   поэтому runtime-ветка OSD-композита из горячего шейдера удалена; старые T-115-варианты
   оставлены для публичного селектора/fallback. В no-OSD вариантах dither берёт фазу из
   `v_uv`/viewport (а не `gl_FragCoord` — замер на 9600 GT дал −0.6…−1.0 мс), явный `clamp`
   убран (RGBA8 framebuffer клампит при конвертации), `u_dither_params.yz`/`u_osd_params.yz` —
   viewport/8 и origin/8.
3. **Аппаратный `glBlitFramebuffer` fast-path** (опциональное поле `rr_gl_api.blit_framebuffer`,
   загрузка `glBlitFramebuffer`/`glBlitFramebufferEXT`): при чистом апскейле (clean VTX/identity
   grade без scanlines и dither) 1080p draw заменяется одним `glBlitFramebuffer` (GL_LINEAR,
   COLOR, source rect RT -> dest rect presented viewport). На 9600 GT (GL 3.3) доступен; на
   WebGL1/GL2.1 без EXT остаётся shader-вариант `identity_no_osd`/`*_no_osd`.
4. **Отклонены по замерам:** аналитический 8×8 Bayer dither (+11…+12 мс на 1080p, старый
   9600 GT драйвер крайне медленно исполняет `fract/step`-цепочку); RGBA8 вместо LUMINANCE8
   dither-текстуры (в пределах шума); NEAREST-фильтр postB (в пределах шума); `gl_FragCoord`
   заменён на `v_uv`-координаты.

Fused/blit включаются только при наличии `blit_framebuffer` в таблице GL (мок-GL без blit и
WebGL1 остаются на двухпроходной цепочке с no-OSD grade, пиксельно совместимой). Legacy-хук
`rr__core_post_legacy_final_set(1)` (только для тестов/диагностики) принудительно возвращает
`post_vtx -> postB -> post_grade`.

### Фактические замеры 9600 GT 1920×1080 (25 %, borderless)

**Стенд:** Windows 10 x64, AMD Ryzen 5 3600, NVIDIA GeForce 9600 GT (драйвер 21.21.13.4201,
`GL_RENDERER=GeForce 9600 GT/PCIe/SSE2`, OpenGL 3.3.0, GLSL 3.30 NVIDIA via Cg compiler),
рабочий стол 1920×1080, clang-cl 20.1.8 + lld-link, Release/Ninja, `MT_ENABLE_SDL=ON`, cleanroom,
build-каталог вне репозитория. Команда:

```powershell
mt_app.exe --scenario <snr|stage4|stage4-bando> --frames <200|140> --width 1920 --height 1080 `
  --vsync 0 --no-save --profile --window-mode borderless --internal-scale 25 --visibility <off|contrast_presharp>
```

HID synthetic, пресеты по умолчанию (`snr`/`stage4` — race_ring + `drone_5_freestyle.json`,
`stage4-bando` — bando + `drone_3_cinewhoop.json`), OSD SD, SNR 40 дБ, `mean/median/p95/max` —
по интервалам `PROFILE` (включают стартовые спайки), `fps` — сводка `mt_app: OK`. Логи — в
temp (`t118_logs/final_*.log`, `final_measurements.csv`), в репозиторий не входят. Прогоны
base/branch чередовались в одной сессии. Фоновые спайки системы (stalls) видны в `max_ms`;
повторы stage4/bando r2/r3 с общими простоями (mean 33–45 мс у обеих сборок) не использованы.

| Сцена / прогон | Сборка | mean, мс | median, мс | p95, мс | max, мс | FPS (OK) | draw_calls |
|---|---|---:|---:|---:|---:|---:|---:|
| `snr` r1 | main base | 17,165 | 15,602 | 22,248 | 106,938 | 58,02 | 101 |
| `snr` r1 | ветка | 15,176 | 13,562 | 21,071 | 116,827 | 65,61 | 101 |
| `snr` r2 | main base | 16,753 | 15,313 | 23,626 | 129,319 | 59,42 | 101 |
| `snr` r2 | ветка | 14,995 | 13,519 | 21,419 | 115,038 | 66,36 | 101 |
| `snr` r3 | main base | 16,886 | 15,862 | 23,420 | 124,798 | 58,97 | 101 |
| `snr` r3 | ветка | 15,116 | 13,569 | 20,845 | 115,872 | 65,89 | 101 |
| `stage4` r1 | main base | 19,745 | 16,435 | 31,576 | 125,798 | 50,25 | 505 |
| `stage4` r1 | ветка | 17,021 | 13,535 | 27,332 | 118,356 | 58,27 | 505 |
| `stage4-bando` r1 | main base | 20,078 | 19,598 | 30,004 | 97,910 | 49,42 | 545 |
| `stage4-bando` r1 | ветка | 18,173 | 19,072 | 29,242 | 92,032 | 54,61 | 545 |
| `snr`, visibility `contrast_presharp` | main base | 30,311 | 30,082 | 38,697 | 222,475 | 32,83 | 101 |
| `snr`, visibility `contrast_presharp` | ветка | 28,264 | 28,220 | 36,156 | 113,994 | 35,20 | 101 |

- **Итог default `snr` (25 %, borderless):** mean −1,6…−2,0 мс (16,75–17,17 → 15,00–15,18;
  ≈−10 %), median −1,7…−2,3 мс (15,31–15,86 → 13,52–13,57), p95 −0,4…−2,5 мс, mean FPS
  58,0–59,4 → 65,6–66,4 (+6,6…+7,9). **Стабильные 60+ по p95 не достигнуты** (p95 20,8–21,4 мс
  > 16,7 мс; стартовые stalls остаются) — не заявлять. `stage4`/`bando` (чистые пары): mean
  −1,9…−2,7 мс, median −0,5…−2,9 мс, FPS 50,3→58,3 и 49,4→54,6; итоговая приёмка — T-122.
- **Почему нет −5…−10 мс на default-конфиге:** T-115 уже заменил grade на identity (без `pow`),
  а включённый по умолчанию dither оставляет один 1080p shader-pass. Диагностика на временных
  патчах (не в коммите): кадр без draw grade — 10,30 мс mean / 96,7 FPS (median 8,93); dither
  в 1080p стоит ~2–3 мс (dither off — 13,35 мс mean / 74,6 FPS); fused-эффекты VTX на 1080p
  +3…+7 мс (отклонено); аналитический Bayer +11…+12 мс (отклонено). Аппаратный blit снимает
  1080p draw целиком при scanlines+dither off (в mock-тестах `draw_calls` 6→4 / 5→4) — эффект
  проявится в пресетах T-114 (Performance/Competitive) и приёмке T-122.
- **Точность:** детерминированные скриншоты `mt_app --screenshot` default `snr` 25 %:
  main vs ветка — `max|ΔRGB|=0`, 0 различающихся пикселей, SSIM 1,0 на 320×240 и 1920×1080
  (полное совпадение, включая dither/OSD/UI). В `render_retro_post_gl_test` (real GL, 25 %):
  fused clean (dither/scanlines) и OSD/visibility bit-exact к legacy-цепочке; blit vs shader
  upscale без dither — в пределах 1 LSB; `render_golden_test` — PASS без изменения порогов.

## 32. T-120: сцена/небо/world-шейдеры — A/B и golden на GeForce 9600 GT

**Статус:** T-120 (2026-12-20), ветка `task/T-120-sky-world-shaders` (от `main` 9b02e5e +
merge `main` `c36718d`/T-118; включает T-115/T-116/T-117/T-118). Зона: `shaders/src/{sky,world_lightmap,alpha_test}.glsl`,
`shaders/variants.json`, `shaders/README.md`, `tests/tooling/test_shader_gen.py`,
`docs/handoff/render_retro.md`, `docs/perf/render_retro.md`. Пост-шейдеры, `src/render/rr_core.c`,
`include/mt_api/*`, `src/app/*`, `src/platform/*`, `src/ui/*`, `research/`, `docs/STATUS.md` и
журнал не менялись. T-120 своих вариантов/битов не добавляет; после merge с T-118 каталог —
14 программ / 62 варианта / 124 блоба (`post_final`, `RR_GRADE_NO_OSD` из T-118).

**Стенд:** Windows 10 x64, AMD Ryzen 5 3600, NVIDIA GeForce 9600 GT (драйвер 21.21.13.4201,
`GL_RENDERER=GeForce 9600 GT/PCIe/SSE2`, OpenGL 3.3.0, GLSL 3.30 NVIDIA via Cg compiler),
рабочий стол 1920×1080; clang-cl 20.1.8 + lld-link 20.1.8, Release/Ninja, `MT_ENABLE_SDL=ON`
(SDL3 4efb4a0), `MT_FC_BACKEND=cleanroom`, build-каталог вне репозитория. Логи — temp
(`t120_logs/`), в репозиторий не входят. Замеры последовательные; baseline и T-120-бинарники
сняты из одной ветки/сборки и чередовались в одной сессии.

### 32.1 Что изменено (по итогам A/B, а не по ожиданиям)

- `sky.glsl`: `pow(h,0.55)` → `sqrt(h)` (h^0.5; максимальная ошибка веса градиента 0.035,
  ≤5/255 по цвету неба); `pow(sd,256)`/`pow(sd,8)` → общее repeated squaring (8 умножений,
  `sd^8` переиспользуется). Ветка `dir.y < 0` сохранена: branchless `step/mix` дал **+2,4 мс**
  на 9600 GT. Шумовые выборки облаков остались только в `base`, а `rr_render_frame` всегда
  выбирает compile-time `sky_no_clouds` — в горячем кадре их нет.
- `world_lightmap.glsl`: маппинг `u_lm_rect` в атлас лайтмапа (`v_uv1`) и overbright-множитель
  (`u_lm.x` в `v_light.a = ca*overbright`) перенесены в вершинную стадию; во фрагменте
  остались 3 выборки (diffuse/lightmap/detail), без remap UV лайтмапа и без runtime-ветвлений;
  `RR_FOG_EXP2` — compile-time ветка в VS. Varyings оставлены 4: лишний `v_uv_det` (5-й
  varying) на 9600 GT оказался медленнее (~+1 мс на bando), поэтому detail-UV считается во
  фрагменте (`v_uv0 * u_lm.y`).
- `alpha_test.glsl`: `RR_FOG_EXP2` — compile-time ветка в VS; включение alpha-test
  (`step`) и двусторонность (`gl_FrontFacing ? 1 : -1`) без runtime-ветвлений, `discard`
  сохранён.
- Отклонённые по замеру варианты: polynomial-градиент `sqrt(h)*poly(h)` (deg4 +0,5 мс к
  `pow`; deg1/deg2 без выигрыша), branchless-горизонт (+2,4 мс), ветка `if (sd > 0)` вокруг
  солнца (без выигрыша), 5-й varying `v_uv_det` (+0,7…1,4 мс на bando).

### 32.2 Golden/SSIM (реальный GL, пороги не менялись: SSIM ≥ 0,98, outlier ≤ 0,5 %)

`render_golden_test`: **569/569 проверок, 0 FAIL**, пороги 0,98 / 0,005 без ослабления.

| Набор | mean SSIM | min SSIM | max outlier |
|---|---:|---:|---:|
| synthetic 9 камер | 0,999479 | 0,999320 | 0,000052 (12 px) |
| `race_ring` 7 камер | 0,997256 | 0,993841 (`east_ring`) | 0,004323 (996 px) |
| `bando` 7 камер | 0,994861 | 0,989795 (`site_overview`) | 0,003542 (816 px) |

Остаточные различия CPU `rr_ref` (точный `pow`) и GL (`sqrt`) — только плавный градиент неба и
краевые пиксели силуэтов; визуальный стиль/атмосфера сохранены. Остаточные outlier'ы `east_ring`
и `container_maze` были и до T-120 (T-042/T-060) и не выросли выше порога.

### 32.3 Scene-only A/B: `mt_gl_smoke --bench 200`, 1920×1080, `RR_FLAG_NO_POST`

Сцена + небо + прозрачные без пост-проходов; по 2 чередующихся прогона base/final на камеру
(ms/кадр, `glFinish` включён в замер; PNG вне замера). В этой сессии абсолютные числа выше
ранней низконагрузочной сессии (~+1,2–2,0 мс, дрейф/фон рабочего стола), но относительная
дельфина устойчива.

| Камера | base, мс | T-120, мс | Δ, мс | Δ, % |
|---|---:|---:|---:|---:|
| `race_ring/start_spawn` | 19,883 | 18,622 | −1,261 | −6,3 % |
| `race_ring/arena_overview` | 16,450 | 15,235 | −1,215 | −7,4 % |
| `bando/start_spawn` | 18,509 | 17,467 | −1,042 | −5,6 % |
| `bando/site_overview` | 18,914 | 18,491 | −0,422 | −2,2 % |
| `bando/hangar_a` | 18,546 | 17,795 | −0,751 | −4,1 % |

В более ранней низконагрузочной серии (5 циклов, `race_ring/start_spawn` / `bando/hangar_a`):
base 18,624 / 17,298 → T-120 17,531 / 16,410 (−1,093 / −0,889 мс, −5,9 % / −5,1 %).
Вклад только `sky` (repeated squaring + `sqrt`) — ~−0,27…−0,30 мс на небо-ёмких камерах;
остальное — world/alpha-шейдеры.

### 32.4 Полный кадр `mt_app`, 1920×1080, окно, `--vsync 0 --no-save --profile`, 200 кадров

`fps`/`frame_ms` — сводка `mt_app: OK`; `mean/median/p95/max` — по 199 интервалам `PROFILE`
(включают стартовые спайки 96–216 мс). `race_ring` — `--scenario snr`; `bando` —
`--scenario stage4-bando` (сценарий `snr` в UI выбирает `race_ring`; `stage4-bando` включает
меню, поэтому его mean выше полётного и `draw_calls=538` в сводке — полный цикл). HID
synthetic, OSD SD, SNR 40 дБ, visibility off.

| Конфигурация | Прогон | mean, мс | median, мс | p95, мс | max, мс | FPS (OK) |
|---|---|---:|---:|---:|---:|---:|
| 100 %, `race_ring` base | 1 / 2 | 57,961 / 57,961 | 57,448 / 57,469 | 69,945 / 69,417 | 219,3 / 217,8 | 17,17 / 17,17 |
| 100 %, `race_ring` T-120 | 1 / 2 | 56,842 / 56,843 | 56,328 / 56,347 | 63,551 / 69,358 | 216,5 / 215,7 | 17,51 / 17,51 |
| 100 %, `bando` base | 1 / 2 | 59,802 / 59,587 | 59,879 / 59,833 | 70,453 / 67,474 | 210,0 / 208,8 | 16,64 / 16,70 |
| 100 %, `bando` T-120 | 1 / 2 | 58,782 / 58,611 | 58,643 / 58,649 | 69,333 / 69,354 | 206,6 / 206,7 | 16,93 / 16,98 |
| 25 %, `race_ring` base | 1 (спайк) / 2 / 3 | 41,304 / 24,201 / 24,416 | 37,982 / 23,590 / 23,652 | 88,43 / 34,98 / 34,58 | 419,3 / 108,5 / 112,8 | 24,08 / 41,04 / 40,84 |
| 25 %, `race_ring` T-120 | 1 / 2 / 3 | 24,281 / 24,384 / 24,345 | 23,515 / 23,579 / 23,543 | 36,01 / 34,47 / 36,03 | 108,4 / 112,7 / 114,3 | 40,90 / 40,79 / 40,85 |
| 25 %, `bando` base | 1 / 2 / 3 | 29,421 / 29,361 / 29,300 | 28,989 / 28,174 / 28,460 | 36,35 / 41,92 / 37,70 | 103,9 / 99,9 / 101,8 | 33,84 / 33,91 / 33,93 |
| 25 %, `bando` T-120 | 1 / 2 (3 — фон) | 29,306 / 29,274 / 41,924 | 28,184 / 28,323 / 43,219 | 38,15 / 37,64 / 57,19 | 105,2 / 103,7 / 216,8 | 33,97 / 34,01 / 23,71 |

**Трактовка (честно):**
- **100 % внутренний RT:** устойчивое ускорение **−1,12 мс mean (−1,9 %)** на `race_ring`
  (57,96 → 56,84 мс, 17,17 → 17,51 FPS) и **−1,00 мс (−1,7 %)** на `bando`
  (59,69 → 58,70 мс, 16,67 → 16,95 FPS); median и p95 не хуже. Это сцена-часть кадра; пост
  (~61–63 мс по T-089) не трогался и остаётся доминантой.
- **25 % внутренний RT (480×270):** разницы в пределах шума (±0,1 мс mean; медианы 23,5–23,6 мс
  `race_ring`, 28,2–28,5 мс `bando`; отдельные спайки 41,9/419 мс — фон рабочего стола, в этой
  сессии T-118 параллельно грузил GPU в части прогонов). Причина ожидаема: savings шейдера сцены
  масштабируется с RT-пикселями (×1/16 на 25 %), т.е. ~0,05–0,08 мс — ниже шума. Резерв T-120
  проявляется на 40–50 %/native и при подъёме внутреннего масштаба (T-122/T-123).
- **60+ FPS:** T-120 не заявляет 60+; в этой сессии 25 % даёт ~40,9 FPS (`race_ring`) / ~34 FPS
  (`bando`, полный цикл), 100 % — ~17,5 / ~17,0 FPS. Нужны P0/P1-оптимизации композита/UI/CPU и
  чистый стенд — приёмка T-122.

### 32.5 Проверки T-120 (локально, clang-cl 20.1.8)

- `shader_gen_test` (после merge с T-118): **1801 проверка, 0 FAIL** (14/62/124; parity
  `world_lightmap`/`alpha_test` с research через задокументированные T-120-правки;
  `glslangValidator` отсутствует — только структурная проверка).
- `render_retro_shader_unit` (после merge): **3625 проверок, 0 FAIL** (62 варианта / 124 блоба).
- `render_retro_core_unit` (после merge): **1873 проверки, 0 FAIL**.
- `render_golden_test` (реальный GL 9600 GT): **569/569 PASS** (SSIM/outlier без ослабления).
- `render_retro_post_gl_test` (реальный GL): PASS; `mt_gl_smoke_test`: PASS.
- `check_deps` OK (14 модулей), `check_flags` OK (30 файлов, clang-cl), `check_symbols` OK
  (9 библиотек, 73 804 инструкции, windows), `check_mojibake` OK (664 файла), `git diff --check` OK.

## 33. T-119: батчинг UI и меню — DC ≤250, пиксельная идентичность (9600 GT)

**Статус:** T-119 (2026-12-21), ветка `task/T-119-ui-batching` (от `deepseek`).
**Зона:** `src/render/rr_core.c`, `tests/unit/test_rr_core.c`, `tests/unit/test_rr_post_gl.c`,
`docs/perf/render_retro.md`, `docs/handoff/render_retro.md`. `include/mt_api/*`, `src/ui/*`,
`shaders/*`, `src/app/*` не менялись; новых зависимостей/бинарников нет.

### 33.1 Что сделано

- `frame_emit_ui` (`rr_core.c`) больше не делает `glDrawArrays` на каждый `RR_CMD_QUAD`.
  Статический staging-поток (2048 квадов / 8192 вершин, interleaved 9 float: x,y,z,u,v,r,g,b,a;
  BSS, без heap) собирает вершины кадра, дескрипторы батчей (до 4096) фиксируют state-run:
  program `ui_quad` (`solid`/`textured`), разрешённая GL-текстура и примитив (`triangles`/`lines`).
  На поток — один `glBufferData(ARRAY_BUFFER, DYNAMIC_DRAW)` и один статический индексный буфер
  (паттерн `0,1,2,0,2,3` на квад, uint16, абсолютные индексы вершин); батч — `glDrawElements` с
  offset в IBO (треугольники) или `glDrawArrays(GL_LINES, first, count)` (линии). При переполнении
  буфера/батчей или перед OSD-путём (`RR_CMD_GLYPH`/текст через OSD-атлас, клиентские массивы)
  поток сбрасывается и переоткрывается; painter order сохраняется. VBO/IBO создаются лениво,
  сбрасываются в `rr_init` и удаляются в `rr_shutdown`; `draw_calls` = число state-run батчей,
  `triangles`/`batches`/`state_changes` учитываются как раньше.
- Вершины квада пишутся в прежнем порядке углов `(x0,y0),(x1,y0),(x1,y1),(x0,y1)` с индексами
  `0,1,2,0,2,3` и прежними значениями (z=0, uv/color); текст страйков шрифта — те же glyph-квады;
  линии — те же 2 вершины; OSD-атласный путь не менялся.
- Тесты: `tests/unit/test_rr_core.c` — `test_ui_batching` (mock GL: слияние state-run, разделение
  по текстуре/примитиву/программе, точный layout вершин и индексов, порядок painter'а, переполнение
  2048→1, батчинг текстовых страйков по текстуре, освобождение буферов) + обновлены ожидания
  существующего UI-теста. `tests/unit/test_rr_post_gl.c` — real-GL блок T-119 (66 solid-квадов →
  1 draw call, порядок перекрытия, пиксели, детерминизм).

### 33.2 Пиксельная идентичность (реальный GL, GeForce 9600 GT, 1280×720)

PNG до/после на дефолтном пресете `performance` (25 % internal, visibility contrast_presharp),
окно, `--vsync 0 --no-save`, курсор мыши вне окна (hover-подсветка LEVELS зависит от реального
указателя: без парковки курсора отличаются 302 px одного hover-текста — не батчинг):

| Экран (сценарий, кадр) | SHA-256 PNG до = после |
|---|---|
| MAIN (меню, 5 кадров) | `8fbee5303aba0693c31a0faa06145414f3b2b1690f9bdc3f1928be6d725d7fc7` |
| LEVELS (`select`, 40) | `ced4170388ae17668f7be73f6ea195c9fb0ac446e2f23addcb25e504b3041a4f` |
| SETTINGS (`settings`, 40) | `069b71e007f99584f553f68e5323fc3b077a9748e38f6ed2929d17dd3a0b9b48` |
| FLIGHT (`stage4`, 100, OSD readable) | `0aa1213c16d068f66c800c419a3b14ca71127c72b3ef00733877fa779d47fe63` |

### 33.3 Draw calls (`mt_app: OK`, 1280×720, окно, vsync 0, `race_ring`, preset 5)

| Экран | UI-команд (quad/text/line) | DC до | DC после |
|---|---:|---:|---:|
| MAIN (меню) | 482 (434/48/0) | 508 | **66** |
| LEVELS (`select`, 40) | 133 | 159 | **54** |
| SETTINGS (`settings`, 40) | 637 | 665 | **54** |
| FLIGHT (`stage4`, 100) | 73 | 98 | **29** |
| `stage4` 140 кадров (последний — MAIN) | 482 | 506 | **64** |

В меню без UI (skip-UI A/B) — 26 DC, т.е. UI даёт 40 батчей вместо ~482 draw calls; бюджет
≤250 DC выполнен на всех экранах (меню — 7,7× снижение).

### 33.4 Время (9600 GT; честно с шумом стенда)

- **CPU `frame_emit_ui`** (временная QPC-инструментация, 60 кадров меню, в коммит не входит):
  mean 66,3 мкс, median 46,5 мкс, p95 77 мкс, max 1134 мкс (первый кадр — компиляция shader'ов);
  сборка вершин и отправка GL на CPU — <0,1 мс.
- **Парный A/B меню** (60 кадров, `--profile`, 3 пары before/after exe, курсор вне окна):
  before median 18,33 / 22,48 / 21,06 мс, after — 18,81 / 20,15 / 20,93 мс; mean before
  20,88 / 24,30 / 28,48, after — 20,50 / 21,46 / 22,24 (сессия шумная: 9600 GT/фон/DWM; T-089
  фиксировал ±10–20 % дрейф; в отдельной серии after median 17,02–17,13 мс). p95 after обычно ниже
  (22,3–28,6 против 29,5–67,9 у before). Устойчивого прироста FPS на 9600 GT этот замер не
  доказывает; детерминированный выигрыш — DC и CPU-время UI.
- **A/B вклад UI-прохода** (after exe против временного `T119_SKIP_UI`, 60 кадров): 1280×720 — UI
  median 22,29–22,40 против 14,49–17,17 мс (Δ ~5–8 мс); 640×360 — 7,37–8,30 против 4,20–6,24 мс
  (Δ ~2–4 мс). Остаток — fill-rate полноэкранного alpha-оверлея в native 1280×720 (пиксели
  сохранены), а не draw-call/CPU: цель <2–3 мс выполнена по CPU и на 640×360, но не строго на
  1280×720 на 9600 GT (потребует изменения оверлея/визуала вне зоны T-119).
- **stage4 140 кадров** (полный цикл), пара: before mean 17,89 / median 15,50 / p95 31,93,
  after — 21,72 / 18,95 / 40,22 (шум сессии); DC 506→64 детерминированно; отдельный прогон after —
  mean 16,02 / median 13,99 / p95 22,34.

### 33.5 Тесты и гейты (локально: GCC 16.2.0 MinGW + SDL3 3.4.22, Release/Ninja)

- `render_retro_core_unit` — **4001/0** (mock GL, включая новый `test_ui_batching`);
  `render_retro_post_gl_test` — **429/0** (реальный GL 9600 GT);
  `render_retro_shader_unit` — **3625/0**; `ui_layer_unit` — **938/0**;
  `render_golden_test` — **569/569** (пороги SSIM/outlier не менялись);
  `mt_app_smoke`/`mt_app_gl_smoke`/`mt_app_e2e` — PASS; `ctest -LE slow -j4` — **59/59 PASS**.
- `check_deps: OK (14 модулей)`, `check_flags: OK (30, gcc)`,
  `check_symbols: OK (9 библиотек, 64 793 инструкции, windows)`,
  `check_mojibake: OK (673 файла, бинарных 140)`, `git diff --check` чисто.
