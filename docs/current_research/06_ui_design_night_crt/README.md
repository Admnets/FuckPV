# 06_ui_design_night_crt — детальные макеты UI FuckPV (night-crt-osd, IBM Plex Sans)

Исследование дополняет `research/06_camera_ui` и `docs/current_research/05_ui_design` в рамках
решения PO от 2026-12-18 (концепция **night-crt-osd**, шрифт **IBM Plex Sans**, растровый атлас).
**Статус: final — принят PO и слит в `main` 2026-12-18 (PR #78)** (2026-12-18: типографика/атласы v2.1 — 9 страйков 8–48 px, TODO 1–3 —
калибровка/биндинги, индикаторы стиков, скроллбары, PID-таблица, `previews/` — закрыты;
раунд 1 ревью PO: ellipsis + тултипы полной строки, tip «?», TEXT BOX со скроллом, модалки
без скролла (растут по высоте), аудит вёрстки — закрыты; **раунд 2 ревью PO**: ellipsis без
уменьшения шрифта, tip «?» по высоте строки с тонкой обводкой 1 px в цвет текста, исправлен
1920×1080/4K (CSS zoom вместо transform + страйки 2×/3×), единая типографическая шкала
плашек/кнопок/тегов, тултип 0 мс + следование за мышью — закрыты). При реализации T-074
pixel-perfect НЕ требуется: мелкие косяки макета допустимы, цель — максимальная схожесть «на глаз».
Главный документ — `report.md`; прогресс и пункты — `PROGRESS.md`. PR:
https://github.com/kotik-1337/FuckPV/pull/78 (squash-merged 2026-12-18); T-074 не начинать без
отдельного указания PO.

## Как открыть макеты (офлайн, без сети)

1. Откройте `index.html` в Chrome/Edge (двойной клик или `file://…/06_ui_design_night_crt/index.html`).
   Дизайн один: **«Фосфор»** (`night-crt-osd`). Просмотрщик позволяет выбрать:
    - **экран**: MAIN, LEVELS, FLIGHT, PAUSE, MODALS, 6 вкладок SETTINGS, CALIBRATION, BINDINGS,
      SCROLLBARS, TIPS (ellipsis + тултип, tip «?», TEXT BOX), PID_RATES (post-MVP), GARAGE (post-MVP),
      BOOT, COMPONENTS 1/3–3/3;
   - **язык**: RU / EN;
    - **разрешение**: 640×360 (0.5×), 1280×720 (1.0×), 1920×1080 (1.5×), 2560×1440 (2.0×),
      3840×2160 (3.0×) — кадр рендерится в iframe ровно в этом разрешении, масштаб
      `min(w/1280, h/720)` через CSS `zoom` (текст рисуется 1:1 в физических пикселях без
      ресайза глифов; `image-rendering: pixelated` для просмотрщика);
   - **поля (safe area)** — оверлей 64×36 (5 %).
2. Напрямую (если iframe ограничен политикой браузера для `file://`):
   `variants/fosfor/index.html`, `components.html`.
   Параметры URL: `?screen=MAIN&lang=ru&res=1280x720&safe=1`; для `components.html`: `?part=1|2|3`.
   Встраиваемый режим для headless-снимков: `?embed=1&screen=…&lang=…&res=…`.
   Диагностика: `&tip=<id>` принудительно открывает тултип (для превью), `&audit=1` пишет
   `<pre id="audit-out">` с находками обрезаний/наложений.
3. Вся вёрстка — только design-time HTML/CSS; рантайм — императивный `ui_layer` (C17,
   `RR_PASS_UI`, ≤ 2048 команд). CSS-шрифтов и внешних URL нет; весь видимый текст рисуется
   из растровых атласов IBM Plex Sans (9 хинтованных grayscale-AA strikes 8/12/16/18/24/32/24s/48/36 px,
   R8 0..255, 2 981 888 Б = 2.84 МиБ) через `shared/atlas-text.js` (canvas, пиксели копируются
   из атласа 1:1 в физические пиксели, tint по CSS `color`, `letter_spacing`). На 640×360
   выбирается страйк 8 px, на 1280×720 — 16/12 px, на 1920×1080 — 24/18 px, на 2560×1440 —
   32/24 px, на 3840×2160 — 48/36 px; pen/baseline привязаны к пиксельной сетке. Масштаб
   холста — CSS `zoom` (не `transform: scale()`), поэтому canvas не пересэмплируется браузером
   (проверка 1:1 — `tools/check_text_pixels.py`, тултип — `tools/check_tooltip.py`).

## Структура папки

```text
06_ui_design_night_crt/
├── report.md                    отчёт Deep Researcher (review; макеты/атласы/калибровка/стики/скроллбары)
├── README.md                    этот файл
├── PROGRESS.md                  статусы TODO, что сделано/открыто, команды
├── index.html                   офлайн-галерея/просмотрщик (экран/язык/разрешение/поля)
├── shared/
│   ├── atlas-text.js            рендерер текста v2.1 (AA, 9 strikes 8–48 px, 1:1 px, letter-spacing, ellipsis U+2026, наследование .sm)
│   ├── tooltip.js               тултип полной строки и tip «?» (ховер 0 мс, следование за мышью, фокус, safe area)
│   ├── mock.css                 общая сетка 1280×720, типографические роли/токены плашек, ellipsis/tip/tooltip, TEXT BOX
│   ├── mock.js                  переключение экранов/языка/разрешения (CSS zoom), MTText.setScale; ?tip/?audit
│   ├── viewer.css, viewer.js    оболочка просмотрщика
├── variants/
│   └── fosfor/{index.html,components.html,style.css}      «Фосфор» (night-crt-osd)
├── atlas/
│   ├── generate_atlas.ps1       TTF → .r8 + metrics.json (v2.1: GDI+ AntiAliasGridFit, 9 strikes 8–48 px)
│   ├── finalize_atlas.py        .r8 → PNG grayscale 8-bit + metrics.js (data URI), хеши
│   ├── verify_coverage.py       покрытие/атласы/хеши/AA/диакритика/правила (внешние ссылки и т.п.)
│   ├── metrics.json             codepoint→cell/col/row/advance, ячейки, baseline, tracking, хеши
│   ├── metrics.js               то же + встроенные PNG (data URI) для file://
│   ├── ui_font_xs.{r8,png}      8 px, 256×128 R8 AA (×0.5: body+small)
│   ├── ui_font_small.{r8,png}   12 px, 256×256 R8 AA (×1.0 small)
│   ├── ui_font.{r8,png}         16 px, 512×256 R8 AA (×1.0 body)
│   ├── ui_font_small_lg.{r8,png} 18 px, 512×256 R8 AA (×1.5 small)
│   ├── ui_font_lg.{r8,png}      24 px, 512×512 R8 AA (×1.5 body)
│   ├── ui_font_2x.{r8,png}      32 px, 1024×512 R8 AA (×2.0 body)
│   ├── ui_font_small_2x.{r8,png} 24 px, 512×512 R8 AA (×2.0 small; = ui_font_lg)
│   ├── ui_font_3x.{r8,png}      48 px, 1024×1024 R8 AA (×3.0 body)
│   ├── ui_font_small_3x.{r8,png} 36 px, 1024×512 R8 AA (×3.0 small)
│   ├── SOURCE.md                URL/коммит/дата/SHA-256 TTF, параметры v2, хеши артефактов
│   ├── OFL-IBM-Plex.txt         лицензия SIL OFL 1.1
│   └── coverage_report.{json,md} отчёт проверки покрытия/атласов/правил
├── colors/
│   ├── contrast.py              расчёт WCAG 2.1 для палитры «Фосфор»
│   └── contrast_report.{json,md}
├── tools/
│   ├── build_mockups.py         детерминированная генерация HTML макета из описателей
│   ├── shot_matrix.py           headless-съёмка (Edge) экранов/языков/разрешений в temp (фильтры --screens/--res/--langs/--extra)
│   ├── analyze_shots.py         анализ PNG (размер, пустота, доля цвета у краёв)
│   ├── audit_layout.py          headless-аудит обрезаний/наложений (?audit=1) с фильтрами --screens/--langs/--res
│   ├── check_text_pixels.py     проверка 1:1 текста с атласом на 640×360…3840×2160 (TIPS/MAIN/SETTINGS_INPUT)
│   └── check_tooltip.py         проверка тултипа в Edge: 0 мс, следование за мышью, фокус/Esc
└── previews/                    26 PNG ключевых экранов (640×360…3840×2160, RU/EN, тултипы) + README.md
```

## Перегенерация и проверки

```powershell
# атлас v2.1 (9 страйков 8–48 px; TTF скачать вне репозитория; URL и SHA-256 — в atlas/SOURCE.md)
powershell -NoProfile -ExecutionPolicy Bypass -File atlas/generate_atlas.ps1 `
  -TtfPath <путь_к_IBMPlexSans-Regular.ttf> -OutDir atlas
python atlas/verify_coverage.py          # покрытие + атласы/хеши/AA/диакритика + запреты

# макеты (после правок tools/build_mockups.py)
python tools/build_mockups.py
python atlas/verify_coverage.py

# контраст WCAG
python colors/contrast.py

# точечные проверки (headless Edge, вне репозитория; полную матрицу 126 снимков гоняет оркестратор при приёмке)
python tools/shot_matrix.py C:\Temp\shots06 --screens TIPS,MAIN --langs ru --res 640x360,1280x720,1920x1080,2560x1440,3840x2160
python tools/analyze_shots.py C:\Temp\shots06
python tools/audit_layout.py --screens TIPS,MAIN,SETTINGS_INPUT,CALIBRATION,MODALS,COMPONENTS_1,PID_RATES --langs ru,en --res 640x360,1280x720,1920x1080
python tools/check_tooltip.py            # 0 мс, следование за мышью, фокус/Esc, 1280/1920
python tools/check_text_pixels.py        # 1:1 текст с атласом, 640×360…3840×2160, TIPS/MAIN/SETTINGS_INPUT
# тултип в превью: --extra "tip=demo-ell" --suffix -ell (см. previews/README.md)

# гигиена кодировки (из корня репозитория)
python scripts/check_mojibake.py --root <repo>
```

TTF в репозиторий не коммитится; в `atlas/` лежат только производные атласы и лицензия OFL.
Открытие `index.html` и страниц макета не требует сети и локального сервера.
Итог текущей проверки: `verify_coverage.py` — PASS (191 глиф, 9 strikes 8–48 px, 171
используется, включая `…` U+2026 и `?` U+003F, 2 981 888 Б R8 = 2.84 МиБ, 0 ошибок);
`shot_matrix` — точечные серии (TIPS/MAIN на 5 разрешениях 640×360…3840×2160; 7 экранов на
640/1280/1920; тултипы), все `bad=0`; `analyze_shots` — `empty=0`; `audit_layout` — точечные
прогоны 27+2+6, `with_issues=0`, `errors=0`; `check_tooltip.py` — PASS (1280/1920);
`check_text_pixels.py` — PASS (15 кейсов, 0 расхождений с bitmap атласа); `contrast.py` — PASS
(включая scroll/stick/tip); `previews/` — 26 PNG (1 386 693 Б).
