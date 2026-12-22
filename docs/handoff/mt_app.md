# handoff: mt_app — Stage 4: сценарий, UI/HID/OSD, настройки (T-076, ADR-037)

> **Актуальное состояние (T-135, 2026-12-22):** разделы ниже — исторические срезы по
> задачам; итоговые дефолты и поведение приложения: профиль ADR-040 (`tune=0`, единый газ
> `MT_SIM_FC_HOVER_THROTTLE_US=1242`, таймлайн ARM 5200 / газ 5800, `FC_GYRO_ICM42688P` +
> `FC_IMU_INTERNAL` — T-134), калибровка HID по устройствам с блокировкой
> неоткалиброванного пульта (T-144), HID hot plug и безопасное состояние (T-145).
> Golden/fixture в T-135 не перегенерировались (`hover_fc` `0x3aa251d1f7b2bc05`,
> `hover_bf` `0x1de1f2f6b52d129d`; см. `docs/handoff/fc_sitl.md`, раздел T-135).
> `docs/STATUS.md` и `docs/ORCHESTRATOR_LOG.md` обновляет оркестратор.

**Состояние (T-076, историческое):** `mt_app` интегрирует `ui_layer` v2 (`src/ui`) и
`platform_hid` в видимом окне SDL3/GL и в headless. Сценарий Stage 4:
MAIN → LEVELS → пресет → уровень → FLIGHT (UI+OSD+стики+темпы) → PAUSE/модалка
→ выход/возврат; ввод клавиш/указателя SDL3 → `ui_input_frame` → `ui_requests`
и HID-профиль → `hid_inject_sample` → `hid_to_rc` → `rc_frame_to_fc` →
`fc_set_rc` → `cp_step`/`fc_step`; UI-команды `ui_emit` рисуются в `RR_PASS_UI`
через страйки шрифта `render_retro`; сохранение `settings_ui.json` и экспорт
`input_profile_custom.json`; сценарий калибровки/биндингов; `mt_app_e2e`.
`include/mt_api/*`, `research/`, `src/ui/*`, `src/platform/hid/*`,
`assets/ui/*`, `docs/STATUS.md`, `docs/ORCHESTRATOR_LOG.md` не менялись;
новых зависимостей нет.

## Файлы T-076

- `src/app/mt_app.c` — Stage 4: CLI-флаги сценариев/настроек/HID/ввода,
  `app_ctx`, загрузка UI-ассетов, HID-профиль (v1) через `hid_get_profile`/
  `hid_inject_sample`, тик `hid_tick_begin → hid_to_rc → rc_frame_to_fc →
  fc_set_rc → cp_step → mt_sim_fc_fill_sensors → fc_step`, `ui_build`/`ui_emit`
  в `RR_PASS_UI`, обработка всех `UI_REQ_*`, OSD `osd_sync`, скриншоты PNG,
  сводка `mt_app: OK ...`, e2e-диагностика (`SCREEN/REQUEST/LEVEL/...`).
- `src/app/app_settings.c/.h` — `settings_ui.json` (format_version 1:
  `lang`, `units`, `hud_scale_pct`, `osd_alpha_pct`, `show_hints`, `show_fps`,
  `invert_stick_y`, `deadzone_permille`, `repeat_delay_ms`, `repeat_rate_ms`,
  `flags`, `stick_mode`, `show_stick_indicators`); атомарная запись `.tmp`;
  экспорт HID-профиля v1 (`urn:fuckpv:schema:input_profile:v1`, match/report/
  layout_override/channels/switches, пропуск каналов `src_axis==0xFF`).
- `src/app/app_ui_assets.c/.h` — загрузка `assets/ui/manifest.json` + 9 `.r8`
  страйков + `ui_panels.rgba` (128×32 RGBA4444) + `ui_icons.rgba` (128×128
  RGBA4444), конвертация в RGBA8, `rr_upload_texture`,
  `rr__ui_font_register`, тема (`ui_theme`), освобождение.
- `src/render/rr_ui_font.h` — приватный интерфейс регистрации страйков
  (`rr_ui_font_strike`, `rr__ui_font_register/reset`).
- `src/render/rr_core.c` — `RR_CMD_TEXT.material` может задавать id текстуры
  страйка (R8-атлас), `ui_font_find/glyph/quad/utf8`, `ui_emit_font_text`;
  `material==0` — прежний путь OSD (`g_osd.atlas_tex`), golden-контракты не
  затронуты.
- `src/platform/mt_window_sdl.c/.h` — расширенные события: `mt_app_events`
  (`key_count/keys[]`, `pointer_*`), `mt_app_key_event` (UP/DOWN/LEFT/RIGHT/
  CONFIRM/BACK/PAUSE/RESTART/TAB_PREV/TAB_NEXT/DELETE/PAGE_UP/PAGE_DOWN/LANG/
  OSD_TOGGLE/DEBUG), `mt_app_key_code`, SDL3 + fallback мыши, `map_sdl_key`.
- `CMakeLists.txt` — `mt_app` += `app_settings.c`, `app_ui_assets.c`, include
  `src/ui`, линковка `ui_layer`, `platform_hid`, дефайны `MT_LEVELS_DIR`,
  `MT_ASSETS_UI_DIR`; ctest `mt_app_e2e`.
- `tests/tooling/test_mt_app.py` — режимы `headless|gl|e2e`; `run_e2e()`
  (8 блоков, 140 проверок): stage4, select/select-start, stage4-bando (без
  `--frames` — проверяется дефолт 140), settings (save/reload/corrupt),
  input, calib/HID-profile, quit; `--fc-backend cleanroom|betaflight|stub`
  передаётся ctest из `${MT_FC_BACKEND}`; GL-режим расширен
  stage4-проверками.
- `docs/handoff/mt_app.md`, `docs/perf/mt_app.md`.

## CLI (`mt_app`)

```text
mt_app [--level <file.mtlvl>] [--preset <file|3|5|7>]
       [--width W] [--height H] [--frames N]
       [--headless | --smoke]
       [--scenario none|stage4|stage4-bando|settings|calib|input|quit|select]
       [--settings <file>] [--no-save]
       [--hid-profile <file>] [--hid-profile-out <file>]
       [--input auto|synthetic|keyboard]
       [--screenshot <out.png> [--force]]
       [--vsync 0|1] [--osd-readable] [--throttle-us N] [--help]
```

- `--level/--preset/--width/--height/--frames` — как в T-075; `--headless`/
  `--smoke` — без окна и GL (тот же сценарий/UI/HID/тик/OSD-контракт); в
  headless без явного `--settings` сохранение настроек отключено
  (`settings_source=disabled`).
- `--scenario none|stage4|stage4-bando|settings|calib|input|quit|select` —
  детерминированные таблицы клавиш по кадрам (`g_keys_*`): stage4 (140
  кадров: MAIN→LEVELS→пресет→FLIGHT→PAUSE→модалка→MAIN), stage4-bando (140,
  уровень `bando`: выбор 3" 10–25, полёт, PAUSE 98–99, выход из модалки
  104–111, возврат в MAIN 114–117), settings (50: вкладки/язык/единицы/HUD/
  режим стиков/BINDINGS), calib (100: калибровка→бинд→сохранение профиля),
  input (80: навигация/язык/OSD toggle/пауза), quit (30: модалка выхода и
  `QUIT_APP`), select (60: выбор без старта до кадра 49, явный CONFIRM на 50).
- `--settings <file>` — путь `settings_ui.json` (по умолчанию
  `settings_ui.json`); `--no-save` — отключить запись (`UI_CFG_NO_SAVE`).
- `--hid-profile <file>` / `--hid-profile-out <file>` — входной HID-профиль
  (по умолчанию `presets/input_profile_elrs.json`) и файл экспорта (по
  умолчанию `input_profile_custom.json`).
- `--input auto|synthetic|keyboard` — реальный HID AUTO / синтетический
  timeline (для сценариев) / клавиатурный fallback.
- `--screenshot <png>` — RGB8 PNG последнего кадра (окно+GL, требует
  `--frames N>0`), атомарная запись через `.tmp`, существующий файл без
  `--force` → exit 3; `--vsync 0|1`, `--osd-readable`, `--throttle-us N` — как
  в T-075.

Коды возврата: `0` ok; `1` аргументы/формат/рендер; `2` SDL/GL недоступны;
`3` IO (нет уровня/пресета, не пишется/существует скриншот); `4` внутренняя
ошибка/память.

## Сценарий и UI/HID (Stage 4)

- Тик 8 кГц: `hid_tick_begin` → `hid_to_rc` → `rc_frame_to_fc` (swap throttle/
  yaw) → `fc_set_rc` → `cp_step` (DShot от FC(T−1), `dshot_valid=0x0F`) →
  `mt_sim_fc_fill_sensors` → `fc_step`; вне полёта инжектится нейтральный
  HID-сэмпл (`raw_fill(&r,NULL)` + `hid_inject_sample`) — HID остаётся
  подключённым (`hid_connected=1`) на экранах меню. При CALIBRATION/BINDINGS
  HID-тик отключён.
- Ввод: события SDL3 (`mt_app_events`: клавиши/указатель/колесо) → при
  необходимости повтор (repeat delay/rate) → `ui_input_key`, указатель →
  `ui_input_frame.pointer`; `app_ui_hid_sample` отдаёт HID-сэмпл в
  `ui_input_frame.hid`; ответы `ui_layer` — `ui_poll_events` → `ui_requests`
  (`REQUEST bits=...`) → `app_process_requests`: START_LEVEL/PRESET/ARM/etc,
  PAUSE/RESUME/EXIT/QUIT, SAVE_SETTINGS, SAVE_HID_PROFILE, CALIBRATION, осд
  toggle, язык; `UI_REQ_SAVE_RECORDS` осознанно no-op (`RECORDS_SAVED ok=0
  skipped=1`).
- UI-кадр: `ui_build` (`ui_frame_in`: tick/дрон/OSD/units/perf/width/height) →
  `ui_emit` в `RR_PASS_UI` (`ui_cmds/quads/texts/text_bytes/hash/dropped/
  overflows` в сводке); текст рисуется страйками шрифта, панели/иконки — из
  `ui_panels.rgba`/`ui_icons.rgba`. OSD-контракт T-078 (`font_rev →
  rr_osd_set_font`, cleanroom-канва пустая) сохранён; OSD-стики/темпы и
  индикаторы строит `ui_layer`.
- Настройки: `app_settings_load/save` (`settings_ui.json`), сбой/битый JSON →
  дефолты (`settings_lang=0`, `nan=0`); HID-профиль экспортируется при
  SAVE_HID_PROFILE и читается обратно `--hid-profile` (`hid_profile_loaded=1`).
- Калибровка (T-084): `app_calibration_shim` удалён — баг T-074 исправлен в
  `src/ui/ui_calib.c` (`hid_calibration_begin` вызывается один раз при входе в
  мастер; центр и min/max сохраняются через шаги 1→2→…→5; на шаге 5 профиль
  применяется `hid_set_profile` и сохраняется по `UI_REQ_CALIBRATION_SAVE |
  UI_REQ_SAVE_HID_PROFILE`). В логе — `CAL_STEP`/`CAL_COMPLETED result=0`,
  ошибочных `status=2` нет; `mt_app.c` больше не включает `ui_internal.h`.

## Окно, GL-контекст и рендер

- SDL3 окно/GL 2.1 Compatibility (ADR-037), `rr_gl_api_load` через хук
  `mt_platform`, `rr_init` (`GLSL 120`, `RR_QUALITY_MEDIUM`), resize/focus/
  minimized, vsync fallback; `mt_app_gl_smoke` и `mt_app_smoke` сохранены.
- Ассеты UI загружаются до первого кадра: `assets=1`, в GL `gl_assets=1`,
  `asset_vram=12009472` Б (RGBA8-конвертированные страйки/панели/иконки,
  128×32 и 128×128; на диске R8/RGBA4444 компактнее). При отсутствии GL
  (`headless`/virtual-only) `gl_assets=0`, `asset_vram=0`, UI-логика работает.
- Штатный цикл: тик → камера/lens → `video_link` → `ui_build/ui_emit` →
  `rr_render_frame` (оптика → OSD → VTX → грейд/display; UI-команды идут в
  UI-проход) → swap; временный буфер только у скриншота PNG.
- Диагностика (`mt_app:`): `UI screen=... settings=... lang=... preset=...
  level=...`, `HID mode=... profile=... keyboard_fallback=...`, `SCENARIO`,
  `SCREEN from=.. to=..`, `REQUEST bits=0x%08x screen=`, `LEVEL path=.. id=`,
  `PRESET_APPLIED`, `FLIGHT_START`, `PAUSE_TOGGLE`/`RESUME`/`RESTART quick=`/
  `EXIT_FLIGHT`, `QUIT_APP`, `SETTINGS_SAVED path=.. ok=.. skipped=..`,
  `RECORDS_SAVED ok=0 skipped=1`, `CALIBRATION_BEGIN/CANCEL`, `HID_PROFILE_SAVED`,
  `MODAL_OPEN/CLOSE`, `CAL_STEP`, `CAL_COMPLETED`, `mt_app: OK`.

## Отклонения / упрощения T-076

1. `UI_REQ_SAVE_RECORDS` не реализуется (`RECORDS_SAVED ok=0 skipped=1`):
   запись рекордов полёта не входит в срез Stage 4.
2. UI не pixel-perfect (масштаб/раскладка по `ui_layer`); OSD cleanroom-канва
   пустая (как в T-075), UI-текст отображается полностью.
3. Реальные SDL-события resize/focus/close не автоматизированы в ctest;
   покрыты кодом и ручными GL-прогонами, headless/e2e покрывает сценарий
   целиком.
4. Сборка без SDL (`-DMT_HID_VIRTUAL_ONLY=1`): окно → exit 2
   `MT-E-GL-UNAVAILABLE`, `mt_app_gl_smoke` SKIP 77; headless/e2e и все
   остальные тесты проходят.
5. В `src/render/rr_core.c` переформатированы только добавленные участки;
   предсуществующие clang-format-отклонения файла не трогались (чтобы не
   раздувать дифф).
6. `app_calibration_shim` удалён в T-084 (фикс `ui_calib.c` принят);
   `tests/tooling/test_mt_app.py` e2e расширен проверками шагов калибровки
   (90 проверок).

## Проверки T-076 (локально, Windows GCC 16.2.0 MinGW, Release/Ninja)

- Default build (SDL3, `C:\Temp\fpv-t076-build`): configure/build PASS;
  `ctest -LE slow -j4`: **53/53 PASS** (включая `mt_app_smoke`,
  `mt_app_gl_smoke` 19 проверок, `mt_app_e2e` 76 проверок).
- Virtual-only (`-DMT_HID_VIRTUAL_ONLY=1`, `C:\Temp\fpv-t076-build-nosdl`):
  build PASS; `ctest -LE slow -j4`: **52/52 PASS**, `mt_app_gl_smoke` SKIP 77.
- `check_deps.py`: OK (14 модулей; WARN: `audio_synth` `src/audio`,
  `platform_fs` `src/platform/fs` отсутствуют — пропущены).
- `check_flags.py`: OK (30 детерминированных файлов, gcc 30; default и
  virtual-only).
- `check_symbols.py --platform windows`: OK (9 библиотек, 62 439 инструкций).
- `check_mojibake.py`: OK (633 файла, 128 бинарных пропущено).
- `clang-format` (LLVM 19.1.7): новые файлы и добавленные участки `rr_core.c`
  чистые; `--dry-run` по новым файлам rc=0.
- Замеры — `docs/perf/mt_app.md`.

### Перепроверка T-084 (2026-12-19, без `app_calibration_shim`)

- Default SDL3 build (`C:\Temp\fpv-t084-build`): configure/build PASS;
  `ctest -LE slow -j4`: **53/53 PASS** (`mt_app_e2e` 90 проверок,
  `ui_layer_unit` 406 проверок).
- Virtual-only (`C:\Temp\fpv-t084-build-nosdl`): build PASS;
  `ctest -LE slow -j4`: **52/52 PASS** (`mt_app_gl_smoke` SKIP 77).
- `check_deps` OK (14), `check_flags` OK (30, обе сборки),
  `check_symbols --platform windows` OK (9 библиотек, 62 439 инструкций),
  `check_mojibake` OK (638 файлов, 128 бинарных), `clang-format --dry-run` OK.

### T-085 + T-087 (2026-12-19, общий срез UI/HID)

- Сценарий `calib` (`g_keys_calib`) обновлён под возврат настроек на ту же вкладку/пункт:
  после калибровки не нужно заново листать вкладки — один `DOWN` до «Привязок» и `CONFIRM`.
- Синтетическая HID-калибровка подаёт 8 сэмплов: центр, все минимумы, все максимумы,
  направления roll+/pitch+/thr+/yaw+, центр — этап 4 закрывает все 4 оси.
- `app_ui_hid_sample` в CALIBRATION не подсовывает устаревший `in->hid` (мастер берёт raw
  через `hid_poll_raw`); `app_inject_frame_hid` формирует полный набор осей.
- `tests/tooling/test_mt_app.py`: e2e calib проверяет открытие/возврат калибровки и
  привязок, 4 калиброванных канала в экспортированном JSON (min/max/center), перезагрузку
  профиля; проверок e2e — 102.
- Проверки: default 53/53 PASS, virtual-only 52/52 PASS, гейты PASS (см. `ui_layer.md` §7).
- Отклонения: реальный Radiomaster Pocket не проверялся; `settings_ui.json` не хранит
  UI-local GFX-настройки (см. `ui_layer.md` §7).

### T-086 (2026-12-19, HR-001-01/02/03)

- **HR-001-01 (выбор без старта).** Поведение `ui_layer` уже click-only после T-085:
  клик по карточке пресета/уровня только меняет `preset_cursor`/`focus`, клавиши
  `UP/DOWN/LEFT/TAB_PREV/TAB_NEXT` — только выбор; `UI_REQ_LOAD_LEVEL` (без
  `UI_REQ_START_FLIGHT`) полёт не стартует. Старт — только явный `CONFIRM`/`RIGHT`
  или клик по кнопке «В ПОЛЁТ» выбранной карточки. В `mt_app.c` добавлен сценарий
  `--scenario select` (выбор → проверка LEVELS без старта → `CONFIRM` на 50 кадре),
  поля сводки `ui_preset`/`ui_focus`/`flight_starts` и e2e-проверки; в
  `tests/unit/test_ui_layer.c` — unit-тест клика по карточкам/кнопке «Старт» и Enter.
  `src/ui/*` не менялся.
- **HR-001-02 (спавн).** `scene_rebind` после чтения `SPWN`/дома ставит центр корпуса
  на опору: raycast вниз по `COLL` уровня (`rr_level_raycast`, fallback `ground_y_m`
  пресета) + `max(body_radius_m, prop_hit_radius_m)`; ориентация yaw из `SPWN`
  сохраняется. Данные уровней/пресетов и `SPWN` не менялись (golden/валидаторы
  уровней не затронуты). Для `race_ring` (`SPWN.y=1.2`) и `bando` (`1.6`) дрон
  стартует на `y≈0.085` (5"), `0.055` (3"), `0.110` (7") и не падает/не респавнится;
  в сводке `SPAWN ... grounded=1`, `spawn_y`, `pos_*`, `vel_y`, `respawns`, `crashes`.
  Проверено headless 3"/5"/7" + bando и 4-секундный полёт 7" (`pos_y=6.76`,
  `vel_y=3.04`, `respawns=0`, `crashes=0`, `nan=0`), а также GL-кадром.
- **HR-001-03 (OSD).** Причина заглушки — пустая cleanroom-канва (`0x20`) и
  ранний UI-лейбл (убран в T-085); рендерер/контракт T-078/ADR-034/035 исправны
  и не менялись. `fc_cleanroom.c` теперь рисует читаемую телеметрию в `fc_osd_frame`
  (30×16) с частотой `osd.framerate_hz`: armed/mode, батарея V/A, газ %, время MM:SS,
  темпы deg/s; весь контент в 80% safe area рендерера (cols 3..26, rows 2..13).
  `osd_seq`/`out->osd_seq` обновляются при изменении/мигании (2 Гц); betaflight-путь
  не тронут. В сводке `osd_cells`, `osd_hash`, `osd_seq`, `osd_frames`; GL-проверка
  `stage4 --osd-readable` находит 1480 точных OSD-пикселей `#F2F5FA` в кадре.
- **Тесты:** `fc_sitl_unit` 346 проверок, `ui_layer_unit` 518, `mt_app_smoke` 54,
  `mt_app_gl_smoke` 27 (PNG 691 678 Б), `mt_app_e2e` 129 на момент T-086
  (после T-088 — 130, после T-090 — 140).
- **Проверки T-086 (Windows GCC 16.2.0 MinGW, Release/Ninja):**
  default SDL3 (`C:\Temp\fpv-t086-main`) — `ctest -LE slow -j4` **53/53 PASS**;
  virtual-only (`C:\Temp\fpv-t086-main-nosdl`, `-DMT_HID_VIRTUAL_ONLY=1`) — **52/52
  PASS** (`mt_app_gl_smoke` SKIP 77); `check_deps` OK (14), `check_flags` OK (30, обе
  сборки), `check_symbols --platform windows` OK (9 библиотек, 63 228 инструкций),
  `check_mojibake` OK (639 файлов, 128 бинарных); clang-format LLVM 23.1.3 — добавленные
  участки `mt_app.c`/`fc_cleanroom.c`/`test_fc_sitl.c` и `test_ui_layer.c` чистые,
  предсуществующие отклонения файлов не трогались. Замеры — `docs/perf/mt_app.md`.
- **Открытые вопросы/отклонения:** `SPWN` уровней остаётся с высотой `altitude_agl_m`
  (валидаторы/golden), посадка на опору выполняется в `mt_app`; пилотский дом для
  SNR = посаженная точка спавна. В окне реальный ручной прогон PO не выполнялся (GL
  проверен автоматическим SDL3/GL-прогоном + скриншот/пиксели).

### T-088 + T-090 (2026-12-19, AUDIT-009 не-PO находки)

- **T-088:** тайминги betaflight-сценариев приведены к реальному boot FC
  (`MT_SIM_FC_BF_BOOT_TICKS=5200`, `ARM_TICKS=600`, `THROTTLE_TICK=5800`;
  `mt_app.c` использует их в `app_inject_frame_hid`); в ctest для
  `test_mt_app.py` добавлен `--fc-backend "${MT_FC_BACKEND}"` (cleanroom /
  betaflight / stub) — тест выбирает пороги OSD по бэкенду.
- **A-005 (T-090):** `scenario_default_frames(SCEN_STAGE4_BANDO)` увеличен
  90 → 140, согласованно с `g_keys_bando` (PAUSE 98–99, модалка/выход
  104–111, RIGHT/CONFIRM 114–117). e2e-блок `stage4-bando` запускается БЕЗ
  `--frames` и проверяет `SCENARIO name=stage4-bando frames=140`, достижение
  PAUSE, `MODAL_OPEN`/`MODAL_CLOSE`, возврат в MAIN.
- **A-004 (T-090):** `flight_osd_ok` для betaflight сужен до измеренного
  полётного диапазона `5..32` ячеек (в headless stage4/stage4-bando на кадрах
  60..140 с `fc_armed=1` наблюдалось 5, 9 и 17 ячеек; в финальной сводке
  кадра 140 — 9; boot-сплэш до взлёта — 101, исключён); cleanroom без
  изменений (`>20`, фактически 50–52). Каждое OSD-проверочное место логирует
  `osd_cells/osd_hash/osd_seq/osd_frames/osd`; в headless-e2e добавлены
  проверки `osd_frames>0`, `osd_seq>0`, `osd=1` и `osd_hash!=0` для stage4 и
  bando, в GL — `osd_seq>0`, `osd=1`.
- **A-006 (T-090):** актуальные счётчики: `mt_app_e2e` — **140 проверок**
  (cleanroom и betaflight), `mt_app_gl_smoke` — 29, `mt_app_smoke` — 54,
  `ui_layer_unit` — 542.
- **Проверки T-090:** cleanroom (`build-t090-clean`, GCC 16.2.0 MinGW,
  Release/Ninja) `ctest -LE slow -j4` — **53/53 PASS**; betaflight
  (`build-hr002-bf`, clang-cl+lld, Release) `ctest -LE "slow|level" -j4` —
  **59/59 PASS** (включая `mt_app_gl_smoke` 29 на GL: betaflight
  `osd_cells=17` в полёте, cleanroom `osd_cells=50`); гейты `check_deps`,
  `check_mojibake`, `check_flags`, `check_symbols` — OK на обеих сборках;
  `git diff --check` чисто. A-001/A-007 — см. `docs/handoff/ui_layer.md` §8.

---

## T-092 — управление полётом: дефолты cleanroom, PITCH, e2e PP4 (2026-12-19)

- `fc_cleanroom.c`: `kff` по умолчанию для roll/pitch = 0 (yaw 0.02); `kp/ki/kd` без изменений.
- PITCH в обеих сборках — как Betaflight/реальный пульт: высокий стик (вперёд) = нос вниз; в
  `fc_betaflight.c` инверсия PITCH убрана, в `fc_cleanroom.c` `sp[1]` отрицается. `mt_app.c` (HID/клавиатура/
  `rc_frame_to_fc`) не менялся; калибровочные подсказки HID — зона T-099.
- Betaflight: патч 0019 (yaw PID 20/20) удалён — штатные PID 4.5.1; корневая причина автоколебаний —
  отсутствие роторного демпфирования в `core_body` — исправлена в `cb_integrator.c` (ADR-039).
- E2E: добавлен `flight_control_e2e` (`tests/unit/test_flight_control_e2e.c`, 75 проверок в каждой
  сборке) — стики → желаемые по рейтам vs фактические угловые скорости/наклон; в `mt_app`-сценариях
  поведение не ломалось (см. `docs/handoff/fc_sitl.md` T-092, `docs/perf/fc_sitl.md`).

---

### T-093 (2026-12-19, HR-002-2b: периодический фриз)

- **Корень фриза:** `ui_hid_name_refresh()` (`src/ui/ui_calib.c`), вызываемая из
  `ui_update()` каждый кадр на всех экранах, раз в 2 с (`hid_name_next_tick =
  tick + 2u * MT_TICK_HZ`) делала синхронный `hid_enumerate()` →
  `SDL_hid_enumerate(0, 0)` + `SDL_GetJoysticks()` в главном потоке. Замер:
  ~210 мс на вызов на стенде без пульта (при реальном пульте/большем числе
  HID-устройств — до ~0.5 с), т.е. фриз каждые 2 с в cleanroom и betaflight,
  на любом экране; без пульта (keyboard fallback) старый код до вызова не
  доходил, поэтому smoke/headless его не видели.
- **Фикс:** кеш имени устройства на подключение (`hid_name_resolved`,
  `hid_name_backend` в `src/ui/ui_internal.h`): `hid_enumerate()` один раз при
  подключении (HIDAPI/SDL_JOYSTICK/REPLAY), сброс кеша только по
  `HID_EVT_ATTACHED`/`HID_EVT_DETACHED` или смене backend; без периодического
  таймера и без перечисления при transient failsafe; `ui_calibration_enter()`
  больше не сбрасывает таймер. `include/mt_api/*` не менялся.
- **Метрика/`--profile`:** `src/app/mt_app.c` — флаг `--profile`, сводка
  `mt_app: PROFILE frames=.. mean_ms=.. max_ms=.. stalls_50ms=.. stalls_100ms=..
  stalls_250ms=..` и до 10 `PROFILE_STALL` (>100 мс), headless и окно.
- **Регрессия:** `tests/unit/test_ui_layer.c` — `test_hid_name_not_periodic`
  (600 кадров ≈ 10 с: `hid_enumerate` ровно 1 раз на подключение; failsafe без
  перечисления; реальный reconnect — ещё 1); `test_device_name_display`
  обновлён на семантику reconnect; стаб `hid_get_status` сбрасывает
  `event_flags` как реальный API. `tests/tooling/test_mt_app.py` — headless
  `--profile` 600 кадров: `stalls_100ms<=1` (фактически 0), `stalls_250ms=0`.
- **Счётчики:** `ui_layer_unit` 545 проверок, `mt_app_smoke` 58,
  `mt_app_gl_smoke` 29, `mt_app_e2e` 140 (cleanroom и betaflight).
- **Замеры до/после** — `docs/perf/mt_app.md` §6: до фикса 6 спайков >100 мс за
  300 кадров (251 мс на старте + 209–213 мс каждые ~53–55 кадров ≈ 2 с); после
  фикса — только однократный 254 мс на первом кадре (первичное определение имени
  при подключении), периодических спайков 0 (обычный режим стенда —
  `stalls_100ms=0`, max 87.9 мс).
- **Проверки T-093:** cleanroom (`build-t093-clean`, GCC 16.2.0 MinGW,
  Release/Ninja) `ctest -LE slow -j4` — **53/53 PASS** (`mt_app_smoke` 58,
  `mt_app_gl_smoke` 29, `mt_app_e2e` 140, `ui_layer_unit` 545); betaflight
  (`build-t093-bf`, clang-cl 19.1.7 + lld-link, Release) `ctest -LE
  "slow|level" -j4` — **59/59 PASS** (те же 58/29/140/545); гейты cleanroom:
  `check_deps` OK (14), `check_mojibake` OK (641 файл, 128 бинарных),
  `check_flags` OK (30, gcc), `check_symbols --platform windows` OK (9
  библиотек, 63 101 инструкция); betaflight: `check_deps` OK, `check_flags` OK
  (140, clang-cl), `check_symbols --platform windows` OK (10 библиотек, 144 290
  инструкций), `check_mojibake` OK; `git diff --check` чисто.
- **Отклонения:** на стенде нет физического пульта (Radiomaster Pocket), поэтому
  «до» воспроизведено тем же путём `hid_enumerate()` с временно снятым
  early-return для keyboard backend (в коммит не вошло) и прямым замером пяти
  вызовов `hid_enumerate()` (211/209/212/210/210 мс); однократное первичное
  перечисление при подключении реального HIDAPI-устройства сохранено (так же
  было и до фикса; публичный API `platform_hid` не расширялся).

### T-095 (2026-12-20): OSD Betaflight полный 30×16, завершение

- `render_retro` (`src/render/rr_core.c`): `osd_rebuild_vbo()` рисует весь канвас 30×16/53×20 без 80 % safe-area crop — реальный Betaflight OSD (крайние строки/колонки) помещается полностью; cleanroom-раскладка в центре не менялась. Добавлены unit- и real-GL-проверки угловых ячеек (0,0) и (15,29).
- `camera`/`video_link`: multipath без временной фазы (geom-only), ghost offset ~3.46 px, порог motion blur 0.15 рад/с; `mtgen/meshbase.py`: вертикальные label-квады с v=0 на верхней кромке (BANDO/RING прямо), перегенерированы уровни/ассеты/эталоны.
- Проверки clang-cl 20.1.8: cleanroom preset `windows-clangcl-cleanroom` `ctest -LE slow -j4` — 55/55 PASS; betaflight preset `windows-clangcl` `ctest -LE "slow|level" -j4` — 61/61 PASS (включая `mt_app_gl_smoke`, `mt_app_e2e`); гейты `check_deps/check_flags/check_symbols/check_mojibake` OK; замеры ускорения — `docs/perf/render_retro.md` §28. `include/mt_api/*` не менялись.

### T-097 (2026-12-20): UI-ввод, курсор, двойной клик (HR-002-8h, PP2)

- `src/platform/mt_window_sdl.c/.h`: `mt_app_window_set_cursor(win, pointer)` (SDL3
  `SDL_SYSTEM_CURSOR_POINTER/DEFAULT`, ленивое создание/освобождение курсоров) — вызывается из
  `mt_app` по `ui_state.hover_id != 0`; исправлен `mt_app_window_poll`: на
  `SDL_EVENT_MOUSE_BUTTON_DOWN/UP` обновляется сохраняемая маска кнопок (`w->buttons`), на
  motion — из `e.motion.state`; клик без движения мыши больше не теряет `buttons`.
- `src/app/mt_app.c`: сценарий `--scenario dblclick` (клавиатурный вход MAIN→LEVELS + клики
  мышью по карточке уровня 1: одиночный выбор, затем двойной клик через 100 кадров);
  `app_apply_scenario_pointer` подаёт виртуальные координаты указателя; в оконном цикле —
  обновление курсора после кадра.
- `tests/tooling/test_mt_app.py`: e2e-блок `dblclick` (175 проверок в `mt_app_e2e` после
  синхронизации с main/T-094/T-096) проверяет старт полёта двойным кликом именно выбранного
  уровня 1 (`bando.mtlvl`), один `FLIGHT_START`, `ui_requests=1`.
- Проверки T-097: headless-nosdl clang-cl 20.1.8 — `ui_layer_unit` 647 PASS, `mt_app_e2e`
  175 PASS, `mt_app_smoke` PASS; SDL-ветка `mt_window_sdl.c` — синтаксическая компиляция
  clang-cl PASS; полный CI — на PR. Подробности — `docs/handoff/ui_layer.md` §9.

### T-094 (2026-12-20): коллизии препятствий (HR-002-2e) и рестарт R (HR-002-2g)

- **Корень 2e (подтверждено):** `mt_app` создавал `cp_world` только из `cp_desc` пресета —
  физический мир содержал бесконечную плоскость земли и НЕ получал геометрию уровня: секция
  `COLL` `.mtlvl` была доступна только рендеру и raycast'у спавна (`rr_level_*`). Поэтому дрон
  пролетал сквозь все коллайдеры уровня (в `src/app` не было ни одного `cb_world_add_obb/mesh`,
  а публичный `core_physics.h` не имел функции передачи геометрии). Дефект воспроизведён в
  детерминированном тесте: тело, отпущенное над стеной, падало сквозь неё до земли.
- **Фикс 2e:** `src/app/app_level_colliders.c/.h` читает `COLL` загруженного `.mtlvl`
  (`rr_level_internal.h`) и переносит статические OBB (`box`; для `convex` — локальный AABB по
  вершинам хвоста, чтобы центр/полуразмеры учитывали смещение локальных вершин) + материалы
  (`friction`/`restitution` из заголовка, дедупликация, до 32 пар) в `cp_world`; геометрия
  финализируется до первого тика. Расширение фасада — приватный `src/core/physics/cp_world_geom.h`
  (`cp_world_add_obb/set_materials/finalize_geometry`), без изменений `include/mt_api/*` и тика.
  `scene_rebind` вызывает перенос при каждом создании мира (старт/смена уровня/пресета) и пишет
  `COLLIDERS count=N` (race_ring 43, bando 204). CCD и дискретные контакты `core_body` не
  менялись (при 8 кГц и радиусе ≥0,055 м туннелирования нет; OBB/материалы уже поддерживались
  `cb_collide.c`). Детерминизм сохранён: добавление OBB детерминировано, `cb_hash` геометрию не
  хеширует, `det_*` goldens совпадают.
- **Корень 2g (подтверждено):** (1) в `ui_keys.c` R в FLIGHT при `flight_ticks > 3 с` вызывает
  `ui_open_modal(CONFIRM_RESTART)`, но FLIGHT не принимает модалки (`accepts_modal=0`) —
  запрос молча отклонялся, рестарт не происходил (работал только в первые 3 с); (2) в PAUSE
  `UI_KEY_RESTART` вообще не обрабатывается; (3) буквенные клавиши в `mt_window_sdl.c`
  маппились по `SDL_Keycode`, зависящему от раскладки (на RU физическая R даёт не `SDLK_R`).
- **Фикс 2g:** `src/app/mt_app.c` — `app_push_key` перехватывает R (press, без auto-repeat): в
  FLIGHT/PAUSE/OSD_MENU выполняет `app_reset_flight` и `RESTART quick=1`, из PAUSE возвращает
  во FLIGHT (`ui_go`), в открытой модалке `CONFIRM_RESTART` подтверждает её; `src/ui/**` не
  менялся. `src/platform/mt_window_sdl.c` — маппинг по физическому `SDL_Scancode` с fallback на
  `SDL_Keycode` (раскладка RU/EN не влияет на R/P/O/L/Q/E/W/A/S/D).
- **Регрессия:** `tests/unit/test_level_colliders.c` (ctest `level_colliders_test`, 29 проверок) —
  `app_level_colliders_apply` (43/204), посадка на верх `col_wall_n` race_ring (y≈50,085) и на
  convex `col_silo` bando (y≈24,085), контроль без коллайдеров (проваливается), детерминизм
  двух прогонов; `tests/tooling/test_mt_app.py` — новый сценарий `restart` (R после 3 с полёта
  и R в паузе → 2×`RESTART quick=1`, `pause→flight`) и проверки `COLLIDERS count=43/204`;
  `mt_app_e2e` — 150 проверок.
- **Проверки T-094 (локально, clang-cl 20.1.8 + lld-link, preset `windows-headless-nosdl`,
  `-DMT_ENABLE_SDL=OFF`):** `level_colliders_test` PASS (29); `mt_app_e2e` PASS (150),
  `mt_app_smoke` PASS (58); `core_body_unit`, `core_physics_unit`, `flight_control_e2e`,
  `det_hover/step/terminal/crash`, `det_hover_fc` PASS; `check_deps` OK (14), `check_mojibake` OK
  (645), `check_flags` OK (30, clang-cl), `check_symbols` OK (8 библиотек, 67 035 инструкций);
  SDL-ветка `mt_window_sdl.c` проверена синтаксически clang-cl `/Zs` с заголовками SDL3
  (`/W4 /WX`). Полный `ctest`/SDL-сборка/Betaflight — на CI PR.
- **Отклонения:** trimesh-коллайдеры (`COLL.type=2`) в текущих уровнях отсутствуют и
  пропускаются; для `convex` используется ограничивающий OBB (в уровнях один convex — silo);
  R в FLIGHT теперь всегда быстрый рестарт без модалки подтверждения (модалка остаётся в
  PAUSE-меню и подтверждается R/Enter); бут-оверлей после R не перезапускается; `include/mt_api/*`
  не менялись.

### T-096 (2026-12-20, HR-002-2c, Q3): вариант C — постоянный SNR с ручным изменением в полёте

- **Модель.** `src/app/video_link.c/.h`: в `mt_vl_config` добавлены `snr_fixed` и
  `snr_fixed_db`; `mt_vl_config_default()` включает вариант C по умолчанию
  (`snr_fixed=1`, `snr_fixed_db=40 дБ`). Диапазон — `-10..60 дБ`
  (`MT_VL_SNR_FIXED_MIN_DB/MAX_DB`), шаг ручной регулировки — `1 дБ`
  (`MT_VL_SNR_FIXED_STEP_DB`). `mt_vl_config_apply_preset()` эти поля не меняет.
- **Поведение в режиме `snr_fixed=1`.** `vl_eval_link_core()` вызывает
  `mt_link_eval()` без occlusion-колбэка (лучи `rr_level_raycast` не трассируются,
  `ray_calls=0`) и переопределяет радиолинк: `snr_db=snr_fixed_db`,
  `rx_power_dbm=noise_dbm+snr_db`, `obstruction=0`, `fresnel_clearance=1`,
  `pol_cos=1`, `pol_loss_db=0`, `fade_db=0`, `flags=MT_LINKF_LOS`
  (+`MT_LINKF_OVER_RANGE` только если ручной SNR ниже `snr_usable_db`). Поэтому
  бетон/окклюзия/дистанция/поляризация/multipath не дают провалов и шума; при
  40 дБ аналог чистый (`noise/snow/chroma/ringing/ghost/sync = 0`,
  `saturation=1`, без `MT_POSTF_FREEZE`). Физическая модель `mt_link_eval`
  сохранена как opt-in `snr_fixed=0` (тесты физики явно выставляют его).
- **Ручное управление.** API `mt_vl_set_fixed_snr(cfg, snr_db)` и
  `mt_vl_adjust_fixed_snr(cfg, delta_db)` (clamp в диапазон, включение
  `snr_fixed`, нечисловые значения санитизируются). В приложении:
  - клавиши в полёте: `[` или `-` — SNR −1 дБ, `]` или `=` — SNR +1 дБ
    (`MT_APP_KEY_SNR_DOWN/UP` в `src/platform/mt_window_sdl.h/.c`,
    `map_sdl_scancode`/`map_sdl_key`; обрабатываются в `app_push_key` до
    `ui_layer`, UI не затрагивается);
  - CLI `--snr <dB>` — стартовое значение (`-10..60`, вне диапазона/не число →
    exit 1 `MT-E-ARG`), применяется в `scene_rebind` при выборе/старте;
    ручное значение переживает рестарт полёта (`app_reset_flight` не сбрасывает
    `vl_cfg`), при смене пресета/старте заново берётся `--snr`/дефолт 40 дБ;
  - лог каждого изменения: `mt_app: SNR_MANUAL snr_db=.. fixed=1 screen=..
    repeat=..`; в сводке `mt_app: OK` добавлены `snr_fixed=`, `snr_set_db=`,
    `snr_manual=` рядом с фактическим `snr_db=`.
- **Сценарий/тесты.** Новый детерминированный сценарий `--scenario snr`
  (100 кадров по умолчанию): старт полёта как в stage4, затем −1 дБ (кадр 50),
  −1 дБ (54), +1 дБ (70) → 40→38→39 дБ в полёте. Обновлены тесты:
  `test_video_link.c` (`test_fixed_snr_variant_c`: дефолты/clamp/adjust;
  race_ring blocked/clear/far/time → ровно 40 дБ, `ray_calls=0`, чистый флаг
  LOS, физика при `snr_fixed=0` даёт провал ≥20 дБ; `mt_vl_update` в бетоне —
  чистый аналог; ручные 25/35/−2 дБ и реакция аналога; детерминизм ×2 с
  ручными изменениями; bando 40 дБ/0 лучей), `test_mt_app.py` (headless:
  `snr_fixed=1/snr_db=40.00`, ошибки `--snr 999`/`abc`; e2e stage4/bando 40 дБ,
  сценарий `snr` с 3 `SNR_MANUAL` в полёте и итогом 39.00, CLI `--snr 25`).
- **Счётчики/проверки (Windows clang-cl 20.1.8, `windows-headless-nosdl`,
  `build/windows-headless-nosdl`, configure 0.5–1.3 с; после синхронизации с
  main/T-094):** `video_link_unit` — **285 проверок**, `mt_app_smoke` — **63**,
  `mt_app_e2e` — **164** (включая T-094 `restart`/`COLLIDERS`), `level_colliders_test`
  — 29; целевой `ctest -R "^(video_link_unit|mt_app_smoke|mt_app_e2e|level_colliders_test)$"`
  — **4/4 PASS**; `check_deps` OK (14), `check_mojibake` OK (653 файла,
  128 бинарных), `check_flags` OK (30, clang-cl), `check_symbols --platform
  windows` OK (8 библиотек, 67 141 инструкция, `video_link` 1936),
  `git diff --check` чисто. Полная SDL/Betaflight-сборка локально не
  запускалась (правило T-107/T-108) — проверяется CI на PR.
- **Отклонения/ограничения:** вариант C временный по решению PO (Q3);
  физическая модель остаётся доступной через `snr_fixed=0`; визуальная
  индикация текущего SNR в HUD не добавлялась (только лог/сводка и клавиши —
  чтобы не конфликтовать с T-097); при ручном SNR < 15 дБ аналог показывает
  шум/снег как раньше (это ручной тест, не провал от бетона); реальный GL/
  ручной прогон клавиш в окне не выполнялся (headless/e2e + GL в CI).

### T-117 (2026-12-20): режим окна и внутренний масштаб независимо от пресетов

- **CLI (`mt_app`).** Добавлены независимые от пресетов опции:
  - `--window-mode window|borderless|fullscreen` (по умолчанию `window`;
    синонимы: `windowed` → `window`, `full` → `fullscreen`); неверное значение
    или пропуск аргумента → exit 1 `MT-E-ARG`;
  - `--internal-scale <25..200>` — внутренний масштаб RT в процентах (по
    умолчанию `100`, прежнее поведение); вне диапазона/не число → exit 1
    `MT-E-ARG`; значение передаётся в `rr_config.internal_scale_pct`
    (`rr_init`, `include/mt_api/*` не менялся);
  - `--width/--height/--vsync` остаются независимыми; окно/разрешение не
    привязаны к пресетам.
  - `usage()` и `--help` обновлены.
  - **SSAA/True:** `--internal-scale 125` даёт внутренний RT 1.25× при native
    выводе (1920×1080 → 2400×1350) и линейный downscale в `post_grade`; в
    `rr_core` `quality=HIGH` по умолчанию тоже 125 %, но `mt_app` всегда
    передаёт явный `internal_scale_pct`. T-114/пресет True должен задавать
    `internal_scale_pct=125` (через CLI или будущий конфиг настроек) — окно и
    разрешение при этом остаются независимыми.
  - В сводке `mt_app: OK` добавлены `window_mode=` и `internal_scale_pct=`;
    в `mt_app: PROFILE` — `window_mode=.. internal_scale_pct=..` (T-122 может
    фиксировать режим/масштаб в логах); в оконном запуске печатается
    `mt_app: WINDOW mode=<режим> requested=WxH drawable=WxH`.
- **Платформа (`src/platform/mt_window_sdl.c/.h`).**
  - `mt_app_window_mode` (`WINDOW/BORDERLESS/FULLSCREEN`),
    `mt_app_window_mode_name`, `mt_app_window_mode_parse`,
    `mt_app_window_create_ex(title, w, h, mode, out)`; прежний
    `mt_app_window_create` сохранён как обёртка с `MT_APP_WINDOW_WINDOW`.
    Stub-ветка без SDL возвращает `MT_ERR_CONFIG` для окна (имя/разбор режима
    доступны и без SDL).
  - `window` — прежние флаги `SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE`.
  - `borderless` — `SDL_WINDOW_OPENGL | SDL_WINDOW_BORDERLESS`, перед
    созданием выставляется подсказка `SDL_BORDERLESS_WINDOWED_STYLE=0`
    (иначе SDL3 добавляет `WS_CAPTION/WS_SYSMENU` — оконный DWM-стиль);
    окно центрируется на мониторе, чей рабочий режим совпадает с запросом,
    иначе на основном; drawable на HiDPI подгоняется под запрошенные пиксели
    (`SDL_SetWindowSize`/`SDL_SyncWindow`, до 2 попыток).
  - `fullscreen` — скрытое окно позиционируется на выбранном мониторе: если
    запрошенный размер совпадает с рабочим режимом монитора — desktop-
    fullscreen без смены режима (`SDL_SetWindowFullscreenMode(NULL)` +
    `SDL_SetWindowFullscreen(true)`); если совпадает с отдельным fullscreen-
    режимом монитора — используется он; иначе — desktop-fullscreen основного
    монитора (drawable = разрешение рабочего стола, приложение адаптируется
    по фактическому drawable). Мультимонитор: выбор монитора по совпадению
    размера, иначе основной.
  - События `focus_lost/focus_gained`, `resize`, `minimized/restored`,
    клавиатура/указатель/курсор и маппинг HID/UI не менялись; alt-tab из
    fullscreen обрабатывается существующими событиями SDL (фокус/сворачивание).
- **Тесты.** `tests/tooling/test_mt_app.py`: headless — дефолт
  `window_mode=window internal_scale_pct=100`, `borderless/30`, `full/125`,
  `windowed/25`, отражение в `--profile` и сводке, независимость
  `--width/--height`, ошибки `MT-E-ARG` для `--window-mode bogus`,
  `--internal-scale 24/201/abc` (итого **80** проверок); GL — borderless
  `drawable=320x180` точно по запросу, fullscreen `WINDOW mode=fullscreen`,
  SSAA `internal_scale_pct=125` (итого **41** проверка); e2e — без изменений
  (**175** проверок).
- **Проверки T-117 (локально, Windows, 9600 GT, GCC 16.2.0 MinGW,
  Release/Ninja, отдельные build-каталоги вне репозитория):**
  - SDL3-сборка (`MT_ENABLE_SDL=ON`): configure/build PASS; ctest
    `mt_app_smoke` PASS (80), `mt_app_gl_smoke` PASS (41, реальный GL на
    9600 GT), `mt_app_e2e` PASS (175);
  - headless без SDL (`MT_ENABLE_SDL=OFF`): build PASS; `mt_app_smoke` PASS
    (80), `mt_app_e2e` PASS (175), `mt_app_gl_smoke` SKIP 77 (ожидаемо);
  - `check_deps` OK (14 модулей), `check_flags` OK (30, gcc, обе сборки),
    `check_symbols --platform windows` OK (9 библиотек, 63 368 инструкций,
    обе сборки), `check_mojibake` OK (659 файлов, 140 бинарных),
    `git diff --check` чисто; синтаксическая проверка clang-cl 23.1.3
    `/Zs /W4 /WX /std:c17` для `mt_window_sdl.c` и `mt_app.c` PASS.
  - Локальные замеры 9600 GT 1920×1080 (`--scenario snr --frames 200 --vsync 0
    --no-save --profile`, race_ring/5"): см. `docs/perf/mt_app.md` §8; логи в
    temp (в репозиторий не входят).
- **Отклонения/ограничения T-117:** на текущей ветке (без оптимизаций
  T-115/T-116/T-118) borderless/fullscreen на 1920×1080 не дали ускорения
  относительно окна (mean 42,0–42,3 мс против 39,2 мс на 25 %); снижение
  present-налога нужно перепроверить в T-122 на оптимизированном рендере.
  Автотесты подтверждают создание режимов, точный drawable borderless и
  прохождение кадра; ручной alt-tab/мультимонитор в ctest не автоматизированы
  (проверены кодом и локальным запуском на одном мониторе 1920×1080).
  Headless принимает `--window-mode` как конфигурацию (валидация и сводка),
  окно в headless не создаётся.

### T-116 (2026-12-20): visibility prep в CLI `mt_app`

- Добавлены независимые от пресетов опции:
  `--visibility off|contrast|presharp|contrast_presharp` (по умолчанию `off` — поведение не
  меняется), `--visibility-strength <0..2>` (сила для выбранного режима; для combo задаёт обе
  силы, дефолт combo contrast 1.5 / presharp 1.0), а также раздельные
  `--visibility-contrast-strength <0..2>` и `--visibility-presharp-strength <0..2>`
  (переопределяют `--visibility-strength`). Неверные значения/пропуск аргумента → exit 1
  `MT-E-ARG`; `usage()`/`--help` обновлены.
- Значения применяются через внутренний `rr__core_visibility_controls_set` после `rr_init`
  (в `--headless` не применяются к GL, но валидируются и отражаются в сводке). Prep эффективен
  только при `--internal-scale 25..99` и включённом `post_optics`; на 100%/SSAA — no-op.
  Опции работают вместе с `--window-mode`/`--internal-scale` T-117.
- Сводка `mt_app: OK`: `visibility=`, `visibility_strength=`,
  `visibility_contrast_strength=`, `visibility_presharp_strength=`. В `mt_app: PROFILE` добавлены
  `visibility=`, `visibility_strength=`, а также `median_ms=` и `p95_ms=` (перцентили интервалов
  кадров по выборке до 8192 значений; используется T-122).
- Тесты `tests/tooling/test_mt_app.py`: headless — дефолт off/0.000/1.500/1.000, combo с
  `--window-mode borderless --internal-scale 30`, contrast с `--visibility-strength 1.2`,
  presharp с раздельными силами, off, ошибки `MT-E-ARG` для неизвестного режима и сил
  2.1/-0.1/abc/3/abc (итого **104** проверки PASS); GL — прогон borderless/25% с combo
  (`visibility=contrast_presharp`, `visibility_strength=1.500`) PASS; e2e — **175** PASS.
- Локальные замеры 9600 GT 1920×1080 и таблицы — `docs/perf/render_retro.md` §30.

### T-098 (2026-12-20): применение и персистентность «Графика»/окно/OSD/HUD/VTX

- **settings_ui.json (аддитивное расширение, `format_version` остался 1):**
  добавлены объекты `"graphics"` (`resolution`/`resolution_idx`, `window_mode`,
  `quality`, `internal_scale_pct`, `vsync`, `hud`, `osd`, `osd_mode`,
  `scanlines`, `crt`, `camera_profile`) и `"drone"` (`vtx_power_dbm`,
  `vtx_power_override`); старые поля `ui_settings` не изменялись; `settings_graphics.json`
  не создаётся (зона T-114). `app_settings_load` (`setup_ui`) читает и применяет
  их до создания окна/`rr_init`.
- **Порядок применения:** явные CLI-опции (`--width/--height`, `--vsync`,
  `--window-mode`, `--internal-scale`) имеют приоритет; иначе разрешение/
  режим окна/VSync/качество/масштаб берутся из `settings_ui.json` до
  `mt_app_window_create_ex` и `rr_init` (`rr_config.quality`,
  `internal_scale_pct`). Разрешение и режим окна применяются при следующем
  запуске (в текущем сеансе сохраняются и показываются в сводке).
- **Live-применение (без перезапуска):** смена режима стиков (ремап осей в
  `sim_step_tick`: Mode1 pitch↔throttle, Mode3 roll↔yaw+pitch↔throttle,
  Mode4 roll↔yaw); качество — `rr_set_quality` + `feature_mask`
  `mt_post_feature_mask`; VSync — `mt_app_gl_set_vsync`; HUD/OSD/OSD-режим и
  FPS — флаги UI/`fd->osd`/`RR_FLAG_OSD_READABLE`; прозрачность OSD —
  `rr_osd_set_palette` (масштаб альфы от значения 80 % по умолчанию, при 80 %
  палитра бит-в-бит прежняя); мощность VTX — `vl_cfg.link.tx_power_dbm`
  (доходит до `mt_vl_update`, отражается в сводке `vtx_power_dbm`).
- **Betaflight PID/рейты (Q13):** в bf-сборке (`MT_FC_BACKEND_BETAFLIGHT`)
  в `fcfg` включается `msp.enabled=1` (иначе `fc_msp_rx` отбрасывает запросы и
  `bf_pid_valid=0`); после `scene_rebind`/`app_reset_flight` асинхронно шлются MSP_PID (112) и
  MSP_RC_TUNING (111) через `fc_msp_rx`; ответы парсятся из `fc_msp_poll`
  без дополнительных тиков FC (MSP исключён из `fc_state_hash`, хеш не меняется), попадают в
  `ui_drone_info` (read-only строка «PID и рейты») и в лог `BF_PID`/сводку
  (`bf_pid_valid`, `bf_pid`, `bf_rates`). Cleanroom: `bf_pid_valid=0`, строка
  остаётся post-MVP.
- **Сценарий и тесты:** добавлен headless-сценарий `settings-gfx` (150
  кадров: FPS/индикаторы → разрешение/окно/качество/VSync/HUD/OSD/режим
  OSD/скан-линии/CRT → мощность VTX → сохранение). `test_mt_app.py`: дефолты
  `gfx_*`/VTX из пресета 5" (27 dBm), сохранение/загрузка/приоритет CLI,
  VTX 3" (23 dBm) из пресета, OSD/HUD off из файла (`osd_visible=0`),
  реальный эффект Mode 1 (`rc_thr_us` меняется 1256→1500), условная проверка
  BF PID для betaflight-бэкенда. После merge с main (T-099/T-100/T-101):
  Headless: **107 проверок PASS**, `mt_app_e2e` — **324 проверки PASS** (cleanroom и
  betaflight; `--mode headless`/`--mode e2e`), полный `ctest -LE "slow|level"` —
  **53/53 PASS** cleanroom и **61/61 PASS** betaflight (`mt_app_gl_smoke` SKIP 77 без SDL);
  BF PID-проверка подтверждена локально (`bf_pid_valid=1`, `45/80/40,47/84/46,45/80/0`).
- **Ограничения:** реальный GL/окно локально не запускались (SDL-сборка не проверялась);
  betaflight-сборка проверена headless (Windows clang-cl, `MT_ENABLE_SDL=OFF`); скан-линии/CRT
  только сохраняются (подключение post — T-114/T-115); профиль камеры disabled (Q7).
### T-100 (2026-12-20, HR-002-8j1–8j4): сценарий `bindings` и сохранение диапазонов

- `src/app/mt_app.c`: новый детерминированный сценарий `--scenario bindings` (160 кадров):
  MAIN→SETTINGS→INPUT→BINDINGS, выбор FREE AUX, старт автоопределения; синтетическая raw-инъекция
  в `app_inject_frame_hid` подаёт AUX2 `high→low` на кадре 72 (нисходящий фронт игнорируется) и
  AUX4 `low→high` на кадре 80 (привязка FREE AUX); далее `←/→`/`Q/E` правят МИН/МАКС (1700→1750,
  MAX 2100→2075), `Esc` возвращает в настройки/меню; HID-профиль сохраняется (`HID_PROFILE_SAVED`).
- UI-часть (алгоритм фронта +15 %, «Отмена» в конфликте, AUX1–AUX12 со скроллом и белой
  полоской, редактор МИН/МАКС, синхронизация `hid_profile.switches`) — `src/ui/*`,
  `tests/unit/test_ui_layer.c`; подробно `docs/handoff/ui_layer.md` §10.
- `tests/tooling/test_mt_app.py`: e2e-блок `bindings` проверяет экраны, сохранение профиля,
  `free_aux` (`aux_channel=3`, `source=axis/index=7`, `threshold_milli [364, 955]`) и перезагрузку
  `--hid-profile`; после merge с T-101 (hot-plug) `mt_app_e2e` — 226 проверок PASS (cleanroom,
  Windows GCC + SDL3-сборка).
- Совместимость с T-101: в `mt_app.c` сохранены оба сценария (`bindings` и `hotplug`), общий
  enum/usage/parse и обе ветки `app_apply_scenario_keys`; синтетическая инъекция T-100 работает
  при `hid_synthetic` (headless-сценарии), hot-plug выбор устройства T-101 не затронут.
- Ограничение: физический пульт в среде отсутствует; проверка синтетическая/виртуальная.

### T-102 (2026-12-20, HR-002-PP5, Q9): горячее подключение Betaflight Configurator

- **Мост (`src/app/app_bf_bridge.c/.h`).** В betaflight-сборке (`MT_FC_BACKEND=betaflight`)
  поднимает/останавливает слушающий TCP-сервер `127.0.0.1:5761` (порт по умолчанию,
  `--bf-bridge-port <0..65535>`, 0 — эфемерный) и пробрасывает MSP/CLI Configurator 10.x
  (`tcp://127.0.0.1:5761`) в **живой** `fc_ctx` приложения через `fc_msp_rx()`/`fc_msp_poll()`
  (MSP включается в `scene_rebind`: `fcfg.msp.enabled=1`, `tx_ring=32768`). Транспорт и
  сессионный слой — существующие `fc_bridge_transport`/`fc_bridge_io` (T-019); в
  `fc_bridge_io` добавлен конструктор на колбэках `fc_bridge_io_create_cb` (legacy
  `fc_bridge_io_create` сохранён для `fc_e2e_bridge`/теста). В cleanroom/stub-сборке мост
  недоступен (`available=0`, `start` → ошибка unavailable), сетевые зависимости не линкуются.
- **Обработка ошибок/краёв.** Повторный `start` → «уже запущен» (-2, без смены состояния);
  занятый порт → `APP_BF_BRIDGE_ERR_PORT_BUSY` (`BF_BRIDGE_ERROR reason=port_busy`), UI
  показывает «ПОРТ ЗАНЯТ»; сбой транспорта закрывает мост и переводит в состояние error;
  клиент disconnect/reconnect (`BF_BRIDGE_CLIENT connected=1/0`); CLI `save`/MSP reboot
  (`FC_STATUS_REBOOT_REQUIRED`) → `BF_BRIDGE_REBOOT`, `app_reset_flight`, сброс VCP/очередей
  (`app_bf_bridge_on_fc_reset`); выход из приложения останавливает мост (`destroy` в `done`).
  В `fc_bridge_transport.c` на Windows `SO_REUSEADDR` заменён на `SO_EXCLUSIVEADDRUSE`
  (иначе второй сокет занимал занятый порт без ошибки; перезапуск после close проверен).
- **UI «Дрон/VTX» (приватный канал, `include/mt_api/ui_layer.h` не менялся).** На вкладке
  DRONE добавлена строка 8 «Betaflight Configurator» (action «ПОДКЛЮЧИТЬ»/«ОТКЛЮЧИТЬ»;
  в cleanroom — disabled «ТОЛЬКО BETAFLIGHT»). Состояние/уведомление передаются через
  `src/ui/ui_ext.h` (`ui_bf_bridge_set_state`): под заметкой вкладки рисуется блок статуса
  (ожидание/отключено/ошибка + `127.0.0.1:<port>`) и тост на `UI_TOAST_TICKS` (3 с)
  «МОСТ ЗАПУЩЕН/ОСТАНОВЛЕН/ОШИБКА: ПОРТ ЗАНЯТ/НЕДОСТУПНО…». Нажатие эмитит
  `UI_EVT_VALUE_CHANGED` с id `0x1308` (без новых `UI_REQ_*` и без участия `ui_state_hash`).
- **Сценарий/CLI.** `--scenario bf-bridge` (180 кадров, по умолчанию): MAIN → SETTINGS →
  3×TAB_NEXT (DRONE) → 8×DOWN (строка 8) → CONFIRM (старт, кадр 46) → CONFIRM (стоп, кадр 160);
  в headless при активном мосте темп кадров реальный 60 Гц (клиент успевает подключиться).
  Сводка `mt_app: OK`: `bf_bridge=<state> bf_bridge_port= bf_bridge_starts= bf_bridge_stops=
  bf_bridge_errors= bf_bridge_clients=`.
- **Тесты.** `tests/unit/test_app_bf_bridge.c` (`app_bf_bridge_test`: betaflight — реальный
  loopback TCP: MSP_API_VERSION 1.46 / MSP_FC_VARIANT BTFL, частичные кадры,
  disconnect/reconnect, сброс VCP, stop/start, порт занят и повторный запуск, destroy при
  активном мосте — **51** проверка; cleanroom — unavailable — **15**).
  `tests/unit/test_ui_layer.c` — `test_t102_bf_bridge_ui` (строка/статус/тосты/событие 0x1308,
  `ui_layer_unit` — **689**). `tests/tooling/test_mt_app.py` — e2e-блок `bf-bridge`:
  cleanroom (`bf_bridge=unavailable`, нет старта) и betaflight (TCP-клиент к живому SITL через
  кнопку UI, остановка закрывает сокет; занятый порт → `port_busy`), CLI-ошибки
  `--bf-bridge-port`; e2e — **182** (cleanroom) / **194** (betaflight).
- **Проверки (Windows x64, clang-cl 20.1.8 + lld-link, headless `MT_ENABLE_SDL=OFF`,
  `<my build>` = `C:\Users\Kot\AppData\Local\Temp\gigatool\build-T-102`):**
  cleanroom `ctest -LE "slow|level" -j4` — **54/54 PASS** (`mt_app_gl_smoke` SKIP; новые тесты
  включены); betaflight `ctest -LE "slow|level" -j4` — **62/62 PASS** (`mt_app_gl_smoke` SKIP);
  `check_deps` OK (14), `check_flags` OK (140, clang-cl), `check_symbols --platform windows` OK
  (10 библиотек, 147 708 инструкций), `check_mojibake` OK (660 файлов, 140 бинарных),
  `git diff --check` чисто; `clang-format --dry-run --Werror` — новые файлы и изменённые
  `ui_*`/`mt_app.c`/`test_ui_layer.c`/`fc_bridge_io.c/.h` чистые (в `fc_bridge_transport.c`
  сохранён исторический стиль T-019, правка 8 строк без полного переформатирования).
- **Отклонения/ограничения.** Реальный GUI Betaflight Configurator 10.x и окно SDL локально не
  запускались (проверено loopback TCP/MSP-клиентом и headless-сценарием UI; GL-сборка/CI — на
  PR). `UI_BF_*`/`ui_ext.h` — приватный интерфейс внутри `src/`; публичный контракт
  `include/mt_api/*` не менялся. Строка DRONE добавлена в конец списка (row 8), чтобы не
  пересекаться с T-098 (VTX/антенна/частота/масса), меняющим строки 0–7.
- **Merge main (T-098…T-101, 2026-12-20) и исправление CI PR #115.** Конфликты разрешены с
  сохранением всех наборов изменений: T-101 hot-plug/HID-устройство (`app_hid_device`,
  `hid_hotplug*` в сводке), T-100 привязки (`bindings`), T-099 калибровка (`calreset`,
  per-axis строки вкладки «Ввод»), T-098 графика/«Дрон‑VTX» (`settings-gfx`, VTX power, PID/рейты
  из BF, `app_bf_poll_info`). В `mt_app.c` в одном кадре вызываются `app_bf_bridge_poll` и
  `app_bf_poll_info`; `scene_rebind` сохраняет `fcfg.msp.enabled=1` (T-098) и `tx_ring=32768`
  (T-102); в `ui_core.c` строки вкладок `{7,10,19,9,6,7}` (DRONE: 8 строк T-098 + строка 8
  BF Configurator). Причина падения Linux/BF-desktop CI (`-Werror=unused-but-set-variable`) —
  неиспользуемая переменная `line` в `ui_s2_draw_bf_status` удалена. После merge: betaflight
  `ctest -LE "slow|level" -j4` — **62/62 PASS** (GL smoke SKIP); `ui_layer_unit` — **897**;
  `mt_app_e2e` — **343**; `app_bf_bridge_test` — **51** (bf) / **15** (cleanroom);
  `check_deps`/`check_flags`/`check_symbols`/`check_mojibake` OK; `git diff --check` чисто.

### T-128 (2026-12-20): согласование RC-центра и газа между сборками

- `src/app/mt_sim_fc.c/.h` не менялись: замороженный `fc_config` не имеет полей под общий
  профиль, поэтому профиль T-128 живёт в приватном `src/fc_sitl/bf_host/fc_rc_parity.h`
  и применяется внутри обеих сборок FC. Код приложения (CLI/сценарии/UI) не тронут.
- Практическое следствие для приложения: рабочая точка газа сместилась — старый cleanroom
  `(us−1000)/1000` заменён на BF-карту `0.070 + 0.930*(us−1050)/950` (idle 0.070 вместо 0.05).
  Демо-значение `T_HOVER` в `mt_app` по-прежнему 1256/1242 мкс и остаётся валидным как
  «restart/hover»; точная настройка газа и подсказок — T-134/T-129 (выполнено в T-134:
  единый `MT_SIM_FC_HOVER_THROTTLE_US=1242`; 1234/1235 мкс — результат hover-hold parity
  `test_flight_control_parity`, не дефолт приложения; подсказки/калибровка — T-144).
- `mt_app_e2e` и `mt_app_smoke` в обеих сборках прошли без изменений (cleanroom 53 теста,
  betaflight в headless-конфигурации); OSD cleanroom продолжает показывать процент стика
  0..100%, как Betaflight (проверки `THR 0%`/`THR 50%` в `fc_sitl_unit` сохранены).
- Предупреждение/индикация ненулевого центра в UI перенесены в T-144 (выделено из T-134;
  зона `src/ui`, `src/app/mt_app.c`); в T-128 подготовлен примитив
  `fc_parity_center_nonzero()` и тесты центров ±2/5/10 мкс.
- Golden `det_hover_fc`/`det_hover_bf` перегенерированы после одобрения оркестратора по
  процедуре `docs/perf/mt_sim.md`: финальные хеши `0x2460f92da3643505` / `0x3f88c1548340c81e`,
  SHA-256 реплеев/эталонов и доказательства детерминизма — `docs/handoff/fc_sitl.md`, раздел
  T-128; полный `ctest` обеих сборок зелёный (55/55 и 64/64).
- Открытый вопрос: полный ADR-040/T-129 (дефолтный профиль BF: рейты/PID/фильтры/тримы);
  после его внедрения или изменений T-126 возможна согласованная перегенерация golden.
### T-114 (2026-12-20): 7 пресетов графики, Custom и `settings_graphics.json`

- **Новый модуль `src/app/app_graphics.c/.h`.** Отдельный версионируемый
  `settings_graphics.json` рядом с `settings_ui.json` (имя `APP_GRAPHICS_FILE`,
  путь — sibling через `sibling_calibration_path`). Схема:
  `$schema="urn:fuckpv:schema:settings_graphics:v1"`, `format_version: 1`,
  `preset` (`performance|competitive|balanced|quality|high|ultra|true|custom`),
  `base_preset`, `settings` — полный снимок (`internal_scale_pct`, `quality`,
  `post_enabled`, `post_optics/post_vtx/post_grade`, `fx_agc/crt/vignette/dither/
  saturation/ca`, `visibility_mode` + `visibility_contrast_strength`/
  `visibility_presharp_strength`, `osd`, `hud`, `osd_mode`, `hud_scale_pct`,
  `osd_alpha_pct`, `camera_profile`, `resolution`, `resolution_idx`,
  `window_mode`, `vsync`). Запись атомарная (temp + rename).
- **Валидация/миграция.** Неизвестные поля игнорируются, отсутствующие берутся
  из пресета/дефолта, числа клампятся (масштаб 25–200, strength 0–2, перечисления
  проверяются). Битый файл → Performance-дефолты в памяти + `GFX_WARN_LOAD`,
  файл **не** перезаписывается; отсутствующий → дефолты + `first_run=1` +
  предупреждение. `preset != custom` при несовпадении значений → Custom.
  Одноразовая миграция из `settings_ui.json` (секция `graphics`, top-level
  `hud_scale_pct`/`osd_alpha_pct`): старые post all passes/effects, visibility
  off, `scanlines/crt` → `fx_crt` + quality HIGH; результат сохраняется в
  `settings_graphics.json`. `app_graphics_detect_gpu_tier` — эвристика по
  `GL_VENDOR/GL_RENDERER` (9600 GT/8600/HD4000/Radeon HD4–6 → weak; RTX/GTX/RX7/
  Arc → modern; иначе unknown), без блокировки выбора.
- **`app_settings.c/.h`.** `settings_ui.json` хранит только UI/язык/единицы/
  доступность (flicker reduce/flashes) и `drone.vtx_power_*`; графические/OSD/HUD/
  камерные поля и `hud_scale_pct`/`osd_alpha_pct` туда не пишутся (legacy-поля
  отфильтровываются, дублирование запрещено). Добавлены поля состояния
  `graphics_path/graphics_warn/graphics_loaded/migrated/corrupt/first_run/saves`,
  `a11y_flicker_reduce/a11y_flashes`; `app_settings_save` пишет оба файла,
  ошибка записи графики возвращает ошибку сохранения.
- **`mt_app.c`.** Карта пресетов: Performance (25 %, passes optics+grade = 5,
  effects 0, visibility contrast_presharp 1.5/1.0, дефолт первого запуска),
  Competitive (30 %, passes 7, effects 5 AGC+VIGNETTE), Balanced (35 %, effects 29),
  Quality (40 %, effects 29), High (50 %, quality HIGH, effects 61, warning),
  Ultra (100 %, quality HIGH, effects 63, visibility off, warning), True (125 %
  SSAA, quality HIGH, effects 63, visibility off, warning); окно/разрешение/VSync
  отвязаны от пресетов (не перезаписываются при выборе пресета, не входят в
  сравнение Custom); любая тонкая настройка → Custom, сброс к пресету и системный
  сброс возвращают значения пресета. Применение: `rr__core_graphics_apply`
  (quality + internal_scale атомарно), post passes/effects через
  `rr__post_controls`, visibility, OSD/HUD/alpha/камера/VSync, HUD scale через UI,
  VTX; CLI `--window-mode/--internal-scale/--width/--height/--vsync` имеют
  приоритет. Окно/разрешение применяются при создании окна/следующем запуске;
  масштаб/качество/пост/visibility/OSD/HUD/alpha/камера — на лету. Логи:
  `GFX_LOAD`, `GFX_WARN_LOAD`, `GFX_APPLIED reason=init|ui|gl`, `GFX_SAVED`,
  `GFX_NOTE`, `GFX_FIRST_RUN`, `GFX_TIP`, `GFX_CUSTOM`, `GFX_WARNING ... manual=1`
  (High/Ultra/True); в сводке `mt_app: OK` добавлены `gfx_preset/base/custom/
  scale/post/passes/effects/visibility/vis_contrast/vis_presharp/hud_scale/
  osd_alpha/camera/camera_hfov/gpu_tier/first_run/loaded/migrated/corrupt/saves`.
- **Сценарии.** `settings` (70 кадров) сохраняет оба файла; `settings-gfx`
  (160 кадров) — Competitive, правка масштаба → Custom, окно/разрешение/VSync,
  OSD/HUD/режим OSD/HUD scale/alpha, сохранение; `gfx-presets` (100 кадров) —
  Competitive → Custom → сброс → Balanced → Quality → High → Ultra → Custom
  (base Ultra), предупреждения и сохранение.
- **Тесты.** Новый `tests/unit/test_app_graphics.c` (`app_graphics_unit` — **181**
  проверка: сериализация/парсинг/валидация/клампы/битый файл без перезаписи/
  миграция/Custom/7 пресетов/GPU tier). `tests/unit/test_rr_core.c` — **1884**
  проверки (добавлен `rr__core_graphics_apply`: quality+scale, 25..200, откат при
  ошибке). `tests/unit/test_ui_layer.c` — **938** проверок (24 строки GFX,
  пресеты/Custom/сброс, независимость окна/разрешения/VSync, HUD scale/FPS
  в FLIGHT, A11Y 2 строки, DRONE camera/VTX). `tests/tooling/test_mt_app.py` —
  обновлены headless/GL ожидания (Performance: 25 %, contrast_presharp 1.5/1.0);
  e2e `settings-gfx`/`gfx-presets`/legacy-миграция/битый `settings_graphics.json`/
  unknown fields/preset mismatch/True/VTX; `mt_app_smoke` — **111** проверок,
  `mt_app_e2e` — **399** (cleanroom).
- **Проверки (Windows x64, clang-cl 20.1.8 + lld-link, Release/Ninja, headless
  `MT_ENABLE_SDL=OFF`, `<build>` = `C:\Users\Kot\AppData\Local\Temp\gigatool\build-T-114`):**
  сборка PASS; полный `ctest` — **59/59 PASS** (`mt_app_gl_smoke` SKIP: нет
  SDL/GL-окна в headless-сборке); `check_deps` OK (14 модулей), `check_flags` OK
  (30, clang-cl), `check_mojibake` OK (668 файлов, 140 бинарных), `git diff
  --check` чисто; `clang-format --dry-run --Werror` по новым/изменённым файлам
  (кроме исторического стиля `rr_core.c/.h`/`test_rr_core.c`, которые уже не
  соответствовали LLVM20-формату в `HEAD` — в них внесены только минимальные
  вставки без переформатирования) — OK.
- **Отклонения/ограничения.** Реальное GL-окно/9600 GT локально не проверялись
  (headless-сборка без SDL; GL smoke — SKIP, проверки на PR/CI и T-122); auto-detect
  GPU проверен unit-тестами и логикой tier, не на реальном 9600 GT; изменение
  режима окна/разрешения в UI применяется при следующем создании окна (в текущей
  сессии live-пересоздание SDL-окна не выполняется), масштаб/качество/пост/
  visibility/OSD/HUD/alpha/камера применяются на лету; `rr__core_graphics_apply`
  добавлен в приватный `rr_core.h` (публичный `include/mt_api/*` не менялся).

### T-125 (2026-12-20): контактная опора на земле и дедупликация ground/OBB

- Код `mt_app`/`app_level_colliders.c` не менялся: `scene_rebind` по-прежнему ставит спавн
  `app_ground_spawn_pos` на `support_y + max(body_radius, prop_hit_radius)` по raycast `COLL`
  (или `ground_y_m`), а `app_level_colliders_apply` переносит `COLL` в OBB. Изменения в
  `core_body` (`src/core/body/cb_collide.c`): тело опирается на 4 сферы `body_radius_m` в точках
  лучей `arm_pos_m` + 4 винтовые сферы; статическая плоскость `ground_y_m` дедуплицируется с
  OBB-полом уровня на той же высоте (покой на `race_ring`/`bando`: 4 контакта OBB, не 8;
  `contact_flags=0xd` BODY|GROUND|OBB, `flags` содержит ON_GROUND/GROUND_EFF).
- Спавн и высоты прежние: 3" `y≈0.0545`, 5" `0.0845`, 7" `0.1095` (rb − slop 0.0005); e2e
  headless cleanroom (`build-T-125`, `MT_ENABLE_SDL=OFF`) — `mt_app_smoke` PASS (111 проверок),
  `mt_app_e2e` PASS (331 проверка), `mt_app_gl_smoke` SKIP (нет SDL/GL в локальной сборке);
  `COLLIDERS count=43` (`race_ring`) / `204` (`bando`), `respawns=0`, `crashes=0`, `nan=0`.
  CLI/сценарии/настройки и публичный ABI не менялись; golden `crash` перегенерирован (см.
  `docs/handoff/core_body.md`), остальные `det_*` без изменений.



### T-121 (2026-12-21): CPU-профиль кадра bando (`--profile-cpu`)

- **CLI/диагностика.** Добавлен флаг `--profile-cpu` (`app_options.profile_cpu`), строка
  `mt_app: PROFILE_CPU frames=.. ticks=.. tick_ms=.. hid_ms=.. fc_set_rc_ms=.. cp_step_ms=..
  sensors_ms=.. fc_step_ms=.. tick_other_ms=.. pre_ms=.. post_ticks_ms=.. ui_update_ms=..
  ui_build_ms=.. build_frame_ms=.. render_ms=.. swap_ms=.. frame_total_ms=..` (средние на
  кадр по QPC). Флаг только диагностический; без него поведение, симуляция, UI, рендер и
  вывод `--profile` не меняются. `frame_total_ms` — `app_process_frame` без
  `rr_render_frame`/`swap`; `render_ms`/`swap_ms` печатаются отдельно (в окне `render_ms`
  включает ожидание GL-драйвера/GPU). `usage()` обновлён.
- **Замеры.** До/после оптимизации `core_body` (OBB broadphase) для `stage4-bando`:
  headless 600 кадров cleanroom 5,142 → 1,558 мс/кадр (tick 5,053 → 1,463; `cp_step`
  4,969 → 1,375; `fc_step` 0,059 → 0,060), Betaflight 8,863 → 1,593 мс/кадр (tick
  8,741 → 1,500; `cp_step` 8,561 → 1,350; `fc_step` 0,151 → 0,126); полётный 90-кадровый
  участок 4,884 → 1,767 (cleanroom) и 5,207 → 2,072 (BF); окно 1280×720/1920×1080 vsync 0 —
  `frame_total_ms` 4,893/4,953 → 2,044/2,109 (cleanroom) и 5,744/5,316 → 2,190/2,229 (BF).
  Цель ≤3–4 мс CPU/кадр выполнена; хеши траектории/FC не изменились. Подробно —
  `docs/perf/mt_app.md` §9, `docs/perf/core_physics.md` (T-121).
- **Проверки.** Cleanroom `ctest -LE slow -j4` — 59/59 PASS; Betaflight
  `ctest -LE "slow|level" -j4` — 65/65 PASS (`mt_app_smoke`/`gl_smoke`/`e2e`,
  `render_*`, все `det_*`); `check_deps`/`check_flags`/`check_symbols`/`check_mojibake`
  PASS (clean и BF); `git diff --check` чисто; `clang-format --dry-run --Werror`
  `mt_app.c` OK (в `core_body` — исторический стиль указателей файла, добавленные строки
  в стиле файла). `include/mt_api/*`, `src/fc_sitl/*`, `research/`, `docs/STATUS.md`,
  `docs/ORCHESTRATOR_LOG.md` не менялись.

### T-134 (2026-12-21): единый профиль паритета ADR-040, дефолты и проверочные сценарии

- **Единые дефолты приложения (desktop cleanroom/betaflight и web/WASM через общий
  `mt_sim_fc`/cleanroom FC).** `src/app/mt_sim_fc.h/.c`: канонический
  `MT_SIM_FC_HOVER_THROTTLE_US = 1242` (5" пресет, профиль ADR-040; hover-hold
  `test_flight_control_parity` даёт 1234/1235 мкс у CR/BF, |Δ|=1≤3 мкс; 1242 —
  рабочая точка 60-с hover-сценариев с реалистичным IMU/просадкой батареи:
  CR y∈[-23.2; 9.2], BF y∈[-24.0; 4.9] м, без крашей/respawn/NaN); единый
  сценарный таймлайн `MT_SIM_FC_SCEN_ARM_TICKS=5200`,
  `MT_SIM_FC_SCEN_THROTTLE_TICKS=5800` (алиасы `MT_SIM_FC_BF_BOOT_TICKS`/
  `MT_SIM_FC_BF_THROTTLE_TICK`) для обоих бэкендов; удалены divergent
  `mt_sim_fc_fill_rc`/`MT_SIM_FC_ARM_DELAY_TICKS` (2600), `mt_sim_fc_fill_rc_bf`
  использует общий таймлайн. `mt_sim_fc_default_config` как дефолт ADR-040:
  `FC_PROFILE_HIGH`, 8k/8k, `FC_GYRO_ICM42688P` + `FC_IMU_INTERNAL` (T-126),
  CRSF 250 Гц/16 каналов, OSD/BB off, `sensor_rot`=I,
  `sensor_sign_gyro={+1,-1,-1}`, `sensor_sign_acc={+1,-1,+1}`, `tune=0`.
- **`mt_app.c`.** `MT_APP_DEFAULT_THROTTLE_US` = `MT_SIM_FC_HOVER_THROTTLE_US`
  (1242) без `#ifdef MT_FC_BACKEND_*`; `MT_APP_SCEN_ARM_TICKS`/`_THROTTLE_TICKS`
  = 5200/5800 для обеих сборок; `--throttle-us` по умолчанию 1242; в
  `scene_rebind` `fcfg.tune` явно обнуляется (приложение не обходит parity-профиль
  ADR-040; для cleanroom — `fc_parity_default`, для BF — `bf_host_parity_default`).
  `mt_app_smoke`/`mt_app_e2e` для cleanroom и betaflight проходят с одинаковыми
  дефолтами.
- **Проверочные сценарии и демо-стики.** В `stage4`/`stage4-bando`/`input`
  roll/pitch/yaw по центру (1024 raw) по умолчанию — проверки паритета/приёмки не
  искажаются; прежние ненулевые стики (1177/1126/973 raw) доступны только по
  явному флагу `--demo-sticks` (маркер `demo_sticks=1` в сводке). Новая сводка
  `mt_app: OK`: `fc_gyro_model`, `fc_imu_mode`, `fc_loop_hz`, `fc_tune_zero`,
  `rc_roll_us`, `rc_pitch_us`, `rc_yaw_us`, `demo_sticks`.
- **Мост/симулятор.** `fc_msp_bridge.c/.h` использует `MT_SIM_FC_HOVER_THROTTLE_US`
  вместо 1242-литерала; `mt_sim_main.c` для `hover_fc`/`hover_bf` применяет один
  `mt_sim_fc_default_config` (убрана избыточная backend-ветка `gyro_model`) и один
  RC-таймлайн/газ 1242.
- **Тесты.** Новый `tests/unit/test_app_fc_defaults.c` (ctest `app_fc_defaults`,
  32 проверки: hover-константа, FC/RC/IMU-дефолты, `tune=0`, знаки сенсоров,
  таймлайн, `fc_validate_config`/`fc_create`) — cleanroom, betaflight и WASM.
  `test_flight_control_e2e.c` берёт общий `MT_SIM_FC_HOVER_THROTTLE_US` (215/0 в
  обеих сборках). `tests/tooling/test_mt_app.py`: e2e `stage4`/`stage4-bando`
  проверяют `fc_gyro_model=1`, `fc_imu_mode=1`, `fc_loop_hz=8000`, `fc_tune_zero=1`,
  `demo_sticks=0`; новый прогон `stage4 --frames 100` в полёте — стики 1500,
  `rc_thr_us=1242`, тот же профиль, отдельный `--demo-sticks` даёт ненулевые стики
  и `demo_sticks=1`; GL-проверки те же; добавлена ошибка `--throttle-us 999`.
- **Golden.** Перегенерированы по процедуре `docs/perf/mt_sim.md` (двойная
  генерация + 3 replay): `hover_fc` — первый дифф тик 100, финал
  **`0x3aa251d1f7b2bc05`** (было `0x56cdab8550ae8c52`), replay SHA-256
  `B5F87A34E5F5B2152CD255C8B24064D1ECA40CC7B9B4BF910B3FF91F43C2E41C`,
  `replay_crc32=0xb38c449d`, hashes SHA-256
  `701F4DA843C45C8B525373A7C46904898F9EE79D8E82E5D50E7DF27246355A58`;
  `hover_bf` после возврата к единому 1242/таймлайну 5200/5800 бит-в-бит совпал с
  T-146 (`0x1de1f2f6b52d129d`, replay/golden SHA-256 без изменений). Причина
  изменения `hover_fc` — единый газ 1242 (было 1256) и общий ARM/газ-таймлайн
  5200/5800 (было 2600/газ сразу).
- **Проверки T-134 (Windows, clang-cl 23.1.3 + lld-link, headless `MT_ENABLE_SDL=OFF`):**
  cleanroom `ctest -LE slow -j4` — 64/64 PASS (2 skipped по дизайну: `mt_app_gl_smoke`,
  `flight_control_parity_compare_fast` без peer); betaflight — целевые ctest
  (`app_fc_defaults`, `mt_app_smoke`, `mt_app_e2e`, `flight_control_e2e`,
  `flight_control_parity_fast`, `det_hover_bf`, `determinism_free_fall`, `det_hover`,
  `det_step`, `det_terminal`, `det_crash`) PASS + unit-тесты BF PASS (smoke 205,
  vspi 136, osd_bb 236, imu_noise 109, rc_smoothing 23, bench 28, osd_upload 308,
  fc_sitl 4, fc_parity 128051, rc_center 123); компаратор CR↔BF fast 16/133 0/0,
  full 58/560 0/0; `check_deps` OK (14), `check_flags` OK (cleanroom 32 / BF 141),
  `check_symbols` OK (9/77415 cleanroom, 10/145924 BF), `check_mojibake` OK (704),
  `git diff --check` чисто. WASM (Emscripten 7.0.5, cleanroom по умолчанию, Node
  22.17.0 локально): `mt_sim`, `test_app_fc_defaults`, `test_flight_control_e2e`,
  `test_flight_control_parity` собраны; `app_fc_defaults` 32/0, e2e 215/0,
  parity fast 0 fails, `det_hover_fc` OK (4801 хеш) на новом golden; полный
  WASM-ctest — CI `wasm-node` (Node 24).
- **Границы задач (явно).** Acro остаётся основным режимом; Angle/Horizon и
  air mode как продуктовая опция — **T-136**, здесь не реализованы. Калибровка
  HID по устройствам, подсказки и предупреждение о ненулевом центре/триме —
  **T-144** (выделено из T-134), здесь не реализованы; примитив
  `fc_parity_center_nonzero()` остаётся в `fc_rc_parity.h`. HID hot plug — T-145.
  `docs/STATUS.md`, `docs/ORCHESTRATOR_LOG.md`, `include/mt_api/*`, `research/`
  не менялись; новых ADR не потребовалось (использованы приватные механизмы
  ADR-040).

### T-144 (2026-12-21): калибровка HID по устройствам и блокировка неоткалиброванного пульта

- **Формат `settings_calibration.json` v2 (`app_settings.c/.h`):**
  `$schema="urn:fuckpv:schema:settings_calibration:v2"`, `format_version: 2`,
  `devices: { "<key>": { kind, shared, label, serial, vendor_id, product_id,
  usage_page, usage, descriptor_hash, path, axes: { roll|pitch|yaw|throttle: {...} } } }`.
  Сохранение сливает запись активного устройства с записями других устройств
  (до 32, атомарно `.tmp`); ключ — из `hid__device_key_active`/`hid__device_test_key`.
  Старые одиночные файлы v1 (root `axes`) читаются и мигрируют в v2 под ключ
  активного устройства; миграция старого имени `calibration_settings.json` сохранена.
  Битый/неподдерживаемый JSON — ошибка без изменения профиля (`calibration ignored`).
- **Ключ устройства:** уникальный `serial`; иначе fallback VID:PID+usage+hash HID
  report descriptor; без дескриптора — VID:PID+usage+hash device path (см.
  `platform_hid.md` §8). Одинаковые пульты без уникального serial делят запись
  (`shared=true`) — UI показывает предупреждение; это осознанное ограничение.
- **Блокировка до калибровки (`mt_app.c`):** для физического HID-пульта
  (`hid__device_calibration_required()`) управление разрешено только при полной
  калибровке активного ключа (`app_settings_calibration_profile_complete` +
  найденная запись/калибровка сессии). Иначе `sim_step_tick` подставляет безопасный
  нейтральный RC-кадр (центр, газ 1000, aux 1000), а `UI_REQ_START_FLIGHT`/
  `UI_REQ_RESUME_FLIGHT` блокируются (`FLIGHT_BLOCKED reason=calibration_required`).
  UI (включая мастер калибровки) остаётся доступен; после сохранения калибровки
  блокировка снимается без перезапуска (`CAL_STATE ... blocked=0`). Сброс калибровки
  снова блокирует пульт.
- **Исключения:** клавиатура, виртуальный/REPLAY, WebHID/Gamepad и
  синтетический/тестовый ввод не блокируются (`cal_required=0`, `cal_blocked=0`);
  существующие e2e остаются зелёными. Для проверки политики без реального пульта
  сценарии `calib`/`calblock` явно включают `hid_cal_force_required` (тестовый режим,
  ключ `test:default`); обычные сценарии не затронуты.
- **T-145:** при hot-plug переключении/отключении активного устройства приложение
  перезагружает калибровку по ключу (`app_hid_calibration_reload`, лог
  `CALIBRATION_SWITCHED`), используя `hid__hotplug_device_key`/кэш descriptor hash.
  Полный hot plug/переподключение не реализовывался (T-145).
- **Предупреждение о центре/триме:** `app_settings_calibration_center_nonzero()`
  использует `fc_parity_center_nonzero()` (отклонение центра/трима RC > ±2 мкс, либо
  калиброванный центр смещён от середины диапазона) и передаётся в UI через
  `ui_cal_state_set(..., center_warn, ...)`; в логе/сводке — `cal_center_warn=1`.
- **Сценарии/сводка:** новый `--scenario calblock` (60 кадров): попытка старта полёта
  на неоткалиброванном пульте → `FLIGHT_BLOCKED`; на откалиброванном (тот же
  `settings_calibration.json`) → `FLIGHT_START`. В сводке `mt_app: OK` добавлены
  `cal_required`, `cal_valid`, `cal_blocked`, `cal_found`, `cal_shared`,
  `cal_center_warn`, `cal_blocked_ticks`, `cal_flight_blocked`, `cal_key`, `cal_kind`;
  лог `CALIBRATION_LOADED` дополнен `key/kind/shared/complete`.
- **Тесты:** новый `tests/unit/test_app_calibration.c` (ctest
  `app_calibration_unit`, 62 проверки: запись/чтение нескольких устройств по serial,
  fallback shared, миграция v1→v2, полнота/неполнота, предупреждение центра/трима,
  битый JSON). `tests/tooling/test_mt_app.py`: обновлены проверки формата v2 +
  добавлены calib unblock, v1-миграция, calblock fresh/calibrated, исключения
  keyboard/stage4/hotplug (e2e PASS). `platform_hid_unit`, `ui_layer_unit` PASS.
- **Проверки (Windows x64, clang-cl 20.1.8 + lld-link, headless `MT_ENABLE_SDL=OFF`,
  `MT_FC_BACKEND=cleanroom`):** полный `ctest -LE "slow|level"` — **63/63 PASS**
  (2 skipped по дизайну: `mt_app_gl_smoke` без SDL и
  `flight_control_parity_compare_fast` без peer); `check_deps` OK (14),
  `check_flags` OK (32, clang-cl), `check_symbols` OK (9 библиотек, 77723 инструкции),
  `check_mojibake` OK (705 файлов), `git diff --check` чисто. Betaflight-сборка
  локально не запускалась: submodule `third_party/betaflight` в worktree не
  инициализирован; CI не проверялся по указанию PO (один прогон после T-144/T-145/T-135).
- **Границы:** `include/mt_api/*`, `research/`, `docs/STATUS.md`,
  `docs/ORCHESTRATOR_LOG.md` не менялись; ADR не требовался (внутреннее API
  `platform_hid_internal.h`, приватный UI-канал `ui_ext.h`). Реальный Radiomaster
  Pocket/живой HIDAPI-путь в среде без пульта не проверялся; одинаковые пульты без
  уникального serial делят запись калибровки.

### T-145 (2026-12-22): HID hot plug с per-device калибровкой, блокировкой и безопасным режимом

- **Подхват калибровки по ключу без перезапуска:** `app_hid_hotplug_poll()` реагирует на
  смену активного устройства/пути/события `SWITCHED|KEYBOARD_FALLBACK|KEYBOARD_LEFT|DETACHED`
  и вызывает `app_hid_calibration_reload()`: ключ T-144 (`serial:`/`desc:`/`path:`)
  вычисляется заново, `settings_calibration.json` v2 перечитывается, профиль
  применяется/сбрасывается к базовому, затем `app_hid_calibration_apply_state()` сразу
  пересчитывает `cal_valid/cal_blocked` и обновляет UI. Лог `CALIBRATION_SWITCHED`
  содержит `key/kind/complete/found/blocked/path`.
- **Новый неоткалиброванный пульт:** при подключении пульта без записи калибровки
  управление и старт/возобновление полёта блокируются (безопасный нейтральный RC:
  roll/pitch/yaw 1500, газ 1000); на попытку старта — `FLIGHT_BLOCKED`, экран остаётся
  на выборе уровня (не уходит в полёт), UI показывает баннер «ТРЕБУЕТСЯ КАЛИБРОВКА
  ПУЛЬТА — УПРАВЛЕНИЕ ЗАБЛОКИРОВАНО (ВВОД → МАСТЕР КАЛИБРОВКИ)»; мастер калибровки
  доступен. После появления записи калибровки для ключа устройства блокировка снимается
  без перезапуска (в т.ч. при переключении устройства/порта).
- **Отключение/безопасное состояние:** отключение активного пульта переводит HID в
  безопасное состояние: при наличии других устройств — переключение на подходящее
  (сначала сохранённый path, затем стабильный ключ T-144 при смене порта), иначе
  keyboard fallback (исключение T-144, газ в минимуме 1000) или закрытие устройства
  (`hid_tick_begin` failsafe). В `sim_step_tick` добавлена страховка: ошибка
  `hid_tick_begin` тоже отправляет в FC безопасный нейтральный кадр.
- **Сценарий `hotplugcal` (220 кадров):** debug-устройства A (`usb://hp-a`, serial
  `HP-A`) и B (`usb://hp-b`, serial `HP-B`) с хуком
  `hid__hotplug_debug_set_calibration_required(1)`: старт с B без калибровки →
  `FLIGHT_BLOCKED`; A (запись `serial:HP-A` в файле) → `CALIBRATION_SWITCHED ... found=1
  blocked=0` и `FLIGHT_START`; смена порта A (`usb://hp-a2`) → та же калибровка;
  B → блокировка/безопасный RC; нет устройств → keyboard fallback (`required=0
  blocked=0`, `test:default`); возврат A → восстановление; снова B → блокировка.
  Сценарий `hotplug` (T-101) расширен логом `CALIBRATION_SWITCHED` для виртуальных
  устройств (без блокировки — исключение T-144).
- **Тесты:** `tests/tooling/test_mt_app.py`: новый e2e-блок `hotplugcal` (2 прогона:
  A откалиброван / A+B откалиброваны — проверка освобождения после сохранения B),
  проверки безопасного RC (`rc_roll/pitch/yaw_us=1500`, `rc_thr_us=1000`), смены порта,
  keyboard fallback и счётчиков блокировки; `tests/unit/test_app_calibration.c`
  расширен hot-plug сценарием (ключ при смене устройства/порта, сброс к базовому
  профилю, сохранение обеих записей, исключение клавиатуры) — `app_calibration_unit`
  95 проверок PASS. `mt_app_e2e` PASS (460 проверок).
- **Проверки T-145 (Windows x64, clang-cl 20.1.8 + lld-link, headless `MT_ENABLE_SDL=OFF`,
  `MT_FC_BACKEND=cleanroom`):** полный `ctest -LE "slow|level"` — **63/63 PASS**
  (2 skipped по дизайну: `mt_app_gl_smoke` без SDL и
  `flight_control_parity_compare_fast` без peer); `check_deps` OK (14),
  `check_flags` OK (32, clang-cl), `check_symbols` OK (9 библиотек, 77723 инструкции),
  `check_mojibake` OK (706 файлов), `git diff --check` чисто. Betaflight-сборка
  локально не запускалась: submodule `third_party/betaflight`/`third_party/SDL` в
  worktree не инициализированы; CI не проверялся по указанию PO (один прогон после
  T-144/T-145/T-135). Реальный HIDAPI-путь и живой hot-plug на железе в среде без
  пульта не проверялись.
- **Границы:** `include/mt_api/*`, `research/`, `docs/STATUS.md`,
  `docs/ORCHESTRATOR_LOG.md` не менялись; ADR не требовался.

### T-135 (2026-12-22): фиксация паритета, golden/fixtures и документация

- Код приложения, HID и UI в T-135 не менялся; изменения — только документация
  (`docs/handoff/fc_sitl.md`, `docs/handoff/mt_app.md`, `docs/perf/fc_sitl.md`,
  `docs/perf/mt_sim.md`, `docs/handoff/mt_sim.md`, ADR-039, ADR-040).
- Проверено, что T-144 (per-device `settings_calibration.json` v2, блокировка
  неоткалиброванного физического пульта, исключения клавиатура/virtual/REPLAY/WebHID/
  Gamepad/тест) и T-145 (hot plug attach/detach/reconnect, безопасный RC при отключении,
  подхват калибровки по ключу T-144) не затронули профиль FC и golden/хеши: `hover_fc`
  `0x3aa251d1f7b2bc05`, `hover_bf` `0x1de1f2f6b52d129d`, fixture
  `tests/fixtures/bf_configurator_e2e_transcript.hex` (LF SHA-256
  `67073ac319d098adc90445bca75f48507c38881522abe776fa30dc7df5009254`) — без
  перегенерации; `mt_app_e2e`/`mt_app_smoke` PASS в cleanroom (SDL) и betaflight
  (headless) сборках.
- Локальные гейты T-135: cleanroom `ctest -LE slow` 66 (65 PASS + 1 SKIP), slow 4
  (3 PASS + 1 SKIP), betaflight `ctest -LE "slow|level"` 72 (70 PASS + 2 SKIP),
  компаратор CR↔BF full 560 PASS (Level A 0 / Level B 0) / fast 133 PASS (0/0),
  `check_deps` (14), `check_flags` (32/141), `check_symbols` (9/77 723 и 10/146 249),
  `check_mojibake` (706), `py_compile`, `git diff --check` — PASS. CI в GitHub не
  проверялся по указанию PO (один прогон после T-144/T-145/T-135).

### T-147 (2026-12-22): MSP-мост BF Configurator — фоновый сервис, вкладки, save/reboot

- **Причины багов.** (1) `app_process_frame` вызывал `fc_step` только при активном окне/сцене
  (`sim_running`), поэтому при потере фокуса или свёртывании окна планировщик BF не выполнял
  `TASK_SERIAL` и MSP/CLI Configurator переставали отвечать. (2) Вкладки (режимы/моторы/приёмник/CLI)
  зависали по той же причине (нет обслуживания MSP/CLI в фоне) и из-за того, что часть длинных
  ответов/переход в CLI не дрейнилась без тика симуляции. (3) `save` в host-HAL был пустой заглушкой
  (`loadEEPROM`/`writeConfigToEEPROM`), поэтому настройки не сохранялись и терялись после reboot/restart.
- **Фоновый сервис (`app_bg_service(ctx, rounds)`).** При `focus_lost`/`sim_minimized` или паузе
  вместо `fc_step` вызывается `app_bf_bridge_poll` + `fc_msp_service()` (BF: `bf_host_msp_service` —
  два прохода `mspSerialProcess`, второй с временным виртуальным сдвигом +110 мс для отложенного
  выхода в CLI, после чего тик восстанавливается; либо `cliProcess()` в `cliMode`). В оконном цикле
  при свёрнутом окне и в headless-цикле при `sim_minimized` также крутится фоновый сервис (с
  `mt_app_sleep_ms(10)`), без рендера. `app_bf_request_info`/`app_bf_poll_info` при запущенном мосте
  не трогают VCP.
- **Reboot/save.** `app_bf_bridge` при `FC_STATUS_REBOOT_REQUIRED` сбрасывает только входной буфер
  (`fc_bridge_io_drop_input`), чтобы недоставленный хвост ответа «saving/Rebooting» ушёл клиенту;
  после остановки моста перезапрашивается `MSP_API_VERSION`/инфо. Для обновления настроек VCP
  используется `fc_msp_service()`.
- **Хранение настроек BF Configurator.** Снимок PG-реестра BF (формат `MTBF`: 16-байтовый заголовок
  с версией `EEPROM_CONF_VERSION`, записи `[u16 pgn, u8 version, u8 flags, u16 size, data]`,
  CRC16-CCITT) хранится в `fc_betaflight.c` (кэш переживает `bf_mem_reset`/reboot через `fc_reset`),
  а `mt_app` регистрирует файловый backend `settings_bf_nvm.bin` рядом с `settings_ui.json`
  (атомарная запись `.tmp`→rename; логи `BF_NVM path=... enabled=`, `BF_NVM_SAVED ... bytes= ok=`).
  Backend отключается при `--no-save` и в headless без `--settings`; каталог настроек должен
  существовать. Пишется только явное пользовательское сохранение (CLI `save`/`defaults` или
  `MSP_EEPROM_WRITE`/`MSP_SET_OSD_CANVAS`), служебные `writeEEPROM()` при инициализации датчиков
  не создают файл и не меняют `size: 0` (транскрипт/фикстура T-146 не изменились).
- **Сценарии и проверки.** Новые сценарии `bf-bridge-bg` (420 кадров: фон при `focus_lost`,
  `sim_minimized`, затем снова active), `bf-bridge-tabs` (260 кадров: MSP_API_VERSION/STATUS/CLI),
  `bf-bridge-save` (220 кадров: save/reboot и повторный запуск с тем же `--settings` для проверки
  персистентности). `tests/tooling/test_mt_app.py`: `run_bf_bridge_bg_e2e`, `run_bf_bridge_tabs_e2e`,
  `run_bf_bridge_save_e2e` (проверяет `settings_bf_nvm.bin` и сохранённый `p_pitch` между
  перезапусками); ручной прогон betaflight: `mt_app_test: PASS (e2e, 530 проверок)`. Unit:
  `test_fc_sitl_bf_msp` (`test_bg_service_no_step`, `test_save_reboot_persist`) — 179/0;
  `test_fc_sitl_bf_bridge` — 119/0; `test_app_bf_bridge` — 53/0 (включая фон без `env_step`).
- **Локальные гейты T-147 (Windows x64, clang-cl 20.1.8 + lld-link, Release/Ninja).**
  Cleanroom `ctest -LE "slow|level"` — 63/63 PASS (2 skipped по дизайну: `mt_app_gl_smoke` без SDL
  и `flight_control_parity_compare_fast` без peer); betaflight `ctest` (bf/app/e2e subset) 14/14
  (1 skipped); `det_hover_bf` PASS (golden не изменились); `check_deps` OK (14), `check_flags` OK
  (cleanroom 32 / BF 141), `check_symbols --platform windows` OK (cleanroom 9/77723, BF 10/146654),
  `check_mojibake` OK (706), `git diff --check` чисто.
- **Границы:** `include/mt_api/*`, `research/`, `docs/STATUS.md`, `docs/ORCHESTRATOR_LOG.md` не
  менялись. Не проверялись: реальное GUI-окно/сворачивание с SDL и живой BF Configurator (headless
  протокольный harness), CI в GitHub (по указанию PO).

### T-148 (2026-12-22): меню не рендерит сцену уровня и не тикает полёт

- **Найденные «меню»:** любой `ui_screen`, кроме `UI_SCREEN_FLIGHT` (`MAIN`, `LEVELS`,
  `GARAGE`, `PAUSE`, `OSD_MENU`, `RESULTS`, `RECORDS`, `SETTINGS`, `CALIBRATION`,
  `BINDINGS`), а также открытая модалка (`ui_state.modal != UI_MODAL_NONE` или
  `UI_STATE_FLAG_MODAL_OPEN`) — `app_menu_active()` в `src/app/mt_app.c`. Раньше
  `sim_running` отключался только для `PAUSE`/focus/minimized, поэтому на MAIN/LEVELS/
  SETTINGS/OSD_MENU/CALIBRATION/BINDINGS и в модалках на фоне рисовалась сцена
  (камера/уровень/пост/VTX/OSD) и тикал 8 кГц полёт с управлением HID → FC.
- **Полное отключение рендера сцены:** для меню `build_menu_frame()` не считает камеру,
  `video_link`, OSD и не передаёт уровень в `rr_render_frame`; окно вызывает новый
  приватный `rr_render_ui_only(&fd)` (`src/render/rr_core.c/.h`, не `include/mt_api/`):
  очищает default-framebuffer цветом фона и рисует только `RR_PASS_UI` (UI/quads/text),
  без level/sky/post/OSD, без `glDraw*` сцены; статистика обнуляет
  `objects_drawn/pvs_leafs/visible_leafs/objects_culled`. `RR_FLAG_CAPTURE` поддержан
  (скриншот меню), `RR_FLAG_VSYNC` игнорируется. `rr_render_frame` и golden-путь не
  менялись.
- **Отключение полётного тика/управления:** в меню цикл `app_process_frame` не вызывает
  `sim_step_tick` (нет `hid_tick_begin/hid_to_rc/fc_set_rc/cp_step/fc_step`),
  `hid_enabled=0`, состояние симуляции/FC заморожено (пауза не теряет позицию/батарею/
  ARM/газ), `app_tick`/UI-кадр/`ui_update`/`ui_build`/`ui_emit` и HID-сэмпл для
  калибровки/UI продолжают работать; в BF-сборке фоном дренится только MSP-мост
  (`app_bg_service`, без `fc_step`). При выходе в `FLIGHT` (resume/confirm/двойной клик)
  тик/управление/рендер сцены возобновляются с того же состояния.
- **Диагностика/счётчики:** лог переходов `mt_app: RENDER_MODE scene=0|1 menu=0|1
  screen=<id> modal=<n> frame=<n>`; в `mt_app: OK` — `flight_ticks=`,
  `menu_skip_ticks=`, `hid_ticks=`, `scene_frames=`, `menu_frames=`, `frame_scene=`;
  в оконной сводке — `scene_objects=`. В меню сводка `snr_db` инициализируется
  действующим фиксированным SNR, `last_osd_visible`/OSD-поля сохраняют последний
  полётный кадр (для диагностики), сам OSD в меню не рисуется.
- **Тесты:** `tests/unit/test_rr_core.c` — `test_render_ui_only_t148` (mock GL: без
  загруженного уровня, очистка default-framebuffer, 1 UI draw/2 треугольника, 0
  scene-объектов, отклонение scene/OSD-флагов, состояние после shutdown);
  `tests/tooling/test_mt_app.py` — headless (`mt_app_smoke` 113 проверок: дефолтный
  MAIN без тика/сцены/OSD, пресеты/уровни в меню `ticks=0/scene_frames=0`) и e2e
  (`mt_app_e2e` 493 проверки: stage4/bando сцены и тик только в FLIGHT, переходы
  `RENDER_MODE` включая модалку, settings 70 кадров без тика/рендера, input — кадры
  70/80 в одной паузе дают одинаковые `ticks/fluid_ticks/hid_ticks/cp_hash/fc_hash/
  scene_frames` при растущих `menu_frames/menu_skip_ticks/ui_frames`, а после RESUME
  кадр 62 снова FLIGHT с выросшими тиками/хешами/`scene_frames`; calib/calblock/
  hotplugcal проверяют отсутствие полётного тика в меню и его наличие в полёте);
  GL-режим расширен проверками меню (3 кадра MAIN: `scene_frames=0`, `frame_scene=0`,
  `scene_objects=0`, `ticks=0`, PNG UI) и паузного кадра `input --frames 80` с
  PNG-скриншотом, снижением `draw_calls/triangles` против полётного кадра и UI-пикселями.
- **Границы/не проверено:** `include/mt_api/*`, `research/`, `docs/STATUS.md`,
  `docs/ORCHESTRATOR_LOG.md` не менялись; локально cleanroom без SDL (`ctest -LE slow`
  65/66 с предсуществующим/исправленным mojibake-замечанием — после правки
  `encoding_hygiene_test` PASS), `check_deps`, `check_flags`, `check_symbols`,
  `check_mojibake`, `py_compile`, `git diff --check` — OK. Реальный GL/SDL-прогон и
  betaflight-сборка локально не выполнялись (нет SDL submodule; BF — по согласованию
  пре-существующий clang-cl warning), проверяются CI/GL-режимом.

### T-149 (2026-12-22): реальная индикация загрузки уровня

- **Где была заглушка.** `ui_d_boot` рисовал жёсткие `512*0.64` и строку `boot.progress`
  «ЗАГРУЗКА ГЕОМЕТРИИ И ФИЗИКИ… 64 %» по таймеру `UI_BOOT_TICKS=400 мс`; фактическая
  загрузка (`scene_load_level_mem` + `scene_rebind`) выполнялась синхронно в одном кадре.
- **Реальные этапы (`src/app/app_loading.h/.c`, `mt_app.c`).** Подтверждение уровня
  (`UI_REQ_LOAD_LEVEL|UI_REQ_START_FLIGHT`) запускает пошаговую загрузку: один этап на
  кадр, проценты монотонны и соответствуют завершённым этапам:
  `read` slurp `.mtlvl` — 10 %; `parse` `rr_level_load` — 35 %; `upload`
  `rr_upload_level` (в headless пропускается, `skipped=1`) — 55 %; `preset` пресет/
  `video_link`/спавн/FC-конфиг — 70 %; `physics` `cp_create`+`app_level_colliders_apply`+
  `cp_reset`+FC — 85 %; `rebind` замена уровня/мира и сборка сцены/камеры/RC/видео — 95 %;
  `ready` `flight_active/flight_starts` — 100 %. Логи: `LOAD_BEGIN`,
  `LOAD_PROGRESS kind=level percent=N stage=<...> active=1 [skipped=1]` (стартовый 0 %
  + каждый этап), `FLIGHT_START` после 100 %, `LOAD_DONE` на следующем кадре (снятие
  оверлея). Пока загрузка/100 %-кадр активны, кадр идёт в UI-only режиме T-148 без
  рендера сцены и полётного тика. Ошибка этапа очищает временные ресурсы, закрывает
  прогресс и возвращает на LEVELS с error-banner (`app_fail_flight_start`). Сценарии
  `stage4`/`bando`/`select-start`/`dblclick`/`snr`/`restart`/`hotplugcal` синхронизированы
  под добавленные кадры загрузки; в `input` события после старта сдвинуты на +8 кадров
  (пауза 62, возврат 66, язык 70, пауза 74), чтобы окно полёта до паузы сохранило ARM
  5200 тиков. Новый сценарий `loading` (40 кадров: MAIN→LEVELS→CONFIRM).
- **Тесты.** `test_app_loading` (`app_loading_unit`, 55 проверок): таблица процентов
  строго монотонна 0→100 %, нет 64-заглушки, порядок/уникальность этапов, пропуск
  READ/PARSE/UPLOAD при повторном пресете; `test_ui_layer` — `test_t149_loading_progress_ui`
  (997 проверок); `tests/tooling/test_mt_app.py` — `validate_load_progress()` в `stage4`
  и отдельный e2e-блок `loading` (повторный прогон даёт идентичную последовательность
  прогресса и хеши полёта, `LOAD_PROGRESS` 0→10→35→55→70→85→95→100, `skipped=1` для
  upload в headless, 100 %→`FLIGHT_START`→`LOAD_DONE`→полёт; `mt_app_e2e` 529 проверок,
  `mt_app_smoke` 113).
- **Границы/не проверено:** `include/mt_api/*`, `research/`, `docs/STATUS.md`,
  `docs/ORCHESTRATOR_LOG.md` не менялись; реальный GL-прогон загрузки (`gl_ready=1`,
  `rr_upload_level` на GPU) локально не выполнялся (нет SDL submodule), проверены
  cleanroom headless и сборка; CI/GL-режим проверит GPU-ветку.
