# handoff: mt_app — первая картинка в видимом окне (T-075, ADR-037)

**Состояние (T-075):** приложение `mt_app` собирается и запускается на `main`
(`fa725c6`): видимое окно SDL3 3.4.22 + реальный GL 2.1/GLSL 120 контекст
(совместимый с `rr_gl_api`/`render_retro`), загрузка JSON-пресета дрона
(`mt_preset`) и уровня `.mtlvl`, `cp_world` + `fc_ctx` (пути `mt_sim_fc`/
ADR-023, тик 8 кГц), камера из `cp_state` (`mt_lens_default`/`mt_lens_solve`/
`mt_cam_build_view`), динамический радиотракт `/VTX` (`video_link`, T-082),
OSD по контракту `font_rev → rr_osd_set_font` (T-078), полный кадр
`rr_render_frame` (3 прохода оптика → OSD → VTX → грейд/display, T-081,
плюс motion/rolling из T-083), present/swap. При отсутствии SDL3/GL доступен
headless-smoke без окна. `include/mt_api/*`, `research/`, `src/ui/`,
`src/platform/hid/` не менялись; новых зависимостей нет (SDL3 уже в main).

## Файлы T-075

- `src/app/mt_app.c` — CLI, загрузка сцены, главный цикл, камера/video_link/OSD,
  window/GL path, headless smoke, PNG-скриншот (собственный stdlib-энкодер).
- `src/platform/mt_window_sdl.h/.c` — приватный модуль окна/GL-контекста/событий
  SDL3 (`mt_app_window_*`, `mt_app_gl_*`, `mt_app_now_ns`); при сборке без SDL
  (submodule не инициализирован или `-DMT_HID_VIRTUAL_ONLY=1`) — заглушка с
  `MT_ERR_CONFIG`, headless-путь продолжает работать.
- `src/platform/mt_platform_internal.h` + правка `src/platform/mt_platform.c` —
  приватный хук `mt__platform_set_gl_hook(...)`: пока активен SDL3-контекст,
  `mt__platform_gl_proc()` берёт символы из `SDL_GL_GetProcAddress`, а адаптеры
  `glGetString`/`glClearDepth` — из переданных функций. WGL/EGL/GLX-пути Stage 3
  (`mt_gl_smoke`, `mt_test_frames`, `render_golden_test`) не изменены.
- `tests/tooling/test_mt_app.py` — ctest `mt_app_smoke` (headless) и
  `mt_app_gl_smoke` (реальный GL + скриншот, SKIP 77 при недоступности GL/SDL).
- `CMakeLists.txt` — цели `mt_window_sdl`, `mt_app`, тесты `mt_app_smoke`/
  `mt_app_gl_smoke`; `mt_app` собирается только `if(NOT EMSCRIPTEN)`.
- `docs/handoff/mt_app.md`, `docs/perf/mt_app.md`.

## CLI (`mt_app`)

```text
mt_app [--level <file.mtlvl>] [--preset <file|3|5|7>]
       [--width W] [--height H] [--frames N]
       [--headless | --smoke] [--screenshot <out.png> [--force]]
       [--vsync 0|1] [--osd-readable] [--throttle-us N] [--help]
```

- `--level` — по умолчанию `levels/race_ring/race_ring.mtlvl` (абсолютный путь
  из CMake); `--preset` — файл JSON или имя `3|5|7` (маппинг на
  `presets/drone_*.json`), по умолчанию `presets/drone_5_freestyle.json`.
- `--width/--height` — начальный размер клиентской области окна (по умолчанию
  1280×720); в окне рендер идёт в фактический drawable/backbuffer
  (`SDL_GetWindowSizeInPixels`), а не в номинальный размер окна.
- `--frames N` — лимит кадров (окно: `0` = до закрытия/Esc; headless: по
  умолчанию 60). `--headless`/`--smoke` — без окна и GL; `--smoke` ==
  `--headless`.
- `--screenshot <png>` (только окно+GL, требует `--frames N>0`) — `rr_capture`
  последнего кадра перед swap (RGB8 PNG, атомарная запись через `.tmp`,
  существующий файл без `--force` → exit 3).
- `--vsync 0|1` (по умолчанию 1) — `SDL_GL_SetSwapInterval`; `RR_FLAG_VSYNC`
  выставляется в `rr_frame_desc.flags`, если vsync запрошен и GL-путь активен.
  При неудаче `SDL_GL_SetSwapInterval` выводится предупреждение в stderr.
- `--osd-readable` — `RR_FLAG_OSD_READABLE` (чистый OSD после Pass 3, ADR-035);
  по умолчанию «реалистичный» OSD (burn-in до VTX/грейда).
- `--throttle-us N` (1000..2000, по умолчанию 1256 cleanroom / 1242 betaflight)
  — фиксированный газ синтетического RC-таймлайна T-075.

Коды возврата: `0` ok; `1` аргументы/формат/рендер; `2` SDL/GL недоступны
(в т.ч. сборка без SDL или нет дисплея); `3` IO (нет уровня/пресета, не
пишется/существует скриншот); `4` внутренняя ошибка/память.

## Окно, GL-контекст и события (SDL3, ADR-037)

- `mt_app_sdl_init` → `SDL_InitSubSystem(SDL_INIT_VIDEO)` (при сборке с
  `MT_WINDOW_SDL_HAVE_SDL=1`, цель `mt_window_sdl` линкует `SDL3::SDL3-static`);
  окно `SDL_CreateWindow(title, w, h, SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE)`
  с клиентской областью `width×height`; атрибуты GL 2.1 Compatibility,
  double buffer, depth 24, stencil 0.
- `mt_app_gl_create` → `SDL_GL_CreateContext`/`MakeCurrent`, `SDL_GL_SetSwapInterval`
  (0/1), `SDL_GL_GetProcAddress` для `glGetString`/`glClearDepth` и всего
  `rr_gl_api` через хук `mt_platform`; затем `rr_gl_api_load` → `rr__core_bind_gl`
  → `rr_init` (`GLSL 120`, `RR_QUALITY_MEDIUM`, `internal_scale_pct=100`,
  `width/height` = фактический drawable). `rr_config.window/gl` передаются
  `NULL`: текущий `render_retro` их не использует (GL-таблица берётся из
  `rr__core_bind_gl`); при будущем использовании нужен мост `mt_window`/
  `mt_gl_context`.
- События (`SDL_PollEvent`): `SDL_EVENT_QUIT`/`WINDOW_CLOSE_REQUESTED` и
  `Esc` (без автоповтора) — выход; `WINDOW_RESIZED`/`PIXEL_SIZE_CHANGED` —
  запрос нового drawable, при изменении размера вызывается `rr_resize(w,h)`;
  `WINDOW_FOCUS_LOST` — пауза симуляции (аккумулятор сбрасывается, тики не
  идут, кадр продолжает рендериться), `WINDOW_FOCUS_GAINED` — снятие паузы и
  сброс базы времени; `WINDOW_MINIMIZED` — цикл спит 10 мс; `RESTORED` —
  возобновление.
- Shutdown: `rr_shutdown` → `rr__core_unbind_gl` → `mt_app_gl_destroy` (сброс
  хука, `SDL_GL_MakeCurrent(NULL)`, `SDL_GL_DestroyContext`) →
  `mt_app_window_destroy` → `mt_app_sdl_shutdown` → `fc_destroy`/`cp_destroy`/
  `rr_level_free`.

## Главный цикл и сцена

- Время: `mt_app_now_ns()` (SDL performance counter; без SDL — QPC/CLOCK_MONOTONIC).
  `dt_ns` ограничен 250 мс; аккумулятор `APP_TICK_NS=125000` (8 кГц); за кадр
  не более 8000 тиков (антиспираль). Ядро (`core_physics`, `fc_sitl`) времени
  не читает: детерминизм только по тикам и `fc_tick`; `sim_time_s` считается от
  `tick_count/8000`, не от wall clock. Пауза по фокусу — `dt=0`.
- Сцена: `mt_preset_load_file` (cp_desc) + `mt_preset_load_video_link_file`
  (VTX/антенны); `.mtlvl` читается в буфер, `rr_level_load` (CPU-валидация) и
  `rr_upload_level` (GL); SPWN-секция даёт спавн дрона и `mt_vl_home` (OQ-1:
  дом пилота = спавн; fallback — `mt_vl_home_from_cp_desc`). `cp_create/cp_reset`
  с `spawn_pos/spawn_rot` из дома; `mt_sim_fc_default_config` (8k/8k, High,
  `FC_IMU_INTERNAL`, OSD `FC_OSD_MODE_MAX7456` 30×16 PAL, BB/MSP off) →
  `fc_validate_config`/`fc_create`.
- Тик (порядок ADR-023, как в `mt_sim`): RC-ZOH → `cp_step` (DShot от FC(T−1),
  `dshot_valid=0x0F`) → `mt_sim_fc_fill_sensors` → `fc_step` (8 кГц). До первого
  кадра выполняется один тик (инициализирует выход FC/OSD-кадр). RC в T-075 —
  синтетический таймлайн `mt_sim_fc_fill_rc_bf` (AUX1/ARM по фазам, газ
  `--throttle-us`); HID/UI-сценарий — T-076.
- Кадр: `mt_cam_vib_step` (rpm/motor_cmd/contact_flags/armed из FC/cp_state) →
  `mt_cam_build_view` (линза по умолчанию 2.1 мм equidistant 131.4°,
  `lens_k1/k2` из `mt_lens_default`, монтаж tilt 30°, shutter 1/120, readout
  1/90) → `rr_camera` (view из `mt_cam_view`, proj из горизонтального FOV,
  near 0.05/far 800, forward = `rot * (0,0,-1)`) → `mt_vl_update` (SNR/окклюзия/
  Френель/AGC/freeze, `feature_mask = mt_post_feature_mask(MT_POST_MEDIUM)`) →
  `rr_render_frame` (`states=&st`, `state_count=1`, `alpha=0`, `time_of_day=12`,
  `time_s` от тиков, `analog=&vl_frame.analog`, motion/roll из `mt_cam_view`,
  `viewport` = весь backbuffer) → `mt_app_gl_swap`.
- Аллокаций в горячем пути тика/рендера нет: `sim_step_tick`, `build_frame`,
  `mt_vl_update`, camera, OSD-upload и `rr_render_frame` работают по
  контрактам без malloc; временный буфер есть только у `--screenshot`/PNG.

## OSD и шрифт (контракт T-078, `docs/handoff/fc_sitl.md` §4)

- Хост хранит `last_font_rev`; на каждом кадре берёт `fc_osd_get(fc)`
  (`ofr->font_rev`) и `fc_osd_font(fc,&size)`; при первом кадре или изменении
  `font_rev` вызывает `rr_osd_set_font(font, 13824)` (GL-путь), затем
  `rr_osd_upload(ofr)` до `rr_render_frame`. `rr_osd_set_invert` следует
  `FC_OSD_FLAG_INVERT`; режим `RR_OSD_SD`, layout 0,0,720/30×576/16, палитра
  night-crt (fg `0xFFFAF5F2`, bg `0xE6140E0B`, outline `0xB3BDA79A`).
- Headless-путь проверяет наличие/размер шрифта и счётчик загрузок без GL.
- В `cleanroom`-сборке (по умолчанию) `fc_osd_frame` — пустая канва 30×16
  (`0x20`), поэтому OSD-контент на экране не виден; контракт `font_rev`/
  загрузка шрифта при этом отрабатывает (`osd_font_loads=1`). В
  `-DMT_FC_BACKEND=betaflight` подключён реальный MAX7456/MSP DP кадр. Смена
  `font_rev` через Configurator/MSP (T-078) в минимальном срезе T-075 не
  триггерится из CLI — путь обновления атласа реализован в `osd_sync()` и
  готов к T-076.

## Отклонения / упрощения T-075

1. UI/сценарий, HID/`platform_hid` и `ui_layer` не подключены (следующая
   задача T-076); event pump SDL3 для окна реализован, RC — синтетический
   таймлайн `mt_sim_fc_fill_rc_bf` с фиксированным газом.
2. OSD в cleanroom-сборке пустой (ограничение cleanroom, не подключения);
   реальный OSD-контент — только в betaflight-сборке. HD OSD не используется.
3. `rr_config.window/gl = NULL` (render_retro их не читает; GL-таблица
   привязана через `rr__core_bind_gl`/хук `mt_platform`).
4. Сборка без SDL3 (`third_party/SDL` не инициализирован или
   `-DMT_HID_VIRTUAL_ONLY=1`) даёт заглушку `mt_window_sdl`: headless-smoke
   работает, оконный запуск — exit 2 с понятным сообщением. SDL3 собирается
   только при `MT_HID_BACKEND=desktop` (T-073); новые внешние зависимости не
   добавлялись.
5. `--screenshot` читает default framebuffer после post-прохода до swap
   (как `mt_gl_smoke`/`mt_test_frames`); в headless не поддерживается.
6. Автоматический тест resize/focus/close в ctest не выполняется (интерактивные
   события); логика покрыта кодом и ручным GL-прогоном; headless-тест проверяет
   загрузку/сборку кадра/детерминизм/exit-коды/NaN.
7. CI: workflow не менялся (вне зоны T-075). В CI submodule `third_party/SDL`
   не инициализируется, поэтому `mt_window_sdl` собирается заглушкой, а
   `mt_app_gl_smoke` честно уходит в SKIP 77; `mt_app_smoke` (headless) проходит
   всегда. Для реального GL-джоба нужно `submodules: recursive` (или только
   `third_party/SDL`), `libudev-dev` на Linux и Xvfb/llvmpipe (аналогично
   `llvmpipe-smoke`), `MT_APP_REQUIRE_GL=1` для strict-режима.

## Проверки T-075 (локально, Windows GCC 16.2.0 MinGW, Release/Ninja)

- Конфигурация/сборка в `C:\Temp\fpv-t075-build` (вне репозитория, SDL3
  desktop): PASS.
- `ctest -LE slow -j4`: **52/52 PASS** (включая `mt_app_smoke` 30 проверок и
  `mt_app_gl_smoke` 10 проверок, PNG 640×360, GL `NVIDIA GeForce GTX 1050 Ti`).
- Без SDL (`-DMT_HID_VIRTUAL_ONLY=1`, `C:\Temp\fpv-t075-build-nosdl`): сборка
  `mt_app` PASS, `--headless` PASS, окно → exit 2 `MT-E-GL-UNAVAILABLE`.
- `check_deps.py`: OK (14 модулей, граф ацикличен).
- `check_flags.py`: OK (30 детерминированных файлов, gcc).
- `check_symbols.py --platform windows`: OK (9 библиотек, 61 853 инструкции).
- `check_mojibake.py`: OK (626 файлов).
- `clang-format` (LLVM 19.1.7, `.clang-format`): новые файлы отформатированы;
  `mt_platform.c` изменён минимальным хунком без переформатирования файла.
- Замеры — `docs/perf/mt_app.md`.
