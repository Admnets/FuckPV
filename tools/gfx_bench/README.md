# Бенчмарк настроек графики FuckPV (T-137, Windows)

Инструмент многократно запускает `mt_app` с компактной матрицей графических
настроек (10 самых важных настроек FPS + 3 предустановленных набора для 13
остальных) и сохраняет машиночитаемые логи сессии для приёмки T-122 и
исследования T-124.

Инструмент работает **строго локально**: только запускает `mt_app.exe` и пишет
файлы. Он не использует интернет, не скачивает данные, не отправляет
телеметрию и не обращается к ИИ-сервисам. Код написан только на stdlib Python
3.11+. В готовый комплект встроен портативный Python runtime, поэтому на
целевом ПК Python устанавливать не нужно.

## Быстрый запуск одним кликом

### Короткий лог (рекомендуется)

1. Запустите **`run_oneclick_short.cmd`** двойным кликом — это short-режим:
   один файл `logs\runs_short.csv` рядом с комплектом (только настройки, FPS и
   4 метрики, без команд/метаданных/timestamp). В конце — путь к файлу и
   пауза (отключается `MT_GFX_BENCH_NO_PAUSE=1`).
2. Для запуска short-режима с параметрами используйте `run_short.cmd`
   (аргументы уходят в `mt_gfx_bench.py --short`), например:

```bat
run_short.cmd --limit 4 --repeats 1 --frames 60
run_short.cmd --out-dir logs\run2
run_short.cmd --dry-run
```

Подробно формат `runs_short.csv` описан в разделе «Short-режим: один файл
runs_short.csv».

### Полный лог сессии

В каталоге комплекта:

1. Запустите **`run_gfx_bench_oneclick.cmd`** двойным кликом.
2. Скрипт использует встроенный `python\python.exe`, запускает бенчмарк с
   параметрами по умолчанию (план `default`, сценарий `stage4-bando`, 140
   кадров, 3 повтора, 1 прогрев, VSync 0), пишет логи в
   `logs\<session-id>\` рядом с комплектом и в конце показывает путь к логам и
   код возврата (сообщения лаунчера — на латинице, чтобы cmd.exe не зависел от
   кодовой страницы; подробная инструкция — этот README). Окно остаётся
   открытым до нажатия клавиши, чтобы результат был виден.
3. Логи для T-122/T-124 — каталог `logs\<session-id>\` (или архив с ним).

Дополнительные параметры можно передать в one-click лаунчер, они уходят в
`mt_gfx_bench.py` (например, для быстрой проверки:
`run_gfx_bench_oneclick.cmd --limit 4 --repeats 1 --frames 60`). Для
автоматического запуска без паузы задайте переменную окружения
`MT_GFX_BENCH_NO_PAUSE=1`.

Для запуска с явными параметрами из командной строки используйте
`run_gfx_bench.cmd` (также предпочитает встроенный `python\python.exe`, затем
системный `python`/`py -3`):

```bat
run_gfx_bench.cmd --list
run_gfx_bench.cmd --dry-run
run_gfx_bench.cmd --plan full --out-dir logs
run_gfx_bench.cmd --plan default --limit 8 --repeats 1 --frames 60 --out-dir logs-test
run_gfx_bench.cmd --plan-file plan.example.json --repeats 2
```

Запуск из репозитория (без упаковки):

```bat
python tools\gfx_bench\mt_gfx_bench.py --list
python tools\gfx_bench\mt_gfx_bench.py --dry-run ^
  --exe output\last-build\cleanroom\mt_app.exe --data-dir .
python tools\gfx_bench\mt_gfx_bench.py ^
  --exe output\last-build\cleanroom\mt_app.exe --data-dir . --out-dir logs
```

## Состав комплекта

Готовый комплект собирается в `output/t137-benchmark` (см. раздел «Сборка
комплекта») и содержит:

| Файл / каталог | Назначение |
|---|---|
| `run_oneclick_short.cmd` | One-click short-режим: один файл `logs\runs_short.csv`, пауза и путь к файлу |
| `run_short.cmd` | Short-режим с произвольными аргументами (пишет только `runs_short.csv`) |
| `run_gfx_bench_oneclick.cmd` | Запуск одним кликом с параметрами по умолчанию, паузой и путём к логам (полный лог сессии) |
| `run_gfx_bench.cmd` | Запуск с произвольными аргументами (предпочитает встроенный Python) |
| `mt_gfx_bench.py` | Основной скрипт: CLI, план, запуск прогонов, логи |
| `bench_core.py` | Ядро: 10 важных настроек, 3 minor-набора, план, парсер `mt_app`, метаданные |
| `plan.example.json` | Шаблон пользовательского плана |
| `README.md` | Эта инструкция |
| `mt_app.exe` | Сборка приложения (обычно `cleanroom` из `output/last-build`) |
| `python/` | Портативный Python runtime (`python.exe`, `python3XY.dll`, `python3.dll`, `vcruntime*.dll`, `Lib/`, `LICENSE.txt`) |
| `data/levels/` | Уровни (`race_ring`, `bando`) |
| `data/presets/` | Пресеты дронов и профиль входа HID |
| `data/assets/ui/` | Ресурсы интерфейса |
| `MANIFEST.json` | Список файлов, размеры, SHA-256, сведения о встроенном Python и размере комплекта |
| `logs/` | Появляется после запуска: `logs/runs_short.csv` (short) и/или каталоги сессий `logs/<session-id>/` (полный режим) |

В репозитории те же файлы инструмента лежат в `tools/gfx_bench/`. Бинарники,
логи, встроенный Python и каталог `output/` в git не коммитятся.

## Что нужно для запуска

1. Windows 10/11 x64.
2. Python на целевом ПК **не требуется**: в комплекте есть портативный
   `python\python.exe` (stdlib Python 3.11+/3.12, лицензия PSF лежит в
   `python\LICENSE.txt`). При наличии системного Python лаунчеры всё равно
   сначала используют встроенный.
3. `mt_app.exe` — оконная сборка с SDL3/GL (`MT_ENABLE_SDL=ON`), например
   `output/last-build/cleanroom/mt_app.exe` или сборка
   `windows-clangcl-cleanroom`. Headless-сборка без SDL подходит только для
   проверки CLI/парсинга: реальные FPS в ней не измеряются.
4. Данные для запуска: `levels/`, `presets/`, `assets/ui/`.

**Где взять `mt_app.exe` и данные.** Собрать из репозитория (см.
`docs/DEV_SETUP.md`) или взять готовую сборку из `output/last-build/<backend>/`.
Данные лежат в корне репозитория: `levels/race_ring/race_ring.mtlvl`,
`levels/bando/bando.mtlvl`, `presets/drone_5_freestyle.json`,
`presets/drone_3_cinewhoop.json`, `presets/input_profile_elrs.json`,
`assets/ui/`.

**Важно про пути UI-ресурсов.** `mt_app.exe` читает `assets/ui` (и профиль HID
по умолчанию) по пути, вшитому при сборке (`MT_ASSETS_UI_DIR`). Бенчмарк
передаёт `--level`, `--preset`, `--settings`, `--hid-profile` явно из
`--data-dir`, поэтому эти данные подхватываются из комплекта, но UI-ресурсы
на другом ПК требуют сборки `mt_app.exe` на этом ПК или сохранения пути
репозитория, указанного при сборке.

## Параметры командной строки

| Параметр | По умолчанию | Описание |
|---|---|---|
| `--exe PATH` | `mt_app.exe` рядом со скриптом | Путь к `mt_app.exe` |
| `--data-dir PATH` | `<скрипт>/data` или корень репозитория | Каталог с `levels/`, `presets/`, `assets/ui/` |
| `--out-dir PATH` | `logs` | Родительский каталог сессий: `<out-dir>/<session-id>/` |
| `--plan {default,full}` | `default` | Встроенный план конфигураций |
| `--plan-file PATH` | — | Пользовательский JSON-план (см. ниже) |
| `--list` | — | Показать пункты, покрытие, minor-наборы и все конфигурации без запусков |
| `--dry-run` | — | Проверить пути и показать план/пример команды без запусков |
| `--limit N` | — | Взять первые `N` конфигураций плана |
| `--repeats N` | `3` | Число повторов каждой конфигурации |
| `--frames N` | `140` для `stage4-bando`/`stage4`, `100` для `snr` | Кадров на прогон |
| `--scenario NAME` | `stage4-bando` | Сценарий `mt_app` (`stage4-bando`, `stage4`, `snr`) |
| `--warmup N` | `1` | Прогревных прогонов базового профиля в начале сессии (`0` — выкл.) |
| `--timeout SEC` | `180` | Таймаут одного прогона в секундах |
| `--session-id ID` | UTC `ГГГГММДД-ЧЧММСС-ммм` | Имя каталога сессии |
| `--extra-arg ARG` | — | Дополнительный аргумент для `mt_app` (для значений с `--` форма `--extra-arg=--headless`) |
| `--build-version STR` | `unknown` | Версия сборки в заголовке лога |
| `--commit STR` | из `git` | Коммит в заголовке лога |
| `--no-meta-probe` | — | Не опрашивать Windows через PowerShell (метаданные частично `unknown`) |
| `--meta-probe-timeout SEC` | `15` | Таймаут локального опроса метаинформации |
| `--short` | — | Short-режим: писать только `<out-dir>/runs_short.csv` (настройки + fps + метрики) |

`--list` и `--dry-run` не запускают `mt_app` и не создают файлов (ни сессии, ни
`runs_short.csv`).

## Сценарий, базовый профиль и компактная матрица

**Сценарий по умолчанию — `stage4-bando`** (140 кадров): самый тяжёлый
короткий сценарий (полёт на уровне bando с плотными коллизиями и наземной
сценой). Команда всегда передаёт `--profile`, `--vsync 0` (VSync принудительно
выключен), явные `--width` / `--height`, `--window-mode`, `--internal-scale`,
`--visibility` и её силы, `--level`, `--preset`, `--settings`, `--calibration`,
`--hid-profile`. Длительность (`--frames`), прогрев и повторы одинаковы для
всех конфигураций.

**Базовый профиль** (major-настройки) совпадает со значениями пресета
Performance (T-114) и использует независимые поля `1920x1080`, `window`,
`vsync=0`; минорные поля базового профиля соответствуют набору `medium`.

### 10 самых важных настроек FPS (перебираются по значениям)

Состав выбран по RESEARCH-09 (§10, §12–§13), T-115…T-120 и T-124: это
настройки, напрямую меняющие разрешение внутреннего RT (пиксельная нагрузка),
режим представления (present-налог), стоимость пост-проходов/шейдеров и
видимость кадра. Для многозначных пунктов взято 3 значения, для булевых — оба
состояния; VSync принудительно 0 и в матрицу не входит.

| Пункт (`settings_graphics.json`) | Значения | Почему важен для FPS |
|---|---|---|
| `internal_scale_pct` | 25, 50, 125 | Квадратично меняет число пикселей рендера/пост-проходов (25% — Performance, 125% — SSAA True); главный рычаг FPS по T-117/research 09 |
| `quality` | low, medium, high | Влияет на разрешение/детализацию сцены, LOD и набор шейдеров/эффектов (`rr_quality`) |
| `resolution` | 1280x720, 1920x1080, 2560x1440 | Размер выходного кадра и стоимость финального композита/UI/OSD; 1080p — цель T-122 |
| `window_mode` | window, borderless, fullscreen | Present-налог окна (до ~9–13 мс на 9600 GT по research 09 §4.3) и путь swap |
| `post_enabled` | true, false | Общий выключатель постобработки: NO_POST fast-path убирает полноэкранные проходы (T-115) |
| `post_optics` | true, false | Проход `post_optics` (оптика/visibility prep), отдельная стоимость на кадр (T-115/T-116) |
| `post_vtx` | true, false | Проход `post_vtx` (FPV-эффекты/виньетка/CRT/AGC), крупная доля пост-стоимости (T-115/T-118) |
| `post_grade` | true, false | Финальный `post_grade`/fused-композит и апскейл (T-115/T-118) |
| `visibility_mode` | off, contrast, contrast_presharp | Source-res visibility prep при 25–99%: отключение/включение меняет стоимость `post_optics` и читаемость (T-116) |
| `fx_crt` | true, false | CRT/scanlines-ветка в пост-обработке: заметно меняет шейдерный путь и стоимость на слабых GPU (T-115/T-118) |

Каждое значение каждого из 10 пунктов реально попадает в прогоны (покрытие
считается в `plan.json`, заголовке лога и выводится в `--list`).

### 13 наименее важных настроек: 3 предустановленных набора (minor bundles)

Эти 13 полей (`fx_agc`, `fx_vignette`, `fx_dither`, `fx_saturation`, `fx_ca`,
`visibility_contrast_strength`, `visibility_presharp_strength`, `osd`, `hud`,
`osd_mode`, `hud_scale_pct`, `osd_alpha_pct`, `camera_profile`) не
перебираются поштучно. Вместо этого заданы три набора с разным влиянием на
FPS; значения всех 13 полей явно зафиксированы:

| Поле | `light` | `medium` (базовый Performance) | `heavy` |
|---|---:|---:|---:|
| `fx_agc` | false | false | true |
| `fx_vignette` | false | false | true |
| `fx_dither` | false | false | true |
| `fx_saturation` | false | false | true |
| `fx_ca` | false | false | true |
| `visibility_contrast_strength` | 0.0 | 1.5 | 2.0 |
| `visibility_presharp_strength` | 0.0 | 1.0 | 2.0 |
| `osd` | false | true | true |
| `hud` | false | true | true |
| `osd_mode` | realistic | readable | readable |
| `hud_scale_pct` | 75 | 100 | 125 |
| `osd_alpha_pct` | 0 | 80 | 100 |
| `camera_profile` | 0 | 0 | 4 |

Обоснование влияния на FPS:

- **`light`** — минорные эффекты выключены, силы visibility 0, OSD/HUD
  выключены, HUD 75%, alpha 0%, camera P1. Минимальная дополнительная
  нагрузка, ожидаемо наибольший FPS среди наборов: нет пост-эффектов и
  полноэкранного UI/OSD (по T-119/D-40 отключение HUD/OSD на 1080p экономит
  fill-rate, до ~5–8 мс на 9600 GT).
- **`medium`** — базовый набор Performance: минорные эффекты выключены,
  visibility 1.5/1.0, OSD/HUD включены (100%/80%, readable), camera P1.
  Нейтральное/среднее влияние и эталон для сравнения; visibility prep даёт
  около +0.5–2.3 мс (RESEARCH-09 §13), OSD/HUD — умеренную стоимость.
- **`heavy`** — включены все минорные эффекты (AGC/vignette/dither/saturation/
  CA), силы visibility 2.0/2.0, HUD 125%, alpha 100%, camera P5 (4).
  Максимальная нагрузка на пост-обработку и UI/OSD, ожидаемо наименьший FPS:
  CA/dither/saturation/AGC/vignette добавляют выборки и ALU в
  `post_optics`/`post_vtx`/`post_grade`, увеличенные HUD/alpha — fill-rate
  UI/OSD; на 9600 GT 1080p потеря относительно `medium` — несколько мс
  (T-115/T-116/T-118).

В каждом плане/снимке/строке прогона фиксируются имя набора (`minor_bundle`)
и полный снимок применённых значений всех 23 настроек.

### Планы и число комбинаций

Полный фактор 10 важных настроек × 3 набора дал бы 23328 конфигураций, поэтому
встроенные планы компактные, а все конфигурации явно перечисляются в
`plan.json` и `--list`:

- **`default` — 48 конфигураций.** Для каждого из 3 minor-наборов: базовый
  профиль + перебор всех значений 10 важных настроек по одному (OAT/sweep от
  базового профиля; 1 базовый + 15 вариаций = 16 конфигураций на набор;
  16 × 3 = 48). Покрыты все 10 настроек, все их значения и все 3 набора.
- **`full` — 264 конфигурации.** Для каждого из 3 minor-наборов: полный фактор
  4 ключевых измерений `internal_scale_pct × quality × window_mode ×
  resolution` (81) + OAT-перебор остальных 6 важных настроек (7 вариаций):
  (81 + 7) × 3 = 264.
- **Пользовательский план** (`--plan-file`): JSON-объект с полями `plan_id`,
  `description`, `base`, `dimensions` (только 10 важных настроек),
  `bundles` (подмножество `light`/`medium`/`heavy` или `all`), `factorial`
  (список важных настроек для полного фактора или `all`), `sweep_rest`
  (`true`/`false`) и/или `configs` (явный список снимков с `minor_bundle`).
  Пример — `plan.example.json`. Защита от гигантского плана: предварительная
  оценка числа конфигураций и жёсткий лимит `MAX_PLAN_CONFIGS = 5000`; при
  превышении `--list`/`--dry-run`/запуск завершаются ошибкой с оценкой и
  подсказкой уменьшить `factorial`, число `bundles` или взять явный `configs`.
  Минорные поля нельзя указать в `factorial`/`dimensions` — они задаются
  наборами.

**Число прогонов и оценка времени** (`--repeats 3`, `--warmup 1`):

| План | Конфигураций | Прогонов (1 прогрев + 3 повтора) | Ориентировочно времени |
|---|---:|---:|---|
| `default` | 48 | 1 + 48 × 3 = **145** | ~10–25 мин на 9600 GT (140 кадров `stage4-bando`), ~2–6 мин на современном GPU |
| `full` | 264 | 1 + 264 × 3 = **793** | ~1–2 ч на 9600 GT, ~15–35 мин на современном GPU |

Оценка времени зависит от GPU, разрешения, масштаба и пост-эффектов (один
прогон `stage4-bando` 140 кадров занимает от ~2–3 с на 25% до ~10–15 с на
125%/2560×1440 слабой карте); это не измеренный FPS, а ориентир для
планирования. Для быстрой проверки используйте `--limit 8 --repeats 1
--frames 60` или `--dry-run`.

## Как передаются настройки в mt_app

Перед каждым прогоном бенчмарк атомарно пишет полный `settings_graphics.json`
(схема T-114, `format_version: 1`, `preset: custom`, `base_preset:
performance`) в рабочий каталог сессии `<session>/work/settings_graphics.json`
и передаёт `--settings <session>/work/settings_ui.json` (файл лежит рядом).
Точный документ для каждой конфигурации сохраняется в
`<session>/configs/<config_id>.json`, а командная строка — в
`raw/<run_id>.txt`, `runs.jsonl` (поле `command`) и `runs.csv` (поле
`command_json`). Значения, продублированные в CLI (`--window-mode`,
`--internal-scale`, `--visibility*`, `--width`, `--height`, `--vsync 0`),
всегда согласованы со снимком. После прогона из строки `mt_app: OK` сохраняется
блок `reported` (`gfx_*`, `window_mode`, `internal_scale_pct`, `visibility*`,
`vsync`, `gfx_res`, ...) — по нему видно, что реально применило приложение.

## Short-режим: один файл runs_short.csv

При запуске с `--short` (или через `run_short.cmd` / `run_oneclick_short.cmd`)
в каталоге `--out-dir` (по умолчанию `logs`) создаётся **ровно один файл**:
`<out-dir>/runs_short.csv`. Никакие `metadata.json`, `plan.json`, `runs.jsonl`,
`runs.csv`, `raw/`, `configs/`, `work/` и другие файлы/каталоги в `--out-dir`
не создаются. Рабочие файлы для `mt_app` (`settings_graphics.json`,
`settings_ui.json`, калибровка, HID) кладутся во временный каталог ОС
(`tempfile.TemporaryDirectory`) вне логов и удаляются после запуска. Дампы
stdout/stderr не сохраняются.

Состав `runs_short.csv`: строка заголовка и далее по строке на измеренный
прогон. Столбцы — **только**:

1. 23 значения настроек `settings_graphics.json` (в порядке схемы):
   `internal_scale_pct`, `quality`, `post_enabled`, `post_optics`, `post_vtx`,
   `post_grade`, `fx_agc`, `fx_crt`, `fx_vignette`, `fx_dither`,
   `fx_saturation`, `fx_ca`, `visibility_mode`,
   `visibility_contrast_strength`, `visibility_presharp_strength`, `osd`,
   `hud`, `osd_mode`, `hud_scale_pct`, `osd_alpha_pct`, `camera_profile`,
   `resolution`, `window_mode` (`vsync` не включается — он всегда 0);
2. `fps` — средний FPS (`fps_mean` из `mt_app: PROFILE`);
3. 4 ключевые метрики: `mean_ms`, `p95_ms`, `p99_ms`, `max_ms`.

Почему выбраны именно эти 4 метрики: `mean_ms` дублирует средний FPS в
миллисекундах для прямого сравнения бюджета кадра; `p95_ms` — целевой порог
T-122 (p95 ≤ 16.7 мс); `p99_ms` — хвостовые просадки/1% низких FPS; `max_ms` —
худший кадр/фриз. `median_ms` и `min_ms` опущены как менее критичные для
приёмки и ресёрча; при необходимости они есть в полном режиме.

В `runs_short.csv` **нет** команд запуска, `config_id`/имён конфигураций,
повторов, timestamp/дат, статусов/ошибок, путей, метаданных, имён
minor-наборов, комментариев и любого другого текста. Если прогон не удался
(ошибка, таймаут, нет `PROFILE`), строка со значениями настроек всё равно
пишется, а поля `fps`/`mean_ms`/`p95_ms`/`p99_ms`/`max_ms` остаются пустыми;
сессия продолжается. Прогрев (`--warmup`) выполняется для прогрева GPU, но в
`runs_short.csv` не пишется (в short-формате нет колонки типа прогона; в
полном режиме он логируется как `kind=warmup`). Число строк данных равно
`число_конфигураций × --repeats`.

Повторный запуск: **append**. Если `runs_short.csv` отсутствует или пуст,
сначала пишется строка заголовка; если файл уже есть, новые строки
дописываются в конец без повторного заголовка (удобно накапливать прогоны с
одного ПК в один файл). Удалите/переименуйте файл вручную, чтобы начать
заново. При `--dry-run` и `--list` файлы не создаются.

## Полный лог сессии

Каталог сессии: `<out-dir>/<session-id>/`, по умолчанию `logs/<session-id>/`.

| Файл | Содержимое |
|---|---|
| `metadata.json` | Заголовок сессии: метаинформация о ПК, ОС, GPU/драйвере, CPU/RAM, мониторах, сборке/коммите, exe (SHA-256), сценарии, протоколе и плане (включая определения minor-наборов) |
| `plan.json` | Явный план: 10 важных настроек, 3 minor-набора с описанием/влиянием/значениями, покрытие, полный список конфигураций со снимками настроек и `minor_bundle` |
| `configs/<config_id>.json` | Точный `settings_graphics.json`, записанный для конфигурации (`WARMUP.json` — для прогрева) |
| `runs.jsonl` | Первая строка — заголовок (та же метаинформация), далее по одной JSON-строке на прогон |
| `runs.csv` | Таблица прогонов: первая строка — имена столбцов, далее по строке на прогон |
| `raw/<run_id>.txt` | Полный stdout/stderr прогона, команда и `minor_bundle` (для отладки) |

### Timestamp с точностью до миллисекунд

**Каждая** запись заголовка и каждый прогон содержат два поля времени:

- `timestamp_iso` — UTC ISO-8601 с миллисекундами: `YYYY-MM-DDTHH:MM:SS.mmmZ`;
- `epoch_ms` — целое число миллисекунд с Unix epoch (UTC).

Время в записи прогона — момент старта запуска. `duration_ms` — фактическая
длительность запуска процесса. В `plan.json` время записано в
`generated_at_iso` / `generated_epoch_ms`.

### Метаинформация один раз в заголовке

Модель GPU и версия драйвера, ОС и сборка, CPU и RAM, монитор/режим экрана,
версия сборки и коммит, дата/время, версия инструмента и плана, сценарий и
базовые настройки пишутся **только** в заголовок (`metadata.json` и первая
строка `runs.jsonl`). В строках прогонов этих данных нет — они не дублируются.
Метаинформация собирается локально: PowerShell `Get-CimInstance` (WMI/CIM),
`git`, чтение файла exe; при недоступности поля получают `unknown`, а причина
фиксируется в `probe`. Сетевых запросов нет.

### Поля строки прогона

В `runs.jsonl` запись прогона (`record: "run"`) содержит:

- `run_id` (`R0001`, ...), `kind` (`measure` / `warmup`), `config_id`,
  `config_name`, `minor_bundle` (`light`/`medium`/`heavy`/`custom`), `repeat`
  (0 для прогрева);
- `timestamp_iso`, `epoch_ms`, `duration_ms`, `exit_code`, `timed_out`,
  `status` (`ok`, `nonzero_exit`, `timeout`, `no_profile`, `launch_error`),
  `error_tag` (`MT-E-...`), `error`;
- `settings` — полный снимок применённых настроек (все 23 поля), `cli_overrides`
  — значения, переданные в CLI, `command` — полная команда запуска;
- `metrics`: `frames`, `profile_frames`, `mean_ms`, `median_ms`, `p95_ms`,
  `p99_ms`, `min_ms`, `max_ms`, `fps_mean`, `fps_median`, `fps_p95`,
  `fps_p99`, `fps_min` (= 1000 / `max_ms`), `fps_max` (= 1000 / `min_ms`),
  `ok_fps`, `ok_frame_ms`, `draw_calls`, `triangles`, `vram_kb`, `asset_vram`,
  `width`, `height`, `window_requested`, `window_drawable`, `stalls_50ms`,
  `stalls_100ms`, `stalls_250ms`, `nan`, `respawns`, `crashes`,
  `flight_starts`, `fc_armed`, `stable`;
- `reported` — значения из `mt_app: OK` (подтверждение применённых настроек).

FPS и время кадра берутся из `mt_app: PROFILE` (`mean_ms`, `median_ms`,
`p95_ms`, `p99_ms`, `min_ms`, `max_ms`; `mt_app` печатает их с аддитивными
`p99_ms` и `min_ms` из T-137). Если сборка `mt_app` ещё не содержит `p99_ms`
или `min_ms`, соответствующие поля будут пустыми (`null`). `ok_fps` и
`ok_frame_ms` — средняя FPS/длительность кадра из `mt_app: OK` (только оконный
запуск). `draw_calls`, `triangles`, `vram_kb` — из `mt_app: OK` оконного
запуска. В headless-режиме FPS/DC/tris/VRAM отсутствуют (это нормально).

`stable` равно `true`, если `status = ok`, `nan = 0`, `crashes = 0` и нет
фризов `stalls_250ms`. Падение, ненулевой код возврата или таймаут одного
прогона не прерывают сессию: запись со статусом ошибки пишется в лог, и
выполнение продолжается. Итог по статусам печатается в конце.

В `runs.csv` те же данные плоскими столбцами (включая `minor_bundle`); полные
снимки и блоки лежат в столбцах `settings_json`, `cli_overrides_json`,
`reported_json`, `command_json`. Пустые значения — пустая строка.

## Как использовать логи в T-122 и передать в T-124

- **T-124 (ресёрч влияния настроек):** передать каталоги `logs/<session-id>/`
  целиком (или zip) с разных ПК. Для анализа нужны `metadata.json`
  (характеристики ПК), `plan.json` (матрица и minor-наборы) и `runs.csv` /
  `runs.jsonl`. Фильтруйте `kind = measure`, сопоставляйте `minor_bundle` и
  снимок `settings`; `sweep:*`-конфигурации дают изолированное влияние одного
  важного пункта при фиксированном minor-наборе, три набора — влияние группы
  минорных настроек (light/medium/heavy) на одном и том же major-профиле.
- **T-122 (приёмка 9600 GT 1080p):** используйте конфигурации с
  `resolution = 1920x1080`, нужным `minor_bundle` (обычно `medium` —
  эквивалент Performance), `window_mode = window|borderless`, нужными
  `quality`/`internal_scale_pct`; берите не менее 3 повторов (`repeat` 1..3),
  проверяйте `mean_ms`, `median_ms`, `p95_ms`, `p99_ms`, `min_ms`, `max_ms`,
  `fps_*`, `draw_calls`, `triangles`, `vram_kb`, `status = ok`,
  `stable = true`. Для контрольных прогонов вне матрицы используйте
  `--plan-file` с явным списком `configs`.
- Имя сессии содержит UTC-время; при сборе с нескольких ПК переименуйте или
  пометьте каталоги (например, `9600gt-ddr2`, `1050ti`) — метаинформация о
  GPU внутри `metadata.json`.

## Сборка комплекта в output (со встроенным Python)

Скрипт упаковки (stdlib) копирует инструмент, README, шаблон плана, оба
лаунчера, exe, данные и портативный Python runtime в каталог назначения (по
умолчанию `output/t137-benchmark`; каталог `output/` в git игнорируется):

```bat
python tools\gfx_bench\package_bundle.py ^
  --dest output\t137-benchmark ^
  --exe output\last-build\cleanroom\mt_app.exe
```

Параметры: `--repo` (корень репозитория с данными), `--data-dir` (каталог с
`levels/`, `presets/`, `assets/ui/`), `--exe`, `--dest`, `--python-dir`
(каталог локальной установки Python 3.11+/3.12; по умолчанию берётся из
`T137_BUNDLE_PYTHON_DIR`, затем `sys.executable`, затем `C:\Python3*`),
`--force` (перезапись непустого каталога назначения).

Во встроенный `python/` попадают `python.exe`, `python3.dll`,
`pythonXY.dll`, `vcruntime*.dll`, минимальный `Lib/` (без `site-packages`,
`test`, `tkinter`, `idlelib`, `ensurepip`, `venv`, `unittest`, `asyncio`,
`email`, `html`, `xml`, `sqlite3` и т.п.) и `LICENSE.txt` (лицензия PSF).
Размер runtime — около 14.3 МБ, всего комплекта с `mt_app.exe` и данными —
около 28–29 МБ (точный размер и SHA-256 файлов — в `MANIFEST.json`, поля
`python_runtime` и `bundle_size_bytes`). После упаковки проверьте запуск на
машине без Python: `run_gfx_bench_oneclick.cmd` или
`run_gfx_bench.cmd --list` в каталоге комплекта. Бинарники, встроенный Python,
логи и `output/` в репозиторий не коммитятся.

## Ограничения

- Инструмент только для Windows x64; `mt_app` должен быть оконной сборкой
  SDL3/GL для реальных FPS. Headless-сборка проверяет только CLI/парсинг.
- 13 минорных настроек не перебираются поштучно: их влияние оценивается тремя
  наборами `light`/`medium`/`heavy`; отдельные значения можно проверить явным
  `--plan-file` с `configs` (в снимке будет `minor_bundle = custom` или
  определённый набор).
- В fullscreen фактический drawable равен режиму монитора/рабочего стола, а не
  запрошенному `--width/--height`; фактические значения — в
  `window_drawable`/`width`/`height` строки прогона.
- Фоновые задачи, энергосбережение и нагрев GPU влияют на результаты; для
  сравнимых замеров запускайте сессии на чистом стенде, все конфигурации с
  одинаковыми `--frames`, `--repeats` и прогревом.
- Пользовательский план ограничен 5000 конфигурациями (`MAX_PLAN_CONFIGS`);
  это защита от случайного миллионного плана.
- Метаинформация о GPU/драйвере/мониторе зависит от доступности WMI/CIM;
  при недоступности будет `unknown` (причину смотрите в `probe`).
- Каталог `logs/` содержит только локальные обезличенные метрики; секретов и
  сетевых данных инструмент не собирает.
- Short-режим намеренно не пишет timestamp, метаданные, статусы, имена
  наборов и команды (только настройки + fps + 4 метрики). Для диагностики
  ошибок, метаинформации о ПК и полного набора метрик (DC/tris/VRAM, min/median,
  стабильность) используйте полный режим и каталог `logs/<session-id>/`.
