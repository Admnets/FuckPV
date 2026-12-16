# ADR-028 — GL-бэкенд Stage 3: встроенный GL 2.1 loader и headless-контекст (WGL/EGL/WebGL1)

**Дата:** 2026-12-16. **Статус:** принято оркестратором для Stage 3 (T-032).

## Контекст
`render_retro` с T-024/T-028/T-031 работает через приватную таблицу `rr_gl_api` и
`rr__core_bind_gl`, но проверялся только на mock-GL. Для гейта Stage 3 нужны реальный
GL 2.1/GLSL 120, `llvmpipe` smoke, `rr_ref` SSIM ≥0.98 и перф-замеры (≤250 draw calls,
≤150k tris, 60 FPS на целевом GPU). `include/mt_api/mt_platform.h` уже описывает окно/контекст,
но `src/platform/` пока отсутствует.

`research/00_MASTER_ARCHITECTURE.md` и `docs/ORCHESTRATOR.md` называют SDL3 3.4.22 и glad2 (GL 2.1)
стеком продукта. При этом:
- новых внешних зависимостей в репозитории нет, а их добавление требует ADR и доступных
  артефактов (SDL3/glad2 сейчас не вендорены и не установлены);
- Stage 3 не требует ввода, UI, звука и интерактивного окна — нужен headless-рендер одного кадра
  с реальным GL/llvmpipe и `rr_capture`;
- публичный контракт `mt_platform.h` и `rr_gl_api` уже заморожен для Stage 3.

## Решение
1. Для Stage 3 реализуется **минимальный встроенный GL 2.1 loader без сторонних зависимостей**:
   - **Windows:** скрытое Win32-окно + WGL (`opengl32.dll`, `gdi32`, `user32`), указатели
     `rr_gl_api` через `wglGetProcAddress`/`GetProcAddress`;
   - **Linux:** динамическая загрузка через `dlopen` (`libEGL.so.1`/`libGL.so.1`), EGL
     surfaceless/pbuffer (предпочтительно для Mesa llvmpipe) или GLX при наличии дисплея;
     линковка с GL-библиотеками не требуется;
   - **Emscripten/WebGL1:** заполнение `rr_gl_api` штатными WebGL1/GLES2-примитивами Emscripten
     (компиляционная ветка; браузерный smoke — Stage 5).
   Все бэкенды заполняют один и тот же `rr_gl_api` (включая `compressed_tex_image2d` и
   поля T-031: attrib pointers/draw/uniform setters) и привязывают его через
   `rr__core_bind_gl`. `include/mt_api/*` не меняется.
2. Реализуется минимальное подмножество `mt_platform.h` в `src/platform/` для desktop-
   рендера/smoke: `mt_platform_init/shutdown`, `mt_window_*`, `mt_gl_*` (без HID/аудио/FS;
   остальные платформенные модули остаются на следующие этапы). `modules.json` уже содержит
   модуль `mt_platform` с путём `src/platform`; CMake-цель и зависимости добавляются в T-032.
3. Добавляется host-only цель `mt_gl_smoke` (не для Emscripten): загружает synthetic `.mtlvl`,
   поднимает headless-контекст, рендерит кадр через `rr_render_frame` с `RR_FLAG_CAPTURE`,
   сохраняет PNG/raw и печатает stats/строку GL renderer (включая `llvmpipe`). При отсутствии
   GL-контекста smoke честно завершается кодом пропуска/ошибки (не маскирует падение реального
   рендера); CI-шаг может быть опциональным до появления гарантированного llvmpipe-окружения.
4. SDL3 и glad2 остаются целевым стеком для Stage 4 (интерактивное окно/ввод/аудио/UI) и могут
   быть добавлены отдельным ADR; Stage 3 использует встроенный loader как осознанное временное
   отклонение от исследовательского стека. Требования GL 2.1 / GLSL 120 / WebGL1 не меняются.
5. Новые внешние зависимости, `include/mt_api/*`, `research/` и уровни `race_ring`/`bando` не
   затрагиваются; `research/` остаётся архивом.

## Влияние
- T-032 получает конкретный объём: `src/platform/` (минимальный `mt_platform`), `src/render/`
  (loader/адаптер `rr_gl_api`), `tools/mt_gl_smoke.c`, CMake/тесты, smoke/перф-замеры;
  T-031 фиксирует поля `rr_gl_api`, поэтому T-032 стартует после его слияния.
- Появляется реальный путь проверки GL 2.1/llvmpipe, `rr_capture` и будущих golden/SSIM;
  mock-GL остаётся основным детерминированным тестом без GPU.
- Риски: собственный loader нужно проверять на реальных драйверах Windows/Linux; Emscripten
  WebGL1-ветка требует отдельного браузерного smoke в Stage 5; минимальный `mt_platform` не
  покрывает ввод/аудио/файловую систему до Stage 4.
- Отклонение фиксируется в `docs/STATUS.md` (D-30) после приёмки T-032; до этого действуют
  D-23/D-27 (реальный GL ещё не подключён).
