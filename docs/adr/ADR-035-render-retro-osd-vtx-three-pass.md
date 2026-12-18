# ADR-035 — render_retro v0.5: три прохода «оптика → OSD → VTX → грейд/display»

**Дата:** 2026-12-18. **Статус:** принято оркестратором по решению PO (Stage 4).

## Контекст
ADR-033 ввёл «реалистичный» (по умолчанию) и «читаемый» (`RR_FLAG_OSD_READABLE`) режимы OSD,
но по контракту T-070/T-071 «реалистичный» OSD рисуется после единственного аналогового
прохода (`post_distort`, где склеены линзовая оптика и VTX-эффекты) и до `post_grade`.
В результате OSD не получает шум/снег/синхру/chroma/ringing/ghost и остаётся чётким поверх
помех VTX. В `ADR-033` это зафиксировано как открытый вопрос. PO решил:
- «реалистичный» OSD должен вжигаться в сигнал до VTX-помех и получать их (включая полный
  снег при низком SNR), но не линзовую дисторсию (OSD после сенсора);
- «читаемый» OSD остаётся полностью чистым overlay после всей постобработки;
- выбран вариант **3 fullscreen-проходов**: оптика → OSD → VTX → грейд/display (PO
  сознательно допускает превышение ориентира research «2 fullscreen-прохода»).

## Решение (`RR_API_VERSION 0x0220 -> 0x0230`, render_retro v0.5)
1. При включённом посте (`RR_FLAG_NO_POST` сброшен) `rr_render_frame` выполняет **три**
   полноэкранных прохода:
   - **Pass 1 — `post_optics`** (scene-текстура → FBO `postA`): только оптика сенсора —
     радиальная дисторсия по LUT Brown–Conrady (`lens_k1/lens_k2`), хроматическая аберрация
     (`MT_POSTF_CA`/`chroma_shift_px`), линзовая виньетка (`LOW 0`, `MEDIUM 0.20`,
     `HIGH 0.30`); без аналогового шума/снега/синхры/грейда/насыщенности.
   - **OSD «реалистичный»** (`RR_FLAG_OSD`, `desc.osd != NULL`, `RR_FLAG_OSD_READABLE`
     сброшен) рисуется в FBO `postA` **после Pass 1 и до Pass 2**: не искажается оптикой,
     но получает все VTX-эффекты Pass 2 и грейд/display Pass 3 (в т.ч. снег/шум перекрывают
     OSD при плохом SNR, вплоть до SNR −130 дБ).
   - **Pass 2 — `post_vtx`** (FBO `postA` → FBO `postB`): аналоговый тракт по
     `rr_frame_desc.analog` (`mt_analog_params`) и флагам `MT_POSTF_*` — `noise`, `snow`,
     `chroma_bleed`, `ringing`, `ghost`, `sync_jitter`, `tear`, `roll_lines_s`, `dirt`,
     `agc_gain`, `interlace`, `saturation`, аналоговая `vignette`. При `analog == NULL` /
     `mt_analog_clean` — нейтральный проход (идентичное копирование, без эффектов).
   - **Pass 3 — `post_grade`** (FBO `postB` → default framebuffer / presented-rect):
     грейд (lift/gamma/gain), скан-линии только в `HIGH`, dither 8×8 Bayer.
   - **OSD «читаемый»** (`RR_FLAG_OSD_READABLE`) — после Pass 3 в default framebuffer
     (при `RR_FLAG_NO_POST` — в сценовом target) до `RR_PASS_UI`/debug/present; не получает
     ни оптику, ни VTX-эффекты, ни грейд/скан-линии (полностью чистый overlay).
2. **`RR_FLAG_NO_POST`**: все три прохода обходятся бит-в-бит как раньше; OSD рисуется в
   сценовом target до UI; golden `render_golden_test` (569/0) и `render_stress_scene_test`
   не меняются. `motion_x/motion_y/roll_*` (ADR-036) при `NO_POST` игнорируются.
3. `RR_FLAG_OSD_READABLE` без `RR_FLAG_OSD` — no-op; `rr_osd_mode` остаётся SD/HD сеткой;
   структуры и `struct_size` не меняются.
4. Шейдеры/генератор: выделить `post_optics.glsl` (оптика) и `post_vtx.glsl` (VTX-аналог)
   из `post_distort.glsl`; `post_grade.glsl` без изменения роли; обновить `variants.json`,
   `tools/shader_gen.py`, `shaders/README.md` и `test_shader_gen.py` (число программ/вариантов
   изменится — зафиксировать честно; parity-проверки не ослаблять, отразить документированный
   сплит T-081).
5. Производительность: 3 fullscreen-прохода вместо 2 — осознанное решение PO; обновить
   `docs/perf/render_retro.md` (бюджеты/замеры на RX 550 и целевой класс 8600 GT), оценить
   стоимость Pass 2 (при clean analog — копия) и возможность отключения неиспользуемых
   веток через `MT_POSTF_*`/профили качества.

## Влияние
- Меняется поведение по умолчанию для «реалистичного» OSD (теперь получает VTX-помехи) и
  порядок GL-вызовов/статистика (`draw_calls`/`batches`/`state_changes`); NO_POST golden
  неизменны.
- Затрагиваются: `src/render/rr_core.c`, `shaders/`, `tools/shader_gen.py`, `tests/unit/
  test_rr_core.c`, `tests/unit/test_rr_post_gl.c`, `tests/tooling/test_shader_gen.py`,
  `tools/mt_test_frames.c`/`tests/tooling/test_test_frames.py` (проверки OSD+SNR),
  `docs/handoff/render_retro.md`, `docs/perf/render_retro.md`.
- Задача: T-081 (Dev-D/Dev-H), выполнять до `mt_app`/T-075 и учитывать в T-072-стенде.

## Открытые вопросы
- `MT_POSTF_FREEZE` (удержание кадра при низком SNR) в T-081 не входит — PO выбрал
  динамический SNR + VTX-эффекты, motion blur/rolling shutter (ADR-036); FREEZE — отдельным
  решением при необходимости.
- Бюджет полного кадра с 3 проходами подтвердить замерами T-081 и этапа T-075.
