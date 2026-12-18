# ADR-038 — Append-only расширение `ui_layer`: события тултипов/калибровки, настройки стиков и страйки шрифта

**Дата:** 2026-12-18. **Статус:** принято оркестратором по решению PO (Stage 4, T-074).

## Контекст
Ресёрч `docs/current_research/06_ui_design_night_crt` (статус final, PR #78) зафиксировал
необходимые для T-074 возможности, которых нет в `include/mt_api/ui_layer.h` v1:
- индикаторы стиков в FLIGHT (опция вкл/выкл, по умолчанию ВКЛ) и режим стиков Mode 2 по
  умолчанию + Mode 1/3/4 (PO 2026-12-18: принять пакет с учётом research 06);
- тултипы/ellipsis: состояние ховера/фокуса, `tip_visible/reason`, 0 мс, следование за мышью;
- мастер калибровки и экран привязок: шаги/события калибровки, запросы к `mt_app` на старт/
  сохранение/отмену; профиль хранится в `presets/input_profile_*.json`, а ссылка/настройки —
  в `settings_ui.json`;
- 9 хинтованных grayscale-AA страйков IBM Plex Sans 8/12/16/18/24/32/24/48/36 px (R8,
  `metrics.json`), которые `ui_layer` должен загружать через `render_retro` (IDs текстур).

PO разрешил **append-only ADR** на события/настройки UI (ответ 2026-12-18). Существующие
значения enum, поля и порядок сохранены; новые — только в конец.

## Решение (append-only, `UI_LAYER_API_VERSION 1 -> 2`)
0. **`ui_screen`** — добавить в конец enum без изменения существующих значений:
   `UI_SCREEN_CALIBRATION = 9` (мастер калибровки пульта), `UI_SCREEN_BINDINGS = 10`
   (экран привязок/тумблеров), `UI_SCREEN_COUNT = 11`.
1. **`ui_event_type`** — добавить в конец enum:
   - `UI_EVT_TIP_OPEN` — `a = tip_id`, `b = reason` (`0 hover`, `1 focus`, `2 forced`);
   - `UI_EVT_TIP_CLOSE` — `a = tip_id`, `b = reason`;
   - `UI_EVT_STICK_MODE_CHANGED` — `a = stick_mode` (0=Mode2, 1=Mode1, 2=Mode3, 3=Mode4);
   - `UI_EVT_STICK_INDICATORS_CHANGED` — `a = 0/1`;
   - `UI_EVT_CALIBRATION_STEP` — `a = step` (0..5), `b = status` (0 in-progress, 1 done, 2 error);
   - `UI_EVT_CALIBRATION_CAPTURE` — `a = channel/axis`, `b = значение/шаг захвата`;
   - `UI_EVT_CALIBRATION_COMPLETED` — `a = result` (0 ok, 1 cancel, 2 error).
2. **`UI_REQ_*`** — добавить в конец битовую маску (`1u << 16 …`):
   - `UI_REQ_CALIBRATION_BEGIN (1u << 16)`;
   - `UI_REQ_CALIBRATION_SAVE (1u << 17)`;
   - `UI_REQ_CALIBRATION_CANCEL (1u << 18)`;
   - `UI_REQ_SAVE_HID_PROFILE (1u << 19)` — записать `presets/input_profile_*.json` /
     `settings_ui.json` (реализация — `mt_app`/T-076).
3. **`ui_state`** — добавить в конец структуры:
   ```c
   /* --- append-only v2 (ADR-038) --- */
   uint32_t hover_id;              /* id строки/виджета под указателем/фокусом, 0 = нет */
   uint32_t tip_id;                /* id текста подсказки, 0 = нет */
   uint8_t  tip_visible;           /* 0/1 */
   uint8_t  tip_reason;            /* 0=hover, 1=focus, 2=forced */
   uint8_t  stick_mode;            /* 0=Mode2, 1=Mode1, 2=Mode3, 3=Mode4 */
   uint8_t  show_stick_indicators; /* 0/1, по умолчанию 1 */
   uint8_t  modal_text_lines;      /* строк текста в модалке (контроль лимита/переноса) */
   uint8_t  reserved2;
   uint16_t reserved3;
   uint32_t reserved4;
   ```
4. **`ui_settings`** — добавить в конец структуры:
   ```c
   /* --- append-only v2 (ADR-038) --- */
   uint8_t stick_mode;            /* 0=Mode2, 1=Mode1, 2=Mode3, 3=Mode4 */
   uint8_t show_stick_indicators; /* 0/1 (по умолчанию 1) */
   uint8_t reserved1[2];
   ```
   Значения по умолчанию: `stick_mode = 0` (Mode 2), `show_stick_indicators = 1`.
5. **`ui_theme`** — добавить в конец структуры 9 `mt_id_t` для страйков (0 = не загружен,
   используется fallback `font_texture`/процедурный текст):
   `font_atlas_xs` (8), `font_atlas_small` (12), `font_atlas_body` (16),
   `font_atlas_small_lg` (18), `font_atlas_lg` (24), `font_atlas_2x` (32),
   `font_atlas_small_2x` (24, может совпадать с `font_atlas_lg`),
   `font_atlas_3x` (48), `font_atlas_small_3x` (36).
   Формат данных — R8 coverage 0..255 (GL_ALPHA/GL_LUMINANCE, NEAREST, без мипмапов),
   загрузка/манифест — `assets/ui/manifest.json` по отчету 06 §4.5.
6. **Константа версии:** `UI_LAYER_API_VERSION` увеличивается `1u -> 2u`; `struct_size` и
   `ui_state_baseline_layout_check` сохраняют первые поля/порядок baseline. `ui_state_hash`
   учитывает новые поля канонической раскладки (golden-хеш T-074 формируется заново).
7. **Границы:** `include/mt_api/ui_layer.h` меняет только оркестратор (этот ADR);
   реализация — T-074 (`src/ui/`, `assets/ui/`, `tests/unit/`); `mt_app` исполняет запросы
   `UI_REQ_*` и передаёт события/указатель/калибровку в `ui_update`/`ui_input_key`.
   `platform_hid.h` не меняется: калибровка/привязки идут через существующие
   `hid_poll_raw`, `hid_calibration_*`, `hid_eval_switches`, `hid_profile` (ADR-037).

## Влияние и проверки
- `include/mt_api/ui_layer.h` (+`UI_LAYER_API_VERSION 2u`, поля/события/запросы выше); тесты
  заголовков (`headers_compile`), `contract-check`/`check_deps` — без нарушения DAG.
- T-074: экраны/калибровка/биндинги/стики/тултипы/9 страйков; golden `ui_build_hash`
  обновляется с учётом новых полей; бюджет `UI_MAX_CMDS 2048` / `RR_MAX_DRAW_CMDS 4096`,
  VRAM атласов 2.84 МиБ; не pixel-perfect (максимальная схожесть «на глаз»).
- T-076: исполнение `UI_REQ_CALIBRATION_*`/`UI_REQ_SAVE_HID_PROFILE`, сохранение профилей.

## Альтернативы
- Не расширять API и хранить состояние вне `ui_layer` — отклонено: T-074 не сможет передать
  настройки/события в `mt_app`, калибровку и привязки без хаков.
- Добавить поля в середину структур — отклонено: нарушает append-only/совместимость.
- Сделать отдельный `ui_layer_v2.h` — отклонено: лишний контракт, проще append-only ADR.

## Открытые вопросы
- Точные значения/имена полей `settings_ui.json` и `input_profile_*.json` — при реализации
  T-074/T-076 (формат профиля уже в `platform_hid.h`/`presets/`); при новых полях — только
  append-only и валидатор.
- Лимит строк текста в модалке (рекомендация 06: заголовок + 2–3 строки + кнопки; длинный
  текст — отдельный TEXT BOX со скроллом) — закрепить в T-074 по `ui_build_stats`/тестам.
