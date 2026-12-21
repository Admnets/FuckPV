# Бенчмарк комбинаций настроек графики FuckPV (T-137, Windows)

Инструмент многократно запускает `mt_app` с каждой конфигурацией графических
настроек (включая разные разрешения и режимы окна `window` / `borderless` /
`fullscreen`) и сохраняет машиночитаемые логи сессии для приёмки T-122 и
исследования T-124.

Инструмент работает **строго локально**: только запускает `mt_app.exe` и пишет
файлы. Он не использует интернет, не скачивает данные, не отправляет
телеметрию и не обращается к ИИ-сервисам. Код написан только на stdlib Python
3.11+ (никаких сторонних пакетов).

## Состав комплекта

Готовый комплект собирается в `output/t137-benchmark` (см. раздел «Сборка
комплекта») и содержит:

| Файл / каталог | Назначение |
|---|---|
| `run_gfx_bench.cmd` | Запуск бенчмарка на Windows (вызывает Python 3.11+) |
| `mt_gfx_bench.py` | Основной скрипт: CLI, план, запуск прогонов, логи |
| `bench_core.py` | Ядро: матрица настроек, план, парсер вывода `mt_app`, метаданные |
| `plan.example.json` | Шаблон пользовательского плана |
| `README.md` | Эта инструкция |
| `mt_app.exe` | Сборка приложения (обычно `cleanroom` из `output/last-build`) |
| `data/levels/` | Уровни (`race_ring`, `bando`) |
| `data/presets/` | Пресеты дронов и профиль входа HID |
| `data/assets/ui/` | Ресурсы интерфейса |
| `MANIFEST.json` | Список файлов комплекта, размеры и SHA-256 |
| `logs/` | Появляется после запуска: каталоги сессий `logs/<session-id>/` |

В репозитории те же файлы инструмента лежат в `tools/gfx_bench/`. Бинарники,
логи и каталог `output/` в git не коммитятся.

## Что нужно для запуска

1. Windows 10/11 x64.
2. Python 3.11+ в `PATH` (или `py -3`). Внешние пакеты не нужны.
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
по умолчанию) по пути, вшитому при сборке (`MT_ASSETS_UI_DIR`). Поэтому на
другом компьютере либо собирайте `mt_app.exe` на этом ПК, либо сохраняйте путь
репозитория, указанный при сборке. Бенчмарк передаёт `--level`, `--preset`,
`--settings`, `--hid-profile` явно из `--data-dir`, поэтому эти данные
подхватываются из комплекта, но UI-ресурсы зависят от вшитого пути.

## Быстрый старт

Из каталога комплекта (`.cmd` сам переходит в свой каталог):

```bat
run_gfx_bench.cmd --list
run_gfx_bench.cmd --dry-run
run_gfx_bench.cmd
```

По умолчанию используются `mt_app.exe` из каталога комплекта, данные из
`data/`, логи пишутся в `logs/<session-id>/`, план `default`, сценарий
`stage4-bando`, 140 кадров, 3 повтора, 1 прогрев.

Запуск из репозитория (без упаковки):

```bat
python tools\gfx_bench\mt_gfx_bench.py --list
python tools\gfx_bench\mt_gfx_bench.py --dry-run ^
  --exe output\last-build\cleanroom\mt_app.exe --data-dir .
python tools\gfx_bench\mt_gfx_bench.py ^
  --exe output\last-build\cleanroom\mt_app.exe --data-dir . --out-dir logs
```

Примеры выбора плана и ограничений:

```bat
run_gfx_bench.cmd --plan full --repeats 3 --out-dir logs
run_gfx_bench.cmd --plan default --limit 10 --repeats 1 --frames 60 --out-dir logs-test
run_gfx_bench.cmd --plan-file plan.example.json --repeats 2
run_gfx_bench.cmd --scenario stage4 --frames 140 --repeats 3
```

### Параметры командной строки

| Параметр | По умолчанию | Описание |
|---|---|---|
| `--exe PATH` | `mt_app.exe` рядом со скриптом | Путь к `mt_app.exe` |
| `--data-dir PATH` | `<скрипт>/data` или корень репозитория | Каталог с `levels/`, `presets/`, `assets/ui/` |
| `--out-dir PATH` | `logs` | Родительский каталог сессий: `<out-dir>/<session-id>/` |
| `--plan {default,full}` | `default` | Встроенный план конфигураций |
| `--plan-file PATH` | — | Пользовательский JSON-план (см. ниже) |
| `--list` | — | Показать пункты, покрытие и все конфигурации без запусков |
| `--dry-run` | — | Проверить пути и показать план/пример команды без запусков |
| `--limit N` | — | Взять первые `N` конфигураций плана |
| `--repeats N` | `3` | Число повторов каждой конфигурации |
| `--frames N` | `140` для `stage4-bando`/`stage4`, `100` для `snr` | Кадров на прогон |
| `--scenario NAME` | `stage4-bando` | Сценарий `mt_app` (`stage4-bando`, `stage4`, `snr`) |
| `--warmup N` | `1` | Прогревных прогонов базового профиля в начале сессии (`0` — выкл.) |
| `--timeout SEC` | `180` | Таймаут одного прогона в секундах |
| `--session-id ID` | UTC `ГГГГММДД-ЧЧММСС-ммм` | Имя каталога сессии |
| `--extra-arg ARG` | — | Дополнительный аргумент для `mt_app` (пример: `--extra-arg=--headless`; для значения, начинающегося с `--`, используйте форму с `=`) |
| `--build-version STR` | `unknown` | Версия сборки в заголовке лога |
| `--commit STR` | из `git` | Коммит в заголовке лога |
| `--no-meta-probe` | — | Не опрашивать Windows через PowerShell (метаданные частично `unknown`) |
| `--meta-probe-timeout SEC` | `15` | Таймаут локального опроса метаинформации |

`--list` и `--dry-run` не запускают `mt_app` и не создают файлов сессии.

## Сценарий, базовый профиль и матрица настроек

**Сценарий по умолчанию — `stage4-bando`** (140 кадров): самый тяжёлый
короткий сценарий (полёт на уровне bando с плотными коллизиями и наземной
сценой, одновременно нагружает CPU и GPU). В начале сценария есть кадры
меню/загрузки, затем полёт, пауза и выход. Команда всегда передаёт
`--profile`, `--vsync 0` (VSync принудительно выключен), явные `--width` /
`--height`, `--window-mode`, `--internal-scale`, `--visibility` и её силы,
`--level`, `--preset`, `--settings`, `--calibration`, `--hid-profile`.
Длительность (`--frames`), прогрев и повторы одинаковы для всех конфигураций.

**Базовый профиль** (`base`) совпадает со значениями пресета Performance
(T-114) на preset-полях и использует независимые поля `1920x1080`, `window`,
`vsync=0`:

| Параметр | Базовое значение |
|---|---|
| `internal_scale_pct` | 25 |
| `quality` | medium |
| `post_enabled` | true |
| `post_optics` / `post_vtx` / `post_grade` | true / false / true (маска 5) |
| `fx_agc`, `fx_crt`, `fx_vignette`, `fx_dither`, `fx_saturation`, `fx_ca` | false |
| `visibility_mode` | contrast_presharp |
| `visibility_contrast_strength` / `visibility_presharp_strength` | 1.5 / 1.0 |
| `osd` / `hud` / `osd_mode` | true / true / readable |
| `hud_scale_pct` / `osd_alpha_pct` | 100 / 80 |
| `camera_profile` | 0 |
| `resolution` | 1920x1080 |
| `window_mode` | window |
| `vsync` | false (принудительно 0) |

**Матрица: 23 пункта настроек** (булевы — оба состояния, многозначные — 3
значения, VSync вне матрицы):

| Пункт (поле `settings_graphics.json`) | Значения в матрице |
|---|---|
| `internal_scale_pct` | 25, 50, 125 (минимум / середина / SSAA 1.25) |
| `quality` | low, medium, high |
| `post_enabled` | true, false |
| `post_optics`, `post_vtx`, `post_grade` | true, false (каждый) |
| `fx_agc`, `fx_crt`, `fx_vignette`, `fx_dither`, `fx_saturation`, `fx_ca` | true, false (каждый) |
| `visibility_mode` | off, contrast, contrast_presharp (из 4 значений взяты 3: минимум, одиночный contrast, максимум) |
| `visibility_contrast_strength` | 0, 1, 2 |
| `visibility_presharp_strength` | 0, 1, 2 |
| `osd`, `hud` | true, false |
| `osd_mode` | readable, realistic |
| `hud_scale_pct` | 75, 100, 125 |
| `osd_alpha_pct` | 0, 50, 100 |
| `camera_profile` | 0, 2, 4 (из 5 профилей) |
| `resolution` | 1280x720, 1920x1080, 2560x1440 (из 4 разрешений; 1600x900 опущен, 1920x1080 — цель T-122) |
| `window_mode` | window, borderless, fullscreen |

Полный фактор по всем 23 пунктам дал бы сотни миллионов конфигураций, поэтому
используются практичные планы с явным перечислением всех конфигураций:

- **`default` — 56 конфигураций.** Полный фактор ключевых рендер-измерений
  `internal_scale_pct × window_mode × resolution` (3 × 3 × 3 = 27, включая
  базовый профиль) + перебор всех значений каждого из остальных 20 пунктов по
  одному на базовом профиле (29 дополнительных конфигураций). Каждый пункт и
  все его значения гарантированно попадают в прогоны; покрытие считается в
  `plan.json` и заголовке лога.
- **`full` — 108 конфигураций.** То же, но фактор включает ещё и `quality`:
  `internal_scale_pct × quality × window_mode × resolution` (3⁴ = 81, включая
  базовый) + перебор остальных 19 пунктов на базовом профиле (27 конфигураций).
- **Пользовательский план** (`--plan-file`): JSON-объект с полями
  `plan_id`, `description`, `base` (переопределения базы), `dimensions`
  (переопределение списков значений), `factorial` (список пунктов для полного
  фактора или `"all"`), `sweep_rest` (`true`/`false`) и/или `configs` (явный
  список снимков настроек). Пример — `plan.example.json`.

При `--repeats 3` и `--warmup 1` план `default` даёт 1 + 56 × 3 = 169 прогонов
(`full` — 1 + 108 × 3 = 325). Ориентировочное время зависит от GPU и
разрешения; для быстрой проверки используйте `--limit`, `--repeats 1` и
`--frames 60`. Прогрев — один прогон базового профиля в начале сессии (вид
записи `warmup`, в расчёт не входит).

## Как передаются настройки в mt_app

Перед каждым прогоном бенчмарк атомарно пишет полный
`settings_graphics.json` (схема T-114, `format_version: 1`, `preset: custom`,
`base_preset: performance`) в рабочий каталог сессии
`<session>/work/settings_graphics.json` и передаёт
`--settings <session>/work/settings_ui.json` (файл лежит рядом). Точный
документ для каждой конфигурации сохраняется в
`<session>/configs/<config_id>.json`, а командная строка — в
`raw/<run_id>.txt`, `runs.jsonl` (поле `command`) и `runs.csv` (поле
`command_json`). Значения, продублированные в CLI (`--window-mode`,
`--internal-scale`, `--visibility*`, `--width`, `--height`, `--vsync 0`),
всегда согласованы со снимком. После прогона из строки `mt_app: OK` сохраняется
блок `reported` (`gfx_*`, `window_mode`, `internal_scale_pct`, `visibility*`,
`vsync`, `gfx_res`, ...) — по нему видно, что реально применило приложение.

## Логи сессии

Каталог сессии: `<out-dir>/<session-id>/`, по умолчанию `logs/<session-id>/`.

| Файл | Содержимое |
|---|---|
| `metadata.json` | Заголовок сессии: метаинформация о ПК, ОС, GPU/драйвере, CPU/RAM, мониторах, сборке/коммите, exe (SHA-256), сценарии, протоколе и плане |
| `plan.json` | Явный план: пункты, значения, покрытие, полный список конфигураций со снимками настроек |
| `configs/<config_id>.json` | Точный `settings_graphics.json`, записанный для конфигурации (`WARMUP.json` — для прогрева) |
| `runs.jsonl` | Первая строка — заголовок (та же метаинформация), далее по одной JSON-строке на прогон |
| `runs.csv` | Таблица прогонов: первая строка — имена столбцов, далее по строке на прогон |
| `raw/<run_id>.txt` | Полный stdout/stderr прогона и его команда (для отладки) |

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
  `config_name`, `repeat` (0 для прогрева);
- `timestamp_iso`, `epoch_ms`, `duration_ms`, `exit_code`, `timed_out`,
  `status` (`ok`, `nonzero_exit`, `timeout`, `no_profile`, `launch_error`),
  `error_tag` (`MT-E-...`), `error`;
- `settings` — полный снимок применённых настроек, `cli_overrides` — значения,
  переданные в CLI, `command` — полная команда запуска;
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
`p99_ms` и `min_ms` в T-137). Если сборка `mt_app` ещё не содержит `p99_ms` или
`min_ms`, соответствующие поля будут пустыми (`null`). `ok_fps` и `ok_frame_ms`
— средняя FPS/длительность кадра из `mt_app: OK` (только оконный запуск).
`draw_calls`, `triangles`, `vram_kb` — из `mt_app: OK` оконного запуска. В
headless-режиме FPS/DC/tris/VRAM отсутствуют (это нормально).

`stable` равно `true`, если `status = ok`, `nan = 0`, `crashes = 0` и нет
фризов `stalls_250ms`. Падение, ненулевой код возврата или таймаут одного
прогона не прерывают сессию: запись со статусом ошибки пишется в лог, и
выполнение продолжается. Итог по статусам печатается в конце.

В `runs.csv` те же данные плоскими столбцами; полные снимки и блоки лежат в
столбцах `settings_json`, `cli_overrides_json`, `reported_json`,
`command_json`. Пустые значения — пустая строка.

## Как использовать логи в T-122 и передать в T-124

- **T-124 (ресёрч влияния настроек):** передать каталоги
  `logs/<session-id>/` целиком (или zip) с разных ПК. Для анализа нужны
  `metadata.json` (характеристики ПК), `plan.json` (матрица) и `runs.csv` /
  `runs.jsonl`. Фильтруйте `kind = measure`, сопоставляйте `config_id` со
  снимком `settings` и сравнивайте `mean_ms`/`median_ms`/`p95_ms`/`p99_ms` по
  повторам; `sweep:*`-конфигурации дают изолированное влияние одного пункта,
  `fact:*` — взаимодействия масштаба, качества, разрешения и режима окна.
- **T-122 (приёмка 9600 GT 1080p):** используйте `config_name = base` и
  конфигурации с `resolution = 1920x1080`, `window_mode = window|borderless`,
  `quality`/`internal_scale_pct` из плана; берите не менее 3 повторов
  (`repeat` 1..3), проверяйте `mean_ms`, `median_ms`, `p95_ms`, `p99_ms`,
  `min_ms`, `max_ms`, `fps_*`, `draw_calls`, `triangles`, `vram_kb`,
  `status = ok`, `stable = true`. Для контрольных прогонов вне матрицы можно
  использовать `--plan-file` с явным списком `configs`.
- Имя сессии содержит UTC-время; при сборе с нескольких ПК переименуйте или
  пометьте каталоги (например, `9600gt-ddr2`, `1050ti`) — метаинформация о
  GPU внутри `metadata.json`.

## Сборка комплекта в output

Скрипт упаковки (stdlib) копирует инструмент, README, шаблон плана, exe и
данные в каталог назначения (по умолчанию `output/t137-benchmark`; каталог
`output/` в git игнорируется):

```bat
python tools\gfx_bench\package_bundle.py ^
  --dest output\t137-benchmark ^
  --exe output\last-build\cleanroom\mt_app.exe
```

Параметры: `--repo` (корень репозитория с данными), `--data-dir` (каталог с
`levels/`, `presets/`, `assets/ui/`), `--exe`, `--dest`, `--force` (перезапись
непустого каталога назначения). После упаковки в каталоге появятся
`MANIFEST.json` и `run_gfx_bench.cmd`; бинарники, логи и `output/` в репозиторий
не коммитятся.

## Ограничения

- Инструмент только для Windows; `mt_app` должен быть оконной сборкой
  SDL3/GL для реальных FPS. Headless-сборка проверяет только CLI/парсинг.
- `visibility_mode = presharp` и разрешение `1600x900` не входят в матрицу
  (правило 3 значений); их можно добавить своим планом.
- В fullscreen фактический drawable равен режиму монитора/рабочего стола, а не
  запрошенному `--width/--height`; фактические значения — в
  `window_drawable`/`width`/`height` строки прогона.
- Фоновые задачи, энергосбережение и нагрев GPU влияют на результаты; для
  сравнимых замеров запускайте сессии на чистом стенде, все конфигурации с
  одинаковыми `--frames`, `--repeats` и прогревом.
- `--repeats` и `--frames` меняют число прогонов и время; при больших
  разрешениях и полном посте один прогон может занимать десятки секунд.
- Метаинформация о GPU/драйвере/мониторе зависит от доступности WMI/CIM;
  при недоступности будет `unknown` (причину смотрите в `probe`).
- Каталог `logs/` содержит только локальные обезличенные метрики; секретов и
  сетевых данных инструмент не собирает.
