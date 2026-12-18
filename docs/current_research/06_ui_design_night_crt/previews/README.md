# previews — ключевые снимки макетов 06_ui_design_night_crt

Подборка PNG для приёмки PO/оркестратором (снято headless Edge 2026-12-18 из
`variants/fosfor/index.html`, `embed=1`, без сети). Все изображения — реальные снимки макетов
(дизайн «Фосфор» / night-crt-osd), не ручные рендеры; суммарно **26 файлов, 1 386 693 Б**.
Обновлены после раунда 2 ревью PO: текст 1:1 через CSS `zoom` (страйки 8–48 px, включая
1920×1080 и 4K), ellipsis без уменьшения кегля, tip «?» 18/22 px с обводкой 1 px в цвет
текста, единая типографическая шкала плашек, тултип 0 мс следование за мышью.

| Файл | Экран | Разрешение | Язык | Что показывает |
|---|---|---|---:|---|
| `main-640x360-ru.png` | MAIN | 640×360 | RU | главное меню на минимальном разрешении (8 px strike) |
| `main-1280x720-ru.png` | MAIN | 1280×720 | RU | главное меню, базовое разрешение (16/12 px) |
| `main-1920x1080-ru.png` | MAIN | 1920×1080 | RU | главное меню, 1.5×: 24/18 px, 1:1 без ресайза (CSS zoom) |
| `main-3840x2160-ru.png` | MAIN | 3840×2160 | RU | главное меню, 4K 3×: 48/36 px, 1:1 без ресайза |
| `flight-640x360-ru.png` | FLIGHT | 640×360 | RU | HUD + OSD + индикаторы стиков (Mode 2, ARM) |
| `flight-1280x720-ru.png` | FLIGHT | 1280×720 | RU | то же на базовом разрешении |
| `settings-input-1280x720-ru.png` | SETTINGS_INPUT | 1280×720 | RU | ввод: режим стиков, мастер калибровки, привязки, deadzone/trim/endpoints + tip «?» у «Мёртвой зоны» (22×22, 1 px, цвет текста) |
| `calibration-640x360-ru.png` | CALIBRATION | 640×360 | RU | мастер калибровки, шаг 3/6 на 640×360 |
| `calibration-1280x720-ru.png` | CALIBRATION | 1280×720 | RU | шаги, live-стики, полосы каналов, проверка/кнопки, tip 18×18 у «Ухода центра» |
| `calibration-1280x720-en.png` | CALIBRATION | 1280×720 | EN | английская локализация мастера |
| `bindings-1280x720-ru.png` | BINDINGS | 1280×720 | RU | функции/привязки MVP и post-MVP, автоопределение тумблера; теги 12 px в 20 px, кнопки body 16/38 px |
| `scrollbars-1280x720-ru.png` | SCROLLBARS | 1280×720 | RU | список настроек 16 строк (body 16, как SETTINGS), TEXT BOX со скроллом (лицензии/9 страйков), состояния/правила |
| `scrollbars-640x360-ru.png` | SCROLLBARS | 640×360 | RU | скроллбар и TEXT BOX на минимальном разрешении |
| `pid-rates-640x360-ru.png` | PID_RATES | 640×360 | RU | PID-таблица (левая сетка) и tip у FF на 640×360 |
| `pid-rates-1280x720-ru.png` | PID_RATES | 1280×720 | RU | PID-таблица (заголовок и значения body 16) + рейты (post-MVP макет) |
| `pid-rates-1280x720-en.png` | PID_RATES | 1280×720 | EN | английская локализация, выбранная ячейка |
| `modals-640x360-ru.png` | MODALS | 640×360 | RU | модалки с высотой по контенту (без обрезания подсказок/кнопок), RU |
| `modals-1280x720-en.png` | MODALS | 1280×720 | EN | то же на 1280×720, EN; единые роли title/body/small/buttons |
| `tips-640x360-ru.png` | TIPS | 640×360 | RU | ellipsis без уменьшения кегля (пунктир), tip «?» (normal/dim/accent/focus/disabled), TEXT BOX и правила |
| `tips-1280x720-ru.png` | TIPS | 1280×720 | RU | то же на базовом разрешении |
| `tips-1280x720-en.png` | TIPS | 1280×720 | EN | английская локализация TIPS |
| `tips-1920x1080-ru.png` | TIPS | 1920×1080 | RU | TIPS на 1.5×: 24/18 px, 1:1 без ресайза глифов |
| `tips-3840x2160-ru.png` | TIPS | 3840×2160 | RU | TIPS на 4K: 48/36 px, 1:1 без ресайза глифов |
| `tips-tooltip-ellipsis-1280x720-ru.png` | TIPS | 1280×720 | RU | открытый тултип полной строки (`?tip=demo-ell`), ховер 0 мс/следует за мышью |
| `tips-tooltip-icon-1280x720-ru.png` | TIPS | 1280×720 | RU | открытый тултип значка tip «?» (`?tip=demo-tip`) |
| `components-1-1280x720-ru.png` | COMPONENTS_1 | 1280×720 | RU | компоненты 1/3: панели, кнопки, селекторы, фокус, модалка; единые теги/кнопки/подписи |

## Как переснять

Из `docs/current_research/06_ui_design_night_crt/` (Windows, Edge; temp-каталог вне репозитория):

```powershell
python tools/shot_matrix.py <tempdir> --screens MAIN,FLIGHT,SETTINGS_INPUT,CALIBRATION,BINDINGS,SCROLLBARS,TIPS,PID_RATES,MODALS,COMPONENTS_1 --langs ru,en --res 640x360,1280x720
python tools/shot_matrix.py <tempdir> --screens TIPS,MAIN --langs ru --res 1920x1080,3840x2160
python tools/shot_matrix.py <tempdir> --screens TIPS --langs ru --res 1280x720 --extra "tip=demo-ell" --suffix -ell
python tools/shot_matrix.py <tempdir> --screens TIPS --langs ru --res 1280x720 --extra "tip=demo-tip" --suffix -icon
python tools/analyze_shots.py <tempdir>
# затем выбрать нужные PNG из <tempdir> и скопировать в previews/ с именами таблицы выше
```

Точечная проверка (полную матрицу 126 снимков гоняет оркестратор при приёмке):
`python tools/check_tooltip.py` (0 мс, следование за мышью, фокус/Esc, 1280/1920),
`python tools/check_text_pixels.py` (1:1 текст с атласом на 640×360…3840×2160, 15 кейсов PASS),
`python tools/audit_layout.py --screens TIPS,MAIN,SETTINGS_INPUT,CALIBRATION,MODALS,COMPONENTS_1,PID_RATES,SCROLLBARS,BINDINGS --langs ru --res 640x360,1280x720,1920x1080`
(`with_issues=0`). Описание дизайна, источники и рекомендации — `../report.md`, статус — `../PROGRESS.md`.
