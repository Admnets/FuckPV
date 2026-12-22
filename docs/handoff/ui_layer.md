# handoff: ui_layer (T-074)

**Дата:** 2026-12-18. **Задача:** T-074 — реализация `ui_layer` (C17, `include/mt_api/ui_layer.h`
v2, ADR-038) и ассетов `assets/ui/` по дизайну PO «night-crt-osd» / «Фосфор» (IBM Plex Sans,
9 страйков R8 8–48 px, RGBA `ui_icons`, палитра «Фосфор»). **Зона:** `src/ui/` (кроме
`src/ui/camera/`), `assets/ui/`, `tests/unit/test_ui_layer.c`, CMake-цель `ui_layer` и тест
`test_ui_layer`, `docs/handoff/ui_layer.md`, `docs/perf/ui_layer.md`.
`include/mt_api/*`, `src/platform/*`, `src/render/*` не изменялись.

## 1. Что реализовано

- **Полный контракт `ui_layer.h` v2 (56 объявлений, все символы присутствуют):**
  - контекст: `ui_create/destroy`, `ui_theme_set`, `ui_config_defaults/validate`,
    `ui_theme_defaults`;
  - состояние: `ui_state_init/validate/hash` (канонический streaming xxHash64, включая
    append-only поля ADR-038), `ui_set_lang/ui_get_lang`, `ui_tr_static/ui_tr`,
    `ui_fmt_int/fixed/time/speed/mass/cells` (без libm/snprintf);
  - события: `ui_emit_event`/`ui_poll_events` (кольцо `UI_MAX_EVENTS=32`), `UI_EVT_*` включая
    `UI_EVT_TIP_*`, `UI_EVT_STICK_*`, `UI_EVT_CALIBRATION_*`, `UI_EVT_MODAL_*`,
    `UI_EVT_REQUEST`; запросы `UI_REQ_*` включая `UI_REQ_CALIBRATION_*` (1<<16..18) и
    `UI_REQ_SAVE_HID_PROFILE` (1<<19);
  - ввод: `ui_update`, `ui_input_key`, `ui_input_nav`, `ui_input_reset`, `ui_go`,
    `ui_open_modal`, `ui_close_modal`;
  - кадр: `ui_build`, `ui_emit`, `ui_render_frame`, `ui_build_stats_get` (команды/квады/текст/
    строки/байты текста/dropped/xxHash64 буфера), `ui_map_to_virtual`, `ui_ui_scale`,
    `ui_test_pressure`, `ui_test_pending_cmds`;
  - baseline-фасад: `ui_init`, `ui_shutdown`, `ui_facade_tick`, `ui_input`, `ui_render`,
    `ui_facade_ctx` (единственный модульный экземпляр);
  - настройки: `ui_settings_defaults/clamp/apply/export` (JSON `settings_ui.json`, поля v2
    `stick_mode`, `show_stick_indicators`);
  - гараж/пресеты: `ui_garage_resolve/from_preset/eval/to_cp_desc`,
    `ui_preset_parse_json/write_json` (минимальный парсер/сериализатор схемы
    `drone_preset.schema.json` v1 без аллокаций).
- **Экраны (макет «Фосфор», виртуальный холст 1280×720, масштаб `min(w/1280,h/720)≥0.5`,
  safe area 64×36, `RR_PASS_UI`):** `MAIN`, `LEVELS`, `GARAGE` (дизайн-уровень/post-MVP),
  `FLIGHT` (HUD, рамка OSD, индикаторы стиков 84×84 в нижних углах, ARM/DISARM, Mode 1/2/3/4,
  FM-разбивка), `PAUSE`, `OSD_MENU` (read-only буфер 30×16), `RESULTS` (Обзор/Круги/График,
  действия Повторить/Дальше/В меню), `RECORDS`, `SETTINGS` (6 вкладок UI/GFX/INPUT/DRONE/A11Y/SYS,
  `--set-row-h 44`, TEXT BOX лицензий со скроллом), `CALIBRATION` (мастер 6 шагов, 3 панели
  340/500/280, live-стики, полосы каналов, прогресс, таймаут 20 с), `BINDINGS` (8 функций,
  таблица, автоопределение тумблера: захват 0.3 с, ожидание 10 с, конфликт → подтверждение).
  `BOOT` — внутренний оверлей при входе в `FLIGHT` из `LEVELS`/рестарта/результатов
  (`UI_BOOT_TICKS=400 мс` как legacy-fallback; с T-149 реальный прогресс этапов
  задаёт `ui_loading_set()` из `mt_app`; отдельного `ui_screen` в ADR-038 нет).
- **Общие компоненты:** 9-slice панели (`theme.panel_texture`, иначе процедурные квады+кант),
  9-slice `ui_panels` (4 ячейки 32×32), `ui_icons` (RGBA4444 128×128, сетка 8×8, 60 иконок,
  включая `★☆◄►` и `●○■□◆◇`), плашки/кнопки/строки настроек/меню, единая типографическая
  шкала (`--plate-tag-h 20`, `--plate-btn-h 42/38`), скроллбары (трек 16, ползунок ≥24,
  стрелки 16×16, колесо/PgUp/PgDn/↑↓, скрыт без переполнения), ellipsis без уменьшения кегля
  (обрезка по advance-метрикам, `…` U+2026 из атласа, пунктир, полный текст в тултипе),
  тултип 0 мс (ховер следует за мышью 1:1, фокус без следования, Esc закрывает, клампинг в
  safe area 64×36, перенос 360 px), tip «?» 22×22/18×18 (пунктирная обводка, цвет текста).
  Выбор страйка по `ui_ui_scale`: ≤0.75 → 8 px, ≤1.25 → 16/12, ≤1.75 → 24/18, ≤2.5 → 32/24,
  иначе 48/36; текст 1:1 физическими пикселями без transform-скейла.
- **ADR-038:** `ui_state.hover_id/tip_id/tip_visible/tip_reason/stick_mode/
  show_stick_indicators/modal_text_lines` обновляются в `ui_update`/`ui_build`; enum-значения
  `UI_SCREEN_CALIBRATION=9`, `UI_SCREEN_BINDINGS=10`, `UI_SCREEN_COUNT=11`; тема использует 9
  `font_atlas_*` как material `RR_CMD_TEXT` (0 → fallback `font_texture`/0).
- **Калибровка/биндинги** используют существующий `platform_hid.h` без его изменения:
  `hid_poll_raw`, `hid_calibration_begin/update/capture_center/finish`, `hid_get_profile`,
  `hid_eval_switches`; при отсутствии сырых сэмплов биндинги используют
  `mt_input_sample.switches` (fallback). В тестах — локальные заглушки, от реализации T-073
  тест не зависит; CMake подключает `platform_hid`, только если цель уже существует.
- **Ассеты `assets/ui/` (25 файлов, 3 374 908 Б):** 9 `.r8` + 9 `.png` (кан. `atlas/`),
  `metrics.json`, `manifest.json` (id/размеры/страйки/уровни/хеши SHA-256/бюджет VRAM/палитра),
  `OFL-IBM-Plex.txt`, `ui_panels.{png,rgba}`, `ui_icons.{png,rgba}`. TTF не коммитились.
  VRAM: страйки 2 981 888 Б (2.84 МиБ; уникально 2 719 744 Б = 2.59 МиБ, `small_2x`=`lg`),
  панели 8 КиБ, иконки 32 КиБ; итого **3 022 848 Б = 2.88 МиБ = 4.50 % от 64 МиБ**.
  Компактные метрики для рантайма сгенерированы в `src/ui/ui_font_data.c/.h` (191 глиф ×
  9 страйков: advance/col/row, размеры/ячейки/кернинг-spacing).
- **Палитра «Фосфор»:** bg `#050a0c`, bg2 `#081215`, panel `#0c1b1f`, panel2 `#0f2e2c`,
  line `#16363c`, line2 `#2b6a6e`, hi `#d8f4ec`, dim `#6e9a94`, ok `#35e29a`, amber `#ffc24d`,
  cyan `#4be0ff`, err `#ff5a36`, warn `#ffd23f`; фокус — плашка amber / тёмный текст.

## 2. Файлы

- `src/ui/ui_internal.h`, `src/ui/ui_draw_priv.h`
- `src/ui/ui_hash.c`, `ui_text.c`, `ui_font_data.c/.h`, `ui_core.c`, `ui_garage.c`, `ui_calib.c`,
  `ui_input.c`, `ui_keys.c`, `ui_draw_core.c`, `ui_draw_screens.c`, `ui_draw_screens2.c`,
  `ui_render.c`
- `assets/ui/` (см. выше)
- `tests/unit/test_ui_layer.c` (348 проверок, mock `rr_draw_list` и заглушки `platform_hid`,
  без GL; golden `ui_build_hash` для MAIN 1280/640, SETTINGS_INPUT, FLIGHT, CALIBRATION,
  BINDINGS, MODAL)
- `CMakeLists.txt`: цель `ui_layer` (`mt_add_deterministic_module`), тест `ui_layer_unit`
- `docs/handoff/ui_layer.md`, `docs/perf/ui_layer.md`

## 3. Осознанные упрощения / отложено

- **Не pixel-perfect** (решение PO): раскладка повторяет макет по блокам/цветам/типографике,
  но координаты и часть второстепенных элементов (иконки меню, декор, часть правых колонок)
  упрощены; в SETTINGS все строки вынесены в левую колонку (7 видимых, скроллбар), правая —
  заметки/блок привязок/TEXT BOX лицензий.
- **Рендер текста:** в текущем `render_retro.h` нет `rr_ui_set_font`/мультистрайкового
  `RR_CMD_TEXT`; `ui_layer` эмитит одну `RR_CMD_TEXT` на строку с `rect[3]` = line-height
  страйка и `material` = id выбранного `font_atlas_*` (иначе `font_texture`/0), метрики для
  обрезки/переноса берёт из встроенных метрик. Подключение 9 страйков к GL — на стороне
  `render_retro`/`mt_app` (вне зоны T-074).
- **ICONS/PANELS:** если `theme.icon_texture`/`panel_texture` = 0 — процедурный fallback
  (символы/квады); 9-slice `ui_panels`/`ui_icons` UV-раскладка зафиксирована в `manifest.json`.
- **GARAGE** — дизайн-уровень (по решению задачи): строки деталей — демо-выборка от пресета,
  без загрузки каталога из `assets/garage` (API `ui_layer.h` не передаёт каталог в кадр);
  `PID_RATES` отдельного экрана в `ui_screen` нет — показан как post-MVP пункт в DRONE.
  В `ui_garage_eval`: `I_peak_m = P_in/V_full + i0` (совпадает с эталоном
  `garage_model.md` §3: AUW 534.7 г, T/W 11.3, Σ130 А, 8.8/3.0 мин); проверка напряжения
  мотора использует загруженные обороты `kv·V_full·k_load` (иначе эталон 5" 6S 1750KV давал
  ложный ERROR 44 100 > 30 000 при `can_fly=1` в отчёте). Поля `cp_desc`, не выводимые из
  каталога (ESC/мотор/батарея/проп-полиномы), берутся из типовых значений `mt_default_desc`
  (обозначено в коде как грубая модель для превью).
- **SETTINGS GFX/DRONE:** часть строк — статические значения MVP; интерактивны: язык,
  единицы, HUD scale, OSD opacity, подсказки, FPS, анимации, stick mode (Mode 2 → 1 → 3 → 4),
  deadzone ±5 ‰ (50..255), repeat delay/rate, invert Y, пресет дрона, A11Y-переключатели,
  stick indicators, сброс, лицензии (скролл), выход.
- **RESULTS/RECORDS:** используются доступные поля `ui_flight_result`/`ui_record`; круги —
  таблица до 12 видимых + скроллбар, график — столбики по `history`; рекорд — один уровень.
- **BOOT:** рисуется как оверлей 400 мс при старте полёта; отдельного `ui_screen` нет.

## 4. Отклонения / открытые вопросы

1. **`ui_settings.deadzone_permille` — `uint8_t`**, поэтому диапазон 50..400 из
   research (`0.40`) в тип не помещается (макс. 255). Реализовано 50..255 (0.05–0.255),
   шаг 5 ‰; для 0.40 нужен append-only ADR (например, `deadzone_permille16`) и T-076.
2. **`ui_stick_state.switch_mask` — `uint8_t`** (2 бита × 16 свитчей не помещаются). Внутри
   ctx хранится полный 32-битный снимок; наружу в `switch_mask` публикуются младшие 8 бит
   (свитчи 0..3). Подтверждение/назад меню привязаны к свитчам 4/5 (не AUX1 ARM) и читаются из
   полного снимка; при необходимости расширения — append-only поле в `ui_stick_state`.
3. **Подтверждение/назад стиками** в fallback-режиме сопоставляют индекс свитча с AUX
   4+idx (AUX5/AUX6 для индексов 4/5), чтобы не трогать ARM (AUX1); точное сопоставление
   каналов — из `hid_profile.switches[].aux_channel` при наличии профиля.
4. **Калибровка:** `hid_calibration_finish` вызывается с `hid_profile.layout` из
   `hid_get_profile()` и при успехе применяет результат через `hid_set_profile` (T-084); если
   профиль ещё не загружен, ядро T-073 вернёт ошибку и мастер покажет статус error (запросы
   `UI_REQ_CALIBRATION_SAVE`/`UI_REQ_SAVE_HID_PROFILE` — зона T-076). Таймаут шага 20 с,
   захват краёв/газа — по нормализованным каналам `mt_input_sample`. При ошибке шага (захват
   центра без raw, `finish`/`hid_set_profile`) мастер остаётся активным: доступны «Повтор»,
   «Назад», «Отмена».
5. **Текстовые глифы:** `…`, `≤`, `×`, `°`, `←→`, стрелки и кириллица входят в атлас;
   при отсутствии глифа используется advance = cell_w/2 и fallback `...` для ellipsis.
6. **Стики в CALIBRATION/BINDINGS** не управляют фокусом (используются для live/захвата);
   навигация — клавиатурой/кнопками; свитчи/стики меню работают на остальных экранах.

## 5. Проверки (выполнены)

- `cmake -S . -B <scratch> -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=gcc` → PASS
- `cmake --build <scratch> --parallel 4` → PASS (все цели, C17, `-Wall -Wextra -Werror`)
- `ctest --test-dir <scratch> -R "ui_layer_unit|headers_compile|api_version_contract"` → PASS
  (`test_ui_layer: OK (348 checks)`, 0.01 c)
- `python scripts/check_deps.py --root . --modules modules.json` → PASS (14 модулей, ui_layer
  только разрешённые зависимости; WARN по отсутствующим `src/audio`, `src/platform/hid`,
  `src/platform/fs` — параллельные/будущие зоны)
- `python scripts/check_flags.py --compile-commands <scratch>/compile_commands.json` → PASS
  (30 детерминированных файлов; `src/ui` не входит в DET_PATTERNS скрипта, но цель собрана
  через `mt_deterministic` — strict-FP флаги применяются)
- `python scripts/check_symbols.py --build-dir <scratch> --platform windows` → PASS
  (6 библиотек, 49904 инструкций; `ui_layer` пока не входит в список проверяемых библиотек
  скрипта)
- `python scripts/check_mojibake.py --root .` → PASS (581 файл, бинарные пропущены: 117)
- `clang-format --dry-run --Werror --style=file` по всем новым `.c/.h` → PASS (exit 0)
- Тест: 0 аллокаций в `ui_update/ui_input_key/ui_build/ui_emit/ui_test_pressure`
  (счётчик `mt_alloc`), детерминизм `ui_build_hash` ×2, лимит `UI_MAX_CMDS` drop/strict,
  golden-хеши зафиксированы в тесте.

## 6. T-084 — фикс калибровки (2026-12-19)

- **Корень бага T-074:** `ui_calibration_advance()` при переходе шага 1→2 (и 0→1/2→3)
  вызывал `hid_calibration_begin()`, стирая снятый на шаге 1 центр и накопленные min/max;
  `hid_calibration_finish()` на шаге 5 падал (`has_center=0`), T-076 вынужден был держать
  `app_calibration_shim`.
- **Исправлено (`src/ui/ui_calib.c`):** `hid_calibration_begin()` вызывается ровно один раз
  при входе в мастер (`ui_calibration_enter`); переходы 0..5 и `ui_calibration_retry()` его
  не вызывают. min/max/center накапливаются в `ctx->cal` через `hid_calibration_update()`
  (шаги 1..3) и `hid_calibration_capture_center()` (шаг 1, только при наличии raw-сэмпла,
  иначе шаг 1 статус error 2 без перехода). `ui_calibration_next()` на шаге 5 применяет
  профиль (`hid_set_profile`) и запрашивает `UI_REQ_CALIBRATION_SAVE|UI_REQ_SAVE_HID_PROFILE`;
  при ошибке `finish`/`hid_set_profile` статус шага 5 = 2, `CALIBRATION_COMPLETED result=2`,
  мастер остаётся активным для повтора/назад/отмены. Таймаут 20 с не перезаписывает уже
  завершённый шаг (status 1) и сбрасывается повтором; при переходе на шаг 2/3 сбрасываются
  `cal_capture_mask`/`cal_thr_min/max`; повтор шага 1 требует нового захвата центра.
- **T-076:** из `src/app/mt_app.c` удалены `app_calibration_shim`, его вызов и include
  `ui_internal.h`.
- **Тесты:** `tests/unit/test_ui_layer.c` — faithful-заглушки `hid_calibration_*` /
  `hid_set_profile` и расширенный `test_calibration_wizard` (0→1→2→3→4→5, `capture_center`,
  `finish`, min/max/center, события `UI_EVT_CALIBRATION_STEP/CAPTURE/COMPLETED`, ошибка
  захвата без raw, ошибка finish + повтор, отмена, таймаут + повтор, begin ровно 1 раз на
  сессию); `ui_layer_unit` — 406 проверок. `tests/tooling/test_mt_app.py` — e2e calib без
  shim проверяет шаги 0..5 (`CAL_STEP step=… status=…`), отсутствие status=2 и
  `CAL_COMPLETED result=0`, сохранение профиля; `mt_app_e2e` — 90 проверок.
- **Проверки T-084 (Windows GCC 16.2.0 MinGW, Release/Ninja, `C:\Temp\fpv-t084-build`):**
  default SDL3 build — configure/build PASS, `ctest -LE slow -j4` **53/53 PASS**;
  virtual-only (`-DMT_HID_VIRTUAL_ONLY=1`, `C:\Temp\fpv-t084-build-nosdl`) — build PASS,
  `ctest -LE slow -j4` **52/52 PASS** (`mt_app_gl_smoke` SKIP 77);
  `check_deps` OK (14 модулей), `check_flags` OK (30 файлов, gcc, обе сборки),
  `check_symbols --platform windows` OK (9 библиотек, 62 439 инструкций),
  `check_mojibake` OK (638 файлов, 128 бинарных), `clang-format --dry-run --Werror` OK.

## 7. T-085 — UI-исправления HR-001 (2026-12-19, общий срез с T-087)

- **Примитивы/виджеты:** `ui_row_meta` + `ui_settings_row_get/title_key/is_action` (единый
  источник значений/типов строк для отрисовки и ввода), общий `ui_d_text_clip` /
  `ui_d_text_clip_align` / `ui_text_wrap_lines`, общий алгоритм переноса текста,
  `ui_d_scrollbar(..., id_base, scroll_id)` с hit-зонами `UI_HIT_SCROLL`, `UI_HIT_ARROW`,
  `UI_HIT_ACTION`, `ui_hit_hovered`, `ui_d_col_alpha`.
- **HR-001-04 (T-090 / AUDIT-009 A-001):** `ui_d_modal` динамическая высота с ограничением по
  экрану; кнопки `ОК/Отмена` всегда внутри панели, фон/рамка/текст/hover/focus рисуются через
  `ui_d_button_layer` на слоях `UI_LAYER_MODAL+2/+3` (выше вуали 45 и панели 50; обычные кнопки
  экранов остаются на `UI_LAYER_CONTENT`); тег `UE` баннера ошибки — через `ui_d_tag_layer` на
  `UI_LAYER_MODAL+2`.
- **HR-001-05/06:** верхняя/нижняя полосы полёта — компактные полупрозрачные плашки у краёв
  (`ui_d_hintbar_flight`), стики сдвинуты к центру (`160/1036`), подписи `L ГАЗ/РЫСК`/
  `R КРЕН/ТАНГАЖ` уменьшены/центрированы/отключаемы (`show_hints`/`COMPACT`), снизу
  `ARMED/DISARMED` и `THR: N%`; заглушка `OSD 30×16…` убрана.
- **HR-001-07/08:** значение строки между стрелками `←`/`→`, hit-зоны только на стрелках;
  клик по строке только выбирает пункт; вкладка «Графика» переключает все 10 параметров
  (UI-local `gfx_*`, `a11y_*`), выставляет dirty и событие `0x11xx`.
- **HR-001-09/12/19:** скроллбары в границах контейнеров, попадание по стрелкам/треку,
  колесо не инвертировано (`wheel>0` → вверх), скролл окна под курсором (список настроек,
  Licences, пресеты на LEVELS); `licenses_scroll` ограничен 0..2.
- **HR-001-10/11:** клиппинг/перенос текста в настройках, CAMERA PROFILES, привязках,
  записях, заголовках; тултип `?` — квадрат 22×18/18×18 с hit-зоной ровно по квадрату,
  ховер только внутри него, при уходе указателя тултип скрывается (фокусный тултип
  остаётся без указателя).
- **HR-001-16/17/18/20/21:** возврат из калибровки/привязок на ту же вкладку/пункт настроек
  (`settings_tab/focus/scroll/parent`), Esc из настроек возвращает родителя (не подэкран);
  привязки показывают `AUX n — занят функцией <функция> (lo–hi)` и кнопку
  `ПОДТВЕРДИТЬ ЗАМЕНУ` (замена освобождает прежнего владельца); полосы AUX1–AUX4
  зажаты в границы; правая стрелка — действие на всех экранах и нарисована `→`; ховеры
  добавлены всем интерактивным элементам (строки, кнопки, вкладки, карточки, привязки,
  скроллбары, модалка, калибровка).
- **HR-001-13/14/15 (T-087):** калибровка читает живые raw-сэмплы (`hid_poll_raw`,
  нормализация по `logical_min/max` профиля), этап 4 — все 4 оси (крен вправо, тангаж вверх,
  газ вверх, рысканье вправо) после центров и краёв; в «Input device» и заголовке
  калибровки — product+VID:PID (`ui_hid_name_refresh`), fallback `HID (VID:PID)`; RU/EN
  строки и события `UI_EVT_CALIBRATION_*` (ADR-038).
- **Тесты:** `tests/unit/test_ui_layer.c` расширен (`test_hr001_ui_fixes`, клики по стрелкам,
  колесо/скроллбары, тултип по квадрату, возврат навигации, ховеры, GFX, модалка, HUD,
  конфликт привязок, калибровка всех осей, имя устройства); golden-хеши обновлены;
  `ui_layer_unit` — 493 проверки. `tests/tooling/test_mt_app.py` — e2e calib проверяет
  возврат `settings→calibration→settings`, `settings→bindings→settings`, 4 калиброванных
  канала (center/min/max) и перезагрузку профиля.
- **Отклонения/открытые вопросы:** GFX-параметры пока UI-local (не сохраняются в
  `settings_ui.json` и не применяются к окну/рендеру — вне контракта ui_layer);
  реальный Radiomaster Pocket в этой среде не проверялся (unit/e2e на стабах/виртуальном
  HID); T-086 (спавн/OSD/полный сценарий выбора) не входил в срез — сделана только
  click-only карточка пресета.
- **Проверки (Windows GCC 16.2.0 MinGW, Release/Ninja):** default SDL3 build
  (`C:/Temp/fpv-t085-build`) — configure/build PASS, `ctest -LE slow -j4` 53/53 PASS;
  virtual-only (`C:/Temp/fpv-t085-build-nosdl`, `-DMT_HID_VIRTUAL_ONLY=1`) — build PASS,
  `ctest -LE slow -j4` 52/52 PASS (`mt_app_gl_smoke` SKIP); `check_deps` OK (14),
  `check_flags` OK (30, обе сборки), `check_symbols --platform windows` OK (9 библиотек,
  62 439 инструкций), `check_mojibake` OK (639 файлов, 128 бинарных);
  `clang-format --dry-run --Werror` (LLVM 19.1.7) по изменённым `.c/.h` — PASS.

## 8. T-090 — не-PO находки AUDIT-009 (2026-12-19)

- **A-001 (BLOCKER, HR-001-04):** добавлены `ui_d_button_layer` и `ui_d_tag_layer` с явным
  слоем; в `ui_d_modal` кнопки `ОК/Отмена` (фон, рамка, текст, hover/focus) рисуются на
  `UI_LAYER_MODAL+2/+3` (выше вуали `UI_LAYER_VEIL=45` и панели `UI_LAYER_MODAL=50`), тег `UE`
  баннера ошибки — на `UI_LAYER_MODAL+2`. Обычные кнопки экранов не изменились
  (`UI_LAYER_CONTENT`). Mock draw-list в `tests/unit/test_ui_layer.c` записывает команды и
  текст; проверка HR-001-04 находит вуаль/панель, сверяет слои фона и текста обеих кнопок
  относительно панели, цвета при фокусе и смену bg при ховере (а не только подстроку
  «ОТМЕНА»); golden MODAL обновлён. `ui_layer_unit` — 542 проверки.
- **A-007 (лицензии):** строка `JetBrains Mono` удалена из экрана «Licences and build»
  (`src/ui/ui_draw_screens2.c`); список синхронизирован с фактическими компонентами:
  `FuckPV — GPL-3.0-or-later`, `Betaflight 4.5.1 — GPL-3.0-or-later`,
  `IBM Plex Sans — SIL OFL 1.1`, `SDL3 — zlib · own modules — MIT`,
  `OFL-IBM-Plex.txt` (без TTF). Тест проверяет IBM Plex Sans/SDL3/GPL-3.0-or-later и
  отсутствие JetBrains.
- **Проверки:** cleanroom (`build-t090-clean`, Windows GCC 16.2.0 MinGW, Release/Ninja):
  `ctest -LE slow -j4` **53/53 PASS** (`ui_layer_unit` 542, `mt_app_e2e` 140,
  `mt_app_gl_smoke` 29, `mt_app_smoke` 54); betaflight (`build-hr002-bf`, clang-cl+lld,
  Release): `ctest -LE "slow|level" -j4` **59/59 PASS**; `check_deps` OK (14),
  `check_mojibake` OK (640 файлов, 128 бинарных), `check_flags` OK (30 gcc / 140 clang-cl),
  `check_symbols --platform windows` OK (cleanroom 9 библиотек/63 228 инструкций; betaflight
  10/139 400), `git diff --check` чисто. A-002 (GFX UI-local) не затрагивался.

## 9. T-097 — UI-вёрстка и интерактив HR-002 (2026-12-20)

- **8b:** на `FLIGHT` убран тёмный прямоугольник-заглушка OSD (`UI_COL_OSD_FRAME` 896×540 и
  его рамка); реальный OSD рисует проход FC.
- **8c:** исправлена коллизия hit-id настроек: строки/стрелки/действия/тултипы вкладки
  «Ввод» (`0x3300..`/`0x3400..`/`0x3600..`/`0x3800..`) совпадали с id вкладок и других
  виджетов. Теперь id строк/стрелок/действий/тултипов — отдельные диапазоны
  `0x100000/0x110000/0x120000/0x130000 + tab*0x1000 + row`; hover «Ввод» не подсвечивает
  вкладки, остальные экраны проверены (id уникальны).
- **8d:** длинные пояснения переведены с ellipsis на перенос (`ui_d_text_wrap`): футер
  настроек (пример «Система»), заметки MAIN/LEVELS/RECORDS, подзаголовок PAUSE; пресеты
  LEVELS переносят sub/meta без обрезки.
- **8e:** скроллбар: отдельная hit-зона ползунка (`id_base+3`, `aux=2`), клик по треку
  центрирует ползунок и начинает drag, удержание ЛКМ двигает ползунок по треку с точной
  привязкой к scroll (абсолютная позиция, а не page-half); работает для SETTINGS и LICENSES;
  геометрия трека сохраняется в `ui_ctx` при отрисовке.
- **8f:** у строки, выделенной жёлтым, стрелки `←/→`, значение action-строки и иконка `?`
  остаются тёмными при ховере; у невыделенных строк ховер по-прежнему amber.
- **8g:** `КЛАВИАТУРА` (fallback без пульта) на MAIN и в строке устройства INPUT рисуется
  disabled-цветом (`UI_COL_DIM`); `HID-ПУЛЬТ` — обычным `UI_COL_HI`.
- **8h:** `ui_state.hover_id != 0` — сигнал pointer-курсора для всех кликабельных hit-зон
  (строки, вкладки, стрелки, действия, кнопки, скроллбары, тултипы; вуаль модалки — нет).
  `mt_window_sdl`: исправлена потеря маски кнопок мыши на SDL_EVENT_MOUSE_BUTTON_DOWN/UP
  (клик без движения теперь доходит до UI), добавлен `mt_app_window_set_cursor()` (SDL3
  system cursor POINTER/DEFAULT, ставится из `mt_app` по `ui_state.hover_id`).
- **8k:** `ui_d_stickbox` упрощён: убраны 3 левые горизонтальные полосы, все подписи
  сверху/снизу (L/R, Armed/Disarmed, THR%), статусы и смена цвета при arm/disarm; рамка
  CYAN и точка AMBER фиксированы. Параметры `armed/label/status/show_label` удалены из
  приватного API (`ui_draw_priv.h`), вызовы FLIGHT/CALIBRATION обновлены; отдельного
  переключателя надписей в настройках не было (и не добавлен).
- **PP1:** с карточек пресетов LEVELS убрана плашка «ВЫБРАНО/SELECTED»; высота карточки
  вычисляется по перенесённому тексту (≤110 px вместо 122, шаг/заметка пересчитаны),
  весь текст пресетов 3"/5"/7" виден.
- **PP2:** двойной клик по карточке уровня (тот же hit `id`, ≤400 мс, смещение ≤8 px)
  выбирает уровень и запускает полёт (`LOAD_LEVEL|START_FLIGHT`); одиночный/медленный
  клик — только выбор; двойной клик по пресету — только выбор. В `mt_app` добавлен
  headless-сценарий `dblclick` (клик мышью по уровню 1 bando) и e2e-проверки к нему.
- **Тесты:** `tests/unit/test_ui_layer.c` — новый `test_t097_ui_layout_interaction`
  (8b/8c/8d/8e/8f/8g/8h/8k/PP1/PP2, drag трека/ползунка, точность, цвета, double-click,
  отсутствие подписей/полос, hit-зоны), обновлены golden-хеши (MAIN/SETTINGS_INPUT/FLIGHT/
  CALIBRATION/MODAL/MAIN640; BINDINGS не менялся) и проверки старого HUD-теста;
  `ui_layer_unit` — 647 проверок. `tests/tooling/test_mt_app.py` — e2e-блок `dblclick`
  (`mt_app_e2e` — 175 проверок после синхронизации с main/T-094/T-096).
- **Проверки (Windows x64, clang-cl 20.1.8 + lld-link, Release/Ninja, headless-nosdl
  `MT_ENABLE_SDL=OFF`, `C:\Users\Kot\AppData\Local\Temp\gigatool\build-t097-nosdl`):**
  configure PASS (1.3 с); build `test_ui_layer`/`mt_app` PASS; `ctest -R
  "ui_layer_unit|mt_app_e2e|mt_app_smoke"` — **3/3 PASS** (`ui_layer_unit` 647, `mt_app_e2e`
  175, `mt_app_smoke`); `check_deps` OK (14), `check_mojibake` OK (645 файлов, 128
  бинарных), `check_flags` OK (30, clang-cl), `check_symbols --platform windows` OK (8
  библиотек, 67 014 инструкций), `clang-format --dry-run --Werror` по изменённым файлам OK,
  `git diff --check` чисто; SDL-ветка `mt_window_sdl.c` проверена синтаксической компиляцией
  clang-cl с SDL3-заголовками (OK). Полный CI (cleanroom/betaflight) — на PR.
- **Отклонения:** в headless-сборке курсор/окно не проверяются визуально (логика курсора —
  в `mt_window_sdl.c` за `MT_WINDOW_SDL_HAVE_SDL`, проверена компиляцией; pointer-сигнал
  `hover_id` покрыт unit). Реальный пульт/окно не запускались (вне headless-проверок).

### T-098 (2026-12-20): настройки «Графика»/окно/«Дрон/VTX» (A-002, HR-002-8m, Q7, Q11–Q15)

- **Приватный API вместо изменения `ui_layer.h`.** Добавлен `src/ui/ui_gfx.h`
  (`ui_gfx_settings`, `ui_vtx_settings`, `ui_drone_info`, `ui_gfx_get/set`,
  `ui_vtx_get/set`, `ui_drone_info_set/get`, разрешения/режимы/качество/масштаб).
  Публичный контракт `include/mt_api/ui_layer.h` и `ui_settings` не менялись.
- **Вкладка «Интерфейс»:** строка 6 — `Индикаторы стиков` (Q14; перенесена из
  «Доступности», реально скрывает/показывает стики в FLIGHT и сохраняется);
  `Показывать FPS` реально скрывает/показывает `FPS` в полётном HUD; строка
  «Анимации UI» убрана (Q15, не реализуется). `invert_stick_y` удалён из UI
  вкладки «Ввод» (Q11; поле JSON сохранено для совместимости, строки нет).
- **Вкладка «Графика»:** разрешение (1280×720/1600×900/1920×1080/2560×1440),
  режим окна (`window/borderless/fullscreen`), качество (low/medium/high,
  масштаб 75/100/125 %), VSync, `HUD в полёте`, `OSD`, `OSD mode`
  (readable/realistic); профиль камеры — только отображение, строка disabled
  (Q7, камера не подключается); скан-линии/CRT сохраняются (подключение к
  посту — T-114/T-115). Значения переключаются и помечают dirty/событие
  `UI_EVT_VALUE_CHANGED` (`0x1100+row`).
- **Вкладка «Ввод»:** после merge с T-099 — 19 строк (per-axis deadzone/trim/invert,
  reset calibration, bindings, repeat delay/rate); старой общей строки «Инверсия стика Y»
  нет (Q11). «Режим стиков» по умолчанию Mode 2; в `mt_app` режим реально переназначает
  оси полёта.
- **Вкладка «Доступность» (Q14):** 6 строк — OSD mode, flicker, scanlines,
  CRT (3 состояния), flashes, OSD opacity; дубли «Масштаб HUD»/«Подсказки» и
  «Индикаторы стиков» удалены; остальные опции доступности к рендеру не
  подключены (UI-local/персистентность).
- **Вкладка «Дрон/VTX»:** мощность VTX редактируется (23/27/30 dBm,
  override сохраняется); антенна/частота/масса·T/W и PID/рейты — только
  чтение (`ui_drone_info` от `mt_app`: из `video_link`/`cp_desc` пресета;
  в bf-сборке PID/рейты приходят MSP-запросом из Betaflight 4.5.1); гараж —
  post-MVP.
- **Сброс (SYS row 5):** сбрасывает только UI/графику/VTX в `settings_ui.json`
  к дефолтам; калибровка (`settings_calibration.json`, T-099) не затрагивается.
- **Тесты:** обновлён `test_settings_navigation` (перенос индикаторов, A11Y=6
  строк) и golden-хеши `SETTINGS_INPUT`/`FLIGHT`; добавлен
  `test_t098_gfx_drone_settings` (дефолты/парсинг/переключение всех строк,
  disabled камеры, VTX override, read-only поля, отсутствие дублей A11Y,
  сброс, HUD/FPS в FLIGHT); после merge с T-099/T-100/T-101 `ui_layer_unit` — 855 проверок
  PASS (golden `SETTINGS_INPUT` 0xfc0244bcc31365a6, `FLIGHT` 0xb598f51b34bb5c97).
## 10. T-100 — экран привязок и алгоритм привязки (HR-002-8j1–8j4, Q6; 2026-12-20)

- **8j1 (алгоритм привязки):** привязка срабатывает только на фронте «меньшее → большее» с
  приростом не меньше порога (по умолчанию `UI_BIND_RISE_PERMILLE_DEFAULT=150`, т.е. 15 %
  полного диапазона ±1; задаётся/читается приватно `ui_bindings_set/get_rise_threshold_permille`).
  Переход «большее → меньшее» и шум меньше порога игнорируются. Порог проверен на шаге 6-поз.
  тумблера (~20 %), 3-поз. и кнопке (`source=1`, AUX11), а также на разных AUX-каналах
  (axis4–axis7). После фронта — удержание 0,3 с; по умолчанию диапазон выбирается по верхнему/
  среднему/нижнему положению (1700–2100 / 1300–1700 / 1000–1300). Живые значения AUX берутся из
  `hid_poll_raw` (раскладка профиля, switch mapping, fallback `mt_input_sample.switches/ch`).
- **8j2:** в состоянии конфликта занятого канала рядом с «ПОДТВЕРДИТЬ ЗАМЕНУ»/«ПОВТОРИТЬ»
  добавлена кнопка «ОТМЕНА» (hit `0x9201`, `aux=1`): мышь — клик, клавиатура — `Esc`/`←` в
  конфликте; отмена не меняет привязки/профиль, эмитит событие `b=2`.
- **8j3:** AUX1–AUX12 в окне `UI_BIND_AUX_*` (5 видимых строк из 12, скроллбар `0x9400`,
  `UI_SCROLL_BINDINGS_AUX`; колесо над окном/стрелки/трек/PageUp/PageDown, `scroll 0..7`);
  белая вертикальная полоска (`UI_COL_WHITE`, 3×20 px, выступает на 2 px за бар 16 px) показывает
  реальное значение канала; диапазоны — amber-полосой, значения `lo–hi`.
- **8j4:** внизу справа — редактор «МИН/МАКС» выбранной привязки со стрелками `←/→` (hit
  `0x9310..0x9313`, `UI_HIT_ARROW`): шаг 25 мкс, границы 1000..2100, зазор ≥50 мкс; клавиатура —
  `←/→` меняет выбранное поле, `Q/E` переключает МИН/МАКС; для незаданной привязки стрелки
  скрыты/неактивны. Изменения синхронизируются с `hid_profile.switches` (по именам функций
  `arm/prearm/mode/flip/beeper/vtx_pit/blackbox/free_aux`, `hid_set_profile`) и сохраняются через
  `UI_REQ_SAVE_HID_PROFILE`; при входе на экран привязки загружаются из активного профиля
  (пороги `threshold_milli` ↔ 1000..2100 мкс). Сброс — `Del` (`aux_channel=0xFF`).
- **Тесты:** `test_t100_bindings_rise_algorithm`, `test_t100_bindings_cancel_button`,
  `test_t100_bindings_aux_bars_scroll`, `test_t100_bindings_range_editor` (порог 15/25/14 %,
  нисходящий фронт, 6-поз. шаг, кнопка/AUX11, отмена кликом, 12 баров/скролл/границы, белая
  полоска, правка границ клавиатурой/мышью, сохранение/перезагрузка профиля, очистка);
  golden BINDINGS обновлён (`0xec6720fa4ad8f336`), `ui_layer_unit` — 733 проверки.
  `tests/tooling/test_mt_app.py` — e2e-блок `bindings`: сценарий `mt_app --scenario bindings`
  проверяет фронт/нисходящий фронт, правку диапазона и сохранение `free_aux` (AUX4,
  `threshold_milli [364, 955]`) с перезагрузкой профиля; после merge с T-101 `mt_app_e2e` —
  226 проверок PASS.
- **Ограничения:** физический Radiomaster Pocket в среде не обнаружен (PnP — только generic
  USB Input/Logitech); проверки синтетические/виртуальные (raw-инъекция, `platform_hid_unit`
  после merge с T-101 — 1900 проверок PASS). Реальный пульт — вручную PO после слияния.

## 10. T-102 — кнопка Betaflight Configurator на вкладке «Дрон/VTX» (2026-12-20)

- **Строка DRONE (row 8):** `set.bf_bridge` «Betaflight Configurator»; значение
  «ПОДКЛЮЧИТЬ»/«ОТКЛЮЧИТЬ» (action), в cleanroom — disabled «ТОЛЬКО BETAFLIGHT».
  `ui_settings_row_count(3)`/`focus_count` для DRONE = 9 (строки 0–7 не трогались — зона T-098).
- **Приватный канал:** `src/ui/ui_ext.h` (`ui_bf_bridge_set_state(ctx, available, running,
  error_code, port, notice)`) + поля в `ui_ctx` (не входят в `ui_state_hash`). Публичный
  `include/mt_api/ui_layer.h` не изменялся; новых `UI_REQ_*` нет.
- **Статус/уведомление:** под note box вкладки DRONE блок «BETAFLIGHT CONFIGURATOR»:
  «ОТКЛЮЧЕНО/ОЖИДАНИЕ CONFIGURATOR/ОШИБКА: ПОРТ ЗАНЯТ/СБОЙ ЗАПУСКА МОСТА/НЕДОСТУПНО
  (CLEANROOM)» + `127.0.0.1:<port>`; тост на `UI_TOAST_TICKS` (3 с) при действии/ошибке.
- **Событие:** CONFIRM/ACTION на строке 8 эмитит `UI_EVT_VALUE_CHANGED` с id `0x1308`
  (`b` = running на момент нажатия); `mt_app` переключает мост (`app_bf_bridge`).
- **Тесты:** `test_t102_bf_bridge_ui` в `tests/unit/test_ui_layer.c` (disabled/action,
  статусы, тосты и истечение, событие 0x1308, отсутствие `pending_request`, неизменность
  `ui_state_hash`); после merge с T-098…T-101 `ui_layer_unit` — **897** проверок; e2e
  `mt_app_test` — **343** (betaflight). Golden-хеши T-102 не менял (в merged-ветке действуют
  golden T-098/T-100).
- **Merge с T-098…T-101:** сохранены строки 0–7 DRONE (T-098) и строки вкладки «Ввод» (T-099,
  T-100), A11Y (6 строк T-098), `t_ui[7]`; строка 8 DRONE (T-102) остаётся последней
  (`rows = {7,10,19,9,6,7}`). В `ui_draw_screens2.c` удалена неиспользуемая переменная `line`
  (падение Linux CI `-Werror=unused-but-set-variable`); `clang-format` по изменённым файлам OK.

## 11. T-114 — 7 пресетов графики, Custom и экран «Графика/Видео» (2026-12-20)

- **Приватная модель (`src/ui/ui_gfx.h/.c`, публичный `include/mt_api/ui_layer.h` не менялся).**
  `ui_gfx_settings` расширен полями `preset/base_preset` (0..6 + `UI_GFX_PRESET_CUSTOM=7`),
  `internal_scale_pct` (25..200), `quality`, `post_enabled/post_passes/post_effects`
  (маски `UI_GFX_POST_PASS_*`, `UI_GFX_POST_FX_*`), `vis_mode` (`UI_GFX_VIS_*`) и силы
  contrast/presharp (0..2), `osd`, `hud`, `osd_readable`, `hud_scale_pct` (75/100/125),
  `osd_alpha_pct`, `camera_profile`, `resolution_idx`, `window_mode`, `vsync`. API:
  `ui_gfx_defaults` (Performance 25 %, visibility contrast_presharp 1.5/1.0, passes
  optics+grade, effects 0), `ui_gfx_select_preset` (7 пресетов; окно/разрешение/VSync
  сохраняются), `ui_gfx_reset_to_base`, `ui_gfx_match_preset`/`ui_gfx_normalize`
  (сравнение по значениям, без окна/разрешения/VSync → Custom при любом отличии),
  `ui_gfx_set/get`, `ui_gfx_clamp`, парсинг/имена значений, `ui_vtx_settings`,
  `ui_drone_info`, `ui_gfx_a11y` (синхронизация `a11y_osd_readable/scanlines/crt`),
  `ui_gfx_note_keys`/tip-ключи, `ui_gfx_set_gpu_info`/`first_run`.
- **Вкладка «Графика/Видео» (24 строки, лимит `UI_MAX_ROWS=24`):** row 0 — пресет
  (Performance/Competitive/Balanced/Quality/High/Ultra/True/Custom, Custom — amber),
  row 1 — сброс к пресету (action, CONFIRM → событие `0x1101`), row 2 — масштаб ±5 %,
  row 3 — общий выключатель постобработки, rows 4–6 — проходы optics/vtx/grade,
  rows 7–12 — эффекты AGC/CRT/vignette/dither/saturation/CA, rows 13–15 — visibility
  mode/contrast ±0.1/presharp ±0.1, rows 16–18 — окно/разрешение/VSync, row 19 — HUD,
  row 20 — OSD, row 21 — OSD mode readable/realistic, row 22 — масштаб HUD 75/100/125,
  row 23 — прозрачность OSD ±5 %. Нота-панель под note box показывает подсказки/
  предупреждения (`gfx.note_*`, `gfx.warn_gpu_depends`, `gfx.warn_ssaa` и `GPU: ...`).
  Значения меняются с событием `0x1100|row`, dirty/сравнение пресета — `ui_gfx_normalize`.
- **Прочие вкладки:** «Интерфейс» — 5 строк (индикаторы стиков row 4), «Доступность» —
  2 строки (flicker reduce/flashes; OSD mode/scanlines/CRT/opacity перенесены в
  «Графику»), «Дрон/VTX» — 9 строк (профиль камеры row 1, событие `0x1301`; VTX
  мощность row 2, `0x1302`; остальные read-only; сброс системы `0x1505` возвращает
  Performance + дефолты UI/A11Y/VTX). «Ввод» — 19 строк без изменений T-099/T-100.
- **HUD/FLIGHT:** масштаб HUD (`hud_scale_pct`) масштабирует верхнюю полосу и
  индикаторы стиков вокруг центров (`ui_d_stickbox`, `ui_d_screen_flight`); FPS
  управляется `show_fps`, индикаторы стиков — `show_stick_indicators`; OSD-флаг
  кадра — `applied_gfx.osd`.
- **Тесты:** `tests/unit/test_ui_layer.c` расширен (`test_t098_gfx_drone_settings`
  переписан под T-114: дефолты Performance, 24 строки, 7 пресетов, Custom при правке
  масштаба/HUD/OSD, сброс к пресету и системе, независимость окна/разрешения/VSync,
  CRT → HIGH, visibility, post passes/effects, GPU note, DRONE camera/VTX, A11Y
  2 строки, FLIGHT HUD scale/FPS/indicators) — `ui_layer_unit` **938** проверок PASS
  (после merge T-098…T-102; golden SETTINGS_INPUT/FLIGHT обновлены под новые строки,
  T-097 scroll-тесты приведены к новой геометрии списка 24 строки).
- **Ограничения:** `include/mt_api/ui_layer.h` и `ui_settings` не менялись; UI-local
  поля хранятся приватно и зеркалируются в `settings_graphics.json` через
  `app_settings`/`mt_app`; реальный рендер/окно проверяются e2e/GL-smoke (в headless
  GL smoke SKIP).

## 12. T-144 — подсказки о статусе калибровки и центре/триме (2026-12-21)

- **Приватный канал (`ui_ext.h`, не `include/mt_api`):**
  `ui_cal_state_set(ctx, state, center_warn, shared, device_label, device_key)` с
  состояниями `UI_CAL_STATE_EXEMPT/OK/REQUIRED/SHARED`; поля `hid_cal_state`,
  `hid_center_warn`, `hid_cal_shared`, `hid_cal_label`, `hid_cal_key` добавлены в
  `ui_ctx` (UI-local, не входят в `ui_state_hash`).
- **Вкладка «Ввод» (настройки):** под note box рисуется блок «СТАТУС КАЛИБРОВКИ»:
  статус активного устройства («КАЛИБРОВКА: ОК» / «ТРЕБУЕТСЯ КАЛИБРОВКА —
  УПРАВЛЕНИЕ ЗАБЛОКИРОВАНО» / «ОБЩАЯ ЗАПИСЬ КАЛИБРОВКИ (НЕТ УНИКАЛЬНОГО SERIAL)»),
  подсказка открыть мастер, имя устройства и предупреждение «ЦЕНТР/ТРИМ НЕ НУЛЕВЫЕ —
  ВОЗМОЖЕН ДРЕЙФ». Для `EXEMPT` без предупреждений блок не рисуется (golden не
  изменились).
- **Экран калибровки:** в заголовке справа добавляется `! КАЛИБРОВКА` / `ОБЩАЯ
  КАЛИБРОВКА`; в панели проверки — короткое предупреждение `ЦЕНТР/ТРИМ ≠ 0` при
  `hid_center_warn`.
- **Строки RU/EN (`ui_text.c`):** `set.cal_status_title`, `cal.status_exempt/ok/
  required/shared`, `cal.status_shared_tip`, `cal.status_required_hint`,
  `cal.status_key`, `cal.warn_center`, `cal.warn_center_tip`,
  `cal.warn_center_short`, `cal.hdr_required`, `cal.hdr_shared`.
- **T-148 (2026-12-22, без изменений `src/ui/*`):** `ui_screen`/`draws_world` в
  `include/mt_api/ui_layer.h` не менялись; `mt_app` (`app_menu_active`) считает меню
  любой экран кроме `UI_SCREEN_FLIGHT` и открытую модалку, поэтому в меню/паузе/OSD-меню
  UI рисуется через `rr_render_ui_only` на чистом фоне без сцены уровня, а полётный тик/FC
  отключены (подробно — `docs/handoff/mt_app.md`, T-148).
- **Тесты:** `test_t144_calibration_hints` в `tests/unit/test_ui_layer.c` (required +
  device + center warn, shared fallback, exempt без блокировки, экран калибровки с
  `! КАЛИБРОВКА` и `ЦЕНТР/ТРИМ ≠ 0`); `ui_layer_unit` PASS (953 проверки).
  `include/mt_api/ui_layer.h` не менялся.

## 13. T-145 — UI-индикация hot-plug подключения и безопасного режима (2026-12-22)

- **Приватный канал (`ui_ext.h`):** `ui_hid_link_set(ctx, state, label)` с состояниями
  `UI_HID_LINK_NONE/CONNECTED/FALLBACK/DISCONNECTED/BLOCKED`; поля `hid_link_state`,
  `hid_link_label` в `ui_ctx` (UI-local, не входят в `ui_state_hash`). Значение по
  умолчанию `NONE` — обычные сценарии и golden-хеши не меняются.
- **Баннер статуса (`ui_draw_screens2.c`):** на MAIN/LEVELS/FLIGHT/PAUSE/SETTINGS (кроме
  экранов калибровки/привязок) при нештатном состоянии рисуется узкая плашка:
  - `BLOCKED` → «ТРЕБУЕТСЯ КАЛИБРОВКА ПУЛЬТА — УПРАВЛЕНИЕ ЗАБЛОКИРОВАНО (ВВОД → МАСТЕР
    КАЛИБРОВКИ)»;
  - `FALLBACK` (авто-отключение пульта) → «ПУЛЬТ ОТКЛЮЧЁН — КЛАВИАТУРА (БЕЗОПАСНЫЙ
    РЕЖИМ; RC НЕЙТРАЛЬ)»;
  - `DISCONNECTED` → «ПУЛЬТ ОТКЛЮЧЁН — ОЖИДАНИЕ ПОДКЛЮЧЕНИЯ (RC НЕЙТРАЛЬ)»;
  - `CONNECTED`/`NONE` → баннер не рисуется (подключённый пульт отображается в
    «Ввод»/строке устройства).
- **Имя устройства:** `ui_hid_name_refresh()` по-прежнему обновляет имя один раз на
  подключение (по `HID_EVT_ATTACHED/DETACHED` и смене backend); добавлен fallback на
  первое устройство активного backend (hot-plug список ставит активное первым), чтобы
  имя обновлялось при переключении пультов даже без совпадения VID:PID профиля.
- **Строки RU/EN (`ui_text.c`):** `hid.link_blocked`, `hid.link_fallback`,
  `hid.link_disconnected`.
- **Тесты:** `test_t145_hotplug_link_banner` в `tests/unit/test_ui_layer.c` — отсутствие
  баннера в NONE/CONNECTED (golden неизменны), баннер блокировки на MAIN и FLIGHT с
  подсказкой калибровки, fallback/disconnected, английские строки; `ui_layer_unit`
  PASS (975 проверок). `include/mt_api/ui_layer.h` не менялся.

## 14. T-149 — реальный прогресс загрузки уровня (2026-12-22)

- **Приватный канал (`ui_ext.h`):** `ui_loading_set(ctx, active, percent, stage)` и этапы
  `UI_LOAD_STAGE_READ/PARSE/UPLOAD/PRESET/PHYSICS/REBIND/READY`; поля `load_active`,
  `load_percent`, `load_stage` в `ui_ctx` (UI-local, не входят в `ui_state_hash`).
  Публичный `include/mt_api/ui_layer.h` не менялся.
- **Экран загрузки (`ui_draw_core.c`, `ui_draw_screens2.c`):** полоса заполнения и строка
  прогресса строятся из фактических `load_percent`/`load_stage` (RU/EN ключи
  `boot.progress_fmt`, `boot.stage.*`), без фиксированных «64 %». Оверлей показывается
  на `FLIGHT`, пока `load_active=1`, и снимается при `ui_loading_set(ctx, 0, 100, READY)`
  (переход в полётный HUD). Клавиши во время реальной загрузки игнорируются
  (`ui_keys.c`); legacy-таймер `UI_BOOT_TICKS` остаётся только для unit-сценариев.
- **Строки RU/EN (`ui_text.c`):** `boot.progress_fmt`, `boot.stage.read/parse/upload/
  preset/physics/rebind/ready`, `boot.cancel` («Подождите…»), `boot.note`.
- **Тесты:** `test_t149_loading_progress_ui` в `tests/unit/test_ui_layer.c` — 0/35/100 %,
  смена текста/полосы/хеша, детерминизм, RU/EN, игнорирование Pause во время загрузки,
  завершение в HUD, клэмп процента; `ui_layer_unit` PASS (997 проверок).
