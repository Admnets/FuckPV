# ADR-036 — render_retro v0.6: motion blur и rolling shutter (append-only поля кадра)

**Дата:** 2026-12-18. **Статус:** принято оркестратором по решению PO (Stage 4).

## Контекст
Флаги `MT_POSTF_MOTION_BLUR` (бит 11) и `MT_POSTF_ROLLING_SHUT` (бит 12) объявлены в
`include/mt_api/camera.h` и входят в HIGH-профиль `mt_post_feature_mask`, камера уже
считает `mt_cam_view.motion_x/motion_y` (NDC-смещение за экспозицию), `exposure_frac`,
`roll_shear`, `roll_shift_y`, но `render_retro` v0.4/0.5 не имеет входа для этих величин
и флаги игнорирует (ограничение T-070). PO выбрал реализацию motion blur и rolling shutter
в Stage 4 (отдельно от FREEZE, который не выбран).

## Решение (append-only, `RR_API_VERSION 0x0230 -> 0x0240`, render_retro v0.6)
1. В конец `rr_frame_desc` (`include/mt_api/render_retro.h`) добавить:
   ```c
   /* --- append-only (v0.6, ADR-036) --- */
   float motion_x, motion_y; /* NDC motion vector over one exposure (MT_POSTF_MOTION_BLUR); 0 = off */
   float roll_shear;         /* ndc.x += roll_shear * ndc.y (MT_POSTF_ROLLING_SHUT); 0 = off */
   float roll_shift_y;       /* ndc.y += roll_shift_y (MT_POSTF_ROLLING_SHUT); 0 = off */
   ```
   Это копии значений `mt_cam_view` (камера заполняет их в рендер-цикле); существующие
   поля/порядок не меняются, `struct_size` по-прежнему `sizeof(rr_frame_desc)`.
2. Семантика:
   - **`MT_POSTF_MOTION_BLUR`** (`analog != NULL` и флаг установлен, `motion_x/motion_y`
     конечны и не нулевые): в **Pass 1 `post_optics`** (ADR-035) scene-текстура читается
     4 тапами вдоль `u_motion = (motion_x, motion_y)` (константный цикл 4, без `textureLod`),
     результат смешивается с исходным: `mix(col, acc/4, clamp(length(u_motion)*80, 0, 0.7))`
     по канону `research/06_camera_ui/camera_shaders.md` §6. Смаз применяется к сцене
     до OSD (OSD вжигается после сенсора и остаётся резким). При флаге 0/`analog==NULL`/
     нулевом векторе — проход бит-в-бит прежний.
   - **`MT_POSTF_ROLLING_SHUT`** (`analog != NULL` и флаг установлен): в вершинном шейдере
     сцены (до Pass 1) применяется shear `ndc.x += roll_shear * ndc.y`, `ndc.y += roll_shift_y`
     (2 ALU на вершину, по тому же research §6); OSD рисуется в screen-space после сцены и
     не искажается. При флаге 0/`analog==NULL`/нулевых коэффициентах — без изменений.
   - При `RR_FLAG_NO_POST` оба эффекта игнорируются (NO_POST golden/SSIM бит-в-бит).
   - Неконечные значения полей → `frame_validate` возвращает `RR_ERR_INVALID` (аналогично
     `f->analog`); значения мягко клампятся при формировании uniform.
3. `MT_POSTF_FREEZE` не реализуется (PO не выбрал; вне объёма T-083).
4. `mt_cam_view` → поля кадра передаёт рендер-цикл/тесты (`mt_app`/`mt_test_frames`), камера
   не меняет контракт `camera.h`.

## Влияние
- append-only: 4 новых `float` в конце `rr_frame_desc` (16 Б); существующие вызовы с нулевыми
  полями работают как раньше (без motion blur/rolling shutter); NO_POST golden не меняются.
- Затрагиваются: `include/mt_api/render_retro.h` (оркестратор, ADR), `src/render/rr_core.c`,
  `shaders/` (`post_optics.glsl`, VS сцены), `tools/shader_gen.py`, `tests/unit/test_rr_core.c`,
  `tests/unit/test_rr_post_gl.c`, `tools/mt_test_frames.c` (опциональные флаги/проверки),
  `docs/handoff/render_retro.md`, `docs/perf/render_retro.md`.
- Задача: T-083 (Dev-D/Dev-E), после T-081 (3-проходный пайплайн) и ADR-036.

## Открытые вопросы
- Точная сила смаза/порог `|ω| > 0.15 рад/с` — по формуле research §6; калибровку при
  необходимости уточнить по замерам T-083 (без изменения контракта).
- Паритет `rr_ref` (CPU) для motion blur/rolling shutter не требуется (NO_POST-паритет
  сохраняется; CPU-пост не реализует).
