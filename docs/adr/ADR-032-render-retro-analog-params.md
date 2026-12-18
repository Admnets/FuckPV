# ADR-032 — render_retro v0.3: параметры аналогового тракта в `rr_frame_desc` (append-only)

**Дата:** 2026-12-18. **Статус:** принято оркестратором (Stage 4, T-070).

## Контекст
`T-069` реализовал `camera`, включая `mt_analog_from_link()` → `mt_analog_params` (шум, снег,
хроматические искажения, синхронизация, AGC и т.д.). По исследованию `research/06_camera_ui`
(`report.md`, `camera_shaders.md`, `analog_link.md`) эти параметры должны подаваться в
`render_retro` для двух fullscreen-проходов (analog/distort → grade/display). В
замороженном `include/mt_api/render_retro.h` v0.2 (`RR_API_VERSION 0x0200`) входа для
`mt_analog_params` нет (есть только `rr_camera.lens_k1/lens_k2`), что блокирует T-070 и T-072.

## Решение (append-only, `RR_API_VERSION 0x0200 -> 0x0210`, render_retro v0.3)
1. `include/mt_api/render_retro.h`:
   - `#include "mt_api/camera.h"` (только POD `mt_analog_params`, без вызовов функций);
   - в конец `rr_frame_desc` добавляется:
     ```c
     /* --- append-only (v0.3, ADR-032) --- */
     const mt_analog_params* analog; /* optional; NULL => clean/прежнее поведение; borrowed на вызов */
     ```
   - `RR_API_VERSION 0x0200u -> 0x0210u`; шапка файла — v0.3.
   - `struct_size` по-прежнему проверяется равенством `sizeof(rr_frame_desc)` (все потребители
     в репозитории используют `sizeof`); существующие вызовы, инициализирующие `analog = NULL`,
     сохраняют прежнее поведение и golden-хеши.
2. `modules.json`: `render_retro.deps += camera` (camera зависит только от core_math — цикла нет).
3. Семантика для T-070/T-072:
   - `analog == NULL` или `RR_FLAG_NO_POST` → аналоговые эффекты не применяются, результат
     совпадает с текущим (Stage 3 golden/SSIM не меняются; `RR_FLAG_NO_POST` обходит оба
     пост-прохода);
   - `analog != NULL` и пост включён → post-проходы применяют параметры (`noise`, `snow`,
     `chroma_bleed`, `ringing`, `ghost`, `sync_jitter`, `tear`, `roll_lines_s`, `saturation`,
     `vignette`, `chroma_shift_px`, `dirt`, `agc_gain`, `interlace`, `noise_seed`, `flags`
     `MT_POSTF_*`); `lens_k1/lens_k2` из `rr_camera` — для дисторсии;
   - финальный кадр должен быть доступен для показа в окне (вывод в default framebuffer перед
     `mt_gl_swap`) и для `rr_capture` (без изменения поведения при `RR_FLAG_NO_POST`/capture);
   - draw-list (`RR_PASS_UI`) — отдельный каркас T-070; OSD-композит (2 режима) — T-071.

## Влияние
- append-only: одно новое поле-указатель в конце `rr_frame_desc` (8 Б на 64-бит), новый include
  и зависимость модуля; существующие поля/типы/порядок не меняются.
- Golden/SSIM при `RR_FLAG_NO_POST` и `analog == NULL` не меняются; `render_golden_test`,
  `render_stress_scene_test`, `test_rr_core`, `test_render_retro_level`, `test_rr_ref`
  обязаны остаться зелёными.
- Реализация: T-070 (`src/render/`, `shaders/`, `tests/`), профили/параметры — T-069/T-072.
- Проверка: CI 7/7, `check_deps/flags/symbols`, ctest default; в T-070 — тесты post-проходов
  с `analog` и без него.

## Открытые вопросы
- Полный паритет постобработки в CPU `rr_ref` — по возможностям T-070 (обязательно сохранить
  существующие NO_POST SSIM-голдены; при реализации post в `rr_ref` — отдельные golden/тесты).
- Профили качества/варианты аналоговых шейдеров (`mt_post_feature_mask`) — используются в T-070
  по `rr_config.quality`/`analog->flags`.
