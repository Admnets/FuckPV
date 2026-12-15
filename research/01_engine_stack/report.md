# Agent 01 — языковой и движковый стек, структура репозитория, AI-процесс

**Роль:** Core Architect & AI-Pipeline Lead
**Дата:** 2026-12-14
**Статус:** v1.0, контракт `contract-v0.1`
**Якоря:** `research/CONSTRAINTS.md`, `research/INTERFACES_BASELINE.md`
**Рабочая папка:** `research/01_engine_stack/`

Краткий вывод: выбран **C17 + SDL3 3.4.22 + glad2 (GL 2.1) + собственный тонкий GL-слой +
SDL3 audio**, сборка **CMake 3.28+ / Ninja / Emscripten 7.0.5**, шейдеры — офлайн-генератор
из одного источника в **GLSL 1.20** и **GLSL ES 1.00**. Это единственный вариант из
рассмотренных, который одновременно даёт GL 2.1/GLSL 1.20 на GeForce 8600 GT, WebGL 1.0
в WASM, C ABI с `render_retro/core_physics/fc_sitl`, предсказуемый размер < 100 МБ и
понятную для ИИ-агентов кодовую базу без C++-рантайма и без «магии» движка.

---

## 1. Решение

### 1.1 Таблица решения

| Критерий | Выбранное значение | Вердикт |
|---|---|---|
| Язык прикладного и движкового кода | C17 (подмножество C11), C ABI, без исключений/RTTI | Совпадает с `core_*`, `fc_sitl`, `render_retro`; собирается MSVC 19.4x, GCC 13+, Clang 18+, Emscripten 7.0.5 |
| Окно, события, gamepad/HID | SDL3 3.4.22 (zlib), `SDL_MAIN_USE_CALLBACKS` | Один API на Windows/Linux/Web; публичный `SDL_hidapi.h`; WebGL-контекст создаётся SDL3 |
| GL-загрузчик | glad2, API `gl:compatibility=2.1` + нужные EXT | На desktop ровно GL 2.1; на web GLES2-функции даёт Emscripten, glad не нужен |
| Рендер | Собственный `render_retro` (C17), без raylib/bgfx/sokol | Полный контроль над GL 2.1/GLSL 120, батчингом, lightmaps и WebGL1-лимитами |
| Аудио | SDL3 audio, 48 кГц, float32, callback | Нет второй библиотеки; WASAPI/ALSA/PipeWire/WebAudio; miniaudio — только fallback |
| Сборка | CMake 3.28+ + Ninja + CMakePresets; emcmake для WASM | Один набор presets на 4 цели; Emscripten-тулчейн официальный; AI-агенты знают CMake |
| Шейдеры | Офлайн-генератор Python из `shaders/src/*.glsl` | Два диалекта из одного источника; валидация glslang + headless Chrome; без runtime-компиляции вариантов |
| Формат ассетов | Собственные `.mtmesh/.mttex/.mtlvl/.mtpak` + JSON-манифесты | Детерминированный bake, версионирование, контроль бюджета в CI |
| Лицензия продукта | GPL-3.0-or-later для комбинированного продукта; исходники наших модулей — MIT | Единственный способ легально линковать Betaflight SITL (GPL-3.0-or-later) в один бинарь и WASM |
| CI | GitHub Actions: Windows x64, Linux x64, Linux ARM64, Emscripten | 4 сборочные цели, 3 платформы детерминизма, size-budget, license scan |
| Бюджет размера | Desktop 55,8 МБ; Web 45,0 МБ; универсальный пакет 69,8 МБ | < 100 МБ с запасом 44/55 МБ |

### 1.2 Ключевые числа

| Параметр | Значение | Комментарий |
|---|---:|---|
| Тик симуляции | 8 000 Гц, dt = 125 мкс | `MT_TICK_HZ`, целочисленный счётчик |
| Кадр 1280×720@60 | 16,67 мс | 921 600 пикселей |
| Бюджет симуляции в кадре (High) | ≈ 11,0 мс | 133 тика × 82,5 мкс (физика 4 кГц + FC 8 кГц) |
| Бюджет рендера CPU | ≤ 2,5 мс | 120–250 draw calls, 150k треугольников |
| Бюджет аудио | ≤ 0,5 мс/кадр | 48 кГц, 64 голоса |
| Draw calls | цель 120, предел 250 | сортировка по material+texture |
| Треугольники | ≤ 150 000 в кадре, ≤ 400 000 в уровне | индекс uint16, меши ≤ 65 535 вершин |
| VRAM | текстуры ≤ 64 МБ, геометрия ≤ 24 МБ, буферы ≤ 8 МБ | 8600 GT: 256/512 МБ |
| Бинарь Windows x64 | ≈ 5,5 МБ | static CRT `/MT`, SDL3 static, linker GC |
| WASM-бандл | ≈ 4,7 МБ (≈ 1,8 МБ brotli) | wasm + JS + worklet |
| Пакет desktop | ≈ 55,8 МБ | тексты, меши, уровни, звук, шрифты |
| Пакет web | ≈ 45,0 МБ | отдельный texture pack |
| Шейдерных вариантов | 10 материалов × 2 диалекта = 20 | компиляция на старте ≤ 1 с |

### 1.3 Отклонения и уточнения от baseline

1. **`fc_sitl` не может быть upstream-SITL как есть.** Проверено по исходникам
   Betaflight 2026.12.2: `src/platform/SIMULATOR/sitl.c` использует `pthread`, `clock_gettime`,
   `micros64_real()`, UDP-потоки и `-Ofast`. Для бит-в-бит детерминизма и WASM нужен
   собственный детерминированный harness: замена времени на тик, удаление потоков/UDP,
   прямой вызов планировщика FC. Это работа Agent 02; контракт `fc_step()` остаётся.
2. **Профиль Low** уточняется до 2 кГц FC + 2 кГц физики (в baseline физика 4 кГц с опцией
   8 кГц). Это не меняет `MT_TICK_HZ = 8000`; профиль — параметр реплея и конфига.
   Причина: WASM на слабом CPU не выдерживает 4 кГц FC при 3–5× замедлении.
3. **GL-контекст создаёт `mt_platform`, а не `render_retro`.** Baseline говорит
   «`rr_init()` создаёт GL-контекст через `mt_platform`»; уточняем: `rr_init()` получает
   уже созданный `mt_gl_context*` и не владеет окном. Это убирает цикл `render -> platform`.
4. **GPL-3.0 — продуктовое решение, не API.** Оно не меняет заголовки, но меняет модель
   распространения: исходники всего комбинированного продукта публикуются, наши модули
   остаются MIT для переиспользования. Подробно в §2.9 и §11.

---

## 2. Альтернативы

### 2.1 Сводная таблица (полная матрица — в `stack_matrix.md`)

| # | Вариант | GL 2.1 | WebGL1 | WASM | Лицензия | Размер (оценка) | Итог |
|---|---|---|---:|---:|---|---:|---|
| 1 | C17 + SDL3 + glad + свой GL | да | да | да | zlib/MIT | бинарь 5,5 МБ | **выбран** |
| 2 | C17 + raylib 6.2 | да (`RL_OPENGL_21`, `#version 120`) | да (GLES2) | да | zlib | lib 2,11 МБ | резерв |
| 3 | C++20 + bgfx | **нет** (официально GL 4.3+) | **нет** (WebGL2) | да | BSD-2 | 6–10 МБ | отклонён |
| 4 | sokol_gfx/sokol_app | **нет** (GL 4.1/4.3, `#version 410`) | **нет** (WebGL2) | да | zlib | ~1 МБ | отклонён |
| 5 | Rust + wgpu/winit | **нет** (GL 3.3+/GLES3) | **нет** (WebGL2) | да | MIT/Apache-2.0 | 3–6 МБ | отклонён |
| 6a | Godot 3.x GLES2 | да | да | да | MIT | wasm > 20 МБ | отклонён |
| 6b | Godot 4.x Compatibility | **нет** (GL 3.3+) | **нет** (WebGL2) | да | MIT | wasm ~ 40 МБ | отклонён |
| 7 | Zig как сборщик | n/a | n/a | частично | MIT | — | вспомогательный |

### 2.2 Вариант 1 — C17 + SDL3 + собственный GL 2.1/GLSL 1.20 слой

**Состав:** SDL3 3.4.22 (zlib), glad2 (MIT), собственный `render_retro`, SDL3 audio,
`yyjson` (MIT) для JSON, `xxHash` (BSD-2), `stb` (public domain/MIT) для bake-инструментов.

**Числа:**
- SDL3 3.4.22: dev-пакет Windows x64 — 1,1 МБ zip; `SDL3.dll` — 2,74 МБ; статическая
  `libSDL3.a`, собранная mingw с полным набором подсистем, — **6,13 МБ** (измерено).
  При отключении GPU/Camera/Sensor/Tray/Dialog/Vulkan и `-ffunction-sections` вклад в
  бинарь после linker GC — **2,0–2,5 МБ** (оценка).
- glad2: generated loader GL 2.1 + EXT — ~100 КБ исходника, ~40–60 КБ кода (оценка).
- Собственный рендер: 8–12 тыс. строк C17 (оценка), без внешнего движка.
- Бинарь Windows x64: **5,0–5,8 МБ** со static CRT `/MT` (оценка; SDL3 + наш код + CRT).

**Почему подходит:**
- GL 2.1 — не «поддерживается», а является единственным целевым API: мы сами решаем, какие
  EXT использовать, и не боимся, что фреймворк позовёт `glVertexAttribDivisor` или `layout()`.
- WebGL1 — тот же GLES2-подмножество; SDL3 на Emscripten создаёт WebGL1, если запросить
  `SDL_GL_CONTEXT_MAJOR_VERSION=2` (проверено по `SDL_emscriptenopengles.c`: WebGL2 только
  при `major_version == 3`).
- C ABI с `core_physics`, `fc_sitl`, `render_retro` — без маршалинга, без C++ name mangling.
- Для ИИ-агентов: один язык, один стиль, минимум «умных» абстракций; каждый модуль
  компилируется отдельно и проверяется контрактным тестом.

**Минусы:** больше кода рендера/платформы, чем у raylib; нужно самим написать батчинг,
FBO-обёртки, загрузку мешей, UI-батч. Компенсируется тем, что всё это всё равно пришлось бы
писать поверх raylib/bgfx для retro-пайплайна.

### 2.3 Вариант 2 — C17 + raylib 6.2 (`rshapes/rlgl`, `GRAPHICS_API_OPENGL_21`)

**Что проверено:**
- raylib 6.2 (2026-10-15), zlib. В `rlgl.h` есть `RL_OPENGL_21 // OpenGL 2.1 (GLSL 120)`;
  дефолтные шейдеры для этого пути начинаются с `#version 120` (строки 5066–5074, 5110–5111).
- Wiki raylib: `PLATFORM_DESKTOP_GLFW` поддерживает OpenGL 1.1/2.1/3.3/4.3;
  `PLATFORM_WEB` — WebGL 1.0 (GLES2) и WebGL 2.0. То есть GL 2.1 и WebGL1 **реально
  достижимы**.
- Размер: `libraylib.a` (mingw x64) — **2,11 МБ** (измерено); `raylib.dll` — 1,93 МБ;
  dev-zip Windows x64 — 2,5 МБ. Вклад в бинарь после GC — ~1,3–1,6 МБ (оценка).

**Почему не выбран:**
- rlgl — это уже готовый батчер/материальный слой со своей моделью: один шейдер на батч,
  vertex colors, `rlBegin/rlEnd`, ограниченный контроль над layout вершин. Для BSP +
  lightmaps + alpha-test + FBO-постобработки придётся обходить rlgl и писать свой GL-код
  рядом — два слоя вместо одного.
- Дефолтные шейдеры raylib для GL 2.1 есть, но материал/lightmap/туман/FPV-дисторсия всё
  равно пишутся с нуля; выигрыш только в window/input/audio, которые SDL3 даёт лучше
  (HIDAPI, main callbacks, WebGL1-контроль).
- rlgl исторически имеет ветки `GRAPHICS_API_OPENGL_11/21/33/ES2`; поведение FBO/VAO на
  2.1 зависит от EXT и меньше тестируется, чем 3.3. Для 8600 GT это лишний риск.

**Вердикт:** хороший резерв, если сроки по собственному рендеру сорвутся. Переход на raylib
оцениваю в **+10–15 агент-дней** на обход rlgl и стабилизацию GL 2.1-ветки; контракт
`render_retro` при этом сохраняется, меняется только реализация.

### 2.4 Вариант 3 — C++20 + bgfx + GLFW/SDL

**Числа и факты:**
- bgfx (BSD-2), README на 2026-12-14: поддерживаемые backend'ы — **OpenGL 4.3+,
  OpenGL ES 3.0+, WebGL 2.0**, D3D11/12, Metal, Vulkan, WebGPU. GL 2.1 и WebGL1 в
  официальном списке **отсутствуют**.
- Размер bgfx static с одним GL-backend'ом — 6–10 МБ в зависимости от включённых renderer'ов
  (оценка; bgfx тянет `bx`, `bimg`, встроенные шейдеры). Плюс `shaderc` для офлайн-компиляции.
- C++20 добавляет второй ABI/рантайм к C-модулям; нужен `extern "C"`-слой, а агенты получают
  ещё один язык и стиль.

**Почему отклонён:** жёсткое требование C3 (GL 2.1/GLSL 1.20) и C5 (WebGL1) не выполняется
официально. Даже если в старых коммитах был GL 2.1-backend, он не поддерживается и не
тестируется; шейдерный тулчейн bgfx генерирует GLSL 120/ES 100 только для старых профилей,
которые уже выпилены. Это не «риск», а несовместимость по определению.

### 2.5 Вариант 4 — sokol_gfx + sokol_app

**Числа и факты:**
- sokol — zlib, один заголовок на модуль, очень маленький (~1 МБ исходников на весь набор).
- `sokol_gfx.h`: desktop GL backend требует `#version 410` или `430`; GLES3 — `300 es`;
  Emscripten — `-s USE_WEBGL2=1`, то есть **WebGL2**.
- `sokol_app.h`: 3D-API — Metal, D3D11, **GL4.1/GL4.3, GLES3, WebGL2**, WebGPU; GL 2.1/GLES2
  нет. На Emscripten допускается только `SOKOL_GLES3` или `SOKOL_WGPU`.

**Почему отклонён:** sokol_gfx — лучший минималистичный API на рынке, но он сознательно
таргетит GL 3.3+/GLES3. Для 8600 GT и WebGL1 не подходит ни GL-слой, ни sokol_app. Если бы
C3/C5 допускали GL 3.3/WebGL2, sokol был бы сильным кандидатом №2 после собственного слоя.

### 2.6 Вариант 5 — Rust + wgpu/winit

**Числа и факты:**
- wgpu README: native — Vulkan/Metal/D3D12/OpenGL; таблица: **OpenGL 3.3+**, **GLES 3.0+**,
  wasm — **WebGL2** и WebGPU. GL 2.1/GLES2/WebGL1 нет.
- Бинарь Rust + wgpu + winit: 3–6 МБ stripped на desktop (оценка), wasm + wasm-bindgen —
  2–4 МБ (оценка), плюс второй тулчейн (`cargo`, `wasm-bindgen`, `wasm-opt`).
- C ABI возможен, но `core_physics/fc_sitl/render_retro` на C17 всё равно остаются; FFI-слой
  и `unsafe` добавляют риск, а выигрыш по GL-уровню нулевой.

**Почему отклонён:** wgpu — это WebGPU-подобная модель, которая на GL backends требует
GLES3/GL3.3 и не умеет GL 2.1. Для 8600 GT/WebGL1 — несовместимость. Плюс два тулчейна
и более медленный цикл правок для ИИ-агентов.

### 2.7 Вариант 6 — Godot 3.x (GLES2) / Godot 4.x (Compatibility)

**Godot 3.x:**
- GLES2-backend официально маппится на **OpenGL 2.1 / GLES2 / WebGL1** (документация Godot 3.5).
- Web-экспорт: пустая 2D-сцена > 20 МБ (3.5), по публичным отчётам — 20–30 МБ wasm;
  desktop-бинарь — 60–90 МБ. Это уже на грани/за пределом 100 МБ с ассетами.
- Интеграция Betaflight C-SITL: только через модуль движка (C++), пересборка Godot,
  свой main loop. Детерминизм 8 кГц и отсутствие `sleep/chrono` в симуляции — борьба с
  движком, а не использование.
- Для 9 параллельных ИИ-агентов: огромная C++-кодабаза, длинная сборка, конфликты в
  `scene/`, `servers/`, `modules/`; агенты не могут работать изолированно по папкам.

**Godot 4.x:**
- Compatibility renderer требует **GL 3.3 / GLES3 / WebGL2** (та же документация);
  WebGL1 нет. Web-экспорт 4.3: ~40 МБ wasm несжатого, ~5 МБ brotli; 4.0 — > 40 МБ.
- Для C3/C5 — прямое несоответствие.

**Вердикт:** Godot 3.x — единственный «готовый движок» с GL 2.1/WebGL1, но цена — размер,
сложность интеграции FC, детерминизм и параллельная работа агентов. Godot 4.x отпадает по
GL/WebGL. Оба не подходят для продукта, который должен быть < 100 МБ и собираться
CLI-агентами без GUI-редактора.

### 2.8 Вариант 7 — Zig (`zig cc` + `build.zig` vs CMake)

**Что даёт Zig:**
- `zig cc` — это Clang + libc + кросс-тулчейны в одном бинаре; отлично для hermetic-сборки
  C17 под Linux ARM64 и Windows без установленного MSVC.
- `zig build` — декларативный build-граф, кэш, кросс-компиляция; версия 0.15.1 (2025-08-29),
  API `build.zig` меняется между минорными версиями (0.11 → 0.12 → 0.13 → 0.14 → 0.15),
  что для ИИ-агентов означает «примеры из интернета часто не компилируются».
- Emscripten — не целевой triple для Zig; `zig build` может вызвать `emcc` как внешнюю
  команду, но это уже не hermetic и не даёт SDL3/Emscripten sysroot «из коробки».

**Вердикт:** **CMake + Ninja + CMakePresets** — основной build. Zig используется точечно:
`zig cc` как `CMAKE_C_COMPILER` для Linux ARM64/Windows cross-сборок в CI, если нет
нативного тулчейна. `build.zig` не вводим: второй build-граф удвоит поддержку и усложнит
AI-агентам поиск ошибок. Оценка выигрыша от Zig как основного build — 0; оценка риска
(смена API, отсутствие Emscripten-порта) — высокая.

### 2.9 Лицензионная совместимость и решение по Betaflight

Лицензии выбранных компонентов:

| Компонент | Лицензия | Совместима с GPL-3.0 | Примечание |
|---|---|---:|---|
| SDL3 3.4.22 | zlib | да | permissive, attribution |
| glad2 | MIT | да | generated loader |
| raylib (резерв) | zlib | да | не линкуется в основной продукт |
| yyjson | MIT | да | JSON |
| cgltf | MIT | да | import glTF |
| stb | public domain / MIT | да | bake-инструменты |
| xxHash | BSD-2 | да | хеши |
| miniaudio (fallback) | public domain / MIT-0 | да | аудио |
| Betaflight 2026.12.2 | **GPL-3.0-or-later** | — | `fc_sitl`, статическая линковка |
| Emscripten runtime | MIT/UIUC | да | wasm |
| glslang (CI) | BSD-3 | да | валидация шейдеров |

В заголовках исходников Betaflight указано «either version 3 of the License, or (at your
option) any later version» (например, `src/platform/SIMULATOR/sitl.c`), поэтому
комбинированный продукт может распространяться как GPL-3.0-or-later.

Варианты распространения:

| Вариант | Как | Плюсы | Минусы | Вердикт |
|---|---|---|---|---|
| **A. Весь продукт GPL-3.0-or-later** | `fc_sitl` статически линкуется в `mt_app`; исходники продукта публикуются | 8 кГц in-process, один бинарь, WASM, детерминизм, простой CI | нельзя закрыть исходники продукта | **выбран** |
| B. Отдельный GPL-процесс + MIT-host | `fc_sitl` — отдельный exe, IPC через shared memory | теоретически host можно оставить MIT | desktop-only; web/WASM всё равно линкует GPL; IPC 3–8% CPU и jitter; юр. риск «combined work» | отклонён |
| C. Clean-room FC | своя реализация без кода Betaflight | проприетарная лицензия возможна | 10+ агент-дней, риск несовпадения с C10, нет «эталонного» Betaflight | только как future path |
| D. Наши модули MIT + комбинированный продукт GPL | inbound MIT, outbound GPL для бинаря | переиспользование наших модулей; GPL соблюдён | получатель бинаря всё равно получает GPL-права на комбинированное произведение | **принято как дополнение к A** |

Почему A, а не B:
- C1 требует Web/WASM. В WASM нет `fork/exec`; Emscripten-потоки и общая память — это
  всё равно один загружаемый модуль, поэтому GPL-код в нём делает GPL весь бандл.
- C2 требует бит-в-бит детерминизма. IPC-локстеп на 8 кГц добавляет планировщик ОС и
  jitter; оценка: 2 сообщения × 2–5 мкс × 8000 = 32–80 мс/с (3–8% CPU), плюс
  недетерминированный порядок пробуждения. Внутрипроцессный вызов `fc_step` — 0 IPC.
- C10 требует полной эмуляции FC (MSP/OSD/Blackbox). Держать два процесса и два набора
  состояния сложнее, чем один in-process.
- GPL-3.0 не запрещает продавать продукт; она требует предоставить исходники получателям
  бинаря. Для проекта, который и так генерируется из текста ИИ-агентами, это приемлемо.

Юридическая оговорка: это инженерная оценка, не заключение юриста. Перед релизом нужен
review лицензий (SPDX, `LICENSES/`, `SOURCE_OFFER.md`) и, при коммерческом распространении,
консультация юриста. «Betaflight» — товарный знак; в UI указывать «Betaflight SITL
(GPL-3.0-or-later)», не создавать впечатление endorsement.

### 2.10 Что изменило бы решение

| Изменение требования | Что станет viable | Почему |
|---|---|---|
| Отказ от GL 2.1 (минимум GL 3.3) | bgfx, sokol_gfx, Godot 4, wgpu | Все они нативно таргетят GL 3.3+/GLES3 |
| Отказ от WebGL1 (минимум WebGL2) | bgfx, sokol_gfx, Godot 4, wgpu | WebGL2 есть у всех |
| Проприетарная лицензия обязательна | Убрать Betaflight SITL или заменить clean-room FC | GPL-3.0 несовместима с закрытым бинарём |
| Срок < 2 недель на playable | raylib или Godot 3 | Готовые окно/ввод/аудио/рендер |
| Нужен редактор уровней | Godot 3/4 | Но GUI-редактор запрещён условиями |

---

## 3. Архитектура модуля

### 3.1 Компоненты

```mermaid
flowchart TB
    subgraph App["mt_app (executable)"]
        LOOP["fixed-step loop<br/>8 kHz tick / 60 Hz frame"]
        REPLAY["replay logger<br/>.mtrep"]
        CLI["CLI / config"]
    end

    subgraph Platform["mt_platform (only OS layer)"]
        WIN["window / events<br/>SDL3"]
        GLC["GL context<br/>GL 2.1 / GLES2 / GLES3"]
        HID["HID / gamepad<br/>SDL3 + SDL_hidapi"]
        AUD["audio device<br/>SDL3 audio"]
        FS["VFS<br/>async load"]
        TIME["monotonic clock<br/>frame pacing only"]
    end

    subgraph Core["deterministic core (no OS, no GL)"]
        MATH["core_math"]
        UNITS["core_units"]
        BODY["core_body"]
        PT["core_powertrain"]
        PHYS["core_physics"]
        FC["fc_sitl<br/>Betaflight GPL-3.0-or-later"]
    end

    subgraph Presentation["presentation (read-only snapshots)"]
        RR["render_retro<br/>GL 2.1 / GLSL 120 / ES 100"]
        AS["audio_synth"]
        UI["ui_layer"]
    end

    subgraph Tools["offline tools (host)"]
        SG["shader_gen"]
        BAKE["asset_bake"]
        LV["level_validate"]
        DET["determinism_check"]
    end

    CLI --> LOOP
    LOOP --> PHYS
    LOOP --> FC
    LOOP --> RR
    LOOP --> AS
    LOOP --> UI
    WIN --> LOOP
    HID --> LOOP
    GLC --> RR
    AUD --> AS
    FS --> LOOP
    TIME --> LOOP
    PHYS --> MATH
    PHYS --> UNITS
    PHYS --> BODY
    PHYS --> PT
    FC --> MATH
    FC --> UNITS
    RR --> MATH
    UI --> RR
    AS --> MATH
    SG --> RR
    BAKE --> RR
    LV --> LOOP
    DET --> LOOP
    REPLAY --> LOOP
```

### 3.2 DAG зависимостей

```mermaid
flowchart LR
    T["mt_types"] --> P["mt_platform"]
    T --> M["core_math"]
    M --> U["core_units"]
    U --> B["core_body"]
    M --> PT["core_powertrain"]
    B --> PH["core_physics"]
    PT --> PH
    T --> FC["fc_sitl (GPL)"]
    M --> FC
    U --> FC
    P --> RR["render_retro"]
    M --> RR
    U --> RR
    M --> AS["audio_synth"]
    RR --> UI["ui_layer"]
    PH --> APP["mt_app"]
    FC --> APP
    RR --> APP
    AS --> APP
    UI --> APP
    P --> APP
```

Правила DAG:
- `core_math` не зависит ни от чего, кроме `<stdint.h>/<stddef.h>/<float.h>`.
- `core_units` — только `core_math`.
- `core_body` — `core_math`, `core_units`.
- `core_powertrain` — `core_math`, `core_units`.
- `core_physics` — фасад над `core_body` + `core_powertrain`.
- `fc_sitl` — `core_math`, `core_units`; **не** зависит от `core_physics`.
- `render_retro` — `core_math`, `core_units`, `mt_platform` (контекст/капы), но **не**
  `core_physics`; получает только `cp_state`/`fc_osd_frame` как read-only.
- `audio_synth` — `core_math`; не зависит от платформы.
- `ui_layer` — `render_retro` (draw API), снапшоты, OSD.
- `mt_app` — единственный, кто знает всё и владеет порядком вызовов.
- `src/platform` — единственное место, где разрешены `SDL3/*`, `GL/*`, `<pthread.h>`,
  `<windows.h>`, `<unistd.h>`, `<time.h>`.
- `src/render/gl` — единственное место в `render_retro`, где разрешены `glad/gl.h` и
  `<GLES2/gl2.h>`; `render_retro` не включает SDL.

### 3.3 Потоки и главный цикл

| Поток | Частота | Что делает | Что не делает |
|---|---:|---|---|
| Main / sim | 8 кГц (батчами по кадру) | `cp_step`, `fc_step`, `as_push_telemetry`, replay | не спит, не читает wall clock внутри тика |
| Render | 60 Гц (main thread) | интерполяция снапшотов, draw list, GL | не пишет в состояние симуляции |
| Audio | callback 48 кГц | `as_render` по SPSC-кольцу телеметрии | не аллоцирует, не блокирует |
| HID | 1000 Гц | опрос HID/gamepad, SPSC-очередь `mt_input_sample` | не вызывает sim/FC напрямую |
| Loader | по требованию | асинхронная загрузка уровня/текстур | не трогает sim во время тика |

Псевдокод главного цикла:

```c
uint64_t next_tick = 0;
uint64_t frame = 0;
while (!mt_platform_should_quit()) {
    mt_platform_pump_events();

    /* wall clock решает только, сколько тиков наверстать; dt не меняется */
    const uint64_t now_ns = mt_platform_ticks_ns();
    const uint64_t target_tick = (now_ns * MT_TICK_HZ) / 1000000000ull;
    uint32_t catch_up = 0;
    while (next_tick < target_tick && catch_up < MT_MAX_CATCHUP_TICKS) {
        cp_step(physics, &esc_in, &cp_snap);
        fc_step(fc, &sensors_from(cp_snap), &fc_out);
        as_push_telemetry(&telemetry_from(cp_snap, fc_out));
        next_tick++;
        catch_up++;
    }
    if (next_tick < target_tick) {
        /* не догоняем бесконечно: пропускаем визуальные кадры, не тики */
        mt_app_report_sim_lag(target_tick - next_tick);
    }

    const float alpha = (float)((now_ns * MT_TICK_HZ) % 1000000000ull)
                      / (float)1000000000ull; /* только для рендера */
    rr_render_frame(&frame_desc_with_interpolation(alpha));
    mt_gl_swap(gl);
    frame++;
}
```

`MT_MAX_CATCHUP_TICKS` = 4 кадра × 133 тика = 532 (High), 2 кадра для WASM. Если симуляция
не успевает, она **отстаёт от wall clock**, но не меняет dt и не пропускает тики: это
сохраняет детерминизм и даёт честный FPS/лаг. На web `rAF` даёт 60–240 Гц; батч тиков
на кадр — 133 (High) / 33 (Low).

### 3.4 Рендер-пайплайн

| Проход | Что рисует | Материалы | Цели | Draw calls (цель) |
|---|---|---|---|---:|
| 0. Sky | купол/фулскрин, туман | `sky` | main color | 1 |
| 1. Opaque world | BSP-листья, статические меши, lightmap | `world_lm`, `world_lm_fog` | main color + depth | 60–120 |
| 2. Alpha-test | растительность, заборы, декали | `alpha_test` | main color + depth | 20–40 |
| 3. Transparent | частицы, пропеллеры, стекло | `particle`, `blend` | main color, sorted | 10–30 |
| 4. FPV post | lens distortion, vignette, scanline, color grade | `post_fpv` | FBO → main | 1–2 |
| 5. UI/OSD | меню, гараж, OSD, debug | `ui`, `osd` | main color, ortho | 10–30 |

Fullscreen-проходов постобработки ≤ 3 (C3): базовый вариант — 1 (`post_fpv`), High — 2
(`post_fpv` + `post_crt`). Bloom/SSAO/тени реального времени отсутствуют.

### 3.5 Граница платформы

`mt_platform` — единственный модуль, который знает ОС. Он предоставляет:
- окно и события (SDL3);
- GL-контекст и капы (SDL3 + glad на desktop, GLES2 на web);
- HID/gamepad (SDL3 gamepad + `SDL_hidapi.h`);
- аудио-устройство (SDL3 audio, callback);
- VFS (sync desktop, async web);
- монотонные часы **только для пейсинга кадра**.

`render_retro` не создаёт окно и не включает SDL. `mt_app` создаёт окно/контекст, передаёт
`mt_gl_context*` в `rr_init`, а `rr_init` лишь загружает GL-функции и ресурсы.

### 3.6 Граница FC

```
mt_app: cp_state (после физики)
   -> fc_sensors (гиро/аксель/батарея/баро/маг/ESC-телеметрия)
   -> fc_step()  [тик FC, 8k/4k/2k]
   -> fc_outputs (dshot[4], motor_cmd[4], OSD, MSP, Blackbox)
   -> cp_esc_input
   -> cp_step() на следующем тике
```

`fc_sitl` не вызывает `core_physics`; `core_physics` не вызывает `fc_sitl`. Композиция —
только в `mt_app`. Это позволяет:
- тестировать физику без FC (stub FC);
- тестировать FC на записанных сенсорах (реплей);
- заменить FC на clean-room реализацию без изменения физики.

### 3.7 Ассет-пайплайн

```
assets/src/*.png  --stb_image-->  mip chain  --stb_dxt-->  .mttex (DXT1/5)
                                      \--RGBA4444/ETC1--> .mttex (web)
assets/src/*.gltf --cgltf------->  quantize  -----------> .mtmesh
levels/<id>/level.json ---------->  validate  ----------> .mtlvl (BSP + lightmaps)
shaders/src/*.glsl -------------->  shader_gen ---------> build/gen/shaders/*.h
all files ----------------------->  mtpak (sorted) -----> .mtpak (web)
```

Bake детерминирован: сортировка файлов по пути, фиксированные параметры компрессии,
никаких timestamp в заголовках, SHA-256 входа в манифесте.

---

## 4. API-контракт

### 4.1 Правила ABI

1. Только C ABI: `extern "C"`, фиксированные `int32_t/uint32_t/uint64_t`, без `bool` в
   публичных структурах (используем `uint8_t`), без битовых полей, без C++ типов.
2. Каждая публичная структура имеет `uint32_t struct_size` первым полем; читатель проверяет
   `struct_size >= MT_SIZEOF_KNOWN`. Это даёт additive-эволюцию без слома ABI.
3. Никаких указателей на внутренние структуры; только opaque handles (`mt_window*`,
   `mt_gl_context*`, `mt_audio_device*`, `mt_fs*`).
4. Владение указано в комментарии у каждой функции: `// owns:`, `// borrows:`, `// thread:`.
5. Ошибки — `mt_status`; никаких `errno`, исключений, `abort()` в публичном API. Текст
   ошибки — `mt_platform_last_error()` (thread-local в платформе).
6. Никаких аллокаций в тике; все публичные функции, которые могут аллоцировать, помечены
   `// alloc: yes` и не вызываются из `cp_step/fc_step`.
7. Заголовки `mt_api/*.h` компилируются отдельно как C17 и как C++17 (для тестов и тулинга).
8. `MT_STATIC_ASSERT` на размеры и offset'ы всех сериализуемых структур; `#pragma pack`
   запрещён, раскладка — explicit padding.

### 4.2 `include/mt_api/mt_platform.h` (владелец Agent 01)

```c
#ifndef MT_API_MT_PLATFORM_H
#define MT_API_MT_PLATFORM_H

#include "mt_types.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct mt_window      mt_window;
typedef struct mt_gl_context  mt_gl_context;

typedef enum {
    MT_GL_API_GL21   = 0,   /* desktop: OpenGL 2.1 compatibility, GLSL 120 */
    MT_GL_API_GLES2  = 1,   /* web: WebGL 1.0, GLSL ES 100 */
    MT_GL_API_GLES3  = 2    /* web: WebGL 2.0, GLSL ES 100 shaders allowed */
} mt_gl_api;

#define MT_WIN_RESIZABLE   (1u << 0)
#define MT_WIN_HIGH_DPI    (1u << 1)
#define MT_WIN_HIDDEN      (1u << 2)
#define MT_WIN_POS_CENTER  INT32_MIN

typedef struct {
    uint32_t    struct_size;
    const char* title;
    int32_t     width;
    int32_t     height;
    int32_t     x;
    int32_t     y;
    uint32_t    flags;
} mt_window_desc;

typedef struct {
    uint32_t struct_size;
    mt_gl_api api;
    int32_t  major;
    int32_t  minor;
    uint8_t  color_bits;
    uint8_t  alpha_bits;
    uint8_t  depth_bits;
    uint8_t  stencil_bits;
    uint8_t  double_buffer;
    uint8_t  vsync;
    uint8_t  srgb;
    uint8_t  debug_context;
    uint8_t  profile;          /* 0 none, 1 core, 2 compat, 3 es */
    uint8_t  _pad[3];
} mt_gl_config;

#define MT_GL_CAP_FBO           (1u << 0)
#define MT_GL_CAP_NPOT          (1u << 1)
#define MT_GL_CAP_DXT           (1u << 2)
#define MT_GL_CAP_ETC1          (1u << 3)
#define MT_GL_CAP_ASTC          (1u << 4)
#define MT_GL_CAP_VAO           (1u << 5)
#define MT_GL_CAP_INSTANCING    (1u << 6)
#define MT_GL_CAP_DEPTH_TEXTURE (1u << 7)
#define MT_GL_CAP_SRGB          (1u << 8)
#define MT_GL_CAP_TIMER_QUERY   (1u << 9)
#define MT_GL_CAP_DERIVATIVES   (1u << 10)
#define MT_GL_CAP_WEBGL         (1u << 11)

typedef struct {
    uint32_t struct_size;
    char     vendor[64];
    char     renderer[64];
    char     version[64];
    char     glsl_version[64];
    int32_t  max_texture_size;
    int32_t  max_texture_units;
    int32_t  max_vertex_attribs;
    int32_t  max_varyings_vec4;
    int32_t  max_fragment_uniform_vec4;
    int32_t  max_vertex_uniform_vec4;
    uint32_t flags;             /* MT_GL_CAP_* */
} mt_gl_caps;

typedef struct {
    uint32_t struct_size;
    int32_t  width;
    int32_t  height;
    int32_t  drawable_width;
    int32_t  drawable_height;
    uint8_t  focused;
    uint8_t  minimized;
    uint8_t  occluded;
    uint8_t  _pad;
} mt_window_state;

#define MT_PLATFORM_HEADLESS (1u << 0)
#define MT_PLATFORM_NO_AUDIO (1u << 1)

typedef struct {
    uint32_t    struct_size;
    const char* app_name;
    const char* app_version;
    const char* org_name;
    mt_alloc    alloc;          /* zero => libc malloc/free; not used in tick */
    uint32_t    flags;          /* MT_PLATFORM_* */
} mt_platform_desc;

/* Process-wide init. Not thread-safe; call once before any other mt_* call. */
mt_status mt_platform_init(const mt_platform_desc* desc);
void      mt_platform_shutdown(void);

/* Main-thread event pump. Returns MT_ERR_BUSY if called from another thread. */
mt_status mt_platform_pump_events(void);
uint8_t   mt_platform_should_quit(void);

/* Monotonic wall clock in nanoseconds. NOT for simulation: only frame pacing,
 * replay timestamps and profiling. Thread-safe. */
uint64_t mt_platform_ticks_ns(void);
double   mt_platform_dpi_scale(void);

/* Window. All functions are main-thread only. */
mt_status mt_window_create(const mt_window_desc* desc, mt_window** out);
void      mt_window_destroy(mt_window* w);
mt_status mt_window_get_state(const mt_window* w, mt_window_state* out);
void      mt_window_set_title(mt_window* w, const char* utf8_title);
void      mt_window_set_fullscreen(mt_window* w, uint8_t fullscreen);
void      mt_window_show(mt_window* w, uint8_t show);

/* GL context. mt_gl_create borrows the window; the context must be destroyed
 * before the window. On web, mt_gl_make_current is a no-op returning MT_OK. */
mt_status   mt_gl_create(mt_window* w, const mt_gl_config* cfg, mt_gl_context** out);
void        mt_gl_destroy(mt_gl_context* ctx);
mt_status   mt_gl_make_current(mt_gl_context* ctx);
void        mt_gl_swap(mt_gl_context* ctx);
void        mt_gl_set_vsync(mt_gl_context* ctx, uint8_t enabled);
mt_status   mt_gl_get_caps(mt_gl_context* ctx, mt_gl_caps* out);

/* Desktop only; returns NULL on web. Do not call before mt_gl_make_current. */
typedef void (*mt_gl_proc)(void);
mt_gl_proc mt_gl_get_proc(const char* name);

/* Last error for the calling thread; valid until the next mt_* call on it. */
const char* mt_platform_last_error(void);

#ifdef __cplusplus
}
#endif
#endif /* MT_API_MT_PLATFORM_H */
```

### 4.3 `include/mt_api/mt_audio_device.h` (владелец Agent 01/07)

```c
#ifndef MT_API_MT_AUDIO_DEVICE_H
#define MT_API_MT_AUDIO_DEVICE_H

#include "mt_types.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct mt_audio_device mt_audio_device;

/* Called on the audio thread. Must not block, allocate, or touch the sim.
 * `interleaved` is float32, `frames * channels` samples, channels interleaved. */
typedef void (*mt_audio_render_fn)(void* user, float* interleaved,
                                   uint32_t frames, uint32_t channels);

typedef struct {
    uint32_t            struct_size;
    const char*         name;           /* NULL => default device */
    uint32_t            sample_rate;    /* request 48000 */
    uint8_t             channels;       /* 1 or 2 */
    uint8_t             _pad[3];
    uint16_t            buffer_frames;  /* request 256; 0 => driver default */
    uint16_t            _pad2;
    mt_audio_render_fn  render;
    void*               user;
    mt_alloc            alloc;          /* zero => libc; not used in callback */
} mt_audio_device_desc;

mt_status mt_audio_device_open(const mt_audio_device_desc* desc,
                               mt_audio_device** out);
void      mt_audio_device_close(mt_audio_device* dev);
mt_status mt_audio_device_pause(mt_audio_device* dev, uint8_t pause);
uint32_t  mt_audio_device_sample_rate(const mt_audio_device* dev);
float     mt_audio_device_latency_ms(const mt_audio_device* dev);

#ifdef __cplusplus
}
#endif
#endif /* MT_API_MT_AUDIO_DEVICE_H */
```

### 4.4 `include/mt_api/mt_fs.h` (владелец Agent 01)

```c
#ifndef MT_API_MT_FS_H
#define MT_API_MT_FS_H

#include "mt_types.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct mt_fs mt_fs;

#define MT_FS_READONLY (1u << 0)
#define MT_FS_PACK     (1u << 1)   /* web: read from .mtpak */

typedef struct {
    uint32_t    struct_size;
    const char* root_dir;          /* desktop: asset root; web: pack URL */
    uint32_t    flags;
    mt_alloc    alloc;
} mt_fs_desc;

typedef struct {
    uint64_t size;
    uint64_t mtime_unix;           /* 0 if unknown; never used by simulation */
    uint32_t flags;
    uint32_t _pad;
} mt_file_info;

/* Async completion runs on the loader thread or main thread; never in a sim tick. */
typedef void (*mt_fs_done_fn)(void* user, mt_status status,
                              const void* data, size_t size);

mt_status mt_fs_init(const mt_fs_desc* desc, mt_fs** out);
void      mt_fs_shutdown(mt_fs* fs);

/* Allocates `*out_data` with `alloc` (or libc if NULL). Caller frees with
 * mt_fs_free(). Synchronous; on web may return MT_ERR_UNSUPPORTED for large
 * files, use the async variant. */
mt_status mt_fs_read_all(mt_fs* fs, const char* path, const mt_alloc* alloc,
                         void** out_data, size_t* out_size);
mt_status mt_fs_read_all_async(mt_fs* fs, const char* path,
                               const mt_alloc* alloc,
                               mt_fs_done_fn done, void* user);
mt_status mt_fs_stat(mt_fs* fs, const char* path, mt_file_info* out);
void      mt_fs_free(mt_fs* fs, void* ptr);

#ifdef __cplusplus
}
#endif
#endif /* MT_API_MT_FS_H */
```

### 4.5 Владение, потоки, ошибки

| Объект | Кто создаёт | Кто уничтожает | Поток | Примечание |
|---|---|---|---|---|
| `mt_window` | `mt_window_create` | `mt_window_destroy` | main | до `mt_gl_destroy` |
| `mt_gl_context` | `mt_gl_create` | `mt_gl_destroy` | main | borrows window |
| `mt_audio_device` | `mt_audio_device_open` | `mt_audio_device_close` | main | callback на audio thread |
| `mt_fs` | `mt_fs_init` | `mt_fs_shutdown` | main | async completion на loader |
| `cp_world` | `cp_create` | `cp_destroy` | sim | не thread-safe |
| `fc_ctx` | `fc_create` | `fc_destroy` | sim | не thread-safe |
| `rr_renderer` | `rr_init` | `rr_shutdown` | render | GL-контекст должен быть current |
| `as_*` | `as_init` | `as_shutdown` | audio/sim | SPSC-кольцо |
| `mt_input_sample` | `hid_poll` | вызывающий | HID/main | POD, копируется |

Ошибки:
- `MT_OK`, `MT_ERR_INVALID`, `MT_ERR_NOMEM`, `MT_ERR_CONFIG`, `MT_ERR_SIM`, `MT_ERR_IO`,
  `MT_ERR_UNSUPPORTED`, `MT_ERR_BUSY`.
- Функция не меняет выходные параметры при ошибке (кроме документированных случаев).
- `mt_platform_last_error()` — thread-local буфер 512 байт; не аллоцирует.

### 4.6 Версионирование контрактов

- `MT_API_VERSION` — `0xMMmm` (major/minor), сейчас `0x0100`.
- `mt_api_version()` и `mt_api_abi_hash()` — в `mt_api.h`; hash считается по нормализованным
  текстам публичных заголовков (LF, без комментариев) и входит в `contracts.lock.json`.
- Изменения:
  - **additive** (новое поле в конец, новая функция) — minor bump, старые бинарники
    продолжают работать;
  - **breaking** (перестановка/удаление поля, смена семантики, смена владения) — major bump,
    RFC, два approval'а, миграционный тест;
  - **deprecated** — макрос `MT_DEPRECATED`, живёт минимум один minor-цикл.
- `contract-v0.1` — baseline; `contract-v0.2` — после уточнения `fc_sitl`, `render_retro`,
  `platform_hid`, `ui_layer`; тег ставится перед интеграционным окном.

### 4.7 Контрактные тесты

| Тест | Что проверяет | Где |
|---|---|---|
| `test_headers.c` | каждый `mt_api/*.h` компилируется отдельно в C17 и C++17 | `tests/contract/` |
| `test_abi.c` | `sizeof/offsetof` всех публичных структур, `struct_size`, enum-значения | `tests/contract/` |
| `test_null.c` | NULL/нулевые аргументы → `MT_ERR_INVALID`, без падения | `tests/contract/` |
| `test_ownership.c` | alloc/free, arena, отсутствие утечек под ASan | `tests/contract/` |
| `test_threads.c` | SPSC-очередь HID/audio, отсутствие гонок под TSan | `tests/contract/` |
| `test_symbols.c` | `nm -u`/`dumpbin` каждого модуля: нет чужих символов | CI |
| `test_no_alloc.c` | `cp_step/fc_step` не вызывают `malloc` (hook-allocator) | `tests/contract/` |
| `test_standalone.c` | каждый модуль линкуется отдельно со своими deps | CI |

---

## 5. Математика и алгоритмы

### 5.1 Генерация шейдеров: один источник → GLSL 120 и GLSL ES 100

Исходники лежат в `shaders/src/*.glsl` и используют **общее подмножество** GLSL 1.20 /
GLSL ES 1.00: `attribute`, `varying`, `uniform`, `texture2D`, `gl_FragColor`, `discard`,
`if`, `for` с константными границами. Всё, что различается, вынесено в `#ifdef MT_WEBGL`
или генерируется заголовком.

Алгоритм `tools/shader_gen`:

```
1. Прочитать variants.json: список вариантов и набор #define.
2. Для каждого варианта:
   a. Рекурсивно раскрыть //#include "..." (пути только внутри shaders/src).
   b. Нормализовать переводы строк в LF, убрать BOM.
   c. Выполнить мини-препроцессор: #define (object-like), #undef,
      #ifdef/#ifndef/#if/#elif/#else/#endif, #error, #pragma once.
      #if поддерживает только: defined(X), целые литералы, !, &&, ||, ==, !=.
   d. Сгенерировать два выхода:
      - desktop: "#version 120\n#define MT_DESKTOP 1\n" + тело;
      - web:     "#version 100\n#define MT_WEBGL 1\n" +
                 "#ifdef GL_FRAGMENT_PRECISION_HIGH\n" +
                 "precision highp float;\n#else\nprecision mediump float;\n#endif\n" +
                 "precision mediump int;\n" + тело.
   e. Посчитать FNV-1a 64 от нормализованного текста + набора define.
   f. Записать build/gen/shaders/<name>.<dialect>.<hash>.h с массивом char[].
3. Записать shader_manifest.json: material -> variant -> {dialect, hash, file}.
4. Валидация: glslangValidator для 120; headless Chrome/ANGLE для 100.
```

Правила совместимости:

| Возможность | GLSL 1.20 (desktop) | GLSL ES 1.00 (WebGL1) | Решение |
|---|---|---|---|
| `#version` | `120` обязателен | `100` (можно опустить) | генератор подставляет |
| `precision` | нет | обязателен в fragment | только web-ветка |
| `in/out` | нет | нет | `attribute/varying` |
| `texture()` | нет | нет | `texture2D` |
| `textureLod` | нет | нет | LOD bias через `texture2D(..., bias)` только desktop; на web без LOD |
| Целочисленная математика | нет | нет | только float, `int` для индексов |
| MRT | нет | нет | один color attachment |
| `dFdx/dFdy` | есть | только `GL_OES_standard_derivatives` | избегать или `#ifdef` |
| Динамические циклы | ограниченно | запрещены Appendix A | фиксированные границы, разворачивать |
| `gl_FragDepth` | есть | нет | не использовать |
| `highp` в fragment | n/a | опционально | `#ifdef GL_FRAGMENT_PRECISION_HIGH` |
| `discard` | есть | есть | можно |
| `gl_FragColor` | есть | есть | можно |

Генератор не пытается «транслировать» произвольный GLSL: он принимает только общее
подмножество и падает с ошибкой, если встречает `in/out`, `texture(`, `layout(`,
`textureLod(` или целочисленную арифметику в арифметическом выражении. Это дешевле и
надёжнее, чем универсальный транспайлер.

### 5.2 Лимиты WebGL1, под которые проектируется рендер

| Лимит | Минимум WebGL1 | Что делаем |
|---|---:|---|
| `MAX_VERTEX_ATTRIBS` | 8 | 5 атрибутов: pos, normal, uv0, uv1, color |
| `MAX_VARYING_VECTORS` | 8 | 5 varying: uv0, uv1, color, fog, normal/aux |
| `MAX_VERTEX_UNIFORM_VECTORS` | 128 | матрицы + параметры материала ≤ 64 |
| `MAX_FRAGMENT_UNIFORM_VECTORS` | 16 | tint, fog, alpha_ref, 2–3 sampler + scale ≤ 14 |
| `MAX_TEXTURE_IMAGE_UNITS` | 8 | 2–3 на проход (diffuse + lightmap + detail) |
| `MAX_TEXTURE_SIZE` | 2048 (практически) | атласы 2048², lightmaps 256–512 |
| Индексы | uint16 | меши ≤ 65 535 вершин, split по 60k |

GL 2.1 desktop имеет большие лимиты (16 attribs, 16 TMU, 512 vertex uniform components),
но рендер проектируется по **минимуму WebGL1**, чтобы один материал/шейдер работал везде.
Это ключевое архитектурное решение: не «два рендера», а один с общим бюджетом.

### 5.3 Пейсинг кадра и интерполяция

- `tick` — целочисленный, `dt = 1/8000` ровно.
- `target_tick = floor(now_ns * 8000 / 1e9)` — только для решения, сколько тиков выполнить.
- `catch_up` ограничен `MT_MAX_CATCHUP_TICKS`; при переполнении симуляция отстаёт, но тики
  не пропускаются.
- Интерполяция рендера: `alpha = frac(now_ns * 8000 / 1e9)`; pose = lerp(prev, curr, alpha)
  для позиции, slerp для кватерниона. Интерполяция **не влияет** на симуляцию и не входит
  в хеш.
- На web `rAF` может дать 60/120/144 Гц; батч тиков на кадр = `8000 / refresh` (133/66/55).
  При `refresh > 60` рендер просто рисует больше кадров, симуляция не меняется.

Формула бюджета кадра:

```
T_frame = T_sim + T_render_cpu + T_audio + T_ui + T_os
T_sim   = (T_phys * 4000 + T_pt * 8000 + T_fc * 8000) / 8000
        = T_phys/2 + T_pt + T_fc
```

При `T_phys=25 мкс`, `T_pt=10 мкс`, `T_fc=60 мкс`: `T_sim = 12.5+10+60 = 82.5 мкс/тик`,
`82.5 × 133 = 10.97 мс/кадр`.

### 5.4 Детерминизм: FP-флаги и окружение

| Платформа | Компилятор | Флаги |
|---|---|---|
| Windows x64 | MSVC 19.4x | `/std:c17 /fp:strict /permissive- /W4 /WX /O2`; без `/arch:AVX2`, без `/fp:fast` |
| Linux x64 | GCC 13+ / Clang 18+ | `-std=c17 -O2 -ffp-contract=off -fno-fast-math -fno-unsafe-math-optimizations -fno-math-errno`; SSE2 baseline |
| Linux ARM64 | GCC 13+ / Clang 18+ | то же + `-fno-tree-vectorize` для hot-path, `-ffp-contract=off` (NEON без FMA) |
| WASM | Emscripten 7.0.5 | `-O2 -ffp-contract=off -fno-fast-math -msimd128` только для audio/render; физика без SIMD |

FP-окружение:
- x86: `mt_fp_env_init()` выставляет MXCSR: round-to-nearest, FTZ/DAZ **выключены**;
  проверка `_MM_GET_FLUSH_ZERO_MODE() == 0`.
- ARM64: FPCR: FZ=0, RN; проверка `fpcr & (1<<24)`.
- WASM: состояние FP не настраивается; денормали поддерживаются, тест обязателен.
- Тест `test_denormal.c`: `1e-40f * 1e-10f`, `sqrtf(1e-40f)`, сравнение битов на 3 платформах.

Запрещённые функции в симуляции: `sinf/cosf/tanf/expf/logf/powf/atan2f`, `rand()`, `time()`,
`getenv()`, `malloc()` в тике. Разрешены `sqrtf`, `fabsf`, `+ - * /`, сравнения.

### 5.5 Бюджет размера: арифметика

Компоненты (МБ):

| Компонент | Desktop | Web | Комментарий |
|---|---:|---:|---|
| Бинарь/wasm + runtime | 5,5 | 4,7 | Windows exe / wasm+js+worklet |
| Текстуры | 22,0 | 14,0 | DXT1/5 vs RGBA4444/ETC1 |
| Меши | 7,0 | 7,0 | quantized, uint16 |
| Уровни | 12,0 | 10,0 | BSP + lightmaps + collision |
| Аудио | 6,0 | 6,0 | OGG music/ambience + procedural |
| Шрифты | 0,5 | 0,5 | UI atlas + OSD 6,9 КБ |
| Пресеты/UI/JSON | 0,3 | 0,3 | текст |
| Betaflight SITL (код) | 2,3 | 2,3 | оценка, не проверено |
| Bluejay-эмулятор (свой) | 0,15 | 0,15 | не прошивка |
| **Итого** | **55,75** | **44,95** | запас 44,25 / 55,05 МБ |

Универсальный пакет с обоими наборами текстур: `55,75 + 14,0 = 69,75 МБ` — всё ещё < 100 МБ.
Исходники (GPL-архив) — отдельный артефакт, ~30 МБ, в бюджет дистрибутива не входят.

Про Betaflight: в задании указано «~1–2 МБ кода», но измеренный `src/main` Betaflight
2026.12.2 — **6,96 МБ / 178 645 строк** (935 файлов C/H). В SITL-сборку входит
подмножество драйверов/сервисов, поэтому оценка объектного кода — 2,3 МБ; это число
надо подтвердить сборкой (`make TARGET=SITL`, stripped) в Stage 7.

CRT/рантайм: Windows — static CRT `/MT` (+0,3–0,5 МБ, уже в 5,5 МБ бинаря); Linux —
динамический glibc (0 МБ в пакете, системная зависимость); WASM — libc/Musl-подобный
runtime внутри wasm (уже в 4,7 МБ). На Linux мы не линкуем glibc статически: это
упрощает лицензирование и уменьшает размер; для переносимого one-file бинаря —
AppImage/Flatpak, но это вне бюджета C6.

Формулы текстур:
- DXT1: 4 бит/пиксель = 0,5 Б/пиксель; 1024² = 512 КБ; с mip-цепочкой ×4/3 = 683 КБ.
- DXT5: 8 бит/пиксель = 1 Б/пиксель; 1024² = 1 МБ; с mip = 1,33 МБ.
- RGBA4444: 16 бит/пиксель = 2 Б/пиксель; 1024² = 2 МБ; с mip = 2,67 МБ.
- ETC1: 4 бит/пиксель = 0,5 Б/пиксель; 1024² = 512 КБ; с mip = 683 КБ.

Отсюда: web-текстуры в 1,57× больше desktop при том же разрешении; чтобы уложиться в 14 МБ,
web-уровни используют lightmaps 256×256 или ETC1, где расширение доступно.

### 5.6 GPU-бюджет 8600 GT

| Параметр | Значение | Расчёт |
|---|---:|---|
| Пиксели кадра | 921 600 | 1280×720 |
| Пиксели/с при 60 FPS | 55,3 млн | 921 600 × 60 |
| Overdraw | 2,5× | 138,2 млн пикс/с |
| Fullscreen-проходы | 1–2 | +55,3–110,6 млн пикс/с |
| Итого fill | 193,5–248,8 млн пикс/с | с запасом до 304 |
| Пропускная способность | ~4,0–4,9 ГБ/с | 8–16 байт/пиксель |
| Память 8600 GT | 22,4 ГБ/с | 128 бит × 700 МГц × 2 |
| Вершины | 9 млн tri/s | 150k × 60 |
| VRAM | 64+24+8 = 96 МБ | 256–512 МБ есть |

Вывод: 8600 GT упирается не в fillrate, а в **шейдерные инструкции** и **draw call overhead**.
Поэтому: простые шейдеры (≤ 64 ALU на fragment в world-проходе), без теней, без blur,
без тяжёлого lighting; батчинг и lightmaps.

### 5.7 CPU-профили

| Профиль | FC loop / gyro | Физика | Тик/кадр (60 FPS) | T_sim/кадр, native | WASM ×3,5 | WASM ×5 |
|---|---|---|---|---:|---:|---:|
| High | 8k/8k | 4 кГц | 133 | 11,0 мс | 38,5 мс | 55,0 мс |
| Medium | 4k/4k | 4 кГц | 133 | 7,0 мс | 24,5 мс | 35,0 мс |
| Low | 2k/2k | 2 кГц | 133 | 3,5 мс | 12,3 мс | 17,5 мс |
| Low-WASM (fallback) | 1k/1k | 1 кГц | 133 | 1,75 мс | 6,1 мс | 8,75 мс |

High на WASM нереален (38–55 мс только симуляции). Web default — Low; если `T_frame > 20 мс`
в течение 2 с, `mt_app` переключается на Low-WASM и пишет это в лог/реплей. Профиль входит
в конфиг реплея, поэтому детерминизм сохраняется: сравниваются одинаковые профили.

### 5.8 Аудио

- 48 кГц, float32, stereo, callback 256 кадров = 5,33 мс.
- 64 голоса: роторы (4), ветер (2), ESC-тон (4), удары/шаги (16), музыка/эмбиент (8),
  резерв (30). На голос ≤ 50 инструкций → 48k × 64 × 50 ≈ 154 млн оп/с; на 2,4 ГГц это
  ~6% одного ядра (оценка).
- SPSC-кольцо телеметрии: 256 слотов × 64 Б = 16 КБ; push из тика без блокировки.
- Ресемплинг: если устройство не отдаёт 48 кГц, линейный ресемплер с фиксированным
  коэффициентом; на web AudioContext обычно 48 кГц.
- Музыка/эмбиент: OGG Vorbis, 96–128 кбит/с; 6 МБ ≈ 6–8 минут. Роторы/ветер — процедурные.

### 5.9 Asset bake

1. **Текстуры:** `stb_image` → RGBA8 → mip chain (box filter) → `stb_dxt` (DXT1/DXT5) или
   RGBA4444; для web — ETC1, если доступен, иначе RGBA4444. Альфа-маски — DXT5.
2. **Меши:** `cgltf` → сварка вершин по (pos, normal, uv) → квантование pos в int16
   (диапазон уровня), normal в int8, uv в uint16 → uint16 indices → `.mtmesh`.
3. **Уровни:** JSON → BSP-компилятор (Agent 05) → lightmap bake (фиксированный seed,
   CPU raycast) → `.mtlvl`; проверка бюджета (triangles, draw calls, texture size).
4. **Шейдеры:** `shader_gen` → `.h` + manifest; валидация.
5. **Пак:** сортировка по пути, выравнивание 16 Б, xxHash64 каждого файла, индекс.

Детерминизм bake: сортировка входа, фиксированные параметры, no timestamps, no random
без seed. CI сравнивает SHA-256 выхода на двух прогонах.

### 5.10 Хеш состояния

- `cp_state_hash` и `fc_state_hash` — xxHash64 по канонической раскладке.
- Каноническая раскладка: little-endian, explicit padding, `memcpy` скаляров, без указателей.
- Хеш на каждом 100-м тике (80 хешей/с); в реплей пишется ряд `(tick, hash)`.
- `mt_state_diff` (debug) сравнивает два состояния по полям и печатает первое расхождение.

---

## 6. Данные и форматы

### 6.1 `levels/<id>/level.json`

```json
{
  "$schema": "../../schemas/level.schema.json",
  "format_version": 1,
  "id": "junkyard_01",
  "name": "Junkyard",
  "bounds": { "min": [-120, -8, -120], "max": [120, 80, 120] },
  "bsp": "junkyard_01.mtlvl",
  "materials": "materials.json",
  "environment": {
    "sun_dir": [-0.4, -0.8, -0.45],
    "sun_color": [1.0, 0.93, 0.82],
    "ambient": [0.18, 0.20, 0.24],
    "fog_color": [0.55, 0.60, 0.66],
    "fog_start_m": 60.0,
    "fog_end_m": 220.0,
    "time_of_day": 17.5
  },
  "spawn": { "pos": [0, 1.2, 0], "yaw_deg": 0 },
  "entities": [
    { "type": "gate", "pos": [12, 0, -8], "yaw_deg": 90, "size": [3, 3, 0.4] },
    { "type": "ring", "pos": [-18, 6, 22], "radius_m": 2.5 }
  ],
  "budget": {
    "triangles_max": 400000,
    "draw_calls_max": 250,
    "texture_bytes_max": 67108864
  }
}
```

Схема: `$schema` + `format_version`; валидатор проверяет типы, диапазоны, существование
файлов, бюджет и что `bsp` — валидный `.mtlvl` с тем же `level_id`.

### 6.2 `presets/drone/<id>.json`

```json
{
  "$schema": "../../schemas/drone.schema.json",
  "format_version": 1,
  "id": "five_inch_freestyle_6s",
  "name": "5\" Freestyle 6S",
  "mass_kg": 0.68,
  "arm_len_m": 0.115,
  "battery": { "cells": 6, "chemistry": "lihv", "cap_ah": 1.3, "r0_ohm": 0.012 },
  "motors": [
    { "kv": 1750, "r_phase_ohm": 0.085, "l_phase_h": 0.000012, "inertia_kgm2": 0.0000021 }
  ],
  "props": { "dia_in": 5.1, "pitch_in": 4.3, "blades": 3, "inertia_kgm2": 0.0000068 },
  "camera": { "tilt_deg": 25, "fov_h_deg": 150, "lens_k1": -0.18, "lens_k2": 0.04 },
  "rates": { "rc_rate": 1.0, "super_rate": 0.7, "expo": 0.2 },
  "fc": { "profile": "betaflight_2026_12", "loop_hz": 8000, "gyro_hz": 8000 }
}
```

### 6.3 `shader_manifest.json`

```json
{
  "$schema": "../../schemas/shader_manifest.schema.json",
  "format_version": 1,
  "generator": "shader_gen 1.0",
  "variants": [
    {
      "name": "world_lm",
      "defines": ["MT_FOG", "MT_LIGHTMAP"],
      "dialects": {
        "glsl120": { "file": "world_lm.glsl120.8f3a2c1d5e6f7a8b.h", "hash": "8f3a2c1d5e6f7a8b" },
        "es100":   { "file": "world_lm.es100.41b7e0aa9c2d3e4f.h",  "hash": "41b7e0aa9c2d3e4f" }
      }
    }
  ]
}
```

### 6.4 Бинарные форматы

| Формат | Magic | Версия | Содержимое | Выравнивание |
|---|---|---:|---|---:|
| `.mtmesh` | `MTMS` | 1 | header + vertices + uint16 indices | 16 Б |
| `.mttex` | `MTTX` | 1 | header + mip data (DXT1/5, RGBA4444, ETC1) | 16 Б |
| `.mtlvl` | `MTLV` | 1 | lumps: BSP, leaves, planes, brushes, lightmaps, entities, visibility | 16 Б |
| `.mtpak` | `MTPK` | 1 | header + sorted index + data | 16 Б |
| `.mtrep` | `MTRP` | 1 | header + input samples + hash series | 8 Б |

```c
/* All fields little-endian. No struct dump: explicit read/write. */
typedef struct {
    uint32_t magic;          /* 'MTMS' */
    uint16_t version;        /* 1 */
    uint16_t flags;
    uint32_t vertex_count;
    uint32_t index_count;
    uint32_t vertex_stride;  /* 32 */
    uint32_t index_type;     /* 0 = uint16 */
    float    bounds_min[3];
    float    bounds_max[3];
    uint32_t data_offset;
    uint32_t data_size;
} mtmesh_header;

typedef struct {
    uint32_t magic;          /* 'MTTX' */
    uint16_t version;
    uint16_t format;         /* 0 DXT1, 1 DXT5, 2 RGBA4444, 3 ETC1 */
    uint16_t width;
    uint16_t height;
    uint8_t  mip_count;
    uint8_t  color_space;    /* 0 linear-ish gamma, 1 sRGB */
    uint16_t _pad;
    uint32_t data_offset;
    uint32_t data_size;
} mttex_header;

typedef struct {
    uint32_t magic;          /* 'MTRP' */
    uint16_t version;
    uint16_t profile;        /* 0 High, 1 Medium, 2 Low, 3 Low-WASM */
    uint64_t seed;
    uint64_t config_hash;
    uint32_t tick_hz;
    uint32_t input_count;
    uint32_t hash_count;
    uint32_t input_offset;
    uint32_t hash_offset;
} mtrep_header;
```

Vertex layout (32 Б): `pos[3] int16` (8 Б с padding), `normal[3] int8` + `color[4] uint8`
(8 Б), `uv0[2] uint16` (4 Б), `uv1[2] uint16` (4 Б), `tangent[4] int8` (4 Б), reserved 4 Б.
Position декодируется в шейдере через `u_pos_scale/u_pos_bias` (2 vec4 uniform).

### 6.5 Реплей `.mtrep`

- Header: seed, profile, tick_hz, config_hash, counts.
- Input samples: `uint64 tick`, `uint16 ch[16]`, `uint32 switches` (28 Б на сэмпл).
- Hash series: `uint64 tick`, `uint64 hash` (16 Б на запись).
- Реплей не содержит wall-clock и платформенных путей; путь к уровню/пресету — в конфиге,
  хеш конфига входит в header.
- Воспроизведение: `mt_app --headless --replay file.mtrep --hash-out file.hash`.

### 6.6 Пак `.mtpak`

- Header: magic, version, file_count, index_offset, index_size, xxHash64 индекса.
- Index entry: `uint64 path_hash`, `uint32 offset`, `uint32 size`, `uint32 flags`, `uint32 crc`.
- Пути сортируются по `path_hash`, затем по строке (стабильность).
- Данные не сжаты; HTTP-слой отдаёт brotli/gzip. Для desktop пак не обязателен: папка
  `assets/` быстрее для итераций.

### 6.7 Версионирование и миграция

- `format_version` — целое, +1 при несовместимом изменении; читатель поддерживает текущую
  и предыдущую версии.
- CI: roundtrip `read(write(x)) == x`; golden-файлы для каждой версии.
- Неизвестные поля JSON игнорируются; неизвестные lumps `.mtlvl` пропускаются по size.
- Ошибка версии — `MT_ERR_UNSUPPORTED`, не падение.

### 6.8 Валидация

- JSON Schema (Draft 2020-12) в `schemas/`; `level_validate` использует `yyjson` + свой
  валидатор (без runtime-зависимости от Python).
- Проверки: типы, диапазоны, существование файлов, budget, размеры текстур (POT для WebGL1),
  количество материалов ≤ 64, draw calls ≤ 250, triangles ≤ 400k, lightmap ≤ 2048.
- CI запускает `level_validate` на всех уровнях и `asset_bake --check` на всех ассетах.

---

## 7. Производительность

### 7.1 Бюджет кадра (High, 1280×720, 60 FPS)

| Статья | Бюджет, мс | Примечание |
|---|---:|---|
| Симуляция (133 тика) | 10,97 | физика 4 кГц, FC 8 кГц |
| Рендер CPU (culling, batch, uniforms) | 2,50 | 120–250 draw calls |
| Аудио (push + callback) | 0,50 | 64 голоса |
| UI/OSD | 0,50 | 1–2 батча |
| ОС/драйвер/своп | 1,00 | vsync |
| **Итого** | **15,47** | запас 1,2 мс |

При `physics 8 кГц` симуляция становится 12,6 мс, итого 17,1 мс — **не проходит** 60 FPS
на 2,4 ГГц. Поэтому High по умолчанию — физика 4 кГц; 8 кГц только как эксперимент/для
быстрых CPU.

### 7.2 GPU-бюджет

| Статья | Бюджет | Примечание |
|---|---:|---|
| Draw calls | 120 (max 250) | сортировка, static batches |
| Треугольники | 150k/кадр | 400k/уровень |
| Fill | ≤ 250 млн пикс/с | overdraw 2,5 + 2 post |
| Shader ALU (world) | ≤ 64 | без теней, без PBR |
| Текстуры | ≤ 64 МБ VRAM | DXT1/5 |
| Геометрия | ≤ 24 МБ VRAM | 32 Б/вершина |
| Буферы | ≤ 8 МБ | dynamic UI/particles |
| Fullscreen passes | 1–2 | ≤ 3 по C3 |

### 7.3 Профили

| Профиль | Разрешение | FC | Физика | Текстуры | Пост | Цель |
|---|---|---|---:|---:|---|---|
| High | 1280×720 | 8k/8k | 4 кГц | DXT1/5 22 МБ | 2 pass | 8600 GT / 60 FPS |
| Medium | 1280×720 | 4k/4k | 4 кГц | DXT1/5 22 МБ | 1 pass | слабый офисный CPU |
| Low | 960×540 | 2k/2k | 2 кГц | DXT1/5 14 МБ | 1 pass | WASM / ноутбук |
| Low-WASM | 854×480 | 1k/1k | 1 кГц | RGBA4444/ETC1 10 МБ | 1 pass | очень слабый браузер |

Профиль — часть конфига и реплея; смена профиля меняет хеш-ряд, поэтому сравнивать
детерминизм между профилями нельзя. Внутри одного профиля — обязано совпадать.

### 7.4 WASM

- Emscripten 7.0.5, `-Oz`, `-sMALLOC=emmalloc`, `-sALLOW_MEMORY_GROWTH=1`,
  `-sMAXIMUM_MEMORY=268435456` (256 МБ), `-sSTACK_SIZE=1048576`.
- `-sMIN_WEBGL_VERSION=1 -sMAX_WEBGL_VERSION=2`: один бинарь, WebGL1 обязателен,
  WebGL2 — если доступен. `-sFULL_ES2=1` для совместимости GLES2-API с WebGL2-контекстом.
- `-sFILESYSTEM=1` + fetch `.mtpak` в MEMFS; уровень грузится до старта симуляции.
- WASM SIMD (`-msimd128`) — только audio/render; физика/FC компилируются без SIMD, чтобы
  не зависеть от порядка редукций.
- Память: 128–256 МБ; VRAM WebGL1 на 32-битном контексте — ≤ 256 МБ, поэтому текстуры
  web-пака 14 МБ и уровень 10 МБ.

### 7.5 Старт и память

| Метрика | Desktop | Web |
|---|---:|---:|
| Старт до меню | ≤ 1,5 с | ≤ 4,0 с |
| Загрузка уровня | ≤ 1,0 с | ≤ 2,5 с |
| Компиляция 20 шейдеров | ≤ 1,0 с | ≤ 1,5 с |
| RSS/память | ≤ 350 МБ | ≤ 256 МБ |
| VRAM | ≤ 96 МБ | ≤ 96 МБ |

### 7.6 Измерение

- `mt_prof` — кольцевой буфер на 4096 событий (tick, render, audio, load), CPU `rdtsc`/
  `clock_gettime` только в профайлере, не в симуляции.
- GPU-таймеры: `EXT_timer_query` на desktop, `EXT_disjoint_timer_query` на WebGL1
  (если доступен), иначе CPU-аппроксимация.
- CI: `mmake bench --profile high --json`; сравнение с baseline ±10%; падение — fail.
- Референс 8600 GT: отдельная машина/образ; софт-рендер (llvmpipe) — только для
  корректности, не для FPS.

---

## 8. Детерминизм

### 8.1 Что влияет

| Фактор | Влияние | Как устранено |
|---|---|---|
| FP-контракция (FMA) | разные биты на x86/ARM | `-ffp-contract=off`, MSVC `/fp:strict`, NEON без FMA |
| libm (`sinf`, `powf`) | разные реализации | `det_math` (полиномы + range reduction) |
| Порядок суммирования | разные биты | фиксированный порядок, без параллельных редукций |
| Хеш-таблицы | порядок обхода | массивы + стабильные индексы, сортировка по `uint32 id` |
| RNG | разные последовательности | PCG32/xoshiro256** с явным состоянием, SplitMix64 |
| Потоки | гонки/порядок | симуляция однопоточная; render/audio только читают снапшоты |
| Денормали | FTZ/DAZ на x86/ARM | `mt_fp_env_init`, clamp малых величин, тест |
| NaN | разное распространение | fail-fast/clamp, счётчик, тест |
| Компилятор | перестановки/векторизация | фиксированные флаги, `-fno-tree-vectorize` в hot-path |
| WASM | float-опкоды | фиксированный набор, без `f32.min/max` NaN-семантики |
| Время | wall clock | только `uint64 tick`; `sleep/chrono/time` запрещены |
| Ассеты | порядок/сжатие | сортировка, фиксированный bake, хеш входа |

### 8.2 Флаги по платформам

| Платформа | C-флаги | Link-флаги |
|---|---|---|
| Windows MSVC | `/std:c17 /fp:strict /permissive- /W4 /WX /O2 /Gy /Gw` | `/OPT:REF /OPT:ICF /LTCG` |
| Linux GCC/Clang | `-std=c17 -O2 -ffp-contract=off -fno-fast-math -fno-unsafe-math-optimizations -fno-math-errno -fno-tree-vectorize -ffunction-sections -fdata-sections` | `-Wl,--gc-sections -Wl,--as-needed` |
| Linux ARM64 | то же + `-march=armv8-a -mtune=generic` | то же |
| WASM | `-O2 -ffp-contract=off -fno-fast-math -fno-unsafe-math-optimizations` | `-Wl,--gc-sections` |

Запрещено: `-march=native`, `-mfma`, `-ffast-math`, `-Ofast`, `/fp:fast`, `-funsafe-math-optimizations`.

### 8.3 Тесты детерминизма

| Тест | Что делает | Платформы |
|---|---|---|
| `test_det_math` | 10 000 значений sin/cos/atan2/exp/log/pow против эталонных битов | 3 |
| `test_denormal` | денормали, FTZ/DAZ, sqrt, сравнение битов | 3 |
| `test_nan` | NaN в физике → fail-fast/clamp, счётчик | 3 |
| `test_rng` | xoshiro256** векторы, 1 млн чисел | 3 |
| `test_hash` | xxHash64 канонического состояния, known vectors | 3 |
| `test_replay_smoke` | 10 с smoke-мира, хеш каждые 100 тиков | 3 |
| `test_replay_matrix` | 3 уровня × 3 профиля × 60 с | 3 |
| `test_asset_bake` | два прогона bake → одинаковый SHA-256 | host |
| `test_shader_gen` | два прогона → одинаковые хеши | host |

Критерий: для одного реплея ряд `(tick, hash)` совпадает **побитово** на Windows x64,
Linux x64 и WASM. ARM64 — четвёртая платформа (CI runner или QEMU); до появления runner'а
считается «обязателен к проверке перед релизом».

### 8.4 Что не обязано быть детерминированным

- Аудио-синтез (кроме записи в реплей, если понадобится).
- Рендер (порядок прозрачных объектов может зависеть от платформы, если сортировка
  стабильна по ключу; визуально допустимо).
- Загрузка ассетов (порядок, время).
- UI-анимации, не влияющие на sim.
- Профайлер/логи.

### 8.5 FC: детерминизм против верности прошивке

Betaflight SITL собирается с `-Ofast` (проверено в `SITL.mk`), использует `double` в
некоторых местах и wall clock. Для детерминизма мы обязаны:
- заменить `-Ofast` на strict FP;
- заменить `micros()/millis()` на тик;
- убрать pthread/UDP;
- заменить `double` на `float` в горячем пути или зафиксировать порядок.

Это **не** будет бит-в-бит копией прошивки на реальном FC. Компромисс: поведение
валидируется по допускам (PID-реакция, OSD, MSP, Blackbox), а не по битам. Если
потребуется «эталонная» верность, придётся держать два режима: `fc_fidelity` (как прошивка,
недетерминированный) и `fc_det` (детерминированный, для реплеев/CI). Рекомендация:
один режим `fc_det` для симуляции, `fc_fidelity` — только для offline-сравнения.

---

## 9. Риски

| # | Риск | Вероятность | Влияние | Смягчение |
|---:|---|---|---|---|
| 1 | Betaflight SITL не портируется на WASM/детерминизм | Высокая | Высокое | Ранний spike (Stage 1.5), чистый C-harness, fallback clean-room FC для web |
| 2 | Драйвер 8600 GT глючит на GL 2.1/FBO | Средняя | Высокое | Тест-стенд с 8600 GT, llvmpipe для корректности, caps-гейты, fallback path |
| 3 | WebGL1-лимиты (8 varying, 16 fragment uniform) | Высокая | Среднее | Бюджет по минимуму WebGL1, генератор шейдеров, headless-тесты |
| 4 | FP-расхождения MSVC/GCC/WASM | Средняя | Высокое | `-ffp-contract=off`, `/fp:strict`, det_math, 3-платформенный CI |
| 5 | SDL3 Emscripten создаёт не тот WebGL-контекст | Средняя | Среднее | Ранний Hello Triangle на WebGL1; fallback — прямой `emscripten_webgl_create_context` |
| 6 | GPL-3.0 несовместима с бизнес-моделью | Определённая | Среднее | Принять GPL для продукта; исходники MIT; отдельный процесс/clean-room — только если бизнес требует |
| 7 | Конфликты 8–10 ИИ-агентов | Высокая | Среднее | CODEOWNERS, contract freeze, мелкие PR, stubs, merge queue |
| 8 | Выход за 100 МБ | Средняя | Среднее | Бюджет по компонентам, CI size-report, web/desktop packs |
| 9 | Нет живой 8600 GT для замеров | Средняя | Высокое | Купить/арендовать карту, зафиксировать драйвер, llvmpipe + GPU-бюджет |
| 10 | Shader toolchain (glslang/ANGLE) расходится | Средняя | Низкое | Pinned versions, Docker-образ, headless Chrome в CI |
| 11 | Аудио-латентность SDL3 | Низкая | Низкое | 48 кГц/256 кадров, miniaudio fallback |
| 12 | Upstream Betaflight меняет API | Средняя | Среднее | Pinned tag 2026.12.2, patches в репо, CI на обновление |
| 13 | WebHID требует разрешения пользователя | Средняя | Низкое | Gamepad API fallback, явный UI-запрос |
| 14 | CMake/Emscripten churn | Низкая | Низкое | Pinned versions, cache, Docker |
| 15 | 2-ядерный CPU не тянет High | Средняя | Высокое | Профили Medium/Low, auto-detect, бюджет 66% ядра |

---

## 10. План работ

### 10.1 Этапы

| Этап | Содержание | Агент-дни | Критерий готовности |
|---|---|---:|---|
| 0 | Скелет репо, CMake, CI, `mt_api`, stubs, линтеры | 3 | `mmake build` на 4 целях; `mmake test` зелёный; include-граф без циклов |
| 1 | `mt_platform` + GL-контекст + clear screen | 5 | Окно и цветной клир на Windows/Linux/ARM64/WASM; WebGL1 подтверждён |
| 2 | Shader generator + material + draw list + куб | 6 | 2 диалекта, 20 вариантов, куб с текстурой на 8600 GT и WebGL1 |
| 3 | Asset bake + level load + BSP + lightmaps | 8 | `_smoke` уровень грузится, 120 draw calls, 150k tri, 60 FPS на 8600 GT |
| 4 | Интеграция core (stub FC) + smoke world | 5 | 10-секундный реплей, хеш-ряд, `--headless` |
| 5 | Audio + UI + input | 6 | Роторы/ветер, меню/гараж, gamepad/HID, OSD |
| 6 | Детерминизм + size + performance | 6 | 3 платформы совпадают; пакет < 100 МБ; бюджеты в CI |
| 7 | Betaflight deterministic harness + GPL | 10 | `fc_step` 8 кГц, MSP/OSD/BB, WASM-спайк, source offer |
| 8 | Hardening, docs, release | 5 | Все DoD, лицензии, reproducible build, tag `v0.1` |
| **Итого** | | **54** | при 8 агентах — 3–4 недели |

Критический путь: `0 → 1 → 2 → 3 → 4 → 6 → 8` = 33 дня. Этап 7 (FC) идёт параллельно,
но его провал блокирует C10; поэтому spike по WASM — уже на этапе 1.5 (2 дня, Agent 02).

### 10.2 CLI-минимум

| Команда | Что делает | Когда нужна |
|---|---|---|
| `mmake build --preset <p>` | configure + build | сразу |
| `mmake test --preset <p>` | ctest: unit + contract | сразу |
| `mmake determinism --replay <f> --platforms win,linux,wasm` | запускает headless, сравнивает хеши | сразу после Stage 4 |
| `mmake level-validate levels/<id>/level.json` | схема + бюджет + файлы | сразу после Stage 3 |
| `mmake asset-bake --target desktop|web` | текстуры/меши/шрифты → пак | сразу после Stage 3 |
| `mmake shaders` | генерация + glslang + headless Chrome | Stage 2 |
| `mmake contract-check` | хеши заголовков, include-граф, символы | Stage 0 |
| `mmake size-report` | размер по компонентам, fail > 100 МБ | Stage 6 |
| `mmake smoke` | `_smoke` мир + реплей + хеш | Stage 4 |
| `mmake bench --profile high --json` | CPU/GPU бюджеты | Stage 6 |
| `mmake replay-record` | запись `.mtrep` | Stage 4 |

Реализация: Python 3.11, только stdlib (`argparse`, `subprocess`, `json`, `hashlib`,
`pathlib`); обёртка над `cmake`, `ctest`, `emcmake`, `glslangValidator`, `node`/Playwright.
Никаких pip-зависимостей в CI.

### 10.3 Definition of Done модуля

1. Публичный заголовок в `include/mt_api/` (полный, с `struct_size`, ownership, thread).
2. Реализация в `src/<module>/`, только разрешённые зависимости.
3. Unit-тесты + контрактный тест + тест на детерминизм (если модуль в sim).
4. `mmake build` на 4 целях, `-Wall -Wextra -Werror`, clang-format.
5. Нет `malloc/free` в тике; нет `time/rand/getenv` в core.
6. Бюджет производительности измерен и записан в `docs/perf/<module>.md`.
7. Нет утечек под ASan; нет гонок под TSan (для потоковых модулей).
8. Обновлены `api_contracts.md`, `repo_layout.md`, `CHANGELOG`.
9. License header + запись в `LICENSES/` (если новый third-party).
10. PR review: 1 агент + 1 человек (архитектор), CI зелёный, contract freeze соблюдён.

---

## 11. Источники

Проверено 2026-12-14. Версии и ссылки:

1. SDL 3.4.22 (2026-12-01), zlib — https://github.com/libsdl-org/SDL/releases/tag/release-3.4.22
2. SDL3 license — https://github.com/libsdl-org/SDL/blob/main/LICENSE.txt
3. SDL3 Emscripten README — https://wiki.libsdl.org/SDL3/README-emscripten
4. SDL3 Emscripten GL backend (WebGL1 при `major_version != 3`) — `src/video/emscripten/SDL_emscriptenopengles.c`, проверено по исходникам 3.4.22.
5. raylib 6.2 (2026-10-15), zlib — https://github.com/raysan5/raylib/releases/tag/6.2
6. raylib platforms/graphics (GL 2.1, WebGL1/2) — https://github.com/raysan5/raylib/wiki/raylib-platforms-and-graphics
7. rlgl `RL_OPENGL_21`, `#version 120` — https://github.com/raysan5/raylib/blob/master/src/rlgl.h
8. bgfx README (OpenGL 4.3+, GLES 3.0+, WebGL 2.0), BSD-2 — https://github.com/bkaradzic/bgfx
9. sokol_gfx (GL 4.1/4.3, GLES3, WebGL2; `#version 410/300 es`) — https://github.com/floooh/sokol/blob/master/sokol_gfx.h
10. sokol_app (3D-API: Metal/D3D11/GL4.1/GL4.3/GLES3/WebGL2/WebGPU) — https://github.com/floooh/sokol/blob/master/sokol_app.h
11. wgpu README (GL 3.3+/GLES 3.0+, wasm WebGL2) — https://github.com/gfx-rs/wgpu
12. Godot 3.5 GLES2 = GL 2.1/GLES2/WebGL1 — https://docs.godotengine.org/en/3.5/tutorials/rendering/gles2_gles3_differences.html
13. Godot 4 Web export size (~40 МБ wasm, ~5 МБ brotli) — https://godotengine.org/article/progress-report-web-export-in-4-3
14. Betaflight 2026.12.2, GPL-3.0 — https://github.com/betaflight/betaflight/releases/tag/2026.12.2
15. Betaflight license — https://github.com/betaflight/betaflight/blob/master/LICENSE
16. Betaflight SITL docs (TCP 5761, UDP 9002/9003/9004) — https://betaflight.com/docs/development/SITL
17. Betaflight SITL source (`pthread`, `clock_gettime`, `-Ofast`) — `src/platform/SIMULATOR/sitl.c`, `src/platform/SIMULATOR/mk/SITL.mk`, проверено по тегу 2026.12.2.
18. Emscripten 7.0.5 (2026-12-11) — https://github.com/emscripten-core/emscripten/releases/tag/7.0.5
19. Emscripten settings (`MIN_WEBGL_VERSION`, `MAX_WEBGL_VERSION`, `FULL_ES2`) — https://emscripten.org/docs/tools_reference/settings_reference.html
20. Zig 0.15.1 (2025-08-29), MIT — https://github.com/ziglang/zig/releases/tag/0.15.1
21. CMake — https://cmake.org/download/
22. glad2, MIT — https://github.com/Dav1dde/glad
23. yyjson, MIT — https://github.com/ibireme/yyjson
24. cgltf, MIT — https://github.com/jkuhlmann/cgltf
25. stb, public domain/MIT — https://github.com/nothings/stb
26. xxHash, BSD-2 — https://github.com/Cyan4973/xxHash
27. miniaudio, public domain/MIT-0 — https://github.com/mackron/miniaudio
28. WebGL 1.0 spec — https://github.com/KhronosGroup/WebGL/blob/main/specs/latest/1.0/index.html
29. GeForce 8600 GT (32 SP, 16 TMU, 8 ROP, 540 МГц, 22,4 ГБ/с, 256/512 МБ) — https://www.techpowerup.com/gpu-specs/geforce-8600-gt.c198
30. GPL-3.0 — https://www.gnu.org/licenses/gpl-3.0.html

**Измерено в этой работе:**
- `libSDL3.a` (mingw x64, все подсистемы) — 6,13 МБ; `SDL3.dll` — 2,74 МБ.
- `libraylib.a` (mingw x64) — 2,11 МБ; `raylib.dll` — 1,93 МБ.
- Betaflight `src/main` — 6,96 МБ, 178 645 строк (935 файлов C/H).
- Размеры релизных zip: SDL3-devel-VC — 16,2 МБ; raylib win64 msvc — 2,5 МБ.

**Оценки, не проверенные замером:** финальные размеры бинарей, вклад SDL3 после GC,
скомпилированный размер SITL (2,3 МБ), размеры Godot web/desktop, производительность
8600 GT в этом приложении, стоимость IPC/FC-порта, размеры ассетов. Все они помечены
в тексте как «оценка».

---

## Приложение A. Пять архитектурных решений для остальных модулей

1. **C17 + C ABI, никаких OS/GL заголовков в core.** `core_math`, `core_units`,
   `core_body`, `core_powertrain`, `core_physics`, `fc_sitl` включают только `mt_api/*`
   и freestanding-заголовки. Это проверяется CI, а не соглашением.
2. **`mt_platform` — единственный владелец окна, GL-контекста, HID и аудио-устройства.**
   `render_retro` получает `mt_gl_context*` и рисует; `ui_layer` рисует через `rr_*`;
   `audio_synth` не знает про SDL. Циклов нет.
3. **Один источник шейдеров, два диалекта, бюджет по минимуму WebGL1.** 8 attribs,
   8 varyings, 16 fragment uniform vectors, 2–3 текстуры на проход. WebGL2 — улучшение
   (VAO, форматы), а не отдельный рендер.
4. **Фиксированный тик 8 кГц, wall clock только для пейсинга.** Профили High/Medium/Low
   входят в реплей; смена профиля меняет хеш-ряд, но не `dt`. Никаких `sleep/chrono/time`
   в симуляции.
5. **`mt_api` — единственная публичная поверхность, контракты заморожены.**
   `CODEOWNERS` по папкам, `contract-v0.x` теги, `contracts.lock.json`, stubs и
   контрактные тесты. Комбинированный продукт — GPL-3.0-or-later; наши модули — MIT.


