# 00_MASTER_ARCHITECTURE.md — мастер-архитектура FPV-симулятора (MultiTool FPV)

**Статус:** итог мультиагентного исследования (9 отчётов, 100+ файлов-артефактов, ~3.9 МБ).
**Дата:** 2026-12-15. **Версия документа:** 1.0. **Версия контрактов:** `mt_api v1.0` (freeze candidate).
**Как читать:** документ — единственный источник истины по архитектуре. Полные детали — в отчётах
агентов (индекс в §17). При противоречии приоритет: `CONSTRAINTS.md` → этот документ → `mt_api` →
отчёты модулей. Изменение контракта — только через ADR (`docs/adr/ADR-XXX.md`).

---

## 1. Резюме для руководства

Продукт — кроссплатформенный FPV-симулятор (Windows x86_64, Linux x86_64/ARM64, Web/WASM) с
эталонной 6-DoF физикой, реальной прошивкой Betaflight 4.5.1 (SITL) и поведенческо-физической
эмуляцией Bluejay ESC, электромеханикой BLDC, моделью пропеллера и аккумулятора Тевенина.
Графика — собственное ретро-ядро уровня 2000–2005 (GL 2.1/GLSL 1.20, WebGL1, lightmaps,
BSP/PVS, LOD), укладывающееся в 60+ FPS на GeForce 8600 GT.

**Ключевые решения**

| # | Решение | Значение |
|---|---|---|
| 1 | Язык и стек | **C17 + C ABI**, без игрового движка. SDL3 3.4.22 (окно/ввод/аудио), glad2 (GL 2.1), собственный `render_retro`, CMake 3.28+/Ninja, Emscripten 7.0.5 |
| 2 | Сборка | 8 CMake-пресетов; Windows — **clang-cl** (обязателен для Betaflight), MSVC — контрольная сборка без FC; Linux x86_64/ARM64 — gcc/clang; WASM — emcc, `-O2`, без LTO, без pthreads |
| 3 | Лицензия | Комбинированный продукт — **GPL-3.0-or-later** (Betaflight линкуется in-process); собственные модули — MIT; `LICENSES/`, `SOURCE_OFFER.md`, юридический review до релиза |
| 4 | Модульность | 7 статических библиотек (`core_math`, `core_powertrain`, `core_body`, `fc_sitl`, `platform_hid`, `render_retro`, `audio_synth`, `ui_layer`) + фасады `core_physics` и `mt_app`; DAG без циклов, проверяется CI |
| 5 | Время | Мастер-сетка `MT_TICK_HZ = 8000`; профили High 8k/8k, Medium 4k/4k, Low 2k/2k; никакого wall clock в симуляции |
| 6 | Детерминизм | `float32`, `-ffp-contract=off`, собственный `det_math` (без libm), фиксированный порядок, xxHash64-срез каждые 100 тиков, реплей **`.mtreplay` v2** с CRC-32C; гейт в CI на 4 платформах |
| 7 | Физика | Полунеявный Эйлер, точное экспоненциальное отображение кватерниона, BVH + капсула + CCD (conservative advancement), 0.95–2.27 мкс/тик |
| 8 | SITL | Betaflight **4.5.1** submodule + патч-сет (~540 строк) + host-HAL; виртуальные SPI-чипы ICM-42688P/BMI270, MAX7456, W25Q128; MSP/CLI/Blackbox `.bbl` |
| 9 | Силовая установка | Bluejay — поведенческая модель (DShot 150/300/600 + bidir, 24/48/96 кГц, timing, demag), BLDC DC-эквивалент, пропеллер `C_T(J)/C_P(J)`, батарея Тевенина 2-RC (LiPo/LiHV/Li-Ion); 0.6–0.9 мкс/тик |
| 10 | Рендер | 12 шейдерных программ / 25 вариантов из одного источника (GLSL 120 + ES 100), 2 fullscreen-прохода, RGB565 lightmaps 8 люкселей/м, ≤8 страниц 512², PVS + LOD, ≤250 draw calls |
| 11 | Уровни | `level_schema.json` (Draft 2020-12) → компилятор → `.mtlvl` v1 (24 секции, 128-байтный заголовок, 3 xxHash64); `mtool validate|gen-*|bake-*|preview` |
| 12 | Размер | Desktop 55.8 МБ, Web 45.0 МБ, универсальный пакет 69.8 МБ; бинарь Windows ≈ 5.5 МБ, WASM ≈ 4.7 МБ — гейт 100 МиБ (104 857 600 Б) |
| 13 | MVP | 70–80 агент-дней, 6–8 параллельных агентов, ~3–5 недель; 7 этапов (Stage 0–6) |

**Соответствие жёстким требованиям**

| Требование | Где закрыто | Статус |
|---|---|---|
| C1 Windows/Linux x64/ARM64/WASM | §3, §4.1, Agent 08 (CMakePresets, toolchains) | Закрыто |
| C2 бит-в-бит детерминизм | §6, §9, Agent 04 (det_math + векторы), Agent 08 (`.mtreplay` v2, гейты) | Закрыто дизайном; подтверждается CI |
| C3 60 FPS на 8600 GT | §10, Agent 05 (3 сцены: 9.4/10.0/11.6 мс GPU), §16 (нужен стенд) | Бюджет есть; физ. замер — спайк |
| C4 60 FPS на слабом CPU | §6.3 (профили: High 15–27 + 0.95 + 0.9 мкс на 8 кГц; Low — 3–6 мкс FC + физика 2 кГц) | Закрыто |
| C5 WebGL1 + WebGL2 | §3.2, §10.3 (MIN_WEBGL_VERSION=1), Agent 05/06 | Закрыто |
| C6 < 100 МБ | §11 (55.8/45.0/69.8 МБ) | Закрыто |
| C7 низкий input lag | §6.4, Agent 07 (0.77 мс типично, ≤2.0 мс worst при бюджете 4 мс) | Закрыто (web — ограничение rAF) |
| C8 модульный монолит | §4 (DAG, `check_deps.py`, `check_symbols.py`) | Закрыто |
| C9 data-driven уровни | §12 (JSON-схема, `.mtlvl`, `mtool`, 43 проверки) | Закрыто |
| C10 полная эмуляция FC | §8, §8.3 (IMU-шум/вибрации, OSD, Blackbox, MSP/CLI) | Закрыто дизайном; e2e-тесты в CI |

---

## 2. Разрешённые противоречия между отчётами (ADR-сводка)

Ниже — единственные существенные расхождения, найденные при сведении 9 отчётов. Все решения
обязательны для разработки; изменения — только новым ADR.

| ADR | Вопрос | Позиции агентов | Решение |
|---|---|---|---|
| ADR-01 | Стек | 01: C17+SDL3+glad2+свой рендер (raylib 6.2 — резерв); 02–09 проектировали под C ABI и GL 2.1 | Принято решение 01. raylib не используется; `render_retro` — свой (нужны BSP/lightmaps/draw-list, rlgl пришлось бы обходить) |
| ADR-02 | Лицензия | Betaflight — GPL-3.0; 01: комбинированный продукт GPL-3.0-or-later, свои модули MIT | Принято. Вариант «GPL-процесс + MIT-host» отклонён: IPC на 8 кГц ломает C2 и добавляет 3–8 % CPU; WASM не имеет процессов. Clean-room FC — future path, не MVP |
| ADR-03 | Версия Betaflight | 02: проверено по тегу **4.5.1**; 01 в источниках ссылается на 2026.12.2 (актуальный upstream) | **Pin 4.5.1** (соответствует «4.5+», интеграция проверена построчно). Апгрейд на 2026.12.x — отдельный тикет после MVP с прогоном golden-реплеев |
| ADR-04 | `fc_sensors.esc_rpm` | 02: механический RPM, `fc_sitl` сам пересчитывает в eRPM; 03: `pt_out.erpm` — электрический RPM | Канон: поле **`esc_erpm[4]`** (электрический RPM, как в bidir DShot). Powertrain отдаёт eRPM, FC делит на `motor_pole_pairs`. Поле `esc_rpm` удалено из v1.0 |
| ADR-05 | Акселерометр | Baseline: `accel_m_s2` без уточнения; 02: удельная сила, в покое +9.80665 по Z (в сенсорном фрейме Betaflight) | Канон: **удельная сила** (specific force) в сенсорном фрейме Betaflight; преобразование FRD→board-фрейм делает единственная функция `mt_frd_to_bf_sensor()` в `mt_app`; golden-тест IMU-01 (покой, крен вправо, газ вверх) |
| ADR-06 | Планировщик и профили | 04: High 8k/8k, Medium 4k/4k, Low 2k/2k + Compat 4k/8k; 02: `fc_step` вызывается на каждом тике сетки 8 кГц, FC делит частоту внутри | Канон: мастер-сетка 8 кГц; **High 8k/8k, Medium 4k/4k, Low 2k/2k**; «Compat 4k/8k» исключён из MVP (лишняя ветка). Порядок тика: физика (T−1→T, ZOH команд) → сенсоры → `fc_step` → команды на T+1 → триггеры → хеш → публикация снапшота |
| ADR-07 | Формат реплея | 04: `.mtreplay` v1 (64 Б заголовок, без CRC); 01: `.mtrep`/MTRP с 28-байтным сэмплом; 08: `.mtreplay` v2 (96 Б, CRC-32C, Q15) | Канон: **`.mtreplay` v2** (Agent 08). Ридер обязан читать v1. `.mtrep`/MTRP — устаревшие, не реализуются |
| ADR-08 | Флаги WASM | 01: `-Oz`, web `FILESYSTEM=1`; 08: `-O2`, web `FILESYSTEM=0`, `fetch → HEAPU8`, без ASYNCIFY, без pthreads | Канон — Agent 08: `-O2` (скорость симуляции важнее пары сотен КБ), `FILESYSTEM=0` для web-приложения (уровни через JS-мост `_mt_level_submit`), `-sPTHREADS=0`, `MIN_WEBGL_VERSION=1`, `MAX_WEBGL_VERSION=2`, `INITIAL_MEMORY=64MiB`, `MAXIMUM_MEMORY=256MiB`, `ALLOW_MEMORY_GROWTH=1`, `STACK_SIZE=1MiB`, `MALLOC=emmalloc` |
| ADR-09 | OSD и постобработка | 05: OSD композитится в проходе post B, линзой не искажается; 06: исторически OSD вставляется до VTX, помехи влияют на OSD | Оба верны и совместимы: порядок **линза (post A) → OSD (текстура в post B) → грейд/VTX-помехи → UI**. Два режима: «реалистичный» (помехи затрагивают OSD) и «читаемый» (OSD поверх помех) |
| ADR-10 | Камера | 06: equidistant `r=f·θ`, HFOV 131° при f=2.1 мм (1/3", 4.8×3.6 мм), Brown-Conrady k1=−0.015, k2=0.004 | Принято. 2 fullscreen-прохода, ROI OSD 720×576 (масштаб 2, nearest) |
| ADR-11 | Компоновка кадра рендера | 05: z-prepass отклонён (+0.16 мс, +1.8 МБ глубины); 12 программ, 25 вариантов; front-to-back world | Принято. GL 2.1: без VAO (VBO + attrib pointer; VAO только при наличии расширения), без textureLod, без MRT |
| ADR-12 | Интегратор и математика | 04: полунеявный Эйлер, экспоненциальное отображение кватерниона, нормировка каждые 64 тика через `sqrtf`, `rsqrt` в физике запрещён | Принято. det_math замораживается golden-векторами (`tests/det_math/`); любые изменения коэффициентов = новая версия и перегенерированные хеши |
| ADR-13 | Ввод и RC | 07: SDL3 HIDAPI (desktop), WebHID→Gamepad→клавиатура (web); 02: `fc_rc_input` 1000..2000 мкс | Принято. `hid_tick_begin(T)` → `hid_to_rc()` → `fc_set_rc()`; каналы `rc_us[0..3] = Roll, Pitch, Yaw, Throttle`, `[4..15]=AUX1..12`. Live-ввод недетерминирован по приходу; реплей пишет уже разрешённый tick-stamped поток |
| ADR-14 | Аудио | 07: 48 кГц, float32, блок 256, seqlock-снапшот телеметрии, процедурный граф без сэмплов | Принято. WASM: audio worklet через JS-кольцо (без SharedArrayBuffer) — латентность web выше десктопной (риск R-06) |
| ADR-15 | Владение контент-тулингом | 05: `level_schema.json`, компилятор `.mtlvl`, валидатор (43 проверки); 09: обёртка `mtool`, генераторы, `mtbake` | Схема и `.mtlvl` — зона 05 (источник истины). `mtool` (Python 3.11 + numpy, пин `requirements.lock`) оркестрирует C-бинарники `mtlvl_build`, `mtlvl_validate`, `mtbake`, `rr_ref` (цель CMake `mt_tools`). Коды возврата 0/1/2/3/4 |
| ADR-16 | Бюджет FC на 8 кГц и DShot | 03: на 8 кГц bidir DShot300 не влезает (139 мкс > 125 мкс) — нужен DShot600; 02: High 15–27 мкс x86 | Принято: для 8k/8k — **только DShot600 bidir**; на WASM профиль High не реального времени (×3–5) → автовыбор Low/Medium |
| ADR-17 | Границы `core_physics` | Baseline: `core_physics` как один модуль; 03/04 разделили на `pt_*` и `cb_*` | Канон: подмодули `core_powertrain` (`pt_*`) и `core_body` (`cb_*`) + фасад `core_physics` (`cp_*`). Зависимость только `cp → pt, cb`; `pt` и `cb` друг от друга не зависят (обмен через `pt_in/pt_out` и `cb_actuation`) |

---

## 3. Итоговый стек, версии и лицензии

### 3.1 Слои

| Слой | Компонент | Версия | Лицензия | Примечание |
|---|---|---|---|---|
| Язык | C17 (C11-подмножество), без исключений/RTTI | — | — | Все публичные заголовки — C ABI |
| Сборка | CMake + Ninja + CMakePresets | 3.28+ | BSD-3 | 8 пресетов (Agent 08) |
| Кроссплатформенный слой | SDL3 (окно, GL-контекст, HIDAPI, аудио, файлы) | 3.4.22 (pin) | zlib | 1–2 МБ на десктопе |
| GL-загрузчик | glad2 (профиль GL 2.1) | 2.x | MIT | Только `render_retro`/`mt_platform` |
| Рендер | `render_retro` (собственный) | — | MIT | GLSL 1.20 / GLSL ES 1.00 из одного источника |
| Звук | `audio_synth` + SDL3 audio | — | MIT | Процедурный синтез, без сэмплов |
| Прошивка FC | Betaflight | **4.5.1** (git submodule) | GPL-3.0 | Патч-сет ~540 строк, in-process |
| WASM | Emscripten | 7.0.5 (pin) | MIT/UIUC | Без потоков, без ASYNCIFY |
| Компиляторы | Windows: clang-cl (LLVM) + MSVC(контроль); Linux: gcc 13+/clang; ARM64: aarch64-linux-gnu-gcc; WASM: emcc | — | — | Требование Betaflight: GNU statement expressions → MSVC не собирает `fc_sitl_bf` |
| Контент-тулинг | Python 3.11 + numpy 2.1.x (пин) + C11 `mtbake`/`mtlvl_build` | — | MIT | Только разработка, в пакет не входит |
| CI | GitHub Actions + QEMU (arm64) + Playwright (web) | — | — | Agent 08, `ci_pipeline.yml` |

### 3.2 Шейдеры

- Один исходник (подмножество GLSL) → генератор `tools/shader_gen` → `#version 120` (desktop) и
  `#version 100` (WebGL1). Бюджет WebGL1: ≤8 attributes, ≤8 varyings, ≤16 fragment vec4 uniforms
  (Agent 05 заложил ≤5 varyings и ≤9 vec4 — запас).
- 12 программ / 25 вариантов: `world_lightmap`, `prop_vertexlit`, `alpha_test`, `sky`,
  `sprite_gate`, `particle`, `decal`, `osd_glyph`, `ui_quad`, `post_distort`, `post_grade`,
  `debug_line`.

### 3.3 Отклонённые альтернативы (кратко)

| Вариант | Причина отказа |
|---|---|
| raylib 6.2 | GL 2.1/WebGL1 работают, но BSP/lightmaps/draw-list не поддерживаются — rlgl пришлось бы обходить; оставлен как резерв |
| bgfx | Официально GL 4.3+/GLES3/WebGL2 — не проходит 8600 GT/WebGL1 |
| sokol_gfx | GL 3.3/GLES3, WebGL2 |
| Rust + wgpu | Нет GL 2.1; WebGL2; WASM-таргет только WebGL2 |
| Godot 3.x | WASM >20 МБ, редактороцентричность, интеграция in-process Betaflight SITL невозможна без форка, плохая параллелизация ИИ-агентов |
| Godot 4.x | Требует GL 3.3/GLES3 (Compatibility — WebGL2), ~40 МБ wasm |
| Zig build | Оставлен только как опциональный `zig cc` для кросс-сборок; основной build — CMake |

---

## 4. Структура репозитория и DAG модулей

### 4.1 Дерево (канон, синхронизировано с Agent 01/08)

```
fpv-sim/
├─ CMakeLists.txt  CMakePresets.json  cmake/            # toolchains, DeterminismFlags, CheckDeps
├─ include/mt_api/                                      # ЕДИНСТВЕННАЯ публичная поверхность
│   mt_types.h  mt_constants.h  core_math.h  core_powertrain.h  core_body.h  core_physics.h
│   fc_sitl.h  platform_hid.h  audio_synth.h  render_retro.h  camera.h  ui_layer.h
├─ src/
│   ├─ platform/        # mt_platform: окно, GL-контекст, аудио-устройство, ФС, потоки, реплей-IO
│   ├─ core/math/       # core_math: det_math, rng, vec/quat
│   ├─ core/powertrain/ # pt_*: battery, motor, prop, esc (Bluejay), dshot/gcr
│   ├─ core/body/       # cb_*: 6dof, aero, collision, triggers
│   ├─ core/physics/    # cp_*: фасад (мир, шаг, снапшоты)
│   ├─ fc_sitl/         # fc_*: host-HAL, vspi, виртуальные чипы, ABI-фасад, патчи
│   ├─ render/          # rr_*: GL 2.1 ядро, загрузка .mtlvl, draw list, OSD-атлас
│   ├─ audio/           # as_*: процедурный синтезатор
│   ├─ ui/              # ui_*: экраны, гараж, локализация
│   ├─ app/             # mt_app: композиция, тик-цикл, CLI, headless, реплей-логгер, TCP/COM-мост MSP
│   └─ stubs/           # детерминированные заглушки для параллельной разработки
├─ third_party/betaflight/   # git submodule, tag 4.5.1 + patches/0001..0008
├─ tools/               # shader_gen, asset_bake, level_validate, determinism_check, mmake, mtool
├─ tests/               # unit, contract, determinism/golden, det_math, render_ref, smoke
├─ levels/              # <id>/level.json + gen/*.json + baked .mtlvl
├─ presets/             # drone/*.json, battery/*.json, motor/*.json, prop/*.json, input/*.json
├─ shaders/src/         # исходники шейдеров
├─ assets/              # шрифты (OFL), атласы; всё генерируемое — в tools/
├─ docs/                # adr/, perf/, handoff/
├─ LICENSES/  SOURCE_OFFER.md
└─ ci/  scripts/
```

### 4.2 DAG зависимостей (без циклов)

```mermaid
flowchart TD
    subgraph P["Платформа (знает ОС)"]
        PLAT[mt_platform<br/>окно, GL-контекст, файлы, потоки, часы-счётчик]
        HID[platform_hid<br/>HIDAPI / WebHID / Gamepad]
        AUD[platform_audio<br/>SDL3 audio callback]
    end
    MATH[core_math<br/>det_math, RNG, vec/quat]
    PT[core_powertrain<br/>pt_*: ESC, BLDC, prop, battery]
    BODY[core_body<br/>cb_*: 6DoF, aero, collision]
    PHYS[core_physics<br/>cp_*: фасад]
    FC[fc_sitl<br/>fc_*: Betaflight 4.5.1 SITL]
    REN[render_retro<br/>rr_*: GL 2.1 / WebGL1]
    AS[audio_synth<br/>as_*: процедурный звук]
    UI[ui_layer<br/>ui_*: экраны, гараж]
    APP[mt_app<br/>композиция, тик-цикл, replay, headless]

    PLAT --> HID
    PLAT --> AUD
    PLAT --> REN
    PLAT --> APP
    MATH --> PT
    MATH --> BODY
    MATH --> FC
    MATH --> REN
    MATH --> AS
    MATH --> UI
    PT --> PHYS
    BODY --> PHYS
    PT --> FC
    FC --> APP
    PHYS --> APP
    HID --> APP
    REN --> APP
    REN --> UI
    UI --> APP
    AS --> APP
    AUD --> AS
    APP --> AUD
    APP --> HID
```

Правила (проверяются `ci/check_deps.py` и `scripts/check_symbols.py`):
- Core-модули (`core_*`, `fc_sitl`, `audio_synth`) не включают заголовки ОС, SDL, GL, файловой
  системы. `render_retro` не вызывает core-функции, мутирующие состояние; `ui_layer` и
  `audio_synth` — тем более.
- `fc_sitl` не включает `core_physics.h`; `core_physics` не включает `fc_sitl.h`.
- Обратные зависимости запрещены; каждая библиотека линкуется в тестах отдельно.
- Единственный, кто знает и ОС, и GL, — `mt_platform` (создаёт контекст до `rr_init`).

### 4.3 Заголовки и владельцы

| Заголовок | Модуль | Владелец-агент | Источник |
|---|---|---|---|
| `mt_types.h`, `mt_constants.h` | ядро | Оркестратор | baseline §0 + §7 |
| `core_math.h` | core_math | Agent 04 | `04_aerodynamics/mt_api_math.h` |
| `core_powertrain.h` | core_powertrain | Agent 03 | `03_powertrain_battery/mt_api_core_powertrain.h` |
| `core_body.h` | core_body | Agent 04 | `04_aerodynamics/mt_api_core_body.h` |
| `core_physics.h` | core_physics (фасад) | Agent 04 + 03 | baseline §3 + ADR-17 |
| `fc_sitl.h` | fc_sitl | Agent 02 | `02_fc_sitl/mt_api_fc_sitl.h` |
| `platform_hid.h` | platform_hid | Agent 07 | `07_hid_audio/mt_api_platform_hid.h` |
| `audio_synth.h` | audio_synth | Agent 07 | `07_hid_audio/mt_api_audio_synth.h` |
| `render_retro.h` | render_retro | Agent 05 | `05_graphics_levels/mt_api_render_retro.h` |
| `camera.h` | camera (часть ui_layer) | Agent 06 | `06_camera_ui/mt_api_camera.h` |
| `ui_layer.h` | ui_layer | Agent 06 | `06_camera_ui/mt_api_ui_layer.h` |

Правило эволюции: структуры расширяются только **append-only** с полем `struct_size` и
`MT_API_VERSION`; удаление/переименование полей — major-версия + ADR.

---

## 5. Поток данных и временная модель

### 5.1 Тик

```mermaid
sequenceDiagram
    participant HID as platform_hid
    participant APP as mt_app (тик 8 кГц)
    participant CP as core_physics (cp_/pt_/cb_)
    participant FC as fc_sitl (Betaflight)
    participant OUT as render, audio, ui

    HID->>APP: mt_input_sample (SPSC, по seq)
    loop Каждый тик T, сетка 8000 Гц
        APP->>APP: hid_tick_begin(T) → hid_to_rc() (ZOH)
        APP->>CP: cp_step(esc_cmd из FC(T−1), dt)
        CP-->>APP: cp_state (поза, gyro, accel, rpm, vbat, ibat, thrust/torque)
        APP->>FC: fc_set_rc(rc); fc_step(sensors(T) ← cp_state)
        FC-->>APP: dshot(T+1), OSD grid, MSP TX, BB chunk
        APP->>APP: триггеры (ворота/чекпоинты), краш-логика
        APP->>OUT: seqlock/snapshot: cp_state, OSD, телеметрия
        APP->>APP: каждый 100-й тик — xxHash64 состояния → hash-log
    end
    OUT->>OUT: 60 Гц: render_retro + ui_layer; аудио-поток: as_render(256)
```

- **Порядок на тике** (ADR-06): физика интегрирует T−1→T с командами FC, полученными на T−1
  (ZOH); сенсоры снимаются с только что полученного состояния; FC считает и выдаёт команды для
  T+1. Латентность контура «стик → мотор» = 1 тик FC + 1 тик физики = 250 мкс на 8 кГц.
- **Профили:**

| Профиль | Физика | FC | DShot | Применение |
|---|---|---|---|---|
| High | 8 кГц | 8 кГц | 600 bidir (обязательно) | десктоп, 4-ядерный+ CPU |
| Medium | 4 кГц | 4 кГц | 600/300 | средние CPU, WASM desktop |
| Low | 2 кГц | 2 кГц | 300/600 | 2-ядерный офис, WASM |

- **Виртуальные часы Betaflight:** `micros()/millis()` идут от счётчика тиков (масштаб
  `simRate`), планировщик пропатчен на «детерминированный квант» (без busy-wait `getCycleCounter`),
  tie-break фоновых задач — по task id.
- **RNG:** master seed → SplitMix64 → потоки: `phys`, `imu_noise`, `imu_vib`, `wind`, `battery`,
  `dshot_telem_jitter`. Состояние RNG входит в хеш.

### 5.2 Порядок вызовов в `mt_app` (контракт композиции)

1. `hid_tick_begin(T)` → пришёл ли сэмпл → `hid_apply_profile` → `mt_rc_frame` → `fc_set_rc`.
2. `cp_step(&esc_in, &state)` (внутри — `cb_step` и `pt_step`).
3. `fc_sensor_adapter(&state, &sensors)` (FRD→Betaflight board frame, добавление IMU-шума — внутри
   `fc_sitl` по модели Agent 02; `mt_app` передаёт «чистые» gyro/accel, шум добавляет виртуальный
   IMU-драйвер `fc_sitl`).
4. `fc_step(&sensors, &fc_out)`.
5. `cp_set_motor_cmd(fc_out.dshot)` (команды применяются на следующем тике).
6. `cb_trigger_poll()` → события гонки; `cb_is_crashed()` → respawn по правилам.
7. Раз в 100 тиков — `cp_state_hash()` + `fc_state_hash()` в hash-log.
8. `audio_synth_push_telemetry()`, публикация `rr_frame_desc`/`ui` (seqlock), OSD-буфер
   обновляется по `fc_osd_frame.seq`.

---

## 6. API-контракты v1.0 (канонические сигнатуры)

Полные заголовки — в отчётах (см. §17). Здесь — обязательный минимум и правила. Все функции с
пометкой `det` детерминированы и не имеют права аллоцировать память.

### 6.1 Общие типы (`include/mt_api/mt_types.h`)

```c
#define MT_TICK_HZ 8000u
#define MT_DT_S    (1.0f / 8000.0f)            /* 1.25e-4f; для 4k/2k: 2*MT_DT_S, 4*MT_DT_S (точно) */
#define MT_API_VERSION 0x0100u
typedef uint64_t mt_tick_t;
typedef uint32_t mt_id_t;
typedef struct { float x, y, z; }    mt_vec3;
typedef struct { float x, y, z, w; } mt_quat;   /* w — скаляр */
typedef struct { mt_vec3 pos; mt_quat rot; mt_vec3 vel; mt_vec3 ang_vel; } mt_pose;
typedef enum { MT_OK=0, MT_ERR_INVALID, MT_ERR_NOMEM, MT_ERR_CONFIG, MT_ERR_SIM } mt_status;
```

Единицы: м, с, рад, кг, Н, В, А, Ом, Гн. Мир — правая тройка, Y-up, −Z forward; корпус — FRD.
Гравитация `(0, −9.80665, 0)`. `mt_frd_to_world()` / `mt_world_to_frd()` — единственные
конверсии; `mt_frd_to_bf_sensor()` — единственная конверсия в сенсорный фрейм Betaflight.

### 6.2 `core_math` (Agent 04, `mt_api_math.h`)

```c
/* det: побитово одинаково на всех платформах. Только +,-,*,/,sqrtf и полиномы. */
float mt_sin(float x); float mt_cos(float x); float mt_tan(float x);
float mt_atan2(float y, float x); float mt_exp(float x); float mt_log(float x);
float mt_pow(float x, float y); float mt_sqrt(float x);
float mt_rsqrt(float x);        /* приближение; ЗАПРЕЩЁН в физике */
float mt_saturate(float x); float mt_lerp(float a, float b, float t);
void  mt_quat_mul(mt_quat* out, mt_quat a, mt_quat b);
void  mt_quat_normalize(mt_quat* q);
void  mt_quat_integrate_gyro(mt_quat* q, mt_vec3 gyro_rad_s, float dt); /* точное exp-отображение */
void  mt_rng_seed(mt_rng* r, uint64_t seed, uint64_t stream);
uint32_t mt_rng_u32(mt_rng* r); float mt_rng_f32(mt_rng* r); float mt_rng_gauss(mt_rng* r);
```

Спецификация `det_math` (заморожена, `04_aerodynamics/det_math.md`):
- `sin/cos`: Cody-Waite из 4 фрагментов по 11 бит (`0x3FC90000, 0x39FDA000, 0x33A22000,
  0x2C346000`), `sin = r + r·z·P(z)` степень 9, `cos = 1−z/2 + z²·Q(z)` степень 10;
  ошибка ≤ 1.87 ULP на `|x| ≤ 8192`.
- `atan2`: сокращение до `tan(π/8)`, полином степени 11 (6 коэффициентов), ≤ 2.85 ULP.
- `exp`: `k·ln2` (2 части: `0x3F317180`, `0x3717F7D1`), полином степени 6, ≤ 1.25 ULP.
- `log`: `s=(m−1)/(m+1)`, степень 11 по `w`, ≤ 3.5 ULP. `pow`: `exp2(y·log2(x))`, ≤ 12 ULP при
  `|y| ≤ 3`. `rsqrt`: bit-hack + ровно 1 итерация Ньютона (~1.7e-3, только для рендера/UI).
- `floor/ceil/round/rint/trunc` — битовые, точные.
- Эталон: `04_aerodynamics/test_vectors/` (13 хешей математики + 5 траекторных; C-харнесс
  `verify/` уже подтвердил 13/13 и 5/5 на gcc с `-ffp-contract=off`).

### 6.3 `core_powertrain` (Agent 03, `mt_api_core_powertrain.h`)

```c
/* det, 0 аллокаций в шаге. pt_world ≤ 4 КБ, 0.6–0.9 мкс/тик (x86), 2–4.5 мкс (WASM). */
pt_world* pt_create(const pt_desc* desc, const mt_alloc* alloc);
void      pt_reset(pt_world* w, const pt_desc* desc, uint64_t seed);
void      pt_step(pt_world* w, const pt_in* in, pt_out* out);   /* 1 тик = 1/8000 с */
uint64_t  pt_hash(const pt_world* w);
void      pt_gyro_torque(const pt_world* w, const pt_in* in, float out_body_nm[3]);
/* подсистемы: */
void pt_battery_step(pt_battery* b, float ibat_a, float dt, pt_battery_out* out); /* Thevenin 2-RC */
void pt_esc_dshot_rx(pt_esc* e, uint16_t dshot_frame);
void pt_esc_step_ex(pt_esc* e, float v_bus, float omega_rad_s, float dt, pt_esc_out* out);
void pt_motor_step(pt_motor* m, float v_bus, float esc_duty, float omega, float dt, pt_motor_out* out);
void pt_prop_eval(const pt_prop_desc* p, float omega_rad_s, float v_ax_m_s, float v_inplane, pt_prop_out* out);
/* кодеки DShot/GCR/eRPM/EDT: pt_dshot_encode, pt_dshot_crc4, pt_gcr_wire_encode/decode, ... */
```

Модель (подробно — `03_powertrain_battery/`):
- **ESC Bluejay** (поведенческая, не потактовая эмуляция CIP-51 — 2–6 ГГц хоста на 4 мотора
  недопустимы): DShot 150/300/600, 11-бит throttle + telem + CRC4 (в bidir CRC инвертируется),
  лимиты 48..2047 и 3D-раздел, arming 300 мс по нулю, FSM (DISARMED/IDLE/STARTUP/RUN/BRAKE/
  DESYNC/FAULT/SIGNAL_LOST), open-loop старт 80 мс + 3 boost-попытки, timing 0..30° через
  `cos(θ_adv − θ_need(f_e))`, demag `t_d = L·I/(V_bus − E)` против окна `1/(6·f_e)`, ШИМ
  24/48/96 кГц (10/9/8 бит + целочисленный дитеринг до 11 бит), eRPM-кадр (3 бита экспоненты +
  9 мантиссы, GCR 4b/5b, 21 бит на 1.25× битрейте, пауза 30 мкс), EDT-телеметрия.
- **BLDC** (DC-эквивалент двухфазного контура): `L_eq·di/dt = D·V_bus − ke·ω − R_eq·i`,
  `T = kt_eff·i`, `kt = 60/(2π·KV)`; 2306 1750KV: R_ф 75 мОм, L_ф 15 мкГн, τ_e = 200 мкс,
  J_total = 1.07e-5. При dt=125 мкс `dt/τ` до 14.6 → **точная экспонента**, не Эйлер; механика
  полунеявная; тепло — 2 узла (обмотка 4.5 Дж/К → колокол 7 Дж/К → среда 2.2 К/Вт).
- **Пропеллер**: `T = C_T(J)·ρ·n²·D⁴`, `Q = C_P(J)·ρ·n²·D⁵/(2π)`, `J = V_eff/(n·D)`;
  51466: `C_T = 0.182 − 0.1092J − 0.2002J²`, `C_P = 0.123 + 0.0246J − 0.246J²`, `J_T0 = 0.719`.
  Контроль: 6S середина (21.5 В) — 28 050 об/мин, 35 А, 13.7 Н (1.40 кг), 752 Вт.
- **Батарея**: Тевенин OCV(SoC) + R0 + 2 RC (0.5 с и 20 с), точная ZOH-дискретизация; параметры
  ячейки 6S 1300 LiPo: R0/R1/R2 = 2.2/1.2/1.4 мОм + шлейф 1.2 мОм; Li-Ion P45B: 9/2.5/3.5 мОм,
  4.5 А·ч, 45 А; Peukert 1.03/1.04; R(T) по Аррениусу (×2.09 при 0 °C); деградация
  `1 + 0.05·√cycles`; отсечки 3.0/2.5 В; instant sag 0.50 В и установившаяся 1.05 В (LiPo 6S
  1300); P45B — 1.67/2.75 В. Шина решается алгебраически:
  `V_bus = (V_src + R_s·(H − I_idle)) / (1 + R_s·G)`.
- `pt_in` (от `core_body`): `v_ax_m_s` (осевая скорость воздуха относительно диска, + со стороны
  всасывания), `v_inplane_frd` (поперечная). `pt_out`: `thrust_n[4]`, `prop_torque_nm[4]`,
  `yaw_torque_nm`, `gyro_torque_nm[3]`, `erpm[4]`, `vbat_v`, `ibat_a`, `esc_temp_c[4]`.
  **Тяга из RPM повторно не пересчитывается** — единственный источник — `pt_prop_eval`.

### 6.4 `core_body` (Agent 04, `mt_api_core_body.h`) и `core_physics` (фасад)

```c
cb_world* cb_create(const cb_desc* desc, const mt_alloc* alloc);
void cb_reset(cb_world* w, const cb_desc* desc, const mt_pose* spawn, uint64_t seed);
void cb_airflow_sample(const cb_world* w, cb_airflow* out);          /* для pt_in */
void cb_step(cb_world* w, const cb_actuation* act, float dt);        /* 6DoF + аэро + коллизии */
int  cb_raycast(const cb_world* w, mt_vec3 o, mt_vec3 d, float max_d, cb_ray_hit* hit);
uint32_t cb_trigger_poll(cb_world* w, cb_trigger_hit* out, uint32_t cap);
int  cb_is_crashed(const cb_world* w); void cb_respawn(cb_world* w, const mt_pose* pose);
uint64_t cb_hash(const cb_world* w);

/* Фасад core_physics: */
cp_world* cp_create(const cp_desc* desc, const mt_alloc* alloc);
void cp_reset(cp_world* w, const cp_desc* desc, uint64_t seed);
void cp_step(cp_world* w, const cp_esc_input* in, cp_state* out);    /* in — DShot от FC */
uint64_t cp_state_hash(const cp_world* w);
int cp_validate(const cp_desc* desc, char* err, size_t cap);
```

Физика (`04_aerodynamics/physics_model.md`):
- `m·v̇ = R(q)·F_body + m·g`, `I·ω̇ = M − ω×(I·ω)`, `q̇ = ½·q⊗(0,ω)`;
  `M = Σ r_i×(T_i·a_i) + yaw_torque + gyro_torque + r_cp×F_drag` (`prop_torque_nm` входит в
  `yaw_torque_nm`, дважды не суммируется).
- Сопротивление: `F_i = −0.5·ρ·|v_rel|·CdA_i·v_rel_i`, CdA = 0.012/0.015/0.024 м² (терминальные
  скорости 28.3/25.3/20.0 м/с). Индуктивная скорость: `v_i = (−v_ax + √(v_ax² + 2T/(ρA)))/2`.
  Граунд-эффект: `1/(1 − (R/4h)²)`, кламп `h ≥ 0.75R`, `f ≤ 1.35`. VRS:
  `1 − 0.25·exp(−((r−1.1)/0.45)²)`, `r = v_down/v_h`, `v_h = 6.75 м/с`. Propwash: ±8 % на 17/29 Гц.
  Ветер: профиль `(h/10)^0.14` + Dryden + расписание порывов из seed.
- Интегратор: полунеявный Эйлер (силы → v → p; ω → q), кватернион — точное экспоненциальное
  отображение (серия при θ < 1e-3), нормировка каждые 64 тика через `sqrtf` (не `rsqrt`).
  RK4/Verlet отклонены: при `dt·λ ≤ 1.5e-3` выигрыш ниже погрешности параметров.
- Коллизии: статика — трисетка + BVH (32 Б/узел, median split, radix sort по
  `(float_bits(centroid), index)`); дрон — капсула (3 сферы) + 4 сферы пропов; CCD — conservative
  advancement, 8 итераций, eps 1e-4 м; контакт — 8 итераций последовательных импульсов, трение
  Кулона, Baumgarte 0.2/0.5 мм; контакты сортируются по 64-битному ключу (≤16). Триггеры — swept
  отрезок центра против плоскости OBB (проход не пропускается на 60 м/с). Краш:
  `E = 0.5·m·v_n² + 0.15·½·ωᵀIω ≥ 6 Дж` → 0.35 с кувыркания → respawn на чекпоинт (батарея не
  сбрасывается).
- Команды моторов: ZOH при равных частотах физики и FC; при `physics > fc` — FOH (sinc-7
  отвергнут: групповая задержка 3·T_fc = 375 мкс).
- Бюджет: 0.95 мкс типично / 2.27 мкс worst case (CCD + 4 контакта) при бюджете 25 мкс; 0
  аллокаций; AoS (~1.1 КБ); BVH 13.6 МБ на уровень 400k трис.

### 6.5 `fc_sitl` (Agent 02, `mt_api_fc_sitl.h`, ABI v2)

```c
fc_ctx* fc_create(const fc_config* cfg, const mt_alloc* alloc);   /* синглтон Betaflight: второй → NULL */
void    fc_destroy(fc_ctx* c);
void    fc_reset(fc_ctx* c, const fc_config* cfg);
int     fc_validate_config(const fc_config* cfg, char* err, size_t cap);
void    fc_set_rc(fc_ctx* c, const fc_rc_input* rc);
void    fc_step(fc_ctx* c, const fc_sensors* s, fc_outputs* out);  /* один тик FC */
size_t  fc_msp_rx(fc_ctx* c, const uint8_t* in, size_t len);
size_t  fc_msp_poll(fc_ctx* c, uint8_t* out, size_t cap);
size_t  fc_blackbox_read(fc_ctx* c, uint8_t* out, size_t cap);
const fc_osd_frame* fc_osd_get(const fc_ctx* c);
uint64_t fc_state_hash(const fc_ctx* c);
void fc_get_stats(const fc_ctx* c, fc_stats* out);
```

- **Интеграция:** submodule `third_party/betaflight` (4.5.1) + `patches/0001..0008` (~540 строк:
  виртуальные часы, квант планировщика, `target.h`, motor/DShot, EEPROM/reboot, сборка). Логика
  PID/фильтров/IMU/OSD/MSP/CLI/Blackbox **не форкается**. Static lib `fc_sitl_bf` + host-слой
  `fc_sitl_port` + фасад `fc_sitl`.
- **Виртуальная периферия** (`fc_vspi` + регистровые модели): ICM-42688P (`WHO_AM_I=0x47`,
  банки 0/1/2, `PWR_MGMT0 0x4E`, `GYRO_CONFIG0 0x4F`, данные 0x25/0x1F, AAF 258/536/997/1962 Гц);
  BMI270 (`CHIP_ID=0x24`, 16-бит чтения с dummy-байтом, конфиг 328 Б в 0x5E, данные 0x12/0x0C,
  ODR до 3.2k); MAX7456 (VRAM 480/390 Б, NVM 54 Б/глиф, `OSDM=0x1B`, `DMM` auto-inc, `0xFF` —
  конец); W25Q128 (JEDEC `EF 40 18`, 4096 секторов × 4 КБ, страница 256 Б); виртуальный
  UART/CRSF (420 кбод, 250/500 Гц, кадры `0x16`, CRC8 DVB-S2); ADC (vbat/current в counts);
  motor-устройство SITL → DShot + bidir eRPM.
- **Конфиг `fc_config`**: `struct_size`, `abi_version`, `master_seed` (все RNG-потоки выводятся из
  него), `profile` (0 Low / 1 Medium / 2 High), `gyro_model` (ICM-42688P = 1, BMI270 = 2),
  `imu_mode` (0 = external: шум уже добавлен вызывающим; **1 = internal: `fc_sitl` сам добавляет
  шум/вибрации/квантование/SPI-задержку — режим по умолчанию**), `enable_gps/baro/mag`, OSD
  (`video_system`, `framerate_hz=12`, `font_bank`), Blackbox (`flash_kb`), MSP (`rx_ring/tx_ring`,
  API 1.46), RX (CRSF/ELRS 250/500 Гц, 420 кбод, 16 каналов), board alignment/pole pairs.
- **`fc_sensors`** (правила): `gyro_rad_s` — сырой сигнал гироскопа в сенсорном фрейме BF;
  `accel_m_s2` — **удельная сила** (покой → +9.80665 по Z); **`esc_erpm[4]`** — электрический RPM
  (ADR-04), FC делит на `motor_pole_pairs`; `motor_cmd[4]` — для модели вибраций; `vbat_v`,
  `ibat_a`, `baro_alt_m`, `mag[3]`, `esc_temp_c[4]`, `pose` (GPS/утилиты), `valid_mask`.
- **`fc_outputs`**: `dshot[4]`, `motor_cmd[4]`, `osd` (указатель на внутренний `fc_osd_frame`,
  валиден до следующего `fc_step`), `msp_out/msp_len`, `bb_chunk/bb_len` (views; основной путь —
  `fc_msp_poll`/`fc_blackbox_read`).
- **IMU-модель** (`02_fc_sitl/imu_model.md`): ARW 0.0028 °/с/√Гц (ICM-42688P) и 0.007 (BMI270) →
  0.177/0.443 °/с на 8 кГц; BI 0.01/0.02 °/с (OU, τ=300 с); аксель 70/160 µg/√Гц; квантование
  0.061035 °/с и 0.004788 м/с²; вибрации: 1×/2×/blade-pass = 1.5/0.8/2.0 °/с на полном газу,
  резонансы рамы 120/175/240 Гц, Q 8–15; задержка SPI 2.5 ± 0.3 мкс; AAF 2-го порядка.
  Спектральный тест: динамический notch и RPM-фильтр Betaflight подавляют гармоники ≥15 дБ.
- **OSD**: MAX7456 30×16 (`ch` — коды символов, `attr`: bit6 blink, bits1:0 font, bit7 invert;
  поля `cols/rows/blink_phase/flags/font_rev` — append-only), шрифт 256×54 Б (12×18, 2 бит/пиксель,
  13 824 Б); MSP DisplayPort — 53×20 как safe area/future. Обновление 12 Гц, blink 2 Гц.
  Навигация OSD-меню — стиками через CMS (штатный код Betaflight).
- **Blackbox**: реальный `blackbox.c` → flashfs → W25Q128; 280–360 КБ/с на 8k/8k (16 МБ — 44–57 с);
  выгрузка `MSP_DATAFLASH_SUMMARY/READ/ERASE`; `.bbl` открывается в Betaflight Blackbox Explorer.
  (Команды `MSP_BLACKBOX` не существует.)
- **MSP/Configurator**: кольца `fc_msp_rx/poll`; мост TCP (порт 5761+ как в SITL) или виртуальный
  COM на десктопе, JS-мост в WASM; обязательные команды для Configurator 10.x: API 1.46,
  `MSP_STATUS_EX`, `MSP_OSD_*`, `MSP_DATAFLASH_*`, `MSP_SET_MOTOR`, `MSP_EEPROM_WRITE`; CLI `#`,
  `diff all`, `save` (через soft reboot → `fc_reset`).
- **Производительность** (x86 2.4 ГГц): High 15–27 мкс/тик, Medium 6–11, Low 3–6; WASM ×3–5 →
  High 44–134 мкс (вне реального времени, только Low/Medium).
- **Сборка:** `-ffp-contract=off -fno-fast-math` даже для upstream (Makefile 4.5.1 использует
  `-Ofast` — флаги принудительно переопределяются), без LTO, `nm -u` без libm (кроме `sqrtf`),
  `objdump` без FMA (`vfmadd`/`fmla`).

### 6.6 `platform_hid` (Agent 07, `mt_api_platform_hid.h`)

```c
int  hid_init(void);
int  hid_enumerate(hid_device_info* out, int cap);
int  hid_open(mt_id_t device_id, const hid_device_config* cfg);
int  hid_poll(mt_input_sample* out, int cap);      /* drain SPSC, неблокирующе */
void hid_shutdown(void);
/* детерминированный слой (чистые функции, тестируются без ОС): */
void hid_apply_profile(const hid_profile* p, const mt_input_sample* raw, float out_ch[16]);
void hid_tick_begin(mt_tick_t T);                   /* в начале каждого тика симуляции */
int  hid_to_rc(mt_rc_frame* out);                   /* 1000..2000 мкс, каналы AETR */
```

- Desktop: HIDAPI из SDL3 (`SDL_hidapi.h`, `SDL_hid_read_timeout(..., 1 мс)`), свой поток 1 кГц;
  Web: WebHID (Chromium, user gesture) → Gamepad API → клавиатура; на WASM вместо потока — JS-глю.
- Раскладка EdgeTX USB Joystick: 19 байт, report_id 0, 24 кнопки + 8×uint16 (0..2047, центр
  1024); парсер HID-дескриптора + JSON-override (`presets/input_profile_elrs.json`).
- SPSC-кольцо 32×64 Б, head/tail на разных cache line, release/acquire; producer отбрасывает
  новый сэмпл при полной очереди (`seq_gaps`); на тике — ZOH, максимум 1 применённый сэмпл,
  при k≥2 берётся свежий (`HID_TICK_COALESCED`); пусто > 50 мс (400 тиков) → failsafe (газ 1000,
  стики 1500, AUX удерживаются).
- Калибровка: split-scale(min/center/max) → invert → deadband → expo → rate → trim → clamp;
  свитчи 2/3-позиционные → AUX −1/0/+1. Задержка до FC: ~0.77 мс типично, ≤2.0 мс worst.
- Live/replay: LIVE недетерминирован по моменту прихода — логгер пишет tick-stamped поток;
  REPLAY (`hid_replay_begin/push/end`) выдаёт записи в их тики без coalescing.

### 6.7 `audio_synth` (Agent 07, `mt_api_audio_synth.h`)

```c
int  as_init(const as_config* cfg, uint32_t sample_rate, uint32_t max_voices);
void as_shutdown(void);
void as_push_telemetry(const as_telemetry* t);                 /* seqlock-снапшот, ~40 нс */
void as_render(float* interleaved_out, uint32_t frames, uint32_t channels); /* 256 фреймов */
```

- 48 кГц, float32, блок 256 (5.33 мс); граф: 4 ротора (PolyBLEP-пила на `f_bp`, 3 партиала,
  `f_e`, свёрнутый ESC-тон с весами 24/48/96 кГц = 1.0/0.6/0.3) → ветер (белый→розовый→LP) →
  prop-wash → свист SVF Q=18 → интермодуляция `x + 0.25·LP(x²)` → 6 мод рамы (118…1040 Гц,
  Q 12–18) → скрейп/удары/бипер → DC-block → soft limiter 0.89 → master.
- Частоты: `f_m = rpm/60`, `f_e = f_m·pole_pairs`, `f_bp = f_m·blades` (30k об/мин, 14P, 3 лопасти
  → 500/3500/1500 Гц). Стоимость: Medium ~1.5–2.5 % ядра 2.4 ГГц, Low ~0.8–1.5 % (WASM 2.5–5 %),
  High 2.6–3.5 %. Сэмплов нет; таблица синусов 4.1 КБ.
- WASM: `as_render` вызывается из main-thread/JS-кольца; при наличии cross-origin isolation —
  AudioWorklet + SharedArrayBuffer (желаемое улучшение).

### 6.8 `render_retro` (Agent 05, `mt_api_render_retro.h`)

```c
int  rr_init(const rr_config* cfg);                 /* GL-контекст уже создан mt_platform */
void rr_shutdown(void);
void rr_upload_level(const rr_level_gpu* lvl);      /* BSP, меши, lightmaps, LOD */
void rr_render_frame(const rr_frame_desc* f);       /* read-only снапшот + OSD + камера */
void rr_resize(int w, int h);
```

- Вход строго read-only: `cp_state[]`, `fc_osd_frame*`, `rr_camera` (equidistant `r=f·θ`,
  `hfov_deg=131`, `k1=−0.015, k2=0.004`), `level_id`, `flags`.
- Пайплайн кадра: clear → PVS/grid → frustum+distance cull → сортировка батчей по 64-битному
  ключу (pass|material|lightmap page|batch_group|depth) → WORLD (lightmap, front-to-back) →
  PROPS (vertex-lit) → ALPHA_TEST (discard) → SKY (`z=w`, depth write off) → TRANSPARENT
  back-to-front → PARTICLES → DECALS → **post A (линза)** → OSD в RT 720×576 → **post B (грейд +
  OSD + dither + скан-линии)** → UI (draw-list) → DEBUG. Ровно 2 fullscreen-прохода; z-prepass
  отклонён.
- Lightmaps: RGB565, 8 люкселей/м (4–32), overbright ×2, страницы 512², ≤8 страниц; UV-развёртка
  и skyline-упаковка только в компиляторе, dilate 2 текселя; 1 bounce — патчи 1 м²,
  иерархический расчёт (~12 с/уровень). Ambient — 3 коэффициента + кубическая карта 16×16.
- PVS: BSP-листья (RLE-битсет, ≤2048 листьев) для интерьеров + heightfield-LOS по сетке 24 м для
  открытого мира. LOD: 3 уровня по `r_px = radius·(H/2)/(tan(fov/2)·d)`: L0 ≥90, L1 ≥28, L2 ниже,
  гистерезис 10 %. GL 2.1: VAO при наличии `GL_ARB_vertex_array_object`, иначе VBO + attrib
  pointer; без `textureLod`; расширение `EXT_framebuffer_object` обязательно (фолбэк — задний
  буфер, без постобработки).
- API для UI/OSD: `rr_draw_list_*` (≤4096 команд), `rr_osd_upload` (перестраивает VBO только при
  смене `seq`).

### 6.9 `camera` и `ui_layer` (Agent 06)

```c
/* ui_layer.h (расширяет baseline §9) */
int  ui_init(const ui_config* cfg);
void ui_input(const mt_input_sample* s, ui_state* st);
void ui_render(const ui_state* st, const cp_state* drone, const fc_osd_frame* osd);
/* экраны: MAIN, LEVELS, GARAGE, FLIGHT, PAUSE, OSD_MENU, RESULTS, SETTINGS */
```

- Камера: equidistant fisheye, HFOV 131° (диапазон 120–160°), Brown-Conrady, виньетирование,
  хроматическая аберрация, rolling shutter, motion blur (2–4 тапа); вертикальная синхронизация
  не влияет на физику. Аналоговый канал: PAL 625/525, полосы Y 5.5 МГц / C 1.3 МГц, AWGN, AGC,
  ringing; потеря связи — Friis + Fresnel + поляризация + multipath; таблица SNR → эффекты
  (снег, заморозка до 0.30 с, задержка 0–300 мс, потеря цвета). Всё в 2 проходах.
- OSD-композит: атлас 256×512 R8 (128 КиБ), ячейка 16×32, глиф 12×18 в (2,7), UV по целым,
  NEAREST, safe area 80 % (колонки 3..26, ряды 2..13); защёлка 12 Гц по тикам `floor(2000k/3)`,
  blink 2 Гц; режимы «реалистичный»/«читаемый».
- UI: немедленный режим (immediate-mode) через `rr_draw_list_*`, конечный автомат экранов,
  навигация мышь/клавиатура/стики, при активном CMS Betaflight стики не перехватываются; гараж —
  расчёт AUW, T/W, hover throttle, оценка времени полёта, проверки совместимости (C-rate vs ток,
  перегрев, пропы/мотор, напряжение/ESC); шрифты IBM Plex Sans + JetBrains Mono (OFL 1.1,
  атласы 16×16 и 8×16), палитра 26 цветов, 9-slice, 48 процедурных иконок (~134.5 КиБ рантайм).

### 6.10 `mt_app`

- Композиция и тик-цикл (§5.2), CLI (`--headless`, `--replay`, `--profile`, `--level`, `--seed`),
  реплей-логгер, мост MSP (TCP/COM/JS), автовыбор профиля по CPU, пейсинг кадра по wall clock
  (только снаружи симуляции; догоняющие шаги — детерминированными порциями).
- Headless-режим линкует только `core_*` + `fc_sitl` + `core_math` (без SDL/GL/аудио).

---

## 7. Детерминизм: сводка (обязательна для всех)

1. **Правила R1–R15** из `CONSTRAINTS.md` §4 + находка Agent 04: биты NaN различаются
   (`0.0f/0.0f` → `0xFFC00000` на x86 против `0x7FC00000`) → правило **M8**: NaN не допускается
   в каноническом состоянии; любая NaN → детерминированный clamp + счётчик + fail-fast в отладке.
2. **Флаги:** `mt_deterministic` (интерфейсная цель CMake): `-ffp-contract=off -fno-fast-math
   -fno-unsafe-math-optimizations -fno-associative-math -fno-reciprocal-math -fno-finite-math-only
   -fno-math-errno -fno-strict-aliasing`, MSVC `/fp:strict` + `#pragma fp_contract(off)`, `-O2`
   последним, **LTO запрещено**. Проверка фактических флагов — `scripts/check_flags.py` по
   `compile_commands.json`.
3. **Бинарные проверки:** `scripts/check_symbols.py` — нет libm (кроме `sqrtf`/`fabsf`), нет
   `vfmadd`/`fmla`, нет double в hot path, нет SIMD/атомиков/pthread в core/fc; `wasm-objdump` —
   нет `f32x4.*`, `relaxed`, `f64.*`, `memory.atomic` в core/fc.
4. **Хеширование:** xxHash64 по канонической раскладке состояния (explicit padding, LE) каждые
   100 тиков + финальный хеш; стоимость ~0.3 мкс. Hash-log: `# key=value` + `tick 0x<16hex>`.
5. **Реплей `.mtreplay` v2** (LE, канон Agent 08): заголовок 96 Б (`magic="MTREPLAY"`, `version=2`,
   `master_seed`, `config_hash`, `level_hash`, частоты/профиль, `sample_count`, `start_tick`,
   `tick_count`, `header_crc32`); сэмплы 48 Б (`tick u64`, `ch i16[16]` Q15, `switches u32`);
   опциональный hash-манифест; трейлер 16 Б (`final_hash`, `file_crc32` CRC-32C, `"MTRL"`).
   Ридер читает v1 (64 Б, без CRC). `.mtrep`/MTRP не используются.
6. **Headless-CLI:** `mt_sim --headless --replay <f.mtreplay> --ticks <N> --hash-every 100
   --out hashes.txt [--until T] [--hash-detail] [--allow-nan] [--quiet]`.
7. **Эталонные сценарии:** `free_fall`, `hover_10s`, `step_roll_5s`, `crash_fall_10s`, `race_60s`.
8. **CI-гейты (блокируют merge):**
   - `det_math_gate`: 18 хешей на 4 платформах (MSVC участвует только здесь);
   - `determinism_gate`: 5 реплеев × 4 платформы (Windows clang-cl, Linux x64, Linux ARM64 QEMU,
     WASM) vs golden побитово; допуска 1 ULP **не существует**;
   - `bisect_replay.py` — поиск первого расходящегося тика ≤ 7 пробными запусками;
   - `check_deps`, `check_flags`, `symbols scan`, `det_math`, unit/contract, `.mtlvl`/`rr_ref`/
     llvmpipe, ASan+UBSan, size gate.
9. **Что не сравнивается:** время выполнения, такты, адреса, порядок потоков вне тика, пиксели
   GPU-рендера (допуск SSIM), звук, UI-анимации, логи, mtime.
10. **Не-симуляционные подсистемы:** камера, UI, звук, рендер читают снапшоты и не могут влиять на
    тик (проверяется контрактными тестами: `cp_state_hash` до/после `rr_render_frame`/`ui_render`/
    `as_render` совпадает).

---

## 8. SITL: сводка интеграции Betaflight (Agent 02)

### 8.1 Версия и патч-сет

`third_party/betaflight` = tag `4.5.1`; патчи `0001..0008` применяются к копии `build/bf-src`:
время (`micros64`/`millis` от тика, `simRate`), квант планировщика (без busy-wait; tie-break по
task id), `target.h` (включение виртуальных драйверов), motor/DShot (связь с `fc_vspi`),
EEPROM/reboot (soft reboot → `fc_reset`), сборка (флаги, линковка). Патч-сет версионируется и
проверяется `git apply --check` при обновлении.

### 8.2 Виртуальная периферия

| Устройство | Шина | Модель | Зачем |
|---|---|---|---|
| ICM-42688P | vSPI | регистры, FIFO, AAF | основной гиро/аксель; 8 кГц |
| BMI270 | vSPI | регистры, 328-Б конфиг | альтернативный датчик; макс. 3.2 кГц |
| MAX7456 | vSPI | VRAM 30×16, NVM-шрифт, OSDM/DMM | реальный OSD-буфер и шрифт |
| W25Q128 | vSPI | 16 МБ flash | Blackbox `.bbl` |
| UART/CRSF | vUART | кадры 0x16, CRC8 DVB-S2 | RC-линк как в реальности (опционально; основной путь — `fc_set_rc`) |
| ADC | — | counts → В/А | vbat/current |
| Motor/DShot | — | decode/encode + eRPM | RPM-фильтр и bidir телеметрия |

### 8.3 Обязательные e2e-проверки

- Betaflight Configurator 10.x подключается к симулятору (TCP/COM/JS), читает `diff all`, меняет
  PID/рейты, `save` → `fc_reset` → изменённое поведение в следующем реплее.
- Blackbox: полёт 30 с → выгрузка `.bbl` → открывается в Betaflight Blackbox Explorer, видны
  гиро, сетпоинты, моторы, eRPM, vbat.
- OSD: буфер `fc_osd_frame` совпадает с эталонным кадром Betaflight (таймер, вольтаж, RSSI/LQ,
  искусственный горизонт, OSD-меню по стикам).
- Отключение IMU-шума/вибраций меняет поведение PID (доказательство, что шум доходит до
  фильтров); спектральный тест notch/RPM-фильтра ≥ 15 дБ подавления гармоник.

---

## 9. Уровни, форматы и контент-пайплайн

### 9.1 Схема уровня (`05_graphics_levels/level_schema.json`, Draft 2020-12)

- `format_version: "1.0"`, `additionalProperties: false`, метры, Y-up, −Z forward.
- Разделы: `meta`, `world` (bounds, sky, fog, ambient, wind_volumes), `static_geometry`,
  `props[]`, `gates[]` (тип race/freestyle, проём, orientation, pass direction, checkpoint index),
  `checkpoints[]`, `spawn_points[]`, `triggers[]`, `colliders[]` (convex/trimesh/box),
  `audio_emitters[]`, `race` (laps, time limits, class), `nav`, `editor_hints`.
- Правила ворот: `pass_direction == R·(0,0,−1)` (dot ≥ 0.999); проём ≥ 0.60 м; клиренс
  `min(w,h)/2 − 0.16 ≥ 0.10 м`; коридор `r × (approach+exit)` без коллайдеров; дистанция 8–120 м;
  поворот ≤ 90°; видимость ≥ 24 px при HFOV 120°; углы в safe area на 3 точках подхода; зачёт
  только при `dot(v, pass_dir) > 0.5 м/с` и `index == next_cp`.
- Эталонный пример: `example_level.json` — «Ridge Loop»: 6 ворот, 6 чекпоинтов, 353.4 м круга,
  10 коллайдеров, 10 триггеров.

### 9.2 Бинарный формат `.mtlvl` v1 (`05_graphics_levels/binary_format_mtlvl.md`)

Заголовок 128 Б (magic `MTLVL`, version 1, `content_hash`, `source_hash`, `uuid`, `header_hash`),
таблица секций 32 Б × ≤32 (используется 24 тега: INFO, STRT, MATL, MESI/MESD, TEXI/TEXD,
LMPI/LMPD, SURF, BSPL, LEAF, PVSD, GRID, PROP, OCTR, GATE, CKPT, SPWN, TRIG, COLL, CBVH, AUDI,
NAVG), little-endian, выравнивание 16 Б, 3 xxHash64 (заголовок, контент, файл). WASM-загрузка:
`fetch → ArrayBuffer → rr_level_load(ptr, size)`; неизвестные теги игнорируются, неизвестная
версия — отказ. Компилятор детерминирован: два прогона → байт-идентичный файл.

### 9.3 `mtool` (Agent 09) и валидатор (Agent 05)

- **CLI** (Python 3.11+, stdlib + numpy 2.1.x, `requirements.lock`): `validate`, `gen-level`,
  `gen-mesh`, `gen-texture`, `bake-lightmaps`, `bake-level`, `preview`, `registry`, `diff`.
  Коды возврата: 0 — ok, 1 — validation failed, 2 — budget exceeded, 3 — io, 4 — internal.
- **Валидатор**: JSON Schema + 43 проверки (V-01…V-12, V-20…V-41, G1…G9): свип-коридор ворот,
  достижимость чекпоинтов, дыры в полу, замкнутость и пересечения коллайдеров, бюджеты,
  детерминизм (`content_hash` двух прогонов); отчёт JSON
  `{code, severity, path, message, measured, limit, category, unit, fix_hint}`; превышение бюджета
  → `RR_ERR_BUDGET`, `.mtlvl` не пишется.
- **Генераторы мешей**: ворота `square/hex/hoop/arch` (78–142 tris L0), флаги, столбы, контейнеры,
  рампы, деревья/кусты, heightmap-террейн 96×96 (18 432 tris), здания-киты; LOD 0/1/2 (QEM);
  `.mtmesh` (32-Б вершина) + JSON-манифест; UV1-чарты с гранично-ориентированной упаковкой.
- **Генераторы текстур**: 256²/512² (brick, concrete, metal, grass, ground/asphalt, wood,
  flag_cloth, markings, detail, atlas); toroidal noise, квантование RGB565/палитра + Bayer 4×4,
  мипы, детерминированный DXT1-энкодер (CI-порог PSNR ≥ 30 дБ); PNG + `.mttex`.
- **Lightmap-бейкер** `mtbake` (C11, пул потоков): BVH, прямые тени, 1 bounce, AO, dilate 2,
  упаковка в 512² RGB565; 18.29 млн лучей × 0.65 мкс ≈ 12.4 с на ядре (~3.8 с на 4 ядрах);
  результат байт-идентичен при `--jobs 1/2/4/8` и на разных платформах.
- **Registry**: `registry update/verify --lock`, хеши ассетов; ручные правки бинарей запрещены
  (`--check-source`, `diff`).

### 9.4 Пайплайн ИИ-агента-дизайнера

`spec → gen-level / gen-mesh / gen-texture → validate (0 ошибок) → правки по fix_hint → preview
PNG (rr_ref) → bake-level --check-determinism → registry update/verify → commit`.
Шаблоны уровней: `race_ring`, `bando`, `freestyle_spot`. Полный рецепт и промпт-шаблон —
`09_ai_tooling/ai_agent_workflow.md`.

---

## 10. Производительность и бюджеты

### 10.1 Тик симуляции (x86 2.4 ГГц, один поток)

| Компонент | High (8 кГц) | Medium (4 кГц) | Low (2 кГц) | Бюджет/тик |
|---|---|---|---|---|
| core_body + core_physics | 0.95 мкс (worst 2.27) | 0.5–1.1 | 0.25–0.6 | 25 мкс |
| core_powertrain | 0.6–0.9 мкс | 0.3–0.5 | 0.15–0.25 | 10 мкс |
| fc_sitl | 15–27 мкс | 6–11 мкс | 3–6 мкс | 60 мкс |
| **Итого шаг** | **~17–30 мкс из 125 мкс (14–24 %)** | **~7–13 из 250 (3–5 %)** | **~3.5–7 из 500 (<1.5 %)** | — |
| WASM (×3–5) | 44–134 мкс — **не реального времени** | 19–57 мкс | 10–30 мкс | — |

Вывод: на 2-ядерном офисе работает Medium/Low; High — для десктопа; на WASM автовыбор Low/Medium.
Суммарный бюджет тика на слабом CPU ≤ 10 % одного ядра.

### 10.2 Кадр рендера (1280×720, 60 FPS, GeForce 8600 GT)

| Статья | Бюджет |
|---|---|
| Симуляция + логика (60 Гц) | 0.3 мс |
| Рендер: CPU (draw, culling, батчи) | ≤ 3.0 мс |
| Рендер: GPU | ≤ 11.0 мс (оценка 9.4–11.6) |
| Аудио (отдельный поток) | 0.4 мс |
| **Итого в 16.67 мс** | **15.2 мс, запас 1.4 мс** |

| Сцена | Draw calls | Треугольники/кадр | VRAM | GPU (оценка) |
|---|---|---|---|---|
| A. Бандо (BSP, интерьер+двор) | 161 | 128k | 58.7 МБ | 9.4 мс |
| B. Гоночная трасса (grid, 6 ворот) | 131 | 92k | 42.5 МБ | 10.0 мс |
| C. Фристайл-спот (grid, плотные пропы) | 193 | 142k | 77.5 МБ | 11.6 мс (вне бюджета 11.0 — осознанно: не гонка; меры: LOD-bias, лимит пропов) |

Лимиты C3: ≤250 draw calls, ≤150k tris/кадр, ≤400k tris/уровень, ≤64 МБ текстур, ≤24 МБ
геометрии, ≤8 страниц 512² lightmap, overdraw ≤2.5×. Профили: Low (720p, без постэффектов, LOD
раньше), Medium (720p + линза + OSD + лёгкий грейд), High (SSAA 1.25× → 1600×900, всё). Web —
бюджет проверяется по CPU и draw calls; GPU-таймеры недоступны.

### 10.3 Web/WASM

`MIN_WEBGL_VERSION=1`, `MAX_WEBGL_VERSION=2` (один контент; WebGL2 — путь улучшения). Сборка:
`-O2`, без LTO, `-sPTHREADS=0`, `INITIAL_MEMORY=64 MiB`, `MAXIMUM_MEMORY=256 MiB`,
`ALLOW_MEMORY_GROWTH=1`, `STACK_SIZE=1 MiB`, `MALLOC=emmalloc`, `FILESYSTEM=0` для web-приложения,
уровни — `fetch → HEAPU8 → _mt_level_submit` (без ASYNCIFY). WASM-бандл ≈ 4.7 МБ; память W25Q128
в web — 8 МБ. Ограничения WebGL1: 8 attributes, 8 varyings, 16 fragment uniform vectors — бюджет
шейдеров по минимуму (≤5 varyings, ≤9 vec4).

---

## 11. Размер дистрибутива (<100 МБ)

| Компонент | Desktop | Web |
|---|---:|---:|
| Бинарь/исполняемые + SDL3 + glad | ~5.5 МБ | — |
| WASM-бандл (.wasm + .js + HTML) | — | ~4.7 МБ |
| Betaflight SITL (код) | ~1–2 МБ | входит в WASM |
| Текстуры (DXT1/DXT5, атласы) | ~20–30 МБ | ETC1/RGBA4444 — ~15–20 МБ |
| Lightmaps (RGB565, ≤8×512² на уровень) | ~4–12 МБ | то же |
| Геометрия (3–5 уровней) | ~10–20 МБ | то же |
| Шрифты, UI-атласы, звук (0 сэмплов) | ~0.2 МБ | ~0.2 МБ |
| **Итого бюджет (оценка Agent 01)** | **55.8 МБ** | **45.0 МБ** |

Универсальный пакет (desktop + web) — 69.8 МБ. Гейт: staging-каталог `cmake --install` без
debug-символов; `scripts/size_report.py`; порог 100 МиБ = 104 857 600 Б + подбюджеты категорий.

---

## 12. План разработки MVP

### 12.1 Объём MVP («v0.1»)

Один 5" freestyle-дрон (пресет 6S 1300 LiPo, 2306 1750KV, проп 5146/51466) на двух уровнях:
гоночная трасса (`race_ring`) и фристайл/бандо-спот (`bando`). Полный цикл: меню → выбор уровня →
гараж → полёт с Betaflight SITL (OSD, Blackbox, Configurator) → пост-полётная статистика.
Платформы: Windows x86_64 (clang-cl), Linux x86_64, Linux ARM64 (CI через QEMU), Web (Chrome/Edge,
WebGL1). Инструменты: `mtool` (validate/gen-texture/gen-mesh/bake-level), `mt_sim --headless`.
**Вне MVP:** HD OSD (53×20 только safe area), мультиплеер, AI-гонщики, редактор уровней с GUI,
turtle mode UI, кастомные уровни сверх двух, мобильные платформы, апгрейд Betaflight на 2026.12.x.

### 12.2 Этапы

| Этап | Содержание | Агент-дни | Критерий выхода |
|---|---|---:|---|
| **0. Фундамент** | Репо, `include/mt_api` v1.0 (слияние заголовков 02–07), CMakePresets, `mt_deterministic`, `check_deps/check_symbols/check_flags`, стабы, `det_math` + golden-векторы, `.mtreplay` v2, `mt_sim --headless`, CI-скелет | 4–5 | `mmake build` на 4 целях; `free_fall` реплей даёт одинаковый хеш на Windows/Linux/WASM; include-граф без циклов |
| **1. Ядро симуляции** | `core_math`, `core_powertrain`, `core_body`, `core_physics`; unit + физические эталоны (hover, падение, маятник, терминальная скорость); stub-FC | 12–16 | 5 реплеев проходят `determinism_gate` на 4 платформах; 0.95–2.27 мкс/тик; NaN-тест |
| **2. FC SITL** | submodule 4.5.1 + патч-сет, host-HAL, vSPI + ICM-42688P/BMI270/MAX7456/W25Q128, MSP/CLI, Blackbox, OSD-буфер, IMU-шум/вибрации; **спайк WASM (2 дня, первый приоритет этапа)**; e2e Configurator/BB Explorer | 10–14 | `fc_step` 8 кГц; hover-реплей 60 с детерминирован; Configurator подключается и читает `diff all`; `.bbl` открывается; спектральный тест notch ≥ 15 дБ |
| **3. Рендер и уровни** | `render_retro` (GL 2.1), генератор шейдеров (120/ES 100), загрузчик `.mtlvl`, компилятор уровней, lightmap-путь, `rr_ref`, уровень `race_ring`, замер на 8600 GT | 14–18 | Кадр ≤250 draw calls, ≤150k tris; 60 FPS на 8600 GT/целевой машине; `rr_ref` SSIM ≥0.98; llvmpipe smoke |
| **4. Камера, OSD, UI, ввод, звук** | 2 прохода постобработки, аналоговый канал, OSD-композит (2 режима), ui_layer (меню/выбор/гараж/настройки/пауза/результаты), HID (HIDAPI + профиль ELRS + калибровка), `audio_synth` | 10–14 | Полный сценарий «меню → гараж → полёт → результаты» на Windows; задержка ввода ≤4 мс; звук <3.5 % CPU |
| **5. WASM и контент** | WebGL1-сборка, WebHID/Gamepad, fetch-загрузка `.mtlvl`, `mtool` (`validate`, `gen-*`, `bake-level`, `registry`), второй уровень `bando`, генераторы мешей/текстур, `mtbake` | 8–10 | Web-сборка проходит сценарий полёта в Chrome; `determinism_gate` на WASM; `mtool validate` 0 ошибок; пакет <100 МБ |
| **6. Стабилизация и релиз** | Профили High/Medium/Low + автовыбор, soak-тесты (1 ч), ASan/UBSan, лицензии (`LICENSES/`, `SOURCE_OFFER.md`), упаковка, документация, tag `v0.1` | 6–8 | Все DoD; CI зелёный; пакет <100 МБ; юридический review GPL; reproducible build |
| **Итого** | | **64–85** (плановая оценка 70–80) | 6–8 агентов → 3–5 календарных недель |

### 12.3 Критический путь

```
Stage 0 (mt_api, det_math, replay) ──► Stage 1 (core_physics) ──► Stage 2 (fc_sitl) ──► Stage 4 (интеграция) ──► Stage 6
        └──► Stage 3 (render_retro + level) параллельно ──► Stage 5 (WASM/контент) ─────────────┘
```

Ранние спайки (до/в начале Stage 1–2): **SPIKE-W1** — сборка Betaflight SITL под Emscripten без
pthreads (2 дня, Agent 02+08); **SPIKE-G1** — 8600 GT + GL 2.1/FBO на тестовом стенде (1–2 дня);
**SPIKE-W2** — задержка WebHID/аудио в Chrome (1 день, Agent 07). Провал SPIKE-W1 → план Б:
чистый C-harness FC для WASM-сборки с ограниченным набором (без Betaflight) и Betaflight-сборка
только для десктопа (фиксируется ADR, C10 для web деградирует — согласовать с заказчиком).

### 12.4 Definition of Done модуля (обязательно)

1. Публичный заголовок в `include/mt_api/` (полный: `struct_size`, ownership, thread, `det`).
2. Реализация в `src/<module>/`, только разрешённые зависимости (`check_deps.py`).
3. Unit + контрактный + (для sim-модулей) тест детерминизма.
4. Сборка на всех 4 целях, `-Wall -Wextra -Werror`, clang-format (LLVM, 100 колонок).
5. Нет `malloc/free` в тике; нет `time/rand/getenv` в core; нет libm/FMA/double в hot path.
6. Бюджет производительности измерен и записан в `docs/perf/<module>.md`.
7. Нет утечек под ASan; нет гонок под TSan (потоковые модули).
8. Обновлены `docs/handoff/<module>.md`, CHANGELOG, при новом third-party — `LICENSES/`.
9. Ревью: 1 агент-ревьюер + архитектор (человек или агент-оркестратор), CI зелёный.

---

## 13. Организация параллельной работы ИИ-агентов

### 13.1 Роли и владение

| Роль | Зона | Папки (CODEOWNERS) |
|---|---|---|
| Оркестратор / Архитектор | `mt_api`, ADR, слияние, разрешение конфликтов | `include/mt_api/`, `docs/adr/` |
| Dev-A: Math & Physics | `core_math`, `core_body`, `core_physics` | `src/core/math/`, `src/core/body/`, `src/core/physics/`, `tests/core_body/` |
| Dev-B: Powertrain | `core_powertrain` | `src/core/powertrain/`, `presets/{motor,prop,battery}/` |
| Dev-C: FC SITL | `fc_sitl`, патч-сет | `src/fc_sitl/`, `third_party/betaflight/patches/` |
| Dev-D: Render | `render_retro`, шейдеры, загрузчик `.mtlvl` | `src/render/`, `shaders/` |
| Dev-E: Camera/UI | `camera`, `ui_layer` | `src/ui/`, `assets/ui/` |
| Dev-F: HID/Audio | `platform_hid`, `audio_synth` | `src/platform/hid/`, `src/audio/` |
| Dev-G: Build/QA | CMake, CI, headless, тесты детерминизма | `cmake/`, `ci/`, `scripts/`, `tests/determinism/` |
| Dev-H: Content Tooling | `mtool`, генераторы, `mtbake`, уровни | `tools/`, `levels/`, `09_ai_tooling/` |
| Dev-I: Integration | `mt_app`, стабы, smoke-сценарий | `src/app/`, `src/stubs/` |
| QA-агент | Независимая проверка, e2e, перф, ревью | `tests/e2e/`, `docs/qa/` |

### 13.2 Контракт как код

- `include/mt_api/*.h` — заморожен как `v1.0`. Ни один агент-разработчик **не редактирует** чужие
  заголовки и `mt_api` вообще. Нужно изменение → агент пишет `docs/adr/ADR-NNN-<slug>.md`
  (контекст, предлагаемое изменение, влияние, миграция) + PR с заголовком, тестом и CHANGELOG;
  решение принимает оркестратор; после мержа версия `MT_API_VERSION` инкрементируется.
- Правила совместимости: только append-only поля + `struct_size`; удаление/переименование — только
  major-версия.
- Стабы (`src/stubs/`) реализуют каждый заголовок детерминированно (физика — свободное падение,
  FC — нулевой газ, рендер — clear screen, звук — тишина, HID — виртуальный стик). Благодаря
  стабам `mt_app` и контрактные тесты работают с первого дня; реальная реализация заменяет стаб
  без изменения вызовов.

### 13.3 Рабочий цикл агента-разработчика

1. **Вход:** задача с одной целью + версия контракта + ссылки на отчёт/разделы + бюджет +
   критерии приёмки. Шаблон промпта — §13.5.
2. **Ветка:** `feat/<module>/<short-slug>` от `main`; PR ≤ 400 изменённых строк (крупные задачи
   дробятся оркестратором).
3. **Локальные проверки:** `mmake build --preset <p>`, `mmake test --preset <p>`,
   `mmake contract-check`, для sim-модулей — `mmake determinism --replay tests/replays/<name>`.
4. **PR:** описание (что/зачем, файлы, тесты, замеры, отклонения), CI-гейты, ревью (агент-ревьюер
   из другой зоны + оркестратор). Merge queue; запрещено мержить при красном CI.
5. **Handoff:** обновить `docs/handoff/<module>.md`: что готово, что нет, известные ограничения,
   следующий шаг, открытые вопросы. Без этого задача не считается завершённой.
6. **Блокировки:** если нужен чужой API — не править чужой код, а оформить ADR-запрос; до
   решения — работать через стаб/локальный шим в своей папке (не коммитить шим в `mt_api`).

### 13.4 Порядок интеграции и конфликты

- **Волна 1 (Stage 0–1):** G (сборка/CI), A (math/body), B (powertrain), I (app/stubs) — независимы.
  Точки стыка: `pt_in/pt_out` (A↔B), `cp_state` (A↔I) — фиксируются в `mt_api` до старта.
- **Волна 2 (Stage 2–3):** C (fc_sitl), D (render), H (mtool/уровни) — параллельно с волной 1.
  Точка стыка C↔I: `fc_sensor_adapter` + golden-тест IMU-01; D↔H: `level_schema.json` + `.mtlvl`
  (H не меняет формат без ADR D).
- **Волна 3 (Stage 4–6):** E (camera/UI), F (HID/audio), I (интеграция), QA — сходятся в `mt_app`.
- **Ежедневный smoke:** `mmake smoke` (реплей 10 с + хеш + `rr_ref` кадр). **Еженедельный тег**
  `integration/rNN`; расхождение хешей блокирует мерж волны.
- **Разрешение конфликтов:** архитектурный вопрос → оркестратор → ADR (фиксируется в §2/новом
  ADR). Технические споры «как лучше» решает владелец модуля в пределах своего контракта;
  межмодульные — оркестратор. Приоритет: `CONSTRAINTS` > `00_MASTER_ARCHITECTURE` > `mt_api` >
  ADR > отчёт модуля.

### 13.5 Шаблон промпта для агента-разработчика

```
Роль: Module Owner <module> (зона: <paths>).
Прочитай: research/CONSTRAINTS.md; include/mt_api/<module>.h (v1.0, ЗАМОРОЖЕН);
research/<отчёт>/report.md §<N>; docs/handoff/<module>.md; docs/perf/<module>.md.
Задача (одна цель): <...>.
Ограничения: не менять include/mt_api/* и чужие src/; бюджет <N> мкс/тик; 0 аллокаций в тике;
детерминизм R1–R15 + M8; флаги mt_deterministic; стиль C17, clang-format.
Приёмка: <тесты>; mmake build/test --preset <p>; mmake contract-check;
mmake determinism --replay <r> (для sim-модулей).
Не делай: <явные запреты — рефакторинг чужого, новые зависимости без ADR, ручные бинари>.
Верни: список файлов, вывод тестов, замеры, отклонения/открытые вопросы, следующий шаг.
```

### 13.6 Метрики потока

- Время до первого зелёного PR — ≤ 1 день; доля задач без ADR-запроса — ≥ 90 %.
- CI-гейты: 100 % merge только при зелёных `check_deps/check_flags/symbols/contract/determinism`.
- Покрытие sim-модулей ≥ 70 % строк; каждый контрактный тест — на стаб и на реализацию.
- Ноль изменений `mt_api` после freeze без ADR; ноль `malloc` в тике; ноль libm/FMA (скан).

---

## 14. Тестовая стратегия (сводка Agent 08)

| Уровень | Что | Где | Блокирует merge |
|---|---|---|---|
| Unit | функции, граничные случаи, численные тесты | `tests/unit/` | да |
| Contract | каждый `mt_api`-заголовок на стабе и реализации | `tests/contract/` | да |
| det_math golden | 18 хешей, 4 платформы (MSVC — только здесь) | `tests/det_math/` | да |
| Determinism | 5 реплеев × 4 платформы, побитово; bisect | `tests/determinism/`, `scripts/bisect_replay.py` | да |
| Level | `mtool validate` (43 проверки), компилятор два прогона → `cmp` | `tests/levels/` | да |
| Render-ref | `rr_ref` (fixed point, 9 golden-кадров 640×360, SSIM ≥ 0.98) | `tests/render_ref/` | да |
| Render smoke | llvmpipe 1 кадр (SSIM ≥ 0.90), nightly Playwright WebGL1 (SSIM ≥ 0.95) | `tests/e2e/` | nightly |
| Symbols/flags | `nm -u`, `objdump`, `wasm-objdump`, `compile_commands.json` | `scripts/` | да |
| Sanitizers | ASan+UBSan (Linux), TSan — ночной (потоки HID/аудио) | CI | да (ASan) |
| E2E | Configurator 10.x (TCP/COM/JS), Blackbox Explorer, сценарий полёта | `tests/e2e/` | nightly + релиз |
| Soak/fuzz | 100k тиков без NaN, fuzz JSON уровней | `tests/fuzz/` | nightly |
| Size | staging + `size_report.py` < 100 МиБ | `scripts/` | да |

---

## 15. Риски верхнего уровня

| # | Риск | Вероятность | Влияние | Смягчение |
|---|---|---|---|---|
| R-01 | Betaflight SITL не собирается/не детерминирован под WASM | Высокая | Высокое | SPIKE-W1 в первые дни Stage 2; хост-HAL без pthread; fallback: десктоп-only Betaflight + упрощённый FC для web (ADR, согласование) |
| R-02 | Нет физического 8600 GT/драйвер для замеров GL 2.1/FBO | Средняя | Высокое | Стенд с 8600 GT, фиксация версии драйвера; llvmpipe для корректности; бюджетная модель G84; профиль Low |
| R-03 | GPL-3.0 (Betaflight in-process) | Определённая | Среднее | Принять GPL для продукта; `LICENSES/`, `SOURCE_OFFER.md`; юридический review до релиза |
| R-04 | FP-расхождения (FMA, libm, денормали, NaN-биты, планировщик) | Средняя | Высокое | R1–R15 + M8, `det_math`, `check_flags`, `check_symbols`, 4-платформенный гейт, bisect |
| R-05 | Слабый офисный CPU не тянет 8k/8k + 8k | Средняя | Среднее | Профили Medium/Low, автовыбор, бюджет ≤10 % ядра; DShot600 на High |
| R-06 | Web: нет потоков → задержка аудио/HID, WebHID только Chromium | Высокая | Среднее | JS-кольцо для аудио; Gamepad API fallback; явный UI-выбор устройства; задокументировать отличия от C7 |
| R-07 | Производительность рендера на 8600 GT (сцена C — 11.6 мс) | Средняя | Среднее | LOD-bias, лимит пропов, ≥180 draw calls без VAO, профиль Medium |
| R-08 | Сроки/объём (70–80 агент-дней) | Средняя | Среднее | Явные cut-lines (HD OSD, мультиплеер, AI-гонщики, >2 уровней — вне MVP); волны и ежедневный smoke |
| R-09 | Размер пакета >100 МБ | Низкая | Среднее | Бюджеты категорий, DXT1/палитры, генерация ассетов, size gate в CI |
| R-10 | Дрейф детерминизма контент-тулинга (Python/numpy) | Средняя | Среднее | `requirements.lock`, запрет BLAS, `mtmath`, C-бинарники для бейка, тест-векторы `source_hash` |
| R-11 | Совместимость Configurator/BB Explorer | Средняя | Среднее | E2E с зафиксированными версиями (Configurator 10.x, BB Explorer), скриншот-тесты OSD |
| R-12 | Лицензия шрифта `.mcm` в Betaflight | Средняя | Низкое | Проверить лицензию шрифта MAX7456 в upstream; при необходимости — свой шрифт из OFL-источника |
| R-13 | Апгрейд Betaflight на 2026.12.x | Средняя | Низкое | Пин 4.5.1; upgrade-тикет после MVP с прогоном golden-реплеев и `git apply --check` патчей |
| R-14 | Юридические/лицензионные требования РФ к ПО/магазину | Низкая | Среднее | Проверить перед публикацией; в MVP — только открытые лицензии |

---

## 16. Открытые вопросы и спайки (до/в начале разработки)

1. **SPIKE-W1 (2 дня, Agent 02+08):** Emscripten-сборка Betaflight SITL без pthreads; если
   невозможно — зафиксировать fallback ADR.
2. **SPIKE-G1 (1–2 дня):** реальный 8600 GT, драйвер, GL 2.1, `EXT_framebuffer_object`,
   наличие VAO-расширения; замер сцены B.
3. **SPIKE-W2 (1 день):** задержка WebHID/Gamepad и аудио в Chrome; решение по AudioWorklet.
4. **Юридический review GPL-3.0** и порядка `SOURCE_OFFER` (до публичного релиза).
5. **Бенч-данные вместо типовых:** R/L/KV моторов, C_T/C_P пропов, OCV/IR ячеек — заменить
   типовые таблицы (Agent 03) измерениями; формат пресетов уже готов.
6. **Версия Betaflight:** оценка объёма ребейза патч-сета на 2026.12.x (после MVP).
7. **Лицензия шрифта `.mcm`** — подтвердить/заменить.
8. **WASM-производительность 60 с реплея** в CI (время прогона) — кэш/сокращённый сценарий.
9. **Память WASM** (64/256 МиБ) под Blackbox 8 МБ и lightmaps — замерить на реальном контенте.

---

## 17. Индекс артефактов исследования

| Папка | Ключевые файлы |
|---|---|
| `research/` | `CONSTRAINTS.md`, `INTERFACES_BASELINE.md`, `00_MASTER_ARCHITECTURE.md`, `README.md` |
| `01_engine_stack/` | `report.md`, `stack_matrix.md`, `repo_layout.md`, `api_contracts.md`, `agent_workflow.md` |
| `02_fc_sitl/` | `report.md`, `mt_api_fc_sitl.h`, `betaflight_integration.md`, `imu_model.md`, `osd_and_msp.md`, `fc_config.schema.json` |
| `03_powertrain_battery/` | `report.md`, `mt_api_core_powertrain.h`, `bluejay_emulation.md`, `motor_prop_model.md`, `battery_model.md`, `tests_plan.md`, `presets/*.json` |
| `04_aerodynamics/` | `report.md`, `det_math.md`, `physics_model.md`, `collision_and_world.md`, `determinism_spec.md`, `mt_api_math.h`, `mt_api_core_body.h`, `test_vectors/`, `verify/` |
| `05_graphics_levels/` | `report.md`, `mt_api_render_retro.h`, `level_schema.json`, `example_level.json`, `binary_format_mtlvl.md`, `perf_budget.md`, `shaders/`, `tools/` |
| `06_camera_ui/` | `report.md`, `report_ui.md`, `mt_api_camera.h`, `mt_api_ui_layer.h`, `camera_shaders.md`, `analog_link.md`, `osd_compositing.md`, `ui_screens.md`, `garage_model.md`, `ui_assets.md`, `drone_preset.schema.json` |
| `07_hid_audio/` | `report.md`, `mt_api_platform_hid.h`, `mt_api_audio_synth.h`, `hid_design.md`, `audio_design.md`, `presets/input_profile_elrs.json` |
| `08_build_qa/` | `report.md`, `determinism_qa.md`, `tests_strategy.md`, `CMakePresets.json`, `CMakeLists-example/`, `cmake/toolchains/`, `ci/`, `ci_pipeline.yml`, `scripts/` |
| `09_ai_tooling/` | `report.md`, `tool_specs.md`, `procedural_meshes.md`, `procedural_textures.md`, `lightmap_baker.md`, `ai_agent_workflow.md`, `examples/` |

**Следующий шаг (Stage 0):** слить заголовки агентов в `include/mt_api/` (с учётом ADR-04, ADR-05,
ADR-06), создать репозиторий по §4.1, включить `CMakePresets.json` и `ci_pipeline.yml`, заменить
`*_replay`-заглушки на `mt_sim --headless`, запустить SPIKE-W1/G1.
