# ADR-033 — render_retro v0.4: флаг `RR_FLAG_OSD_READABLE` для режима OSD «читаемый» (append-only)

**Дата:** 2026-12-18. **Статус:** принято оркестратором (Stage 4, T-071).

## Контекст
Канон OSD (`research/06_camera_ui/osd_compositing.md` §6) требует два режима композитинга:
«реалистичный» (OSD вжигается в сигнал до финального грейда/вывода) и «читаемый» (OSD поверх
постобработки, чистый, не получает помех/грейда). В замороженном `include/mt_api/render_retro.h`
v0.3 (`RR_API_VERSION 0x0210`, ADR-032) выбор режима отсутствует:
`rr_osd_mode` — это только размер сетки (`RR_OSD_SD` 30×16 / `RR_OSD_HD` 53×20), а в
`rr_frame_desc.flags` заняты биты 0..6 (`VSYNC/OSD/UI/DEBUG/NO_POST/WIREFRAME/CAPTURE`).
Без нового флага T-071 не может реализовать оба режима без нарушения контракта.

## Решение (append-only, `RR_API_VERSION 0x0210 -> 0x0220`, render_retro v0.4)
1. `include/mt_api/render_retro.h`:
   - добавить константу в конец списка флагов (append-only, существующие биты не меняются):
     ```c
     /* --- append-only flags (v0.4, ADR-033) --- */
     #define RR_FLAG_OSD_READABLE (1u << 7)  /* OSD after post B (clean overlay); clear => OSD after post A (burn-in) */
     ```
   - `RR_API_VERSION 0x0210u -> 0x0220u`; шапка файла — v0.4; в комментарии к
     `rr_render_frame` добавлена строка про перенос OSD-прохода при `RR_FLAG_OSD_READABLE`;
   - `struct rr_frame_desc` и `struct_size` не меняются (append-only на уровне константы флага).
2. Семантика (`RR_FLAG_OSD` + `desc.osd != NULL` — иначе флаг ни на что не влияет):
   - **по умолчанию (бит 7 сброшен) — «реалистичный» (burn-in):** OSD рисуется после
     пост-прохода A (`post_distort`: линза/аналог) и до прохода B (`post_grade`: грейд/display/
     scanlines) в цель прохода B, т.е. получает эффекты прохода B; при `RR_FLAG_NO_POST` —
     после сценовых проходов в сценовый render target (без пост-эффектов, NO_POST golden
     сохраняется);
   - **`RR_FLAG_OSD_READABLE` установлен — «читаемый» (clean overlay):** OSD рисуется после
     прохода B в default framebuffer (при `RR_FLAG_NO_POST` — в сценовый target) до
     `RR_PASS_UI`/debug и present; аналоговые/грейдовые эффекты к нему не применяются;
   - `rr_osd_set_mode(RR_OSD_SD/RR_OSD_HD)` по-прежнему задаёт только сетку (30×16 / 53×20);
     режим композитинга ортогонален размеру сетки;
   - `rr_osd_upload()` (перестройка VBO по смене `seq`) и `rr_capture` (с `RR_FLAG_CAPTURE`)
     сохраняют контракт; capture включает OSD согласно выбранному размещению; статистика
     `gpu_ms_osd`/`cpu_ms_osd` учитывает OSD-проход;
   - OSD-батч остаётся в бюджете: 1 draw call на сетку (или ≤8 батчей при группировке по
     `(font,invert)`), атлас 256×512 R8 (`RR_OSD_ATLAS_W/H`), NEAREST, без мипмапов.
3. Декодирование шрифта — по канону MAX7456/Betaflight (см. T-077): 2-битный пиксель
   `00`=фон/чёрный, `10`=белое (2), `01`/`11`=прозрачный; «серый» в коде 3 не используется для
   аппаратно-совместимых шрифтов (допускается только как внутренний резерв Ui, если появится).
4. Реализация T-071:
   - добавить `RR_FLAG_OSD_READABLE` в маску допустимых флагов `RR_FRAME_FLAGS_KNOWN`
     (`src/render/rr_core.c`); неизвестные биты по-прежнему дают `RR_ERR_INVALID`;
   - OSD-композит в GL-пути (`src/render/rr_core.c`, `src/render/rr_cpu_api.c`), шейдер
     `osd_glyph`/атлас из `rr_osd_*`, draw-list `RR_CMD_GLYPH`/`RR_CMD_TEXT`;
   - `rr_ref` (CPU) — сохранить NO_POST-паритет; «реалистичный»/«читаемый» в CPU — по
     возможности без изменения существующих golden NO_POST.

## Влияние
- append-only: один новый define-флаг + инкремент версии; размеры/поля структур и ABI не
  меняются; существующие вызовы без нового бита работают как раньше.
- Golden: `render_golden_test` (569/0, NO_POST) и `render_stress_scene_test` не меняют
  результаты; существующие вызовы без `RR_FLAG_OSD` не затронуты.
- Затронутые модули: `render_retro` (`src/render/`, `shaders/`, `tools/shader_gen.py`,
  `tests/`), документация `docs/handoff/render_retro.md`, `docs/perf/render_retro.md`.
- Проверки: `ctest -LE slow -j4`, `render_golden_test`, `render_stress_scene_test`,
  `check_deps.py`, `check_flags.py`, `check_symbols.py`, CI 7/7.

## Открытые вопросы
- В research «реалистичный» OSD получает также шум/артефакты VTX (эффекты прохода A).
  В текущем контракте `rr_render_frame` OSD стоит после прохода A, поэтому по умолчанию
  «реалистичный» получает только проход B (грейд/display). Если PO/качество потребует
  полного шумового тракта на OSD — отдельное решение/ADR (перенос OSD до прохода A или
  выделение шума в проход B); на объём T-071 это не влияет.
- CPU `rr_ref` полноценный пост/OSD-композит не реализует (см. T-070) — паритет `rr_ref`/GL
  для OSD при необходимости отдельной задачей.
