# render_retro — производительность и бюджеты

**Статус на 2026-12-16:** Stage 3, срезы 1–6. Реализованы CPU-путь `.mtlvl` без GL (T-009),
офлайн-генератор шейдеров `tools/shader_gen.py` (T-020), детерминированное PNG-превью
`tools/mtool.py preview` (T-021, `map`/`top` без GPU), расширенный валидатор уровня (T-022),
рантайм шейдеров `rr_shader.c` с C-каталогом и mock-GL тестом (T-023) и GL-ядро слой 1
`rr_core.c` (T-024: жизненный цикл, caps, RT/FBO, качество, stats, интеграция `rr_shader_init`;
только mock-GL). Реальный GL-рендерер (`rr_init` с реальным GL-контекстом/загрузчиком,
компиляция шейдеров реальным драйвером, `rr_render_frame`, `rr_capture`) ещё не реализован —
GPU/FPS/draw-call бюджеты и SSIM `rr_ref` ниже **PENDING** до следующих срезов Stage 3/4;
время mock-GL и генератора не является замером реальной GPU-компиляции/кадра.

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
