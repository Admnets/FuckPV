# perf: mt_app — полный кадр, UI/HID и CPU-цепочка (T-076)

**Стенд:** Windows x64, Intel Core i5-7500 (как в T-075), GPU **NVIDIA GeForce
GTX 1050 Ti**, драйвер NVIDIA 581.57, GL 4.6.0 Compatibility / GLSL 4.60,
GCC 16.2.0 (MinGW w64), Release/Ninja, SDL3 3.4.22 (static `libSDL3.a`),
сборка `C:\Temp\fpv-t076-build` вне репозитория.

## 1. Stage 4: сценарий + UI/OSD/ассеты (T-076)

**Методика:** `mt_app --scenario stage4 --frames 600 --width W --height H
--vsync 0 --no-save` (140 кадров сценария: MAIN → LEVELS → пресет → FLIGHT →
PAUSE → модалка → MAIN; далее MAIN), пресеты/уровень по умолчанию, UI-ассеты
загружены, HID synthetic, OSD-контракт T-078. `frame_ms` — среднее по
интервалам между кадрами, включая `ui_build`/`ui_emit`, тик 8 кГц, камеру,
`video_link` и `rr_render_frame` (как в T-075, без `glFinish`).

| Разрешение | Прогоны (fps / ms) | Медиана |
|---|---:|---:|
| 1280×720 | 832.1 / 1.202; 861.8 / 1.160; 841.1 / 1.189 | **841 fps / 1.189 ms** |
| 640×360 | 872.3 / 1.146; 830.7 / 1.204 | **~850 fps / 1.18 ms** |

- С UI/HID-сценарием цикл на 1280×720 идёт ~1,16–1,20 мс (≈840 FPS), т.е.
  запас к бюджету 60 FPS (16,67 мс) >13×; по сравнению с T-075 (0,45–0,53 мс
  без UI) добавка ~0,6–0,7 мс/кадр — это `ui_build/ui_emit`, обработка UI-команд
  в `RR_PASS_UI`, HID-тик и загрузка/рисование UI-страйков.
- Кадр FLIGHT 1280×720 (кадр 80): `draw_calls=102`, `triangles=5422`,
  `rr_stats.vram_kb=9000` (базовый RT); UI за кадр: `ui_cmds=92`,
  `ui_quads=74`, `ui_texts=18`, `ui_text_bytes=314`, `ui_dropped=0`,
  `ui_overflows=0`.
- VRAM ассетов UI: `asset_vram=12 009 472` Б (≈11,45 МиБ) — RGBA8-конверсия
  9 R8-страйков шрифта + `ui_panels.rgba` (128×32) + `ui_icons.rgba` (128×128);
  на диске R8/RGBA4444 компактнее. С учётом RT (9000 КБ) и ленивого postB
  (4 Б/пиксель, ≈3,5 МиБ на 720p) суммарно ≈24 МиБ — бюджет ≤64 МБ текстур
  соблюдён. `headless`/virtual-only: `gl_assets=0`, `asset_vram=0`.
- `vsync=1` не перемерялся отдельно в T-076; pacing окна обеспечивается тем же
  `SDL_GL_SetSwapInterval(1)` (T-075: ~60,5 FPS на 1280×720).
- Headless Stage 4: `mt_app --headless --scenario stage4 --frames 600
  --width 1280 --height 720 --no-save` — 600 кадров (≈80 000 тиков + UI/HID)
  за ~912 мс процесса (≈1,5 мс/кадр с учётом запуска/загрузки; в T-075 без
  UI/HID было 418 мс за 600 кадров ≈0,70 мс/кадр). В headless нет GL-рендера
  UI, но `ui_build/ui_emit`, сценарий, HID и OSD-контракт выполняются.
- Аллокаций в горячем пути нет: UI-ассеты загружаются один раз, `ui_build/
  ui_emit` работают в арене `ui_layer`, скриншотный PNG-буфер только при
  `--screenshot`.

## 2. T-075 (справочно): полный кадр без UI

**Методика:** `mt_app --frames 600 --width W --height H --vsync 0` (без
сценария/UI; 3 прохода оптика → OSD → VTX → грейд/display).

| Разрешение | Режим | Медиана |
|---|---|---:|
| 640×360 | `--vsync 0`, 600 кадров | **3096.6 fps / 0.323 ms** |
| 1280×720 | `--vsync 0`, 600 кадров | **1977 fps / 0.506 ms** |
| 1920×1080 | `--vsync 0`, 300 кадров | **1137 fps / 0.881 ms** |
| 1280×720 | `--vsync 1`, 120 кадров | **60.5 fps** (pacing дисплея) |
| 640×360 | `--vsync 1`, 60 кадров | **60.3 fps** (pacing дисплея) |

- Без UI: `draw_calls` 26–27, `triangles≈6462`, VRAM RT 2250/9000/20250 КБ
  (640×360/720p/1080p) + postB.
- Headless T-075: 600 кадров — 418,1 мс; 6000 кадров — 4 181,7 мс
  (0,697 мс/кадр), без UI/HID-сценария.

## 3. Тесты/гейты этой машины (T-076)

- Default build (SDL3, `C:\Temp\fpv-t076-build`): `ctest -LE slow -j4` —
  **53/53 PASS** (`mt_app_smoke` 30 проверок, `mt_app_gl_smoke` 19 проверок,
  `mt_app_e2e` 76 проверок; PNG 640×360 = 691 678 Б; `render_golden_test`,
  `render_stress_scene_test`, `render_retro_post_gl_test`, `det_*` без
  изменений).
- Virtual-only (`-DMT_HID_VIRTUAL_ONLY=1`, `C:\Temp\fpv-t076-build-nosdl`):
  `ctest -LE slow -j4` — **52/52 PASS**, `mt_app_gl_smoke` SKIP 77.
- `check_deps.py` OK (14 модулей; WARN по отсутствующим `src/audio` и
  `src/platform/fs` — пропущены); `check_flags.py` OK (30, gcc);
  `check_symbols.py --platform windows` OK (9 библиотек, 62 439 инструкций);
  `check_mojibake.py` OK (633 файла, 128 бинарных пропущено).
- `clang-format` LLVM 19.1.7: новые файлы и добавленные участки — rc=0;
  предсуществующие отклонения `rr_core.c` вне добавленных участков не
  трогались.

## 4. T-086 (2026-12-19, OSD-телеметрия cleanroom + спавн)

- `mt_app --scenario stage4 --frames 600 --width 1280 --height 720 --vsync 0 --no-save`
  (реальный GL, локальная сборка `C:\Temp\fpv-t086-main`): два прогона —
  **769,7 fps / 1,299 ms** и **772,7 fps / 1,294 ms** (в T-076 с пустой OSD-канвой
  было ~841 fps / 1,19 ms; разница — отрисовка ненулевых OSD-глифов и кадр 80/600).
- Headless `--headless --scenario stage4 --frames 600 --width 1280 --height 720
  --no-save` — ~1,0 с процесса (с учётом запуска и загрузки уровня/UI-ассетов).
- Контент OSD: `osd_cells` 45–52 непустых ячейки на кадр (5 строк телеметрии),
  `osd_seq` растёт по мере изменения времени/состояния.
- Тесты/гейты T-086: default SDL3 `ctest -LE slow -j4` **53/53 PASS**
  (`mt_app_smoke` 54, `mt_app_gl_smoke` 27, `mt_app_e2e` 129 на момент T-086
  — после T-088/T-090 актуально 140, `fc_sitl_unit` 346, `ui_layer_unit` 518
  — после T-090 актуально 542); virtual-only **52/52 PASS**
  (`mt_app_gl_smoke` SKIP 77); `check_deps` OK (14), `check_flags` OK (30, обе
  сборки), `check_symbols --platform windows` OK (9 библиотек, 63 228 инструкций),
  `check_mojibake` OK (639 файлов, 128 бинарных); GL-пиксельная проверка OSD:
  1480 точных пикселей `#F2F5FA` в кадре 640×360 (порог теста >100).

## 5. T-090 (2026-12-19, информативно: `stage4-bando` и счётчики)

- **Сценарий `stage4-bando` после T-088/T-090:** дефолт `--frames` увеличен
  90 → 140; клавиши: PAUSE 98–99, выход из модалки 104–111, возврат в MAIN
  114–117 (`g_keys_bando`, `src/app/mt_app.c`). Прежние 90 кадров не доходили
  до паузы/модалки.
- **GL, та же машина (GTX 1050 Ti, GCC 16.2.0 MinGW, Release/Ninja, сборка
  `build-t090-clean`):** `mt_app --scenario stage4-bando --frames 600
  --width 1280 --height 720 --vsync 0 --no-save` — два прогона:
  **743,3 fps / 1,345 ms** и **748,5 fps / 1,336 ms**; `draw_calls` 528–533,
  `triangles` 8306–8316, `vram_kb=9000`, `asset_vram=12 009 472` Б,
  `fc_armed=1`, `osd_cells=46`, `nan=0`. Запас к бюджету 60 FPS (>16,6 мс)
  более 12×.
- **Headless:** `mt_app --headless --scenario stage4-bando --frames 600
  --width 1280 --height 720 --no-save` — ~1,11 с процесса (с учётом
  запуска/загрузки уровня и UI-ассетов), `ticks=74533`.
- **Тесты T-090:** cleanroom `ctest -LE slow -j4` **53/53 PASS**
  (`mt_app_smoke` 54, `mt_app_gl_smoke` 29, `mt_app_e2e` **140**,
  `ui_layer_unit` 542); betaflight clang-cl `ctest -LE "slow|level" -j4`
  **59/59 PASS** (`mt_app_e2e` 140, в headless OSD betaflight: `osd_cells=9`
  в финале кадра 140, порог `5..32`; cleanroom `osd_cells=50..52`, порог
  `>20`). Гейты `check_deps`/`check_mojibake`/`check_flags`/`check_symbols` —
  OK на обеих сборках.

## 6. T-093 (2026-12-19): периодический фриз 0.5 с каждые 2–3 с (HR-002-2b)

**Корневая причина (инструментально подтверждена).** `ui_update()` каждый кадр
вызывает `ui_hid_name_refresh()` (`src/ui/ui_calib.c`). В ней был таймер
`ctx->hid_name_next_tick = tick + 2u * MT_TICK_HZ` (ровно 2 с) и при каждом
срабатывании — синхронный `hid_enumerate()` в главном потоке. На desktop
`hid_enumerate()` → `hid_refresh_devices()` → `hid__be_enumerate()` →
`SDL_hid_enumerate(0, 0)` + `SDL_GetJoysticks()`, т.е. полное перечисление HID
через SetupAPI с открытием каждого устройства. На стенде (Windows, 9600 GT,
GCC 16.2.0 MinGW, Release/Ninja) пять подряд вызовов `hid_enumerate()` дали
**211.16 / 209.13 / 211.89 / 210.11 / 209.89 мс** (~210 мс каждый); при реальном
пульте и большем числе USB/HID-устройств это те самые ~0.5 с.
`ui_update()` выполняется на всех экранах и в обеих FC-сборках, поэтому фриз
проявлялся «абсолютно везде» и в cleanroom, и в Betaflight; на машине без пульта
(backend `HID_BACKEND_KEYBOARD`) старый код выходил до `hid_enumerate()` — этим
и объясняется, что headless/smoke без контроллера фриз не ловили.

**Фикс.** Имя устройства кешируется на текущее подключение в `ui_ctx`
(`hid_name_resolved`, `hid_name_backend`): `hid_enumerate()` вызывается один раз
при подключении на backend `HIDAPI`/`SDL_JOYSTICK`/`REPLAY`, кеш сбрасывается
только по `HID_EVT_ATTACHED`/`HID_EVT_DETACHED` или смене backend; периодического
таймера нет, кратковременный failsafe (`connected 0→1` без событий) повторного
перечисления не вызывает. `ui_calibration_enter()` больше не сбрасывает таймер.
Публичный контракт `include/mt_api/*` не менялся.

**Замеры до/после (окно 640×360, `--vsync 0 --profile --no-save`, 300 кадров).**
Стенд без пульта, поэтому для воспроизведения пути HIDAPI в диагностической
сборке условие early-return для `HID_BACKEND_KEYBOARD` было временно снято (в
коммит не входит); путь `hid_enumerate()` тот же, что у реального HIDAPI.

| Состояние | Кадров / время | mean_ms | max_ms | stalls_50ms | stalls_100ms | stalls_250ms | Периодические спайки |
|---|---:|---:|---:|---:|---:|---:|---|
| До фикса (enumerate каждые 2 с) | 300 / ~11.25 с | 37.647 | 251.452 | 6 | **6** | 1 | кадры 2 (251.45), 53 (209.46), 108 (208.92), 161 (209.80), 214 (211.87), 271 (213.47) — каждые ~53–55 кадров ≈ 2 с |
| После фикса (тот же принудительный путь) | 300 / ~10.5 с | 35.218 | 254.322 | 2 | **1** | 1 | только первый кадр 2 (254.32) — однократное первичное определение имени при подключении; далее 0 спайков |
| После фикса (обычный режим стенда, keyboard backend) | 300 / ~10.07 с | 33.677 | 87.861 | 2 | **0** | 0 | нет |

- `mt_app --headless --frames 600 --width 640 --height 360 --no-save --profile`:
  `PROFILE frames=600 mean_ms=0.703 max_ms=1.295 stalls_50ms=0 stalls_100ms=0
  stalls_250ms=0`.
- **Регрессия:** `ui_layer_unit` — новый детерминированный тест
  `test_hid_name_not_periodic` (600 кадров ≈ 10 с виртуального времени):
  `hid_enumerate()` вызывается ровно 1 раз на подключение (до фикса было бы 5+),
  failsafe не перечисляет, реальный reconnect — ровно ещё 1 раз; счётчик
  `mt_app_smoke` расширен профилем headless (`stalls_100ms<=1` — фактически 0,
  `stalls_250ms=0`; периодические 200-мс спайки дали бы ~5 и упали бы), всего
  `ui_layer_unit` 545 проверок, `mt_app_smoke` 58.
- **Метрика:** в `mt_app` добавлен CLI-флаг `--profile`: строка
  `mt_app: PROFILE frames=.. mean_ms=.. max_ms=.. stalls_50ms=.. stalls_100ms=..
  stalls_250ms=..` и до 10 строк `PROFILE_STALL` (кадры > 100 мс); работает в
  headless и в окне, поведение без флага не меняется.
- **Проверки T-093:** cleanroom `ctest -LE slow -j4` — **53/53 PASS**
  (`mt_app_smoke` 58, `mt_app_gl_smoke` 29, `mt_app_e2e` 140, `ui_layer_unit`
  545); betaflight clang-cl 19.1.7 `ctest -LE "slow|level" -j4` — **59/59
  PASS** (58/29/140/545); гейты cleanroom/betaflight — OK (`check_deps`,
  `check_mojibake`, `check_flags` 30 gcc / 140 clang-cl, `check_symbols`
  9/63 101 и 10/144 290 инструкций).
- Наблюдение вне T-093: на GeForce 9600 GT кадр меню рисует ~510 draw calls
  (~35–75 мс/кадр), это отдельная производительность рендера UI, не фриз.

## 7. T-096 (2026-12-20): вариант C — постоянный SNR (HR-002-2c, Q3)

- **Стоимость кадра.** В режиме варианта C (`snr_fixed=1`, по умолчанию)
  `vl_eval_link_core()` не передаёт occlusion-колбэк в `mt_link_eval()`:
  `ray_calls=0` на кадр вместо прежних `1+fresnel_samples` (для blocked/clear
  в `race_ring` unit-тест фиксирует 5 вызовов `rr_level_raycast` в физическом
  режиме `snr_fixed=0`). Остальной расчёт `mt_link_eval` (Friis/FSPL, шум)
  выполняется без аллокаций; SNR/поля радиолинка переопределяются
  детерминированно, `analog` при 40 дБ чистый.
- **Headless-замеры (Windows, clang-cl 20.1.8, `windows-headless-nosdl`,
  `build/windows-headless-nosdl`):** `mt_app --headless --scenario stage4
  --frames 600 --width 1280 --height 720 --no-save` — 399 мс процесса;
  `mt_app --headless --scenario snr --frames 100 --no-save` — 152 мс
  (включая запуск/загрузку уровня/UI-ассетов; GL-бенчмарк в T-096 не
  перемерялся — по правилу T-107/T-108 полная SDL-сборка только в CI).
- **Тесты/гейты (тот же стенд; после синхронизации с main/T-094):**
  `video_link_unit` — 285 проверок, `mt_app_smoke` — 63, `mt_app_e2e` — 164
  (включая T-094 `restart`/`COLLIDERS`), `level_colliders_test` — 29; целевой
  `ctest` — 4/4 PASS; `check_deps` OK (14), `check_flags` OK (30, clang-cl),
  `check_symbols --platform windows` OK (8 библиотек, 67 141 инструкция),
  `check_mojibake` OK (653 файла, 128 бинарных). В `mt_app` добавлены поля
  сводки `snr_fixed=`, `snr_set_db=`, `snr_manual=` и лог `SNR_MANUAL`.

## 8. T-117 (2026-12-20): режим окна/внутренний масштаб — локальные замеры

**Стенд:** Windows 10 x64, AMD Ryzen 5 3600, GPU NVIDIA GeForce 9600 GT
(драйвер 21.21.13.4201), рабочий стол 1920×1080, GCC 16.2.0 MinGW,
Release/Ninja, SDL3 3.4.22 (submodule), отдельный build-каталог вне
репозитория, ветка `task/T-117-scale-window-present` (оптимизации T-115/
T-116/T-118 в ней отсутствуют: шейдеры/пост-цепочка как в `main`).
Команда: `mt_app --scenario snr --frames 200 --width 1920 --height 1080
--vsync 0 --no-save --profile --window-mode <m> --internal-scale <s>`
(race_ring, пресет 5", HID synthetic); mean_ms — среднее по 199 интервалам
`PROFILE` (включает стартовые спайки 100–590 мс на прогрев шейдеров),
`fps/frame_ms` — сводка `OK` по 200 кадрам. Логи — в temp, в репозиторий не
входят. Числа: 9600 GT, 1080p.

| Режим | Масштаб | Внутренний RT (расчёт) | mean_ms (PROFILE) | fps (сводка) | VRAM-оценка, КБ |
|---|---:|---|---:|---:|---:|
| window | 100 % | 1920×1080 | 97,796 | 10,17 | 20 250 |
| borderless | 100 % | 1920×1080 | 100,286 | 9,93 | 20 250 |
| fullscreen | 100 % | 1920×1080 | 100,080 | 9,95 | 20 250 |
| window | 25 % | 480×270 | 39,179 / 39,258 (2 прогона) | 25,39 / 25,34 | 1 266 |
| borderless | 25 % | 480×270 | 41,302 / 42,275 / 42,276 (3 прогона) | 24,14 / 23,51 / 23,59 | 1 266 |
| fullscreen | 25 % | 480×270 | 42,080 | 23,62 | 1 266 |
| borderless | 30 % | 576×324 | 43,143 | 23,03 | 1 823 |
| borderless | 40 % | 768×432 | 46,670 | 21,32 | 3 240 |

- Во всех режимах `WINDOW ... requested=1920x1080 drawable=1920x1080`
  (borderless — точный запрошенный drawable), `nan=0`, детерминированные
  `cp_hash=0x653128dd9003d090`/`fc_hash=0x56bfd2c6905885f6` совпадают во
  всех прогонах (режим окна/масштаб не влияет на симуляцию/FC), DC=101,
  треугольников 6 744.
- На 9600 GT 1080p штатный рендер `main` остаётся ~10 FPS (100 %) и ~21–25 FPS
  (25–30 %); 60+ FPS не получено и не заявляется — нужны оптимизации
  T-115/T-116/T-118 и чистый стенд T-122.
- **Present-налог:** в этой ветке borderless/fullscreen на 1080p оказались
  немного медленнее окна (25 %: 42,0–42,3 мс против 39,2 мс; на 100 % разница
  в пределах шума). Дополнительные прогоны: 640×360, 300 кадров, 25 % —
  window 22,163/22,279 мс, borderless 21,666/21,916 мс (borderless быстрее
  на ~0,4–0,5 мс); 320×180, 300 кадров, 25 % — window 13,682/15,242 мс,
  borderless 14,566/15,189 мс (различия в шуме, стартовые спайки ~250–440 мс
  входят в среднее). Уверенного снижения present-налога относительно окна на
  текущем неоптимизированном рендере не зафиксировано; проверка эффекта
  после оптимизаций — T-122 (ожидаемые по T-089 −9…−13 мс на borderless/
  fullscreen относятся к прототипу с оптимизированными шейдерами).
- **Тесты/гейты T-117:** SDL-сборка — `mt_app_smoke` PASS (80),
  `mt_app_gl_smoke` PASS (41), `mt_app_e2e` PASS (175); headless-nosdl —
  `mt_app_smoke` PASS (80), `mt_app_e2e` PASS (175), `mt_app_gl_smoke`
  SKIP 77; `check_deps` OK (14), `check_flags` OK (30, gcc), `check_symbols`
  OK (9 библиотек, 63 368 инструкций), `check_mojibake` OK (659 файлов,
  140 бинарных), `git diff --check` чисто, clang-cl `/Zs /W4 /WX` PASS.



## 9. T-121 (2026-12-21): CPU-стоимость кадра bando (cleanroom и Betaflight)

**Стенд:** Windows 10 x64, AMD Ryzen 5 3600, GPU NVIDIA GeForce 9600 GT (драйвер
21.21.13.4201, GL 3.3.0), clang-cl 20.1.8 + lld-link 20.1.8, Release/Ninja, SDL3 3.4.22;
сборки `C:\Temp\fpv-wt-T121-clean` (cleanroom) и `C:\Temp\fpv-wt-T121-bf` (betaflight,
bf-src 4.5.1 + патчи 0001–0023). Настройки графики по умолчанию (пресет `performance`,
`internal_scale=25`, окно `window`), `--no-save`.

**Команды (каждый пункт — 3 последовательных повтора, ниже медианы):**

```text
mt_app --headless --scenario stage4-bando --frames 600 --width 1280 --height 720 \
       --no-save --profile --profile-cpu
mt_app --scenario stage4-bando --frames 140 --width 1280 --height 720 --vsync 0 \
       --no-save --profile --profile-cpu
mt_app --scenario stage4-bando --frames 140 --width 1920 --height 1080 --vsync 0 \
       --no-save --profile --profile-cpu
```

Новый диагностический флаг `--profile-cpu` (T-121) печатает строку `mt_app: PROFILE_CPU`
со средним CPU-разложением кадра по `mt_app_now_ns()` (QPC): `tick_ms` (сумма
`sim_step_tick`), `hid_ms` (`hid_tick_begin` → `hid_to_rc` → `rc_frame_to_fc`),
`fc_set_rc_ms`, `cp_step_ms`, `sensors_ms` (`mt_sim_fc_fill_sensors`), `fc_step_ms`,
`tick_other_ms`, `pre_ms` (опрос/запросы перед тиками + `app_inject_frame_hid`),
`ui_update_ms`, `ui_build_ms` (`app_build_ui_frame`), `build_frame_ms`, `render_ms`
(`rr_render_frame`), `swap_ms` (`mt_app_gl_swap`), `frame_total_ms` (`app_process_frame`).
Без `--profile-cpu` поведение, вывод и `--profile` не меняются. `frame_total_ms` не
включает `render_ms`/`swap_ms`; `render_ms` в окне — время главного потока внутри
`rr_render_frame` и включает ожидание/блокировку GL-драйвера 9600 GT (GPU-bound), а не
CPU-цепочку физики/FC.

### 9.1 Headless, `stage4-bando`, 600 кадров (медиана 3 повторов, мс/кадр)

| Метрика | cleanroom до | cleanroom после | Betaflight до | Betaflight после |
|---|---:|---:|---:|---:|
| `PROFILE` mean (интервал кадра) | 5,142 | **1,558** | 8,863 | **1,593** |
| `tick_ms` (`sim_step_tick`) | 5,053 | **1,463** | 8,741 | **1,500** |
| `hid_ms` (HID → `rc_frame_to_fc`) | 0,015 | 0,015 | 0,018 | 0,015 |
| `fc_set_rc_ms` | 0,005 | 0,005 | 0,005 | 0,005 |
| `cp_step_ms` | 4,969 | **1,375** | 8,561 | **1,350** |
| `sensors_ms` (`mt_sim_fc_fill_sensors`) | 0,005 | 0,005 | 0,006 | 0,005 |
| `fc_step_ms` | 0,059 | 0,060 | 0,151 | 0,126 |
| `pre_ms` (poll/requests/inject HID) | 0,008 | 0,008 | 0,011 | 0,010 |
| `ui_build_ms` (`ui_build` + `ui_emit`) | 0,076 | 0,080 | 0,095 | 0,076 |
| `frame_total_ms` (`app_process_frame`) | 5,142 | **1,558** | 8,857 | **1,592** |

p95 интервала кадра (`PROFILE`) — cleanroom 5,843 → 1,996 мс; Betaflight 13,113 → 2,083 мс.
В T-121 изменён только `core_body`: OBB-broadphase по консервативному world-AABB
(см. `docs/perf/core_physics.md`); `fc_sitl`, `mt_sim_fc`, `sim_step_tick` и UI не
менялись. В полёте (сценарий `stage4-bando`, 90 кадров, преимущественно полёт, headless):
cleanroom 4,884 → 1,767 мс/кадр (`cp_step` 4,697 → 1,589, `fc_step` 0,051 → 0,049);
Betaflight 5,207 → 2,072 мс/кадр (`cp_step` 4,909 → 1,768, `fc_step` 0,141 → 0,134).
Цель T-121 — CPU-цепочка кадра bando ≤3–4 мс — выполнена с запасом: 1,56–1,59 мс
(весь `app_process_frame` в headless) и 1,77–2,07 мс в полётном участке.

### 9.2 Окно GL, `stage4-bando`, 140 кадров, vsync 0 (медиана 3 повторов)

| Разрешение | Бэкенд | `tick_ms` до → после | `cp_step_ms` до → после | `frame_total_ms` до → после | `PROFILE` mean (GPU-bound), мс до → после |
|---|---|---:|---:|---:|---:|
| 1280×720 | cleanroom | 4,182 → 1,314 | 4,112 → 1,245 | 4,893 → 2,044 | 19,847 → 18,083 |
| 1280×720 | Betaflight | 4,449 → 1,451 | 4,273 → 1,302 | 5,744 → 2,190 | 25,430 → 16,957 |
| 1920×1080 | cleanroom | 4,132 → 1,310 | 4,063 → 1,242 | 4,953 → 2,109 | 29,408 → 29,350 |
| 1920×1080 | Betaflight | 4,408 → 1,429 | 4,233 → 1,289 | 5,316 → 2,229 | 34,366 → 28,571 |

В оконном GL-прогоне `frame_total_ms` включает `pre_ms` (в окне ~0,6–0,7 мс: hot-plug/
события/HID-опрос), `ui_build_ms` (~0,06–0,07 мс) и тики; `render_ms` (14–27 мс) —
ожидание GL-драйвера/GPU на 9600 GT и в цель CPU-цепочки не входит. После оптимизации
CPU-цепочка приложения в полёте/меню — 1,6–2,2 мс/кадр; суммарный кадр 1080p остаётся
GPU/present-bound (см. RESEARCH-09, T-115…T-120/T-122).

### 9.3 Детерминизм и проверки T-121

- Хеши до/после совпадают байт-в-байт: cleanroom headless600 `cp_hash=0x4502bc443fe4444e`,
  `fc_hash=0xf2f0dc5740f0b3a7`; cleanroom GL140 `cp_hash=0xf2c750f5697c5951`,
  `fc_hash=0xa0457522ed44b275`; Betaflight headless600 `cp_hash=0x4cc5fe6c2e203283`,
  `fc_hash=0xf7ef3f549c96ea33`; Betaflight GL140 `cp_hash=0xc41e7e91c678f7e1`,
  `fc_hash=0x2e9d523736a4e57b`.
- `ctest -LE slow -j4` (cleanroom): 59/59 PASS; `ctest -LE "slow|level" -j4`
  (Betaflight): 65/65 PASS (включая `det_hover_fc`, `det_hover_bf`, `core_body_unit`,
  `core_physics_unit`, `core_physics_refs`, `fc_sitl_unit`, `flight_control_e2e`,
  `render_retro_core_unit`, `render_golden_test`, `mt_app_smoke`, `mt_app_gl_smoke`,
  `mt_app_e2e`); `check_deps` OK (14), `check_flags` OK (30 clean / 140 BF),
  `check_symbols` OK (9 библиотек / 74 144 инстр. clean, 10 / 144 847 BF),
  `check_mojibake` OK (673 файла, 140 бинарных), `git diff --check` чисто.

## 10. T-145 (2026-12-22): HID hot-plug в кадре приложения

- `app_hid_hotplug_poll()` уже вызывался раз в кадр (T-101); T-145 добавляет к нему
  только сравнение пути активного устройства и проверку битов событий. При смене
  устройства/порта выполняется однократный `app_hid_calibration_reload()` (чтение
  `settings_calibration.json` v2, разбор JSON и `hid_set_profile`) — вне горячего тика
  8 кГц и только на событие attach/detach/switch, не на каждом кадре.
- `app_hid_refresh_state()` читает `hid__hotplug_status_get()` без аллокаций;
  `app_ui_link_sync()` обновляет два поля `ui_ctx` и плашку UI (0/1 квад + текст).
  `sim_step_tick` в блокировке/сбое HID-тика использует прежний безопасный кадр
  `app_hid_safe_rc` (без новых вычислений/аллокаций).
- Отдельных замеров производительности T-145 не требовалось: headless `mt_app_e2e`
  (включая `hotplug`/`hotplugcal`) проходит за 8.3 с набора; бюджеты FPS/кадра не
  изменились. Реальный hot-plug HIDAPI-пульта в среде без пульта не замерялся.

## 11. T-147 (2026-12-22): фоновый MSP-мост BF Configurator

- Отдельных замеров производительности не требовалось: фоновый сервис (`app_bg_service`) работает
  только когда окно неактивно/свёрнуто или стоит пауза, и заменяет `fc_step` (poll моста +
  `fc_msp_service`, в BF — два прохода `mspSerialProcess` с восстановлением виртуального тика), т.е.
  нагрузка на кадр активного полёта не меняется. `mt_app_e2e` (включая `bf-bridge`, `bf-bridge-bg`,
  `bf-bridge-tabs`, `bf-bridge-save`) проходит за ~35 с в headless-betaflight сборке; бюджеты
  FPS/кадра не затронуты. Замеры реального GUI с SDL не проводились (headless-среда).

## 12. T-148 (2026-12-22): меню без рендера сцены и без полётного тика

- **Что изменилось для цены кадра.** В меню (все экраны кроме `FLIGHT` и модалки) кадр
  больше не проходит оптику/VTX/грейд/OSD и не рисует геометрию уровня: вместо
  `rr_render_frame` вызывается приватный `rr_render_ui_only` (очистка
  default-framebuffer + `RR_PASS_UI`). Это убирает draw calls сцены и world-проходы в
  кадре меню; UI-проход (батчинг T-119) остаётся прежним. CPU-цепочка кадра меню тоже
  меньше: `app_process_frame` не вызывает `sim_step_tick` (8 кГц hid/pc/fc-тики) и не
  строит камеру/`video_link`/OSD; в BF-сборке вместо `fc_step` работает только
  фоновый дренаж MSP (`app_bg_service`). В `FLIGHT` поведение/замеры не менялись.
- **Инструменты замера (headless, cleanroom GCC 16.2.0 MinGW, Release/Ninja):**
  `mt_app: OK` содержит `flight_ticks=/menu_skip_ticks=/hid_ticks=/scene_frames=/
  menu_frames=/frame_scene=`, логи переходов `RENDER_MODE scene=/menu=`, в оконной
  сводке `scene_objects=` (в UI-only кадре 0). Headless-прогоны: `settings` 50 кадров —
  `ticks=0 flight_ticks=0 hid_ticks=0 scene_frames=0 menu_frames=50
  menu_skip_ticks=6666`; `input` кадры 70/80 в паузе — `ticks=5867` без прироста
  (ранее рос на ~1333 тика за 10 кадров), `scene_frames=44` без прироста; после RESUME
  кадр 62 — `scene_frames`/`ticks` растут, `frame_scene=1`. Полные окно/GL-замеры
  FPS/draw calls на стенде с SDL локально не выполнялись (в этой среде нет SDL
  submodule); GL-режим `test_mt_app.py` проверяет `scene_frames=0/scene_objects=0` для
  MAIN и снижение `draw_calls/triangles` паузного кадра против полётного.
- **Бюджеты.** Запас к 60 FPS не уменьшается: меню дешевле по GPU/CPU, полётный кадр
  не менялся; лишних аллокаций/зависимостей нет, `include/mt_api/*` не менялся.

## 13. T-149 (2026-12-22): реальный прогресс загрузки уровня

- Пошаговая загрузка (`read`/`parse`/`upload`/`preset`/`physics`/`rebind`/`ready`)
  разносит прежнюю синхронную работу `scene_load_level_mem`+`scene_rebind` на 7 кадров
  (один этап на кадр, без искусственных sleep/задержек). Загрузочные кадры идут в
  UI-only режиме T-148 (без сцены и полётного тика); суммарная работа та же, лишних
  аллокаций нет (временные буферы/мир освобождаются при ошибке/завершении).
- В headless `upload`-этап пропускается (`skipped=1`, `gl_ready=0`); в GL-сборке он
  включает реальный `rr_upload_level` на новом уровне до освобождения старого.
  UI-кадр загрузки — те же квады/текст (полоса по проценту + строка этапа), без
  дополнительных проходов рендера. Замеры FPS/кадра не требовались: этапы занимают
  единицы кадров один раз при входе в полёт, бюджеты 60 FPS не затронуты.
  `mt_app_e2e` (включая `stage4`/`loading`) PASS; реальный GL-прогон локально не
  выполнялся (нет SDL submodule).
