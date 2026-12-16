# render_retro — производительность и бюджеты

**Статус на 2026-12-16:** Stage 3, срезы 1–3. Реализованы CPU-путь `.mtlvl` без GL (T-009),
офлайн-генератор шейдеров `tools/shader_gen.py` (T-020) и детерминированное PNG-превью
`tools/mtool.py preview` (T-021, `map`/`top` без GPU). GL-рендерер (`rr_init`,
компиляция/кэш шейдеров, `rr_render_frame`, `rr_capture`) ещё не реализован — GPU/FPS/
draw-call бюджеты ниже **PENDING** до следующих срезов Stage 3/4, маскировать их замером
генератора/превью нельзя.

## 1. Шейдерный генератор (T-020, offline)

Машина: Windows x64, GCC 16.2.0 (w64devkit), CMake 4.5.1, Ninja 1.13.2; Python 3.13.3 в
PATH (генератор также проверен Python 3.15.2 — манифест совпадает побайтно). Только
stdlib, без внешних зависимостей.

Команда: `python tools/shader_gen.py --out <dir>` (вход — `shaders/`: 12 программ,
25 вариантов, 50 заголовков + `shader_manifest.json`).

| Метрика | Значение |
|---|---:|
| Время генерации (3 прогона) | 348,2 / 356,1 / 363,2 мс |
| Заголовков | 50 (`.glsl120` ×25, `.es100` ×25) |
| Суммарный размер `.h` | 618 068 Б (~604 КБ) |
| `shader_manifest.json` | 11 002 Б, SHA-256 `650cdc7bc3760d4ef6f345a8bb963bd1173c26c6cc22c951d587b7265c129a17` |
| Самый крупный `.h` | `world_lightmap_detail.es100.b029fd99a6f3c3ae.h` — 19 436 Б |
| Самый маленький `.h` | `debug_line_base.glsl120.bf5a39e40707d041.h` — 4 727 Б |
| Детерминизм | два прогона `cmp` байт-в-байт: манифест и все 50 заголовков равны |
| `shader_gen_test` | 742 проверки, 0 FAIL; ~3,2 с в ctest (включая фикстуры препроцессора и отказов) |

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
